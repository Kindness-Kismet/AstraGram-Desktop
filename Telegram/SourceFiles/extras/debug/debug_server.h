#pragma once

#include <QtCore/QString>

namespace ExtrasDebug {

// Debug 本机 IPC 在主线程执行命令，响应为 LF 分隔的 UTF-8 JSON。
void StartServer();
[[nodiscard]] QString ServerInstanceId();

} // namespace ExtrasDebug
