#!/usr/bin/env python3
"""解析、绑定并顺序执行 AstraGram Debug 指令。"""
from __future__ import annotations

import sys

sys.dont_write_bytecode = True

import argparse
import json
import os
import re
import subprocess
import time
from contextlib import contextmanager
from datetime import datetime
from pathlib import Path

os.environ["PYTHONDONTWRITEBYTECODE"] = "1"

from commands import print_command_help, register_commands, server_args

PROJECT_ROOT = Path(__file__).resolve().parents[4]
LAUNCH_COMMANDS = ("app.start", "app.ensure", "app.restart")
TERMINAL_COMMANDS = ("app.stop", "app.quit", "app.install-update")
START_TIMEOUT_SECONDS = 60
EXIT_TIMEOUT_SECONDS = 15


class Parser(argparse.ArgumentParser):
    def error(self, message: str) -> None:
        self.print_usage(sys.stderr)
        raise ValueError(message)


def print_result(result: dict) -> None:
    print(json.dumps(result, ensure_ascii=False, separators=(",", ":")))


def failure(command: str, error: Exception, exit_code: int) -> dict:
    os_code = getattr(error, "winerror", None) or getattr(error, "errno", None)
    message = str(error) if os_code is None else f"Debug operation failed ({type(error).__name__}, code {os_code})."
    return {"ok": False, "command": command, "error": message, "exit_code": exit_code}


def parse_commands(parser: Parser, argv: list[str]) -> list[argparse.Namespace]:
    segments = [[]]
    for token in argv:
        if token == "+":
            segments.append([])
        else:
            segments[-1].append(token)
    if any(not segment for segment in segments):
        raise ValueError("Commands are required on both sides of +.")
    commands = [parser.parse_args(segment) for segment in segments]
    for index, args in enumerate(commands):
        profile = getattr(args, "profile", None)
        if profile is not None and not re.fullmatch(r"[a-z0-9][a-z0-9_-]{0,47}", profile):
            raise ValueError("Debug profile must contain 1 to 48 lowercase letters, digits, underscores or hyphens.")
        if args.command in LAUNCH_COMMANDS and index != 0:
            raise ValueError("App start or restart must be the first command in a chain.")
        if args.command in TERMINAL_COMMANDS and index != len(commands) - 1:
            raise ValueError("An exit or update command must be the last command in a chain.")
        args.values = server_args(args)
    profiles = {args.profile for args in commands if getattr(args, "profile", None) is not None}
    if len(profiles) > 1:
        raise ValueError("All commands in a chain must target the same Debug profile.")
    return commands


def main() -> int:
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(encoding="utf-8", errors="replace")
    parser = Parser(prog="app-debug", add_help=False)
    subparsers = parser.add_subparsers(dest="command", required=True)
    register_commands(subparsers)
    argv = sys.argv[1:]
    if not argv or argv[0] in ("-h", "--help"):
        print_command_help(subparsers)
        return 0
    try:
        commands = parse_commands(parser, argv)
    except SystemExit as error:
        return int(error.code)
    except (ValueError, OSError) as error:
        print_result(failure(argv[0], error, 2))
        return 2

    from client import CommandFailure

    selected = next((args.profile for args in commands if getattr(args, "profile", None) is not None), None)
    steps = []
    try:
        with DebugTarget(selected) as target:
            try:
                for index, args in enumerate(commands, 1):
                    args.request = target.prepare(args, index)
                for index, args in enumerate(commands, 1):
                    result = target.execute(args)
                    steps.append({"index": index, "ok": True, "command": args.command, "result": result})
            except (CommandFailure, OSError, ValueError, subprocess.SubprocessError) as error:
                code = getattr(error, "exit_code", 1)
                step = failure(args.command, error, code)
                if len(commands) == 1:
                    print_result(step)
                else:
                    print_result({**step, "failed_index": index, "steps": [*steps, {"index": index, **step}]})
                return code
    except (CommandFailure, OSError, ValueError, subprocess.SubprocessError) as error:
        print_result(failure(commands[0].command, error, 1))
        return 1
    if len(steps) == 1:
        step = steps[0]
        del step["index"]
        print_result(step)
    else:
        print_result({"ok": True, "steps": steps})
    return 0


@contextmanager
def serialized(root: Path, timeout: int):
    path = root / "build" / "app-debug-cli.lock"
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("a+b") as file:
        if sys.platform == "win32":
            import msvcrt

            def lock() -> None:
                file.seek(0)
                msvcrt.locking(file.fileno(), msvcrt.LK_NBLCK, 1)

            def unlock() -> None:
                file.seek(0)
                msvcrt.locking(file.fileno(), msvcrt.LK_UNLCK, 1)
        else:
            import fcntl

            def lock() -> None:
                fcntl.flock(file.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)

            def unlock() -> None:
                fcntl.flock(file.fileno(), fcntl.LOCK_UN)

        deadline = time.monotonic() + timeout
        while True:
            try:
                lock()
                break
            except OSError as error:
                if time.monotonic() >= deadline:
                    raise TimeoutError("Timed out waiting for the debug CLI serialization lock.") from error
                time.sleep(0.1)
        try:
            yield
        finally:
            unlock()


class DebugTarget:
    def __init__(self, profile: str | None) -> None:
        import client

        sys.path.insert(0, str(PROJECT_ROOT / "scripts"))
        from build_support.paths import APP_NAME, TARGET_SUFFIX

        self.client = client
        self.root = Path(os.environ.get("AYUGRAM_DEBUG_ROOT", PROJECT_ROOT)).resolve()
        self.name = client.endpoint_name()
        self.profile_file = self.root / "build" / "app-debug-profile.json"
        self.selected_profile = profile
        version_file = self.root / "Telegram" / "build" / "version"
        version = re.search(r"^AppVersionOriginal\s+(\S+)", version_file.read_text(encoding="utf-8"), re.MULTILINE)
        if version is None:
            raise ValueError("AppVersionOriginal not found in Telegram/build/version.")
        platform = "mac" if sys.platform == "darwin" else "linux"
        if sys.platform == "win32":
            platform = f"win-{TARGET_SUFFIX}"
        debug_dir = self.root / "build" / f"{APP_NAME}-v{version[1]}-{platform}-dev"
        binary = {
            "win32": f"{APP_NAME}.exe",
            "darwin": f"{APP_NAME}.app/Contents/MacOS/{APP_NAME}",
        }.get(sys.platform, APP_NAME)
        self.executable = Path(os.environ.get("AYUGRAM_DEBUG_EXE", debug_dir / binary)).resolve()
        self._default_dir = debug_dir
        self._lock = serialized(self.root, client.COMMAND_TIMEOUT_SECONDS + 30)
        self.connection: client.Connection | None = None

    def __enter__(self) -> DebugTarget:
        self._lock.__enter__()
        try:
            selected = self.selected_profile
            if selected is None and self.profile_file.is_file():
                selected = json.loads(self.profile_file.read_text(encoding="utf-8")).get("profile")
            if selected and not re.fullmatch(r"[a-z0-9][a-z0-9_-]{0,47}", selected):
                raise ValueError("Invalid remembered Debug profile name.")
            self.profile = selected if selected and selected != "default" else ""
            directory = self.root / "build" / "debug-profiles" / self.profile if self.profile else self._default_dir
            self.directory = directory.resolve()
            return self
        except BaseException:
            self._lock.__exit__(*sys.exc_info())
            raise

    def __exit__(self, *exception) -> None:
        try:
            self.close()
        finally:
            self._lock.__exit__(*exception)

    def close(self) -> None:
        if self.connection is not None:
            self.connection.close()
            self.connection = None

    def connect(self, *, deadline: float | None = None):
        if self.connection is None:
            self.connection = self.client.Connection(
                self.name, self.executable, self.directory, bool(self.profile), deadline=deadline,
            )
        return self.connection

    def prepare(self, args: argparse.Namespace, index: int):
        command = args.command
        if command in LAUNCH_COMMANDS:
            mode = getattr(args, "focus_mode", None)
            return self.client.encode_request("window.focus-mode", [mode]) if mode else None
        if command in ("app.stop", "app.quit"):
            return None
        values = self.screenshot_args(args, index) if command == "screenshot.take" else args.values
        return self.client.encode_request(command, values)

    def start(self, args: argparse.Namespace) -> dict:
        deadline = time.monotonic() + START_TIMEOUT_SECONDS
        timeout_message = f"Debug IPC did not become ready within {START_TIMEOUT_SECONDS} seconds."
        try:
            connection = self.connect(deadline=deadline)
        except self.client.EndpointUnavailable as error:
            if args.request is not None:
                raise self.client.CommandFailure("Debug application is not running; --focus-mode cannot start it.") from error
            if not self.executable.is_file():
                raise self.client.CommandFailure(f"Debug executable does not exist: {self.executable}.") from error
            if self.client.running_executable(self.executable, deadline=deadline):
                raise self.client.CommandFailure("The target process already exists without Debug IPC. Check the application log or close the old Debug build.") from error
            command = [str(self.executable), "-workdir", str(self.directory)]
            for enabled, flag in (
                (bool(self.profile), "-debugprofile"),
                (args.background, "-startintray"),
                (args.offline, "-debugoffline"),
                (args.no_focus, "--no-focus"),
            ):
                if enabled:
                    command.append(flag)
            self.directory.mkdir(parents=True, exist_ok=True)
            detached = {"creationflags": subprocess.DETACHED_PROCESS} if sys.platform == "win32" else {"start_new_session": True}
            if time.monotonic() >= deadline:
                raise TimeoutError(timeout_message) from error
            started = subprocess.Popen(command, cwd=self.directory, stdin=subprocess.DEVNULL,
                                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, **detached)
            while time.monotonic() < deadline:
                try:
                    connection = self.connect(deadline=deadline)
                except self.client.EndpointUnavailable as waiting:
                    if (code := started.poll()) is not None:
                        raise self.client.CommandFailure(f"Debug application exited before IPC was ready (exit code {code}).") from waiting
                    time.sleep(min(0.2, max(0, deadline - time.monotonic())))
                    continue
                if connection.pid != started.pid:
                    raise self.client.CommandFailure("Debug IPC belongs to a different process than the one just started.")
                break
            else:
                raise TimeoutError(timeout_message) from error
        if args.offline and not connection.info.get("offline"):
            raise self.client.CommandFailure("The application is already online. Use app.restart --offline.")
        if args.request is not None:
            result = connection.request(args.request, deadline=deadline)
        else:
            result = connection.info
        if args.profile is not None:
            self.profile_file.write_text(json.dumps({"profile": self.profile}), encoding="utf-8")
        return result

    def stop(self, force: bool) -> dict:
        try:
            connection = self.connect()
        except self.client.EndpointUnavailable as error:
            if self.client.running_executable(self.executable):
                raise self.client.CommandFailure("Cannot verify the running Debug instance without its IPC endpoint.") from error
            return {"stopped": False}
        if force:
            connection.terminate()
        else:
            connection.request(self.client.QUIT_REQUEST)
        connection.wait_for_exit(EXIT_TIMEOUT_SECONDS)
        self.close()
        return {"stopped": True, "pid": connection.pid}

    def execute(self, args: argparse.Namespace) -> object:
        command = args.command
        if command == "app.restart":
            self.stop(False)
            return self.start(args)
        if command in ("app.start", "app.ensure"):
            return self.start(args)
        if command in ("app.stop", "app.quit"):
            return self.stop(getattr(args, "force", False))
        try:
            connection = self.connect()
        except self.client.EndpointUnavailable as error:
            raise self.client.CommandFailure("Debug application is not running. Start it with app.start --no-focus.") from error
        if command == "screenshot.take":
            (self.root / "build" / "screenshots").mkdir(parents=True, exist_ok=True)
        return connection.request(args.request)

    def screenshot_args(self, args: argparse.Namespace, index: int) -> list[str]:
        directory = self.root / "build" / "screenshots"
        extension = "png" if args.high_quality else "webp"
        stamp = datetime.now().strftime("shot-%Y%m%d-%H%M%S-%f")
        suffix = f"-{index}" if index > 1 else ""
        path = directory / f"{stamp}{suffix}.{extension}"
        for mode in ("popup", "animation", "buffer", "screen", "notification"):
            if getattr(args, mode):
                return [str(path), mode, args.bg] if mode == "notification" else [str(path), mode]
        return [str(path)]


if __name__ == "__main__":
    sys.exit(main())
