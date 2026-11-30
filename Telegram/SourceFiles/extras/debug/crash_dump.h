#pragma once

namespace ExtrasDebug {

#if defined(_DEBUG) && defined(_WIN32)
// 装 Windows 未处理异常过滤器，把崩溃调用栈写到工作目录 crash.log。
void InstallCrashHandler();
#else
inline void InstallCrashHandler() {}
#endif

} // namespace ExtrasDebug
