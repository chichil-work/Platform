#include "QtExecutor.hpp"

#include <QMetaObject>
#include <exception>
#include <utility>

namespace platform::ui {

client::Executor qtExecutor(QObject& context, std::function<void(const std::string&)> failed) {
    return [&context, failed = std::move(failed)](std::function<void()> task) {
        QMetaObject::invokeMethod(
            &context,
            [task = std::move(task), failed] {
                try {
                    task();
                } catch (const std::exception& error) {
                    failed(error.what());
                }
            },
            Qt::QueuedConnection);
    };
}

} // namespace platform::ui
