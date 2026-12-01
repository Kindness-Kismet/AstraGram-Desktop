#pragma once

#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace ExtrasWebviewProxy {

void prepareStorage(const QString &path);
[[nodiscard]] QJsonObject state();

} // namespace ExtrasWebviewProxy
