#pragma once

#include <platform/kernel/ChangeSet.hpp>
#include <platform/kernel/DateTime.hpp>
#include <platform/kernel/RecordSnapshot.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/Uuid.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace platform::protocol {

// Растёт, когда старый клиент перестаёт понимать сервер.
inline constexpr std::uint32_t kProtocolVersion = 6;

inline constexpr std::uint16_t kDefaultPort = 7430;

// Предел любого сообщения.
inline constexpr std::size_t kMaxMessageBytes = 16 * 1024 * 1024;

// Предел сообщения до входа пользователя: незнакомому клиенту большие сообщения не нужны.
inline constexpr std::size_t kMaxGreetingBytes = 64 * 1024;

// Записей в одном Fetch (D-078).
inline constexpr std::size_t kMaxFetchItems = 1000;

// Представлений в одном FetchPresentations (D-135).
inline constexpr std::size_t kMaxPresentations = 1000;

// Сохранений в одном FetchHistory (D-136).
inline constexpr std::size_t kMaxHistoryItems = 100;

// Записей в одном Commit (D-079).
inline constexpr std::size_t kMaxCommitChanges = 1000;

// Записей в одном Notify (D-085).
inline constexpr std::size_t kMaxNotifyRecords = 1000;

// Разных записей в очереди уведомлений одного соединения. Не помещается - клиент не успевает
// читать, и сервер закрывает соединение (D-085).
inline constexpr std::size_t kMaxQueuedChanges = 10'000;

// Форм, которые сервер помнит открытыми у одного пользователя (D-095).
inline constexpr std::size_t kMaxOpenForms = 200;

// Записей, отложенных одним пользователем (D-095).
inline constexpr std::size_t kMaxPostponed = 200;

// Форм в каждом поле одного ChangeForms.
inline constexpr std::size_t kMaxFormChanges = 1000;

// Сообщение не разобрать, оно слишком большое или с неверными данными.
class ProtocolError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Почему сервер отказал. Те же числа - в envelope.proto.
enum class ErrorCode : int {
    Unspecified = 0,
    BadRequest = 1,
    // Клиент и сервер разных версий (D-071).
    VersionMismatch = 2,
    // У клиента не те модули, что у базы (D-064). Это решает клиент, сервер так не отвечает.
    SchemaMismatch = 3,
    InfobaseNotFound = 4,
    // Таблицы базы ещё не обновлены под версию сервера (D-072).
    InfobaseNotUpdated = 5,
    InfobaseUnavailable = 6,
    Internal = 7,
    // Неверный логин или пароль. Других подробностей нет: по ним подбирают логины.
    AuthFailed = 8,
    // Ответ не помещается в одно сообщение: запросите меньше записей.
    ResponseTooLarge = 9,
    // Запись пакета уже другой версии.
    Conflict = 10,
    // Не заполнены обязательные поля или отказал модуль.
    ValidationFailed = 11,
    // Запись пакета ссылается на запись, которой нет.
    MissingReference = 12,
    // Нет права изменять запись пакета или помечать её на удаление (D-066).
    AccessDenied = 13,
    // Отложенных записей уже kMaxPostponed.
    LimitReached = 14
};

// Запись, которую просит клиент.
struct FetchItem {
    std::string record;
    kernel::Uuid id;
    // Версия, которая есть у клиента, 0 - никакой.
    std::int64_t knownVersion = 0;
};

// Запись, представление которой просит клиент.
struct RecordRef {
    std::string record;
    kernel::Uuid id;
};

enum class FetchStatus {
    // У клиента та же версия.
    UpToDate,
    // В snapshot - запись другой версии, в том числе помеченная на удаление.
    Changed,
    // Записи в базе нет.
    Missing
};

struct FetchResult {
    FetchStatus status = FetchStatus::Missing;
    // Только у Changed.
    std::optional<kernel::RecordSnapshot> snapshot = {};
};

struct HistoryQuery {
    std::string record;
    kernel::Uuid id;
    // Только версии меньше этой. 0 - с последней.
    std::int64_t before = 0;
    // От 1 до kMaxHistoryItems.
    std::size_t limit = 20;
};

// Изменённое значение. Значения - текстом kernel::valueText, пусто - nullopt.
struct HistoryValue {
    // Табличная часть. Пусто - поле самой записи.
    std::string part;
    // Только у строки табличной части.
    std::optional<kernel::Uuid> rowId;
    // Поле, deleted или line_number: у добавленной строки у номера нет старого значения, у
    // удалённой - нового. Поля может уже не быть в описании Record.
    std::string field;
    std::optional<std::string> oldValue;
    std::optional<std::string> newValue;

    friend bool operator==(const HistoryValue&, const HistoryValue&) = default;
};

// Одно сохранение записи.
struct HistoryItem {
    // Версия после сохранения.
    std::int64_t version = 0;
    kernel::Uuid user;
    std::string userName;
    kernel::DateTime time;
    // Поля - в порядке описания. Пусто у создания: значения новой записи журнал не хранит, как и
    // значения добавленной строки.
    std::vector<HistoryValue> values = {};

    friend bool operator==(const HistoryItem&, const HistoryItem&) = default;
};

struct History {
    // От нового к старому.
    std::vector<HistoryItem> items = {};
    // Есть и более старые.
    bool more = false;
};

// Что стало с записью пакета.
struct SavedRecord {
    std::int64_t version = 0;
    // Кто и когда сохранил. nullopt - запись на самом деле не изменилась, версия прежняя.
    std::optional<kernel::SaveStamp> stamp = {};
    // Как запись сохранена. nullopt - так, как её прислали. Есть, если её дополнил обработчик
    // модуля (D-119) или пакет повторён: был ли обработчик, сервер тогда уже не знает.
    std::optional<kernel::RecordSnapshot> snapshot = {};
};

// Запись, которую сохранил кто-то другой (D-068).
struct ChangedRecord {
    std::string record;
    kernel::Uuid id;
    // Новая версия.
    std::int64_t version = 0;
};

// Record, который можно читать, и что ещё с ним можно (D-146).
struct CatalogRecord {
    std::string record = {};
    bool change = false;
    bool markDeleted = false;

    friend bool operator==(const CatalogRecord&, const CatalogRecord&) = default;
};

// Какие Record пользователь вправе читать (D-133).
struct Catalog {
    // Все Record базы со всеми правами, records тогда пуст.
    bool all = false;
    std::vector<CatalogRecord> records = {};
};

// Вид открытой формы (D-095).
enum class FormKind {
    // Карточка записи.
    Record,
    // Список записей Record.
    List
};

struct Form {
    FormKind kind = FormKind::Record;
    std::string record;
    // Только у карточки.
    std::optional<kernel::Uuid> id = {};

    friend bool operator==(const Form&, const Form&) = default;
};

// Что пользователь закрыл и открыл. Сначала закрывается, потом открывается.
struct FormChanges {
    std::vector<Form> closed = {};
    std::vector<Form> opened = {};
    // Отложенное, которое больше не нужно.
    std::vector<kernel::Uuid> dropped = {};
};

// Несохранённые правки одной записи: черновик на компьютере пользователя (D-092) или отложенное на
// сервере (D-091).
struct Draft {
    // Снимок, относительно которого сделаны правки. nullopt - запись ещё ни разу не сохраняли.
    std::optional<kernel::RecordSnapshot> base = {};
    kernel::ChangeSet changes = {};
    // Только у черновика: правки ушли на сервер пакетом с этим id, а ответа ещё нет.
    std::optional<kernel::Uuid> commit = {};
    // Только у черновика: отложенное, которое эти правки продолжают.
    std::optional<kernel::Uuid> postponed = {};
};

// Отложенная запись в списке пользователя.
struct Postponed {
    // Новый у каждого «Отложить», создаёт клиент.
    kernel::Uuid id;
    std::string record;
    kernel::Uuid recordId;
    // По часам сервера.
    kernel::DateTime time;

    friend bool operator==(const Postponed&, const Postponed&) = default;
};

struct PostponeResult {
    // false - у записи уже есть другое отложенное, оно в postponed, и ничего не изменилось.
    bool accepted = false;
    Postponed postponed;
};

// Рабочее место пользователя в одной базе (D-095).
struct WorkspaceState {
    // В порядке открытия.
    std::vector<Form> forms = {};
    // От давнего к новому.
    std::vector<Postponed> postponed = {};
};

// SHA-256 описания схемы, 32 байта (D-064).
std::string schemaFingerprint(const kernel::Schema& schema);

} // namespace platform::protocol
