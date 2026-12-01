"""本机调试传输、端点身份与有界 JSON 行协议。"""

from __future__ import annotations

import ctypes
import errno
import json
import os
import select
import signal
import socket
import struct
import subprocess
import sys
import time
from dataclasses import dataclass
from functools import cache
from pathlib import Path

if sys.platform == "win32":
    import _winapi
    from ctypes import wintypes

    _kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    _security = ctypes.WinDLL("advapi32", use_last_error=True)

    _kernel.GetNamedPipeServerProcessId.argtypes = (wintypes.HANDLE, ctypes.POINTER(wintypes.ULONG))
    _kernel.QueryFullProcessImageNameW.argtypes = (
        wintypes.HANDLE, wintypes.DWORD, wintypes.LPWSTR, ctypes.POINTER(wintypes.DWORD),
    )
    _kernel.LocalFree.argtypes = (ctypes.c_void_p,)
    _kernel.LocalFree.restype = ctypes.c_void_p
    _security.OpenProcessToken.argtypes = (wintypes.HANDLE, wintypes.DWORD, ctypes.POINTER(wintypes.HANDLE))
    _security.GetTokenInformation.argtypes = (
        wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p, wintypes.DWORD, ctypes.POINTER(wintypes.DWORD),
    )
    _security.ConvertSidToStringSidW.argtypes = (ctypes.c_void_p, ctypes.POINTER(wintypes.LPWSTR))
elif sys.platform == "darwin":
    _libc = ctypes.CDLL("/usr/lib/libSystem.B.dylib", use_errno=True)
    _libc.getpeereid.argtypes = (ctypes.c_int, ctypes.POINTER(ctypes.c_uint), ctypes.POINTER(ctypes.c_uint))
    _libproc = ctypes.CDLL("/usr/lib/libproc.dylib", use_errno=True)
    _libproc.proc_pidpath.argtypes = (ctypes.c_int, ctypes.c_void_p, ctypes.c_uint32)

CONNECT_TIMEOUT_SECONDS = 3
COMMAND_TIMEOUT_SECONDS = 180
REQUEST_LIMIT = 2 * 1024 * 1024
RESPONSE_LIMIT = 16 * 1024 * 1024
CHUNK_SIZE = 64 * 1024


class EndpointUnavailable(RuntimeError):
    """本机端点尚未监听。"""


class CommandFailure(RuntimeError):
    def __init__(self, message: str, exit_code: int = 1) -> None:
        super().__init__(message)
        self.exit_code = exit_code


@dataclass(frozen=True)
class Request:
    command: str
    frame: bytes


def encode_request(command: str, args: list[str]) -> Request:
    frame = json.dumps({
        "command": command, "args": {"values": args} if args else {},
    }, ensure_ascii=False, separators=(",", ":")).encode("utf-8") + b"\n"
    if len(frame) > REQUEST_LIMIT:
        raise CommandFailure("Debug request exceeds the size limit.")
    return Request(command, frame)


STATUS_REQUEST = encode_request("app.status", [])
QUIT_REQUEST = encode_request("app.quit", [])


def _remaining(deadline: float) -> float:
    remaining = deadline - time.monotonic()
    if remaining <= 0:
        raise TimeoutError("The Debug IPC deadline elapsed.")
    return remaining


def _windows_error(operation: str) -> OSError:
    return OSError(f"{operation} failed (WinError {ctypes.get_last_error()}).")


def _user_sid(process: int) -> str:
    token = wintypes.HANDLE()
    if not _security.OpenProcessToken(process, 0x0008, ctypes.byref(token)):
        raise _windows_error("OpenProcessToken")
    try:
        size = wintypes.DWORD()
        _security.GetTokenInformation(token, 1, None, 0, ctypes.byref(size))
        data = ctypes.create_string_buffer(size.value)
        if not _security.GetTokenInformation(token, 1, data, size, ctypes.byref(size)):
            raise _windows_error("GetTokenInformation(TokenUser)")
        sid = ctypes.cast(data, ctypes.POINTER(ctypes.c_void_p))[0]
        text = wintypes.LPWSTR()
        if not _security.ConvertSidToStringSidW(sid, ctypes.byref(text)):
            raise _windows_error("ConvertSidToStringSidW")
        try:
            return text.value
        finally:
            _kernel.LocalFree(ctypes.cast(text, ctypes.c_void_p))
    finally:
        _winapi.CloseHandle(token.value)


@cache
def _current_user_sid() -> str:
    return _user_sid(_winapi.GetCurrentProcess())


def endpoint_name() -> str:
    if sys.platform == "win32":
        return "AstraGram.Debug." + _current_user_sid()
    name = f"astragram-debug-{os.geteuid()}"
    if sys.platform == "darwin":
        return f"/tmp/{name}/control-v2.sock"
    if sys.platform.startswith("linux"):
        snap = os.environ.get("SNAP_INSTANCE_NAME")
        return f"snap.{snap}.{name}" if snap else name
    raise CommandFailure(f"Debug IPC is not supported on {sys.platform}.")


def _windows_process_executable(process: int) -> Path | None:
    if (_winapi.WaitForSingleObject(process, 0) != _winapi.WAIT_TIMEOUT
            or _user_sid(process) != _current_user_sid()):
        return None
    path = ctypes.create_unicode_buffer(32768)
    size = wintypes.DWORD(len(path))
    if not _kernel.QueryFullProcessImageNameW(process, 0, path, ctypes.byref(size)):
        if ctypes.get_last_error() in (6, 31):
            return None
        raise _windows_error("QueryFullProcessImageNameW")
    return Path(path.value).resolve()


def process_executable(pid: int) -> Path | None:
    if sys.platform == "win32":
        try:
            process = _winapi.OpenProcess(0x00101000, False, pid)
        except OSError as error:
            if error.winerror in (5, 87):
                return None
            raise
        try:
            return _windows_process_executable(process)
        finally:
            _winapi.CloseHandle(process)
    if sys.platform == "darwin":
        path = ctypes.create_string_buffer(4096)
        size = _libproc.proc_pidpath(pid, path, len(path))
        return Path(os.fsdecode(path.value)).resolve() if size > 0 else None
    try:
        return Path(os.readlink(f"/proc/{pid}/exe")).resolve()
    except (FileNotFoundError, PermissionError, ProcessLookupError):
        return None


def running_executable(expected: Path, *, deadline: float | None = None) -> bool:
    # 端点尚未就绪时也不能重复启动同一个 Debug 产物。
    if sys.platform == "win32":
        name = expected.name.replace("'", "''")
        command = [
            "powershell", "-NoProfile", "-Command",
            f"Get-CimInstance Win32_Process -Filter \"Name='{name}'\" | "
            "Select-Object -ExpandProperty ProcessId",
        ]
    else:
        command = ["ps", "-x", "-o", "pid="]
    timeout = 10 if deadline is None else min(10, _remaining(deadline))
    result = subprocess.run(command, capture_output=True, text=True, check=True, timeout=timeout)
    for line in result.stdout.splitlines():
        if deadline is not None:
            _remaining(deadline)
        if line.strip().isdigit() and process_executable(int(line)) == expected:
            return True
    return False


def _open_pidfd(pid: int) -> int | None:
    if not hasattr(os, "pidfd_open"):
        return None
    try:
        return os.pidfd_open(pid)
    except OSError as error:
        if error.errno not in (errno.ENOSYS, errno.ENODEV, errno.EPERM, errno.EACCES):
            raise
        return None


class _WindowsPipe:
    def __init__(self, name: str, deadline: float) -> None:
        path = "\\\\.\\pipe\\" + name
        while True:
            _remaining(deadline)
            try:
                self._handle = _winapi.CreateFile(
                    path, 0xC0000000, 0, 0, _winapi.OPEN_EXISTING,
                    _winapi.FILE_FLAG_OVERLAPPED | 0x00110000, 0,
                )
                break
            except OSError as error:
                if error.winerror == 2:
                    raise EndpointUnavailable("The Debug pipe is not listening.") from error
                if error.winerror != 231:
                    raise
            remaining_ms = int(_remaining(deadline) * 1000)
            if not remaining_ms:
                raise TimeoutError("The Debug pipe is busy.")
            try:
                _winapi.WaitNamedPipe(path, remaining_ms)
            except OSError as error:
                if error.winerror == 2:
                    raise EndpointUnavailable("The Debug pipe is not listening.") from error
                if error.winerror == 121:
                    raise TimeoutError("The Debug pipe is busy.") from error
                raise

        pid = wintypes.ULONG()
        if not _kernel.GetNamedPipeServerProcessId(self._handle, ctypes.byref(pid)):
            error = _windows_error("GetNamedPipeServerProcessId")
            self.close()
            raise error
        self.pid = pid.value

    def close(self) -> None:
        if self._handle is not None:
            _winapi.CloseHandle(self._handle)
            self._handle = None

    @staticmethod
    def _complete(operation, error: int, deadline: float) -> int:
        if error == _winapi.ERROR_IO_PENDING:
            try:
                milliseconds = max(0, int((deadline - time.monotonic()) * 1000))
                status = _winapi.WaitForSingleObject(operation.event, milliseconds)
                if status != _winapi.WAIT_OBJECT_0:
                    raise TimeoutError("The Debug pipe I/O deadline elapsed.")
            except BaseException:
                operation.cancel()
                operation.GetOverlappedResult(True)
                raise
        count, error = operation.GetOverlappedResult(True)
        if error:
            raise ctypes.WinError(error)
        return count

    def send(self, data: bytes, deadline: float) -> None:
        view = memoryview(data)
        while view:
            _remaining(deadline)
            operation, error = _winapi.WriteFile(self._handle, view[:CHUNK_SIZE], overlapped=True)
            count = self._complete(operation, error, deadline)
            if not count:
                raise EOFError("The Debug pipe closed during the write.")
            view = view[count:]

    def receive(self, size: int, deadline: float) -> bytes:
        _remaining(deadline)
        operation, error = _winapi.ReadFile(self._handle, size, overlapped=True)
        self._complete(operation, error, deadline)
        return operation.getbuffer()


class _UnixSocket:
    def __init__(self, name: str, deadline: float) -> None:
        self._socket = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        try:
            self._socket.settimeout(_remaining(deadline))
            try:
                self._socket.connect(name if sys.platform == "darwin" else "\0" + name)
            except OSError as error:
                if error.errno in (errno.ENOENT, errno.ECONNREFUSED):
                    raise EndpointUnavailable("The Debug socket is not listening.") from error
                raise
            self.pid, uid = self._peer_credentials()
            if uid != os.geteuid():
                raise CommandFailure(f"Unexpected Debug socket peer UID {uid}.")
        except BaseException:
            self.close()
            raise

    def _peer_credentials(self) -> tuple[int, int]:
        if sys.platform == "darwin":
            uid, gid = ctypes.c_uint(), ctypes.c_uint()
            if _libc.getpeereid(self._socket.fileno(), ctypes.byref(uid), ctypes.byref(gid)):
                raise OSError(f"getpeereid failed (errno {ctypes.get_errno()}).")
            # Darwin 的 LOCAL_PEERPID 位于 SOL_LOCAL 协议层。
            pid = self._socket.getsockopt(0, 2)
            return pid, uid.value
        fmt = "iII"
        credentials = self._socket.getsockopt(socket.SOL_SOCKET, socket.SO_PEERCRED, struct.calcsize(fmt))
        pid, uid, _gid = struct.unpack(fmt, credentials)
        return pid, uid

    def close(self) -> None:
        self._socket.close()

    def send(self, data: bytes, deadline: float) -> None:
        self._socket.settimeout(_remaining(deadline))
        self._socket.sendall(data)

    def receive(self, size: int, deadline: float) -> bytes:
        self._socket.settimeout(_remaining(deadline))
        return self._socket.recv(size)


def _connect(name: str, deadline: float | None) -> _WindowsPipe | _UnixSocket:
    connect_deadline = time.monotonic() + CONNECT_TIMEOUT_SECONDS
    if deadline is not None:
        connect_deadline = min(connect_deadline, deadline)
    if sys.platform == "win32":
        return _WindowsPipe(name, connect_deadline)
    return _UnixSocket(name, connect_deadline)


def _endpoint_is_listening(name: str, deadline: float) -> bool:
    try:
        channel = _connect(name, deadline)
    except EndpointUnavailable:
        return False
    channel.close()
    return True


class Connection:
    def __init__(
        self, name: str, executable: Path, directory: Path, isolated: bool, *, deadline: float | None = None,
    ) -> None:
        self.name = name
        self._executable = executable
        self._channel = _connect(name, deadline)
        self.pid = self._channel.pid
        self._buffer = bytearray()
        self._process = None
        self._pidfd = None
        try:
            if self.pid <= 0:
                raise CommandFailure("Debug IPC did not provide a valid peer PID.")
            if sys.platform == "win32":
                self._process = _winapi.OpenProcess(0x00101000, False, self.pid)
                actual_executable = _windows_process_executable(self._process)
            else:
                if sys.platform.startswith("linux"):
                    self._pidfd = _open_pidfd(self.pid)
                actual_executable = process_executable(self.pid)
            if actual_executable != executable:
                raise CommandFailure(f"Cannot verify Debug IPC PID {self.pid} as {executable}.")
            # 先取得进程句柄，再在新连接上取得应答，排除绑定前 PID 已被复用。
            info = self.request(STATUS_REQUEST, deadline=deadline)
            if (not isinstance(info, dict) or info.get("configuration") != "Debug"
                    or info.get("instanceId") != name or info.get("pid") != self.pid
                    or not isinstance(info.get("executable"), str)
                    or Path(info["executable"]).resolve() != executable):
                raise CommandFailure("Debug IPC returned an unexpected application identity.")
            actual_directory = info.get("workingDir")
            if not isinstance(actual_directory, str) or Path(actual_directory).resolve() != directory:
                raise CommandFailure(f"Running Debug profile uses {actual_directory}; expected {directory}.")
            if bool(info.get("isolatedDebug")) != isolated:
                raise CommandFailure("Debug profile isolation does not match the selected target.")
            if deadline is not None:
                _remaining(deadline)
            self.info = info
        except BaseException:
            self.close()
            raise

    def close(self) -> None:
        try:
            self._channel.close()
        finally:
            if self._process is not None:
                _winapi.CloseHandle(self._process)
                self._process = None
            if self._pidfd is not None:
                os.close(self._pidfd)
                self._pidfd = None

    def request(self, request: Request, *, deadline: float | None = None) -> object:
        command = request.command
        command_deadline = time.monotonic() + COMMAND_TIMEOUT_SECONDS
        if deadline is not None:
            command_deadline = min(command_deadline, deadline)
        # 冷启动时管道先于主线程就绪，握手首帧沿用启动截止时间。
        write_deadline = (command_deadline if request is STATUS_REQUEST and deadline is not None
                          else min(command_deadline, time.monotonic() + CONNECT_TIMEOUT_SECONDS))
        try:
            self._channel.send(request.frame, write_deadline)
            response = self._read_reply(command_deadline)
        except (OSError, EOFError) as error:
            code = getattr(error, "winerror", None) or getattr(error, "errno", None)
            detail = f" ({type(error).__name__}, code {code})" if code is not None else f" ({type(error).__name__})"
            raise CommandFailure(f"Debug IPC did not complete {command}{detail}; the command may have run.") from error
        if not isinstance(response, dict) or response.get("command") != command:
            raise CommandFailure("Unexpected debug response command.")
        if response.get("ok") is True and "result" in response:
            return response["result"]
        if response.get("ok") is False and isinstance(response.get("error"), str):
            code = response.get("exit_code")
            if type(code) is int and 1 <= code <= 125:
                raise CommandFailure(response["error"], code)
        raise CommandFailure("Invalid debug response envelope.")

    def _read_reply(self, deadline: float) -> object:
        while (end := self._buffer.find(b"\n")) < 0:
            if len(self._buffer) >= RESPONSE_LIMIT:
                raise CommandFailure("Debug response exceeds the size limit.")
            chunk = self._channel.receive(min(CHUNK_SIZE, RESPONSE_LIMIT - len(self._buffer)), deadline)
            if not chunk:
                raise EOFError("The Debug endpoint closed before replying.")
            self._buffer.extend(chunk)
        frame = self._buffer[:end]
        del self._buffer[:end + 1]
        try:
            return json.loads(frame.decode("utf-8"))
        except (UnicodeDecodeError, ValueError) as error:
            raise CommandFailure("Invalid UTF-8 JSON debug response.") from error

    def terminate(self) -> None:
        if self._process is not None:
            # 查询句柄仍持有进程对象，PID 不会被重用。
            handle = _winapi.OpenProcess(0x00000001, False, self.pid)
            try:
                _winapi.TerminateProcess(handle, 1)
            finally:
                _winapi.CloseHandle(handle)
            return
        if self._pidfd is None or not hasattr(signal, "pidfd_send_signal"):
            raise CommandFailure("Forced stop requires a bound process handle; use app.stop without --force.")
        if self._process_exited() or process_executable(self.pid) != self._executable:
            raise CommandFailure(f"Cannot verify Debug PID {self.pid} before forced stop.")
        signal.pidfd_send_signal(self._pidfd, signal.SIGKILL)

    def wait_for_exit(self, timeout: int) -> None:
        self._channel.close()
        deadline = time.monotonic() + timeout
        while (remaining := deadline - time.monotonic()) > 0:
            if self._process_exited() and not _endpoint_is_listening(self.name, deadline):
                return
            time.sleep(min(0.1, remaining))
        raise TimeoutError(f"Debug PID {self.pid} or its local endpoint did not exit within {timeout} seconds.")

    def _process_exited(self) -> bool:
        if self._process is not None:
            return _winapi.WaitForSingleObject(self._process, 0) == _winapi.WAIT_OBJECT_0
        if self._pidfd is not None:
            waiting = select.poll()
            waiting.register(self._pidfd, select.POLLIN)
            events = waiting.poll(0)
            if not events:
                return False
            flags = events[0][1]
            if flags & (select.POLLERR | select.POLLNVAL):
                raise CommandFailure(f"Cannot observe exit of Debug PID {self.pid} (poll flags {flags}).")
            return bool(flags & (select.POLLIN | select.POLLHUP))
        try:
            os.kill(self.pid, 0)
        except ProcessLookupError:
            return True
        except PermissionError as error:
            raise CommandFailure(f"Cannot observe exit of Debug PID {self.pid} (errno {error.errno}).") from error
        return False
