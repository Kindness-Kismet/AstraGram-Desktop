#pragma once

#include <QtCore/QCoreApplication>

#ifdef Q_OS_WIN
#include "base/platform/win/base_windows_winrt.h"

#include <QtCore/QDir>
#include <QtCore/QVariant>

#include <WebView2.h>
#include <string>

namespace ExtrasWebviewProxy {

[[nodiscard]] inline bool applyOptions(
		ICoreWebView2EnvironmentOptions *options,
		const std::string &storagePath) {
	const auto paths = QCoreApplication::instance()->property(
		"astragram.webviewProxyPorts").toMap();
	const auto key = QDir::cleanPath(
		QString::fromStdString(storagePath)).toCaseFolded();
	const auto i = paths.constFind(key);
	if (i == paths.cend()) {
		return true;
	}
	const auto port = i->toUInt();
	if (!port) {
		return false;
	}
	LPWSTR existing = nullptr;
	if (FAILED(options->get_AdditionalBrowserArguments(&existing))) {
		return false;
	}
	auto arguments = existing ? std::wstring(existing) : std::wstring();
	CoTaskMemFree(existing);
	// 固定回环入口保留浏览器存储；上游切换和认证由应用处理。
	arguments += L" --proxy-server=socks5://127.0.0.1:"
		+ std::to_wstring(port)
		+ L" --proxy-bypass-list=<-loopback> --disable-quic"
			L" --force-webrtc-ip-handling-policy=disable_non_proxied_udp"
			L" --host-resolver-rules=\"MAP * ~NOTFOUND, EXCLUDE 127.0.0.1\"";
	return SUCCEEDED(options->put_AdditionalBrowserArguments(arguments.c_str()));
}

} // namespace ExtrasWebviewProxy
#endif // Q_OS_WIN
