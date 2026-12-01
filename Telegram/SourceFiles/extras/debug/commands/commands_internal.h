#pragma once

#include "extras/debug/debug_commands.h"

#include "extras/libs/json.hpp"

#include <QString>
#include <QStringList>

#include <map>
#include <vector>

class QWidget;

namespace Main {
class Session;
} // namespace Main

namespace ExtrasDebug::Commands {

using Handler = Result (*)(const QStringList &args);
using HandlerMap = std::map<QString, Handler>;

// 每个域一个注册表，实现文件在 commands/ 下与域同名。
[[nodiscard]] const HandlerMap &AppHandlers();
[[nodiscard]] const HandlerMap &webviewHandlers();
[[nodiscard]] const HandlerMap &SessionHandlers();
[[nodiscard]] const HandlerMap &cacheHandlers();
[[nodiscard]] const HandlerMap &simulationHandlers();
[[nodiscard]] const HandlerMap &simulationCacheHandlers();
[[nodiscard]] Result simulationMessageOrder(const QStringList &args);
[[nodiscard]] Result simulationHistoryJump(const QStringList &args);
[[nodiscard]] const HandlerMap &SettingsHandlers();
[[nodiscard]] Result verifySettingsSerialization(const QStringList &args);
[[nodiscard]] const HandlerMap &GhostHandlers();
[[nodiscard]] const HandlerMap &StorageHandlers();
[[nodiscard]] const HandlerMap &ScreenshotHandlers();
[[nodiscard]] const HandlerMap &ControlHandlers();
[[nodiscard]] const HandlerMap &MessageHandlers();
[[nodiscard]] const HandlerMap &WindowHandlers();
[[nodiscard]] const HandlerMap &NavigationHandlers();
[[nodiscard]] const HandlerMap &FilterHandlers();
[[nodiscard]] const HandlerMap &chatFilterHandlers();
[[nodiscard]] const HandlerMap &FeatureHandlers();
[[nodiscard]] const HandlerMap &AccountHandlers();
[[nodiscard]] const HandlerMap &playerHandlers();
[[nodiscard]] const HandlerMap &downloadHandlers();
[[nodiscard]] const HandlerMap &messageBusinessHandlers();
[[nodiscard]] const HandlerMap &messageCacheHandlers();
[[nodiscard]] const HandlerMap &transferHandlers();
[[nodiscard]] const HandlerMap &animHandlers();
[[nodiscard]] const HandlerMap &editorHandlers();
[[nodiscard]] const HandlerMap &storyHandlers();
[[nodiscard]] const HandlerMap &themeEditorHandlers();
[[nodiscard]] const HandlerMap &ivHandlers();
[[nodiscard]] const HandlerMap &dialogHandlers();
[[nodiscard]] const HandlerMap &secretChatHandlers();
[[nodiscard]] QWidget *controlWindow();

[[nodiscard]] uint64 beginJob(const char *kind);
void finishJob(uint64 id, bool ok, nlohmann::json result);
[[nodiscard]] Result jobStarted(uint64 id);
[[nodiscard]] nlohmann::json describeMessage(not_null<HistoryItem*> item);

// 界面登录入口与命令入口共用同一份本地场景。
void seedSimulationScenarios(not_null<Main::Session*> session);
[[nodiscard]] PeerData *simulationPeer(
	not_null<Main::Session*> session, const QString &key);
[[nodiscard]] MTPMessage simulationTextMessage(not_null<PeerData*> peer, PeerId sender,
	int id, const QString &text, bool edited = false);
[[nodiscard]] MTPMessage simulationMediaMessage(not_null<PeerData*> peer,
	PeerId sender, int id, const QString &text, MTPMessageMedia media);

// json 序列化为单行字符串，所有 payload 的统一出口。
[[nodiscard]] inline QString Compact(const nlohmann::json &value) {
	return QString::fromStdString(value.dump());
}

// 按通知窗口标识收集可见窗口；定义在 screenshot_commands.cpp。
[[nodiscard]] std::vector<not_null<QWidget*>> notificationWindows();

// 当前活跃会话，无会话时为空；定义在 debug_commands.cpp。
[[nodiscard]] Main::Session *ActiveSession();
[[nodiscard]] Main::Session *sessionByIndex(int index);
[[nodiscard]] PeerData *findPeer(const QString &id);
[[nodiscard]] HistoryItem *findMessage(const QString &peerId, const QString &messageId);
[[nodiscard]] HistoryItem *findSessionMessage(not_null<Main::Session*> session, FullMsgId id);

} // namespace ExtrasDebug::Commands
