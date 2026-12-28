#pragma once

#include <platform/client/ConnectionTypes.hpp>
#include <platform/kernel/ChangeSet.hpp>
#include <platform/kernel/RecordList.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/protocol/Protocol.hpp>

#include <chrono>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace platform::client {

// Ответ сервера или причина, по которой его нет.
template <typename T> class Result {
public:
    explicit Result(T value) : value_(std::move(value)) {}
    explicit Result(std::exception_ptr failure) : failure_(std::move(failure)) {}

    // Отдаёт ответ, один раз. Нет ответа - бросает ServerError и его наследников, если сервер
    // отказал, или ConnectionError, если связь потеряна.
    T get() {
        if (failure_) {
            std::rethrow_exception(failure_);
        }
        return std::move(value_).value();
    }
    // nullptr, если ответ есть.
    const std::exception_ptr& failure() const noexcept { return failure_; }

private:
    std::optional<T> value_;
    std::exception_ptr failure_;
};

template <> class Result<void> {
public:
    Result() = default;
    explicit Result(std::exception_ptr failure) : failure_(std::move(failure)) {}

    void get() const {
        if (failure_) {
            std::rethrow_exception(failure_);
        }
    }
    const std::exception_ptr& failure() const noexcept { return failure_; }

private:
    std::exception_ptr failure_;
};

template <typename T> using Callback = std::function<void(Result<T>)>;

// "Выполни это у себя": ставит задачу в очередь потока вызывающего. Зовётся из разных потоков, в
// том числе из сетевого, поэтому сама задачу не выполняет и исключений не бросает. Порядок задач
// сохраняется.
using Executor = std::function<void(std::function<void()>)>;

struct ConnectionEvents {
    // Записи, которые сохранили другие (D-085). Версия не новее известной - не новость.
    std::function<void(std::vector<protocol::ChangedRecord>)> changed = {};
    // Соединения больше нет, reason - текст для пользователя. Один раз, после отказов на все
    // запросы, которые остались без ответа.
    std::function<void(const std::string& reason)> closed = {};
    // Пользователь открыл, закрыл или отложил что-то на другом устройстве (D-095): списки отдаёт
    // changeForms.
    std::function<void()> workspaceChanged = {};
};

// D-093.
struct ConnectionTimeouts {
    // Подключение и ответ на запрос.
    std::chrono::milliseconds request = std::chrono::seconds(30);
    // Сколько после последнего ответа сервера ждать, прежде чем проверить связь сообщением Ping.
    std::chrono::milliseconds silence = std::chrono::seconds(20);
    // Ответ на Ping.
    std::chrono::milliseconds ping = std::chrono::seconds(10);
    // Пауза перед подключением. Запросы в это время уже принимаются.
    std::chrono::milliseconds pause = std::chrono::milliseconds(0);
};

// Байты соединения вместе с TLS.
struct Traffic {
    std::uint64_t sent = 0;
    std::uint64_t received = 0;
};

// Соединение с сервером, которое никого не заставляет ждать (D-096). Сеть работает в своём
// потоке, а ответы и события приходят задачами через Executor, в поток вызывающего. Объект
// создают, вызывают и уничтожают в этом же потоке.
//
// Запросы можно отправлять, не дожидаясь подключения и прежних ответов: они уходят и получают
// ответы по порядку. Каждый Callback вызывается ровно один раз, пока жив объект. После потери связи
// объект больше не подключается: нужен новый.
class AsyncConnection {
public:
    // Начинает подключаться. Не удалось - придёт events.closed.
    AsyncConnection(ServerAddress address, Executor executor, ConnectionEvents events,
                    ConnectionTimeouts timeouts = {});
    AsyncConnection(const AsyncConnection&) = delete;
    AsyncConnection& operator=(const AsyncConnection&) = delete;
    // Закрывает соединение. После этого не придёт ничего, даже то, что уже стоит в очереди. Можно
    // из Callback и событий этого же объекта. Ждёт, только если система ещё ищет имя сервера.
    ~AsyncConnection();

    // То же, что у ServerConnection, но без ожидания. Запрос больше предельного размера сообщения -
    // сразу protocol::ProtocolError, соединение остаётся рабочим.
    //
    // Следующий запрос - после удачного ответа на openInfobase, а login - до остальных.
    void openInfobase(const std::string& name, SchemaOf schemaOf, Callback<OpenedInfobase> done);
    void login(const std::string& login, const std::string& password, Callback<User> done);
    void fetch(std::vector<protocol::FetchItem> items,
               Callback<std::vector<protocol::FetchResult>> done);
    void commit(const kernel::Commit& commit, Callback<std::vector<protocol::SavedRecord>> done,
                const std::vector<kernel::Uuid>& postponed = {});
    void subscribe(const std::vector<std::string>& records, Callback<void> done);
    void changeForms(const protocol::FormChanges& changes, Callback<protocol::WorkspaceState> done);
    void postpone(const kernel::Uuid& id, const protocol::Draft& draft,
                  const std::optional<kernel::Uuid>& replaces,
                  Callback<protocol::PostponeResult> done);
    void fetchPostponed(const kernel::Uuid& id, Callback<std::optional<protocol::Draft>> done);
    void list(const kernel::ListQuery& query, Callback<kernel::ListPage> done);
    void fetchCatalog(Callback<protocol::Catalog> done);
    void fetchPresentations(const std::vector<protocol::RecordRef>& records,
                            Callback<std::vector<kernel::Value>> done);
    void fetchHistory(const protocol::HistoryQuery& query, Callback<protocol::History> done);
    void fetchVersion(const std::string& record, const kernel::Uuid& id, std::int64_t version,
                      Callback<std::optional<kernel::RecordSnapshot>> done);

    // На сейчас, с точностью до сообщения.
    Traffic traffic() const noexcept;

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace platform::client
