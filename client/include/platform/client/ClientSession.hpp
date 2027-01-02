#pragma once

#include <platform/client/Workspace.hpp>

#include <filesystem>
#include <functional>
#include <set>
#include <string>
#include <utility>

// Вход и связь (D-093, D-141), без окон и без Qt (D-145).
namespace platform::client {

// Нужен ли после такого отказа другой клиент. working - вход уже был: тогда и другой набор модулей
// базы значит, что клиент надо запустить заново.
bool needsNewClient(protocol::ErrorCode code, bool working) noexcept;

enum class SessionState {
    // Нужен логин и пароль.
    SignedOut,
    // Подключение и вход.
    SigningIn,
    Online,
    // Связь оборвалась, рабочее место подключается само.
    Reconnecting,
    // Оно перестало подключаться после входа: нужен пароль того же пользователя.
    PasswordNeeded,
    // Нужно запустить клиент заново, его версию узнает загрузчик.
    RestartNeeded
};

// Всё в одном потоке, как у Workspace.
class ClientSession {
public:
    // changed зовётся после каждого изменения состояния или draftsProblem.
    ClientSession(ServerAddress address, const std::string& infobase, SchemaOf schemaOf,
                  const std::filesystem::path& drafts, Executor executor,
                  std::function<void()> changed, ConnectionTimeouts timeouts = {});
    ClientSession(const ClientSession&) = delete;
    ClientSession& operator=(const ClientSession&) = delete;

    // Из SignedOut и PasswordNeeded, во втором случае - с прежним логином. WorkspaceError в
    // остальных состояниях.
    void signIn(const std::string& login, const std::string& password);

    // changed зовётся, когда открытое изменилось не здесь (D-090): другое устройство открыло или
    // закрыло запись или список, запись изменили на сервере. Задаётся до входа.
    void watchForms(std::function<void()> changed) { formsChanged_ = std::move(changed); }
    // changed зовётся, когда изменились записи, на Record которых подписаны, - с именами этих
    // Record, а после своего сохранения - с пустым набором: устареть мог любой список. Задаётся
    // до входа.
    void watchRecords(std::function<void(const std::set<std::string>&)> changed) {
        recordsChanged_ = std::move(changed);
    }
    // Что сказать о том, что сервер не принял часть открытого (D-135), и забыть. Пусто - нечего.
    std::string takeFormsNotice() { return std::exchange(formsNotice_, {}); }

    SessionState state() const noexcept { return state_; }
    // Вход уже был.
    bool wasSignedIn() const noexcept { return wasSignedIn_; }
    // Почему состояние такое, для пользователя. Пусто - причины нет.
    const std::string& message() const noexcept { return message_; }
    // Имя вошедшего.
    const std::string& userName() const noexcept { return userName_; }
    // Почему черновики не пишутся на диск. Пусто - пишутся.
    const std::string& draftsProblem() const noexcept { return draftsProblem_; }
    Workspace& workspace() noexcept { return workspace_; }

private:
    WorkspaceEvents events();
    void signedIn(Result<User> answer);
    // Отказ сервера после входа или на вход.
    void refused(const ServerError& error);
    void move(SessionState state, std::string message);
    void formsChanged();

    const std::function<void()> changed_;
    SessionState state_ = SessionState::SignedOut;
    bool wasSignedIn_ = false;
    std::string message_;
    std::string userName_;
    std::string draftsProblem_;
    std::string formsNotice_;
    std::function<void()> formsChanged_;
    std::function<void(const std::set<std::string>&)> recordsChanged_;
    // Последним: ответы приходят, пока он жив, а остальное ещё цело.
    Workspace workspace_;
};

} // namespace platform::client
