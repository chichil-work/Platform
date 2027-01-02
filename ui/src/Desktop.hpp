#pragma once

#include "FormModules.hpp"
#include "MainWindow.hpp"
#include "SessionDialog.hpp"
#include "WorkArea.hpp"
#include <platform/client/ClientSession.hpp>
#include <platform/client/ConnectionList.hpp>

#include <QObject>
#include <QString>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace platform::ui {

struct DesktopOptions {
    client::ServerAddress address = {};
    std::string infobase = {};
    // Что подставить в окно входа.
    std::string login = {};
    // Каталог черновиков, пусто - их нет.
    std::filesystem::path drafts = {};
    client::ConnectionTimeouts timeouts = {};
    // Каталог сохранённых подключений (D-155). Задан - подключение выбирают в окне входа, а
    // address, infobase и login не читаются.
    std::filesystem::path connections = {};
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
    client::SessionState state() const noexcept;
    // Есть с первого нажатия «Войти», а без списка подключений - сразу.
    client::ClientSession& session() noexcept { return *session_; }

private:
    void signIn(const QString& login, const QString& password);
    // Прежнее рабочее место уничтожается. Не зовётся из его же обработчиков.
    void createSession(const client::ServerAddress& address, const std::string& infobase);
    void update();
    // После первого входа: элементы модулей базы и то, что вернулось из черновиков.
    void fill();

    // Всё для списка подключений.
    void reload(std::optional<kernel::Uuid> chosen);
    void choose(int index);
    void openForm(client::SavedConnection connection);
    void confirmRemoval();
    void remember();

    const DesktopOptions options_;
    const LoadedForms loaded_;
    const std::function<void(int)> finish_;
    std::optional<client::ConnectionList> list_;
    std::vector<client::SavedConnection> saved_;
    int current_ = -1;
    // Что сказать в окне входа, пока рабочего места нет.
    QString notice_;
    QString infobase_;
    std::string login_;
    MainWindow window_;
    SessionDialog dialog_;
    bool filled_ = false;
    bool draftsWarned_ = false;
    // Меню и вкладки, есть после первого входа. Владеет window_, но ссылается на session_.
    WorkArea* area_ = nullptr;
    client::SessionState shownState_ = client::SessionState::SignedOut;
    // Получатель ответов сети одного рабочего места: вместе с ним пропадают и задачи в очереди.
    std::unique_ptr<QObject> context_;
    // Последним: уничтожается первым.
    std::unique_ptr<client::ClientSession> session_;
};

} // namespace platform::ui
