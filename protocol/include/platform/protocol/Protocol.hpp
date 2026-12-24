#pragma once

#include <platform/kernel/ChangeSet.hpp>
#include <platform/kernel/RecordSnapshot.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/Uuid.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace platform::protocol {

// Растёт, когда старый клиент перестаёт понимать сервер.
inline constexpr std::uint32_t kProtocolVersion = 1;

inline constexpr std::uint16_t kDefaultPort = 7430;

// Предел сообщения до входа пользователя: незнакомому клиенту большие сообщения не нужны.
inline constexpr std::size_t kMaxGreetingBytes = 64 * 1024;

// Записей в одном Fetch (D-078).
inline constexpr std::size_t kMaxFetchItems = 1000;

// Записей в одном Commit (D-079).
inline constexpr std::size_t kMaxCommitChanges = 1000;

// Записей в одном Notify (D-085).
inline constexpr std::size_t kMaxNotifyRecords = 1000;

// Разных записей в очереди уведомлений одного соединения. Не помещается - клиент не успевает
// читать, и сервер закрывает соединение (D-085).
inline constexpr std::size_t kMaxQueuedChanges = 10'000;

// Форм, которые сервер помнит открытыми у одного пользователя (D-095).
inline constexpr std::size_t kMaxOpenForms = 200;

// Форм в каждом поле одного ChangeForms.
inline constexpr std::size_t kMaxFormChanges = 1000;

// Почему сервер отказал. Те же числа - в envelope.proto.
enum class ErrorCode : int {
    Unspecified = 0,
    BadRequest = 1,
    // Клиент и сервер разных версий (D-071).
    VersionMismatch = 2,
    // Разные описания Record (D-064).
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
    // Не заполнены обязательные поля или нарушено правило платформы.
    ValidationFailed = 11,
    // Запись пакета ссылается на запись, которой нет.
    MissingReference = 12,
    // Нет права изменять запись пакета или помечать её на удаление (D-066).
    AccessDenied = 13
};

// Запись, которую просит клиент.
struct FetchItem {
    std::string record;
    kernel::Uuid id;
    // Версия, которая есть у клиента, 0 - никакой.
    std::int64_t knownVersion = 0;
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

// Что стало с записью пакета.
struct SavedRecord {
    std::int64_t version = 0;
    // Кто и когда сохранил. nullopt - запись на самом деле не изменилась, версия прежняя.
    std::optional<kernel::SaveStamp> stamp = {};
};

// Запись, которую сохранил кто-то другой (D-068).
struct ChangedRecord {
    std::string record;
    kernel::Uuid id;
    // Новая версия.
    std::int64_t version = 0;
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
};

// SHA-256 описания схемы, 32 байта (D-064).
std::string schemaFingerprint(const kernel::Schema& schema);

} // namespace platform::protocol
