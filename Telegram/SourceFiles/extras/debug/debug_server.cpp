#ifdef _DEBUG
#include "extras/debug/debug_server.h"

#include "extras/debug/crash_dump.h"
#include "extras/debug/debug_commands.h"
#include "extras/libs/json.hpp"
#include "platform/platform_specific.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtNetwork/QLocalServer>
#include <QtNetwork/QLocalSocket>

#include <cstddef>
#include <memory>
#include <optional>

#ifdef Q_OS_WIN
#include <windows.h>
#include <sddl.h>
#else
#include <unistd.h>
#endif
#ifdef Q_OS_MACOS
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <cerrno>
#endif

namespace ExtrasDebug {
namespace {

using Json = nlohmann::json;

constexpr auto kRequestLimit = 2 * 1024 * 1024;
constexpr auto kResponseLimit = 16 * 1024 * 1024;
constexpr auto kActiveConnectionLimit = 4;
constexpr auto kIdleTimeoutMs = 180'000;

#ifdef Q_OS_WIN
[[nodiscard]] QString userSid() {
	auto token = HANDLE();
	if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
		return {};
	}
	const auto closeToken = gsl::finally([&] { CloseHandle(token); });
	alignas(TOKEN_USER) std::byte data[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
	auto size = DWORD();
	auto sid = LPWSTR();
	if (!GetTokenInformation(token, TokenUser, data, sizeof(data), &size)
		|| !ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(data)->User.Sid, &sid)) {
		return {};
	}
	const auto freeSid = gsl::finally([&] { LocalFree(sid); });
	return QString::fromWCharArray(sid);
}
#endif

[[nodiscard]] QString endpointName() {
#ifdef Q_OS_WIN
	const auto sid = userSid();
	return sid.isEmpty() ? QString() : u"AstraGram.Debug."_q + sid;
#else
	const auto name = u"astragram-debug-%1"_q.arg(geteuid());
#ifdef Q_OS_MACOS
	return u"/tmp/"_q + name + u"/control-v2.sock"_q;
#else
	const auto snap = qEnvironmentVariable("SNAP_INSTANCE_NAME");
	return snap.isEmpty() ? name : u"snap."_q + snap + '.' + name;
#endif
#endif
}

struct Request {
	QString command;
	QStringList args;
};

[[nodiscard]] std::optional<Request> parseRequest(const QByteArray &line) {
	const auto json = Json::parse(line.begin(), line.end(), nullptr, false);
	if (!json.is_object()) {
		return std::nullopt;
	}
	const auto command = json.find("command");
	const auto args = json.find("args");
	if (command == json.end() || !command->is_string()
		|| args == json.end() || !args->is_object()) {
		return std::nullopt;
	}
	auto result = Request{ .command = QString::fromStdString(command->get<std::string>()) };
	if (result.command.isEmpty() || result.command.size() > 128) {
		return std::nullopt;
	}
	const auto values = args->find("values");
	if (values == args->end()) {
		return args->empty() ? std::make_optional(result) : std::nullopt;
	} else if (!values->is_array() || args->size() != 1) {
		return std::nullopt;
	}
	for (const auto &arg : *values) {
		if (!arg.is_string()) {
			return std::nullopt;
		}
		result.args.push_back(QString::fromStdString(arg.get<std::string>()));
	}
	return result;
}

[[nodiscard]] QByteArray reply(const QString &command, const Result &result) {
	const auto name = command.toStdString();
	const auto errorReply = [&](std::string error) {
		return Json{
			{ "ok", false }, { "command", name },
			{ "error", std::move(error) }, { "exit_code", 1 },
		}.dump();
	};
	auto output = [&] {
		auto payload = result.payload.toStdString();
		if (!result.ok) {
			return errorReply(std::move(payload));
		}
		auto value = Json::parse(payload, nullptr, false);
		if (value.is_discarded()) {
			value = payload.empty() ? Json(nullptr) : Json(std::move(payload));
		}
		return Json{
			{ "ok", true }, { "command", name }, { "result", std::move(value) },
		}.dump();
	}();
	if (output.size() >= kResponseLimit) {
		output = errorReply("Debug response exceeds the size limit.");
	}
	return QByteArray(output.data(), qsizetype(output.size())) + '\n';
}

class Connection final : public QObject {
public:
	Connection(not_null<QLocalServer*> server, not_null<QLocalSocket*> socket)
	: QObject(server.get())
	, _socket(socket) {
		_socket->setParent(this);
		_socket->setReadBufferSize(kRequestLimit);
		_idle.setSingleShot(true);
		_idle.setInterval(kIdleTimeoutMs);
		connect(&_idle, &QTimer::timeout, _socket.get(), &QLocalSocket::abort);
		connect(_socket.get(), &QLocalSocket::readyRead, this, [=] { consume(); });
		connect(_socket.get(), &QLocalSocket::bytesWritten, this, [=] { consume(); }, Qt::QueuedConnection);
		connect(_socket.get(), &QLocalSocket::disconnected, this, [=] {
			if (!_executing) {
				finish();
			}
		});
		_idle.start();
		QTimer::singleShot(0, this, [this] { consume(); });
	}

private:
	void consume() {
		if (_executing || _closing || _socket->bytesToWrite()) {
			return;
		}
		const auto readLine = _socket->canReadLine();
		if (!readLine && _socket->bytesAvailable() < kRequestLimit) {
			return;
		}
		_idle.stop();
		_executing = true;
		const auto request = readLine
			? parseRequest(_socket->readLine(kRequestLimit + 1))
			: std::nullopt;
		const auto weak = QPointer<Connection>(this);
		auto result = request
			? Execute(request->command, request->args)
			: Result::Err(readLine ? u"Invalid debug request."_q : u"Debug request exceeds the size limit."_q);
		if (!weak) {
			return;
		}
		_executing = false;
		_afterReply = std::move(result.afterReply);
		_closing = !request || bool(_afterReply);
		if (_socket->state() != QLocalSocket::ConnectedState) {
			finish();
			return;
		}
		_idle.start();
		if (_socket->write(reply(request ? request->command : QString(), result)) < 0) {
			_socket->abort();
			return;
		}
		_socket->flush();
		if (_closing) {
			_socket->disconnectFromServer();
		}
	}

	void finish() {
		_closing = true;
		if (_afterReply) {
			crl::on_main(std::move(_afterReply));
		}
		deleteLater();
	}

	const not_null<QLocalSocket*> _socket;
	QTimer _idle;
	Fn<void()> _afterReply;
	bool _executing = false;
	bool _closing = false;
};

class LocalServer final : public QLocalServer {
public:
#ifdef Q_OS_MACOS
	~LocalServer() override {
		close();
		if (_endpointLock >= 0) {
			::close(_endpointLock);
		}
	}

	[[nodiscard]] bool prepareEndpoint(const QString &name) {
		const auto directory = name.left(name.lastIndexOf('/')).toLatin1();
		if (::mkdir(directory.constData(), 0700) != 0 && errno != EEXIST) {
			return false;
		}
		struct stat info = {};
		if (::lstat(directory.constData(), &info) != 0
			|| !S_ISDIR(info.st_mode)
			|| info.st_uid != geteuid()
			|| (info.st_mode & 0777) != 0700) {
			return false;
		}
		const auto lockPath = directory + "/control-v2.lock";
		// 持锁到监听关闭；锁文件不删除，所有进程锁定同一个 inode。
		_endpointLock = ::open(lockPath.constData(),
			O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK,
			0600);
		if (_endpointLock < 0
			|| ::fstat(_endpointLock, &info) != 0
			|| !S_ISREG(info.st_mode)
			|| info.st_uid != geteuid()
			|| (info.st_mode & 0777) != 0600
			|| ::flock(_endpointLock, LOCK_EX | LOCK_NB) != 0) {
			return false;
		}
		if (::lstat(name.toLatin1().constData(), &info) != 0) {
			return errno == ENOENT;
		}
		return S_ISSOCK(info.st_mode)
			&& info.st_uid == geteuid()
			&& removeServer(name);
	}
#endif // Q_OS_MACOS

	void acceptConnections() {
		while (const auto socket = nextPendingConnection()) {
			if (_activeConnections >= kActiveConnectionLimit
				|| !::Platform::LocalSocketPeerAllowed(socket->socketDescriptor())) {
				socket->abort();
				socket->deleteLater();
				continue;
			}
			++_activeConnections;
			const auto connection = new Connection(this, socket);
			connect(connection, &QObject::destroyed, this, [this] {
				--_activeConnections;
			});
		}
	}

private:
	int _activeConnections = 0;
#ifdef Q_OS_MACOS
	int _endpointLock = -1;
#endif // Q_OS_MACOS
};

std::unique_ptr<LocalServer> Server;

} // namespace

void StartServer() {
	if (Server) {
		return;
	}
	InstallCrashHandler();
	const auto name = endpointName();
	if (name.isEmpty()) {
		LOG(("Debug server: cannot determine a secure local endpoint."));
		return;
	}
	auto server = std::make_unique<LocalServer>();
#ifdef Q_OS_MACOS
	if (!server->prepareEndpoint(name)) {
		LOG(("Debug server: cannot lock or prepare the local endpoint."));
		return;
	}
#endif
#if defined Q_OS_LINUX
	server->setSocketOptions(QLocalServer::AbstractNamespaceOption);
#else
	// Qt 在 Windows 上同时设置 PIPE_REJECT_REMOTE_CLIENTS。
	server->setSocketOptions(QLocalServer::UserAccessOption);
#endif
	server->setListenBacklogSize(8);
	server->setMaxPendingConnections(kActiveConnectionLimit);
	if (!server->listen(name)) {
		LOG(("Debug server: cannot listen on local IPC: %1").arg(server->errorString()));
		return;
	}
	const auto raw = server.get();
	QObject::connect(raw, &QLocalServer::newConnection, raw, &LocalServer::acceptConnections);
	Server = std::move(server);
	QTimer::singleShot(0, raw, &LocalServer::acceptConnections);
	QObject::connect(qApp, &QCoreApplication::aboutToQuit, qApp, [] {
		Server.reset();
	});
	LOG(("Debug server: listening on local IPC."));
}

QString ServerInstanceId() {
	return Server ? Server->serverName() : QString();
}

} // namespace ExtrasDebug
#endif // _DEBUG
