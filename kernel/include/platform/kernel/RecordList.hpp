#pragma once

#include <platform/kernel/DateTime.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/kernel/Value.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// Список записей одного Record по частям (D-097, D-102). Запрос составляет клиент, выполняет
// сервер.
namespace platform::kernel {

// Дата создания: по ней список упорядочен, если не попросили иначе.
inline constexpr const char* kCreatedAt = "created_at";
inline constexpr const char* kRecordId = "id";

enum class Comparison {
    Equal,
    // Пустое значение тоже не равно.
    NotEqual,
    Greater,
    Less,
    Empty,
    NotEmpty,
    // Строка содержит текст, без учёта регистра.
    Contains
};

struct ListCondition {
    // Поле Record или kCreatedAt.
    std::string field;
    Comparison comparison = Comparison::Equal;
    // У Empty и NotEmpty не нужно.
    Value value = {};
};

struct ListSort {
    // Сортируемое поле, kCreatedAt или kRecordId.
    std::string field = kCreatedAt;
    bool descending = true;
};

// Последняя строка части: следующая начинается после неё.
struct ListPosition {
    // Значение поля сортировки. Пустые значения всегда в конце списка.
    Value value;
    Uuid id;

    friend bool operator==(const ListPosition&, const ListPosition&) = default;
};

inline constexpr std::size_t kMaxListRows = 500;
inline constexpr std::size_t kMaxListConditions = 100;
// Поле вида Text приходит в список началом такой длины, за ним - многоточие. Целиком текст отдаёт
// только сама запись.
inline constexpr std::size_t kMaxListText = 200;

struct ListQuery {
    std::string record;
    // Поля Record без повторов, в этом порядке они придут в строках. Обычно
    // RecordDescriptor::listFields.
    std::vector<std::string> fields = {};
    // Строка подходит, если выполнены все. Не больше kMaxListConditions.
    std::vector<ListCondition> conditions = {};
    ListSort sort = {};
    std::optional<ListPosition> after = {};
    // От 1 до kMaxListRows.
    std::size_t limit = 50;
    // И помеченные на удаление.
    bool withDeleted = false;
};

struct ListCell {
    Value value;
    // У ссылки - представление записи, на которую она ведёт. Пусто, если Record его не объявил
    // или пользователь не вправе читать ту запись.
    Value presentation = {};

    friend bool operator==(const ListCell&, const ListCell&) = default;
};

struct ListRow {
    Uuid id;
    std::int64_t version = 0;
    bool deleted = false;
    DateTime createdAt;
    std::vector<ListCell> cells = {};

    friend bool operator==(const ListRow&, const ListRow&) = default;
};

struct ListPage {
    std::vector<ListRow> rows = {};
    // Для ListQuery::after. Пусто - это последняя часть.
    std::optional<ListPosition> next = {};
};

} // namespace platform::kernel
