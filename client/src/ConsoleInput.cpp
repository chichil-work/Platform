#include "ConsoleInput.hpp"

#include <platform/kernel/Error.hpp>
#include <platform/kernel/FieldType.hpp>
#include <platform/kernel/RecordDescriptor.hpp>
#include <platform/kernel/ValueText.hpp>

#include <charconv>
#include <system_error>
#include <utility>

namespace platform::client {

namespace {

constexpr const char* kListUsage =
    "Формат команды: list RECORD [ПОЛЕ=ЗНАЧЕНИЕ ...] [sort:ПОЛЕ] [fields:ПОЛЕ,ПОЛЕ] [rows:ЧИСЛО] "
    "[deleted]";

constexpr std::size_t kListRows = 20;

// Остаток text после prefix. nullopt, если text начинается иначе.
std::optional<std::string> after(const std::string& text, const std::string& prefix) {
    if (text.rfind(prefix, 0) != 0) {
        return std::nullopt;
    }
    return text.substr(prefix.size());
}

std::vector<std::string> splitByComma(const std::string& text) {
    std::vector<std::string> parts;
    std::size_t start = 0;
    for (std::size_t comma = text.find(','); comma != std::string::npos;
         comma = text.find(',', start)) {
        parts.push_back(text.substr(start, comma - start));
        start = comma + 1;
    }
    parts.push_back(text.substr(start));
    return parts;
}

// Чего ждёт поле этого типа. Строке подходит любой текст.
std::string expectedValue(const kernel::FieldType& type) {
    switch (type.kind()) {
    case kernel::FieldKind::Boolean:
        return "true или false";
    case kernel::FieldKind::Integer:
        return "целое число";
    case kernel::FieldKind::Decimal:
        return "число, дробная часть - через точку";
    case kernel::FieldKind::Date:
        return "дата вида 2026-12-25";
    case kernel::FieldKind::DateTime:
        return "время UTC вида 2026-12-25T18:30:00Z";
    case kernel::FieldKind::Reference:
        return "id записи " + type.targetRecord();
    case kernel::FieldKind::String:
    case kernel::FieldKind::Text:
        break;
    }
    return "текст";
}

kernel::Value parseValue(const std::string& name, const std::optional<std::string>& text,
                         const kernel::FieldType& type) {
    try {
        return kernel::parseValueText(text, type);
    } catch (const kernel::KernelError&) {
        throw UsageError("Полю " + name + " не подходит \"" + text.value_or("") +
                         "\", нужно: " + expectedValue(type));
    }
}

// ПОЛЕ=ЗНАЧЕНИЕ, != > < и ~ (содержит). Без значения = - пусто, != - не пусто.
kernel::ListCondition parseCondition(const std::string& text, const kernel::FieldSet& fields) {
    const std::size_t sign = text.find_first_of("=!<>~");
    const bool negative = sign != std::string::npos && text[sign] == '!';
    if (sign == std::string::npos || sign == 0 || (negative && text.substr(sign, 2) != "!=")) {
        throw UsageError(kListUsage);
    }
    kernel::ListCondition condition{text.substr(0, sign)};
    if (condition.field != kernel::kCreatedAt && kernel::isServiceField(condition.field)) {
        throw UsageError("Поле " + condition.field + " служебное, условие по нему задать нельзя");
    }
    const std::string value = text.substr(sign + (negative ? 2 : 1));
    if (value.empty() && (negative || text[sign] == '=')) {
        condition.comparison = negative ? kernel::Comparison::NotEmpty : kernel::Comparison::Empty;
        return condition;
    }
    if (value.empty()) {
        throw UsageError("Нет значения: " + text);
    }
    switch (text[sign]) {
    case '!':
        condition.comparison = kernel::Comparison::NotEqual;
        break;
    case '>':
        condition.comparison = kernel::Comparison::Greater;
        break;
    case '<':
        condition.comparison = kernel::Comparison::Less;
        break;
    case '~':
        condition.comparison = kernel::Comparison::Contains;
        condition.value = value;
        return condition;
    default:
        break;
    }
    condition.value = condition.field == kernel::kCreatedAt
                          ? parseValue(condition.field, value, kernel::FieldType::dateTime())
                          : fieldValue(fields, condition.field, value);
    return condition;
}

} // namespace

std::vector<std::string> words(const std::string& line) {
    std::vector<std::string> result;
    std::string word;
    bool started = false;
    bool quoted = false;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char symbol = line[i];
        if (symbol == '\\' && i + 1 < line.size() && (line[i + 1] == '"' || line[i + 1] == '\\')) {
            word += line[++i];
            started = true;
        } else if (symbol == '"') {
            quoted = !quoted;
            started = true;
        } else if (!quoted && (symbol == ' ' || symbol == '\t' || symbol == '\r')) {
            if (started) {
                result.push_back(word);
                word.clear();
                started = false;
            }
        } else {
            word += symbol;
            started = true;
        }
    }
    if (quoted) {
        throw UsageError("Не закрыта кавычка");
    }
    if (started) {
        result.push_back(word);
    }
    return result;
}

void requireArguments(const std::vector<std::string>& arguments, std::size_t count,
                      const char* usage) {
    if (arguments.size() != count) {
        throw UsageError(std::string("Формат команды: ") + usage);
    }
}

std::size_t parseNumber(const std::string& text, std::size_t maximum) {
    std::size_t number = 0;
    const char* end = text.data() + text.size();
    const auto [parsed, error] = std::from_chars(text.data(), end, number);
    if (error != std::errc() || parsed != end || number == 0 || number > maximum) {
        throw UsageError(maximum == 1 ? "Номер здесь может быть только 1"
                                      : "Нужно число от 1 до " + std::to_string(maximum));
    }
    return number;
}

kernel::Value fieldValue(const kernel::FieldSet& fields, const std::string& name,
                         const std::optional<std::string>& text) {
    const kernel::FieldDescriptor* field = fields.find(name);
    if (kernel::isServiceField(name)) {
        throw UsageError(
            "Поле " + name + " служебное, его заполняет платформа, изменить нельзя" +
            (name == "deleted" ? ". Пометку на удаление ставит mark, снимает unmark" : ""));
    }
    if (field == nullptr) {
        throw UsageError("Нет поля " + name);
    }
    return parseValue(name, text, field->type);
}

kernel::ListQuery parseList(const std::vector<std::string>& arguments,
                            const kernel::Schema& schema) {
    if (arguments.size() < 2) {
        throw UsageError(kListUsage);
    }
    const auto record = schema.get(arguments[1]);
    kernel::ListQuery query{
        .record = record->name, .fields = record->listFields, .limit = kListRows};
    for (std::size_t i = 2; i < arguments.size(); ++i) {
        const std::string& argument = arguments[i];
        if (const auto sort = after(argument, "sort:")) {
            const std::optional<std::string> descending = after(*sort, "-");
            query.sort = {descending.value_or(*sort), descending.has_value()};
        } else if (const auto fields = after(argument, "fields:")) {
            query.fields = splitByComma(*fields);
        } else if (const auto rows = after(argument, "rows:")) {
            query.limit = parseNumber(*rows, kernel::kMaxListRows);
        } else if (argument == "deleted") {
            query.withDeleted = true;
        } else {
            query.conditions.push_back(parseCondition(argument, record->fields));
        }
    }
    return query;
}

std::vector<std::string> parseExcept(const std::string& argument, const kernel::Schema& schema) {
    const std::optional<std::string> names = after(argument, "except:");
    if (!names) {
        throw UsageError(kCloseUsage);
    }
    std::vector<std::string> records = splitByComma(*names);
    for (const std::string& record : records) {
        if (record.empty()) {
            throw UsageError(kCloseUsage);
        }
        schema.get(record);
    }
    return records;
}

} // namespace platform::client
