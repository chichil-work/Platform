#pragma once

#include "FormModules.hpp"
#include "MainWindow.hpp"
#include "SessionDialog.hpp"
#include <platform/client/ClientSession.hpp>

#include <QObject>
#include <QString>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace platform::ui {

struct DesktopOptions {
    client::ServerAddress address;
    std::string infobase;
    // Что подставить в окно входа.
    std::string login = {};
    // Каталог черновиков, пусто - их нет.
    std::filesystem::path drafts = {};
    client::ConnectionTimeouts timeouts = {};
};

// Программа с окнами после разбора аргументов: связывает вход с окнами. Сама задаёт очередь
// ответов сети, поэтому уничтожается раньше QApplication.
class Desktop : public QObject {
    Q_OBJECT

public:
    // finish получает код завершения программы.
    Desktop(const DesktopOptions& options, LoadedForms loaded, std::function<void(int)> finish);
    ~Desktop() override;

    // Показывает окно входа.
    void start();

    MainWindow& window() noexcept { return window_; }
    SessionDialog& dialog() noexcept { return dialog_; }
    client::ClientSession& session() noexcept { return *session_; }

private:
    void update();
    // После первого входа: элементы модулей базы и то, что вернулось из черновиков.
    void fill();

    const QString infobase_;
    const bool hasDrafts_;
    const LoadedForms loaded_;
    const std::function<void(int)> finish_;
    MainWindow window_;
    SessionDialog dialog_;
    bool filled_ = false;
    bool draftsWarned_ = false;
    // Последним: уничтожается первым, и задачи сети больше не приходят.
    std::unique_ptr<client::ClientSession> session_;
};

} // namespace platform::ui
