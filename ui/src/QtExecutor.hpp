#pragma once

#include <platform/client/AsyncConnection.hpp>

#include <QObject>
#include <functional>
#include <string>

namespace platform::ui {

// Очередь событий Qt для AsyncConnection и Workspace (D-096): задачи выполняются по одной в потоке
// context. Он должен жить дольше соединений, обычно это QApplication. Исключение задачи Qt через
// свой цикл не пропускает, поэтому его текст получает failed, а следующие задачи выполняются.
client::Executor qtExecutor(QObject& context, std::function<void(const std::string&)> failed);

} // namespace platform::ui
