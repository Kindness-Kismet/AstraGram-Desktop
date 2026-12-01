#ifdef _DEBUG
#include "extras/debug/commands/commands_internal.h"
#include "extras/debug/window_focus.h"
#include "extras/features/webview_proxy/webview_proxy.h"

#include "core/application.h"
#include "storage/localstorage.h"
#include "webview/webview_embed.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QJsonDocument>
#include <QtCore/QPointer>
#include <QtCore/QUrl>
#include <QtWidgets/QWidget>

namespace ExtrasDebug::Commands {
namespace {

class ProxyPage final : public QWidget {
public:
	ProxyPage() {
		setObjectName(u"webview.proxy"_q);
		setWindowTitle(u"WebView proxy"_q);
		setAttribute(Qt::WA_ShowWithoutActivating);
		resize(800, 600);
		const auto path = cWorkingDir() + u"tdata/webview-proxy"_q;
		ExtrasWebviewProxy::prepareStorage(path);
		_view = std::make_unique<Webview::Window>(this, Webview::WindowConfig{
			.storageId = { .path = path },
		});
		_view->setNavigationDoneHandler([=](bool success) {
			_loading = false;
			_loaded = success;
			if (success) {
				_view->eval("window.chrome.webview.postMessage(JSON.stringify({"
					"title:document.title,href:location.href,ready:document.readyState}));");
			}
		});
		_view->setMessageHandler(Fn<void(Webview::Message)>([=](Webview::Message message) {
			_content = QJsonDocument::fromJson(
				QByteArray::fromStdString(message.text)).object();
		}));
		connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit,
			this, [=] { delete this; });
	}

	[[nodiscard]] bool valid() const {
		return _view->valid();
	}

	void navigate(const QString &url) {
		_loading = true;
		_loaded = false;
		_content = {};
		_view->navigate(url);
		if (const auto widget = _view->widget()) {
			widget->setGeometry(rect());
		}
		WindowFocus::showWithoutActivating(this, false);
	}

	[[nodiscard]] QJsonObject state() const {
		return {
			{ u"loading"_q, _loading },
			{ u"loaded"_q, _loaded },
			{ u"content"_q, _content },
		};
	}

private:
	std::unique_ptr<Webview::Window> _view;
	QJsonObject _content;
	bool _loading = false;
	bool _loaded = false;
};

QPointer<ProxyPage> Page;

[[nodiscard]] Result proxy(const QStringList &args) {
#ifndef Q_OS_WIN
	return Result::Err(u"WebView proxy inspection requires Windows"_q);
#else
	if (args.size() > 1) {
		return Result::Err(u"usage: webview.proxy [http(s)://url|close]"_q);
	}
	if (!args.empty()) {
		if (!cDebugProfile()) {
			return Result::Err(u"WebView proxy navigation requires an isolated profile"_q);
		}
		if (args.front() == u"close"_q) {
			delete Page.data();
		} else {
			const auto url = QUrl(args.front());
			if (!url.isValid() || url.host().isEmpty() || !url.userInfo().isEmpty()
				|| (url.scheme() != u"http"_q && url.scheme() != u"https"_q)) {
				return Result::Err(u"expected an HTTP or HTTPS URL without credentials"_q);
			}
			if (!Page) {
				Page = new ProxyPage();
			}
			if (!Page->valid()) {
				delete Page.data();
				return Result::Err(u"could not create WebView2"_q);
			}
			Page->navigate(url.toString());
		}
	}
	auto result = ExtrasWebviewProxy::state();
	if (Page) {
		result.insert(u"page"_q, Page->state());
	}
	return Result::Ok(QString::fromUtf8(QJsonDocument(result).toJson(QJsonDocument::Compact)));
#endif // Q_OS_WIN
}

} // namespace

const HandlerMap &webviewHandlers() {
	static const auto result = HandlerMap{
		{ u"webview.proxy"_q, &proxy },
	};
	return result;
}

} // namespace ExtrasDebug::Commands
#endif // _DEBUG
