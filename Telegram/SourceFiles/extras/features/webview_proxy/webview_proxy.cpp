#include "extras/features/webview_proxy/webview_proxy.h"

#ifdef Q_OS_WIN
#include "core/application.h"
#include "core/core_settings.h"
#include "mtproto/mtproto_proxy_data.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QJsonArray>
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtCore/QUrl>
#include <QtCore/QVariant>
#include <QtNetwork/QHostAddress>
#include <QtNetwork/QNetworkProxy>
#include <QtNetwork/QTcpServer>
#include <QtNetwork/QTcpSocket>

#include <cstring>
#include <optional>
#include <set>
#endif // Q_OS_WIN

namespace ExtrasWebviewProxy {
#ifdef Q_OS_WIN
namespace {

constexpr auto kBufferLimit = qint64(256 * 1024);
constexpr auto kConnectTimeout = 30000;

[[nodiscard]] QString mode() {
	const auto &settings = Core::App().settings().proxy();
	if (settings.isDisabled()) {
		return u"direct"_q;
	}
	if (settings.isEnabled()) {
		switch (settings.selected().type) {
		case MTP::ProxyData::Type::Http: return u"http"_q;
		case MTP::ProxyData::Type::Socks5: return u"socks5"_q;
		default: break;
		}
	}
	return u"system"_q;
}

[[nodiscard]] std::optional<QNetworkProxy> resolveProxy(
		const QString &host,
		quint16 port) {
	const auto &settings = Core::App().settings().proxy();
	const auto selectedMode = mode();
	if (selectedMode == u"direct"_q) {
		return QNetworkProxy(QNetworkProxy::NoProxy);
	}
	if (selectedMode != u"system"_q) {
		return MTP::ToNetworkProxy(MTP::ToDirectIpProxy(settings.selected()));
	}
	auto url = QUrl();
	url.setScheme(port == 443 ? u"https"_q : u"http"_q);
	url.setHost(host);
	url.setPort(port);
	const auto proxies = QNetworkProxyFactory::systemProxyForQuery(
		QNetworkProxyQuery(url, QNetworkProxyQuery::TcpSocket));
	for (const auto &proxy : proxies) {
		if (proxy.type() == QNetworkProxy::NoProxy
			|| ((proxy.type() == QNetworkProxy::Socks5Proxy
				|| proxy.type() == QNetworkProxy::HttpProxy)
				&& proxy.capabilities().testFlag(QNetworkProxy::TunnelingCapability))) {
			return proxy;
		}
	}
	return std::nullopt;
}

class Tunnel final : public QObject {
public:
	Tunnel(
		QTcpSocket *client,
		QObject *parent,
		Fn<void(QString, quint16, QNetworkProxy)> routed,
		Fn<void()> connected,
		Fn<void(QString)> failed)
	: QObject(parent)
	, _client(client)
	, _routed(std::move(routed))
	, _connected(std::move(connected))
	, _failed(std::move(failed)) {
		_client->setParent(this);
		_client->setReadBufferSize(kBufferLimit);
		_upstream.setReadBufferSize(kBufferLimit);
		_timer.setSingleShot(true);
		connect(&_timer, &QTimer::timeout, this, [=] {
			fail(6, u"connection timed out"_q);
		});
		connect(_client, &QTcpSocket::readyRead, this, [=] { readClient(); });
		connect(&_upstream, &QTcpSocket::readyRead, this, [=] { readUpstream(); });
		connect(_client, &QTcpSocket::bytesWritten, this, [=] { drainUpstream(); });
		connect(&_upstream, &QTcpSocket::bytesWritten, this, [=] {
			if (_stage == Stage::Relay) {
				pump(_client, &_upstream);
			}
		});
		connect(_client, &QTcpSocket::disconnected, this, [=] {
			_stage = Stage::Closed;
			_upstream.abort();
			deleteLater();
		});
		connect(&_upstream, &QTcpSocket::disconnected, this, [=] {
			_upstreamEnded = true;
			drainUpstream();
		});
		connect(&_upstream, &QTcpSocket::errorOccurred, this,
			[=](QAbstractSocket::SocketError error) {
				if (_stage != Stage::Relay
					|| error != QAbstractSocket::RemoteHostClosedError) {
					fail(1, u"upstream socket error %1"_q.arg(int(error)));
				}
			});
		connect(&_upstream, &QTcpSocket::connected, this, [=] {
			if (_proxy.type() != QNetworkProxy::Socks5Proxy) {
				startRelay();
				return;
			}
			_stage = Stage::ProxyGreeting;
			_upstream.write(QByteArray::fromHex(
				(_proxy.user().isEmpty() && _proxy.password().isEmpty())
					? "050100" : "05020002"));
		});
		_timer.start(kConnectTimeout);
		QTimer::singleShot(0, this, [=] { readClient(); });
	}

	~Tunnel() {
		_client->disconnect(this);
		_upstream.disconnect(this);
		_timer.disconnect(this);
	}

	[[nodiscard]] QJsonObject state() const {
		return {
			{ u"stage"_q, int(_stage) },
			{ u"clientReadable"_q, _client->bytesAvailable() },
			{ u"clientPending"_q, _client->bytesToWrite() },
			{ u"upstreamReadable"_q, _upstream.bytesAvailable() },
			{ u"upstreamPending"_q, _upstream.bytesToWrite() },
			{ u"upstreamState"_q, int(_upstream.state()) },
			{ u"upstreamEnded"_q, _upstreamEnded },
		};
	}

	void stop() {
		_stage = Stage::Closed;
		_timer.stop();
		_upstream.abort();
		_client->abort();
		deleteLater();
	}

private:
	enum class Stage {
		Greeting,
		Request,
		Connecting,
		ProxyGreeting,
		ProxyAuth,
		ProxyReply,
		Relay,
		Closed,
	};

	void startRelay() {
		_stage = Stage::Relay;
		_timer.stop();
		_connectRequest.clear();
		_client->write(QByteArray::fromHex("05000001000000000000"));
		_connected();
		if (!_request.isEmpty()) {
			_upstream.write(base::take(_request));
		}
		pump(_client, &_upstream);
		drainUpstream();
	}

	void sendProxyConnect() {
		_stage = Stage::ProxyReply;
		_upstream.write(_connectRequest);
	}

	[[nodiscard]] bool readProxyGreeting() {
		if (_upstream.bytesAvailable() < 2) {
			return false;
		}
		const auto reply = _upstream.read(2);
		if (uchar(reply[0]) != 5) {
			fail(1, u"invalid SOCKS proxy greeting"_q);
			return false;
		}
		if (reply[1] == 0) {
			sendProxyConnect();
			return true;
		}
		const auto user = _proxy.user().toUtf8();
		const auto password = _proxy.password().toUtf8();
		if (reply[1] != 2 || (user.isEmpty() && password.isEmpty())
			|| user.size() > 255 || password.size() > 255) {
			fail(2, u"unsupported SOCKS proxy authentication"_q);
			return false;
		}
		auto auth = QByteArray(1, char(1));
		auth.append(char(user.size())).append(user);
		auth.append(char(password.size())).append(password);
		_stage = Stage::ProxyAuth;
		_upstream.write(auth);
		return true;
	}

	[[nodiscard]] bool readProxyAuth() {
		if (_upstream.bytesAvailable() < 2) {
			return false;
		}
		const auto reply = _upstream.read(2);
		if (reply[0] != 1 || reply[1] != 0) {
			fail(2, u"SOCKS proxy authentication failed"_q);
			return false;
		}
		sendProxyConnect();
		return true;
	}

	[[nodiscard]] bool readProxyReply() {
		if (_upstream.bytesAvailable() < 5) {
			return false;
		}
		const auto reply = _upstream.peek(5);
		if (uchar(reply[0]) != 5 || reply[2] != 0) {
			fail(1, u"invalid SOCKS proxy response"_q);
			return false;
		}
		if (reply[1] != 0) {
			fail(uchar(reply[1]), u"SOCKS proxy connection rejected"_q);
			return false;
		}
		const auto type = uchar(reply[3]);
		const auto size = (type == 1) ? 10 : (type == 4) ? 22
			: (type == 3 && uchar(reply[4])) ? 7 + uchar(reply[4]) : 0;
		if (!size) {
			fail(8, u"invalid SOCKS proxy address"_q);
			return false;
		}
		if (_upstream.bytesAvailable() < size) {
			return false;
		}
		_upstream.read(size);
		startRelay();
		return true;
	}

	void readUpstream() {
		switch (_stage) {
		case Stage::ProxyGreeting:
			if (!readProxyGreeting()) return;
			break;
		case Stage::ProxyAuth:
			if (!readProxyAuth()) return;
			break;
		case Stage::ProxyReply:
			if (!readProxyReply()) return;
			break;
		case Stage::Relay:
			drainUpstream();
			return;
		default:
			return;
		}
		if (_upstream.bytesAvailable()) {
			readUpstream();
		}
	}

	void pump(QTcpSocket *from, QTcpSocket *to) {
		if (to->state() != QAbstractSocket::ConnectedState) {
			return;
		}
		const auto capacity = kBufferLimit - to->bytesToWrite();
		if (capacity <= 0) {
			return;
		}
		const auto rearm = (from == &_upstream)
			&& (from->proxy().type() != QNetworkProxy::NoProxy)
			&& (from->bytesAvailable() > 0);
		// Qt 代理引擎合并部分读取的通知，重置限流以唤醒内部剩余数据。
		if (rearm) {
			from->setReadBufferSize(1);
		}
		const auto data = from->read(capacity);
		if (rearm) {
			from->setReadBufferSize(kBufferLimit);
		}
		if (!data.isEmpty()) {
			to->write(data);
		}
	}

	void drainUpstream() {
		if (_stage != Stage::Relay) {
			return;
		}
		pump(&_upstream, _client);
		if (_upstreamEnded && !_upstream.bytesAvailable()) {
			_client->disconnectFromHost();
		}
	}

	void fail(uchar code, const QString &error) {
		if (_stage == Stage::Closed) {
			return;
		}
		const auto reply = (_stage != Stage::Relay);
		_stage = Stage::Closed;
		_timer.stop();
		_failed(error);
		_upstream.abort();
		if (reply) {
			auto data = QByteArray::fromHex("05000001000000000000");
			data[1] = char(code);
			_client->write(data);
		}
		_client->disconnectFromHost();
		if (_client->state() == QAbstractSocket::UnconnectedState) {
			deleteLater();
		}
	}

	void readClient() {
		if (_stage == Stage::Relay) {
			pump(_client, &_upstream);
			return;
		}
		if (_stage != Stage::Greeting && _stage != Stage::Request) {
			return;
		}
		_request += _client->read(1024 - _request.size());
		if (_stage == Stage::Greeting && !greet()) {
			return;
		}
		readRequest();
	}

	[[nodiscard]] bool greet() {
		if (_request.size() < 2) {
			return false;
		}
		const auto methods = uchar(_request[1]);
		if (uchar(_request[0]) != 5 || !methods) {
			stop();
			return false;
		}
		if (_request.size() < 2 + methods) {
			return false;
		}
		if (!_request.mid(2, methods).contains(char(0))) {
			_client->write(QByteArray::fromHex("05ff"));
			_stage = Stage::Closed;
			_client->disconnectFromHost();
			return false;
		}
		_client->write(QByteArray::fromHex("0500"));
		_request.remove(0, 2 + methods);
		_stage = Stage::Request;
		return true;
	}

	void readRequest() {
		if (_request.size() < 5) {
			return;
		}
		if (uchar(_request[0]) != 5 || uchar(_request[1]) != 1 || _request[2]) {
			fail(7, u"unsupported SOCKS request"_q);
			return;
		}
		const auto type = uchar(_request[3]);
		const auto length = (type == 1) ? 4
			: (type == 4) ? 16
			: (type == 3) ? int(uchar(_request[4])) : 0;
		if (!length) {
			fail(8, u"invalid SOCKS address"_q);
			return;
		}
		const auto offset = (type == 3) ? 5 : 4;
		const auto size = offset + length + 2;
		if (_request.size() < size) {
			return;
		}
		auto host = QString();
		if (type == 3) {
			host = QString::fromLatin1(_request.mid(offset, length));
		} else if (type == 1) {
			auto address = quint32(0);
			for (auto i = 0; i != 4; ++i) {
				address = (address << 8) | uchar(_request[offset + i]);
			}
			host = QHostAddress(address).toString();
		} else {
			auto address = Q_IPV6ADDR();
			memcpy(address.c, _request.constData() + offset, 16);
			host = QHostAddress(address).toString();
		}
		const auto port = quint16((uchar(_request[size - 2]) << 8)
			| uchar(_request[size - 1]));
		_connectRequest = _request.left(size);
		_request.remove(0, size);
		if (host.isEmpty() || host.contains(QChar(0)) || !port) {
			fail(8, u"invalid SOCKS destination"_q);
			return;
		}
		const auto proxy = resolveProxy(host, port);
		if (!proxy) {
			fail(1, u"no supported system proxy"_q);
			return;
		}
		_stage = Stage::Connecting;
		_proxy = *proxy;
		_routed(host, port, _proxy);
		// SOCKS5 握手后使用普通 TCP，避免 Qt 嵌套代理缓存丢失可读通知。
		if (_proxy.type() == QNetworkProxy::Socks5Proxy) {
			_upstream.setProxy(QNetworkProxy::NoProxy);
			_upstream.connectToHost(_proxy.hostName(), _proxy.port());
		} else {
			_upstream.setProxy(_proxy);
			_upstream.connectToHost(host, port);
		}
	}

	QTcpSocket *_client = nullptr;
	QTcpSocket _upstream;
	QNetworkProxy _proxy;
	QTimer _timer;
	QByteArray _request;
	QByteArray _connectRequest;
	Stage _stage = Stage::Greeting;
	bool _upstreamEnded = false;
	Fn<void(QString, quint16, QNetworkProxy)> _routed;
	Fn<void()> _connected;
	Fn<void(QString)> _failed;
};

class Bridge final : public QObject {
public:
	explicit Bridge(QObject *parent) : QObject(parent) {
		_server.setProxy(QNetworkProxy::NoProxy);
		_server.listen(QHostAddress::LocalHost, 0);
		connect(&_server, &QTcpServer::newConnection, this, [=] {
			while (const auto client = _server.nextPendingConnection()) {
				accept(client);
			}
		});
		Core::App().proxyChanges() | rpl::on_next([=] {
			++_generation;
			for (const auto tunnel : _tunnels) {
				tunnel->stop();
			}
		}, _lifetime);
	}

	~Bridge() {
		_lifetime.destroy();
		while (!_tunnels.empty()) {
			delete *_tunnels.begin();
		}
	}

	[[nodiscard]] quint16 port() const {
		return _server.serverPort();
	}

	[[nodiscard]] QJsonObject state() const {
		auto tunnels = QJsonArray();
		for (const auto tunnel : _tunnels) {
			tunnels.push_back(tunnel->state());
		}
		return {
			{ u"tunnels"_q, tunnels },
			{ u"mode"_q, mode() },
			{ u"port"_q, port() },
			{ u"listening"_q, _server.isListening() },
			{ u"generation"_q, _generation },
			{ u"accepted"_q, _accepted },
			{ u"connected"_q, _connected },
			{ u"failed"_q, _failed },
			{ u"active"_q, int(_tunnels.size()) },
			{ u"lastRoute"_q, _lastRoute },
			{ u"lastError"_q, _lastError },
		};
	}

private:
	void accept(QTcpSocket *client) {
		++_accepted;
		const auto tunnel = new Tunnel(client, this,
			[=](QString host, quint16 port, QNetworkProxy proxy) {
				const auto type = proxy.type();
				_lastRoute = {
					{ u"host"_q, host },
					{ u"port"_q, port },
					{ u"proxyType"_q, type == QNetworkProxy::HttpProxy ? u"http"_q
						: type == QNetworkProxy::Socks5Proxy ? u"socks5"_q : u"direct"_q },
					{ u"proxyHost"_q, proxy.hostName() },
					{ u"proxyPort"_q, proxy.port() },
				};
			}, [=] { ++_connected; }, [=](QString error) {
				++_failed;
				_lastError = std::move(error);
			});
		_tunnels.insert(tunnel);
		connect(tunnel, &QObject::destroyed, this, [=] {
			_tunnels.erase(tunnel);
		});
	}

	QTcpServer _server;
	std::set<Tunnel*> _tunnels;
	QJsonObject _lastRoute;
	QString _lastError;
	int _generation = 0;
	int _accepted = 0;
	int _connected = 0;
	int _failed = 0;
	rpl::lifetime _lifetime;
};

[[nodiscard]] Bridge *bridge() {
	static auto instance = QPointer<Bridge>();
	if (!instance) {
		instance = new Bridge(QCoreApplication::instance());
	}
	return instance.get();
}

} // namespace
#endif // Q_OS_WIN

void prepareStorage(const QString &path) {
#ifdef Q_OS_WIN
	const auto app = QCoreApplication::instance();
	auto ports = app->property("astragram.webviewProxyPorts").toMap();
	ports.insert(QDir::cleanPath(path).toCaseFolded(), bridge()->port());
	app->setProperty("astragram.webviewProxyPorts", ports);
#endif // Q_OS_WIN
}

QJsonObject state() {
#ifdef Q_OS_WIN
	return bridge()->state();
#else
	return { { u"supported"_q, false } };
#endif // Q_OS_WIN
}

} // namespace ExtrasWebviewProxy
