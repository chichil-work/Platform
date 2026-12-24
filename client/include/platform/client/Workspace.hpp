#pragma once

#include <platform/client/AsyncConnection.hpp>
#include <platform/client/ConnectionTypes.hpp>
#include <platform/kernel/Record.hpp>
#include <platform/kernel/RecordEdits.hpp>
#include <platform/kernel/RecordSnapshot.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/protocol/Protocol.hpp>

#include <compare>
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace platform::client {

// Действие с записью сейчас невозможно. Текст - для пользователя.
class WorkspaceError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Записи нет или её нельзя читать: сервер этого не различает (D-078).
class RecordMissing : public WorkspaceError {
public:
    RecordMissing();
};

struct RecordKey {
    std::string record;
    kernel::Uuid id;

    friend auto operator<=>(const RecordKey&, const RecordKey&) = default;
};

// Что делать, если запись уже изменили (D-094).
enum class ConflictAction {
    // Перенести мои правки: выбирать нужно только там, где правки совпали.
    Carry,
    // Сравнить: пользователь решает о каждой правке.
    Compare,
    // Открыть заново: свои правки пропадают. Подтверждение спрашивает вызывающий.
    Reload
};

enum class Choice { Undecided, Mine, Theirs };

// Правка пользователя, которой нет в версии с сервера, и что с ней делать.
struct Difference {
    kernel::RecordEdit edit;
    Choice choice = Choice::Undecided;
};

// Рабочее место пользователя в одной информационной базе (D-096): открытые записи, их правки,
// сохранение, конфликты и кэш в памяти. Окна и консоль работают с записями только через него.
//
// Вызовы не ждут сервера. Правила те же, что у AsyncConnection: всё в одном потоке, каждый Callback
// вызывается ровно один раз, пока жив объект, уничтожить объект можно и из него. Методы с key
// бросают WorkspaceError, если запись не открыта; тогда Callback не вызывается.
class Workspace {
public:
    // Начинает подключаться. Не удалось или связь потеряна - events.closed, дальше нужен новый
    // объект.
    Workspace(ServerAddress address, std::string infobase, kernel::Schema schema, Executor executor,
              ConnectionEvents events, ConnectionTimeouts timeouts = {});
    Workspace(const Workspace&) = delete;
    Workspace& operator=(const Workspace&) = delete;
    ~Workspace();

    const kernel::Schema& schema() const noexcept { return schema_; }
    Traffic traffic() const noexcept { return connection_.traffic(); }

    // Выбирает базу и входит. Один раз и до остальных запросов.
    void login(const std::string& login, const std::string& password, Callback<User> done);
    // Как у AsyncConnection. Открытые записи от уведомлений не меняются.
    void subscribe(const std::vector<std::string>& records, Callback<void> done);

    // Открытые записи в том порядке, в котором их открыли.
    std::vector<RecordKey> opened() const;
    // Ссылка действительна до следующего вызова не-const метода и до следующей задачи Executor.
    const kernel::Record& record(const RecordKey& key) const;
    // Есть что терять при закрытии: несохранённые правки или незаконченный выбор.
    bool isModified(const RecordKey& key) const;

    // Новая запись, сразу открытая. KernelError, если такого Record нет.
    RecordKey create(const std::string& record);
    // Открывает запись. Версия из кэша сверяется с сервером, и целиком запись приходит, только если
    // её там изменили. Уже открытая запись без правок становится свежей, с правками - остаётся как
    // есть. Нет записи - RecordMissing. KernelError, если такого Record нет.
    void open(const RecordKey& key, Callback<void> done);
    // Несохранённое пропадает, спрашивает об этом вызывающий. Нельзя, пока запись ждёт сервера.
    void close(const RecordKey& key);

    // Меняет запись. Правка делается в копии: после исключения из change запись прежняя.
    // WorkspaceError, пока запись ждёт ответа сервера (D-096) или выбора правок. Сам change методов
    // Workspace не вызывает.
    void edit(const RecordKey& key, const std::function<void(kernel::Record&)>& change);
    // Сохраняет запись. Нельзя тогда же, когда нельзя править. После отказа правки на месте:
    // CommitConflict - запись уже изменили, дальше resolve; остальные - как у
    // ServerConnection::commit. Запись больше предельного размера сообщения - сразу
    // protocol::ProtocolError.
    void save(const RecordKey& key, Callback<protocol::SavedRecord> done);

    // Берёт с сервера свежую версию записи и поступает с правками, как велит action. Отдаёт правки,
    // которых в ней нет. Пока среди них есть Undecided, запись ждёт выбора: их отдаёт differences,
    // а в самой записи - версия с сервера с правками Mine. Выбрано всё - запись снова обычная.
    // Можно вызвать ещё раз, не закончив выбор: он начнётся заново, правки не пропадут.
    // RecordMissing - записи больше нет, правки на месте. WorkspaceError, если запись новая.
    void resolve(const RecordKey& key, ConflictAction action,
                 Callback<std::vector<Difference>> done);
    // Пусто, если выбирать нечего. Номера не меняются, пока выбор не закончен.
    const std::vector<Difference>& differences(const RecordKey& key) const;
    void choose(const RecordKey& key, std::size_t index, Choice choice);

private:
    using Snapshot = std::shared_ptr<const kernel::RecordSnapshot>;

    struct Merge;
    struct Entry;

    // WorkspaceError, если запись не открыта; idle - ещё и если она ждёт сервера, editable - и если
    // ждёт выбора.
    const Entry& entry(const RecordKey& key) const;
    Entry& entry(const RecordKey& key);
    Entry& idle(const RecordKey& key);
    Entry& editable(const RecordKey& key);

    // Свежий снимок: из кэша, если на сервере та же версия.
    void load(const RecordKey& key, Callback<Snapshot> done);
    std::vector<Difference> takeVersion(Entry& entry, const Snapshot& theirs,
                                        ConflictAction action) const;
    // Накладывает выбранное. Выбрано всё - заканчивает выбор.
    void applyMerge(Entry& entry, Merge merge) const;

    const std::string infobase_;
    const kernel::Schema schema_;
    // Снимки всего, что получено за время работы. На диск не попадают (D-092).
    std::map<RecordKey, Snapshot> cache_;
    std::vector<Entry> entries_;
    // Последним: его уничтожают первым, и ответы больше не приходят.
    AsyncConnection connection_;
};

} // namespace platform::client
