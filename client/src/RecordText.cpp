#include "RecordText.hpp"

#include <platform/kernel/RecordSnapshot.hpp>
#include <platform/kernel/TablePart.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/kernel/ValueText.hpp>

#include <cstddef>
#include <optional>
#include <ostream>
#include <variant>

namespace platform::client {

namespace {

constexpr const char* kEmpty = "пусто";
constexpr const char* kDeletedField = "deleted";
constexpr const char* kLineNumberField = "line_number";
constexpr const char* kDeletionMark = "пометка на удаление";

// nullptr - такого поля в описании нет.
const kernel::FieldDescriptor* findField(const kernel::RecordDescriptor& record,
                                         const std::string& part, const std::string& field) {
    if (part.empty()) {
        return record.fields.find(field);
    }
    const kernel::TablePartDescriptor* rows = record.findTablePart(part);
    return rows == nullptr ? nullptr : rows->fields.find(field);
}

std::string partTitle(const kernel::RecordDescriptor& record, const std::string& part) {
    const kernel::TablePartDescriptor* found = record.findTablePart(part);
    return found == nullptr ? part : kernel::displayTitle(*found);
}

// nullopt - это не заполненная ссылка.
std::optional<RecordKey> target(const kernel::FieldDescriptor* field, const kernel::Value& value) {
    const auto* id = std::get_if<kernel::Uuid>(&value);
    if (field == nullptr || id == nullptr || field->type.kind() != kernel::FieldKind::Reference) {
        return std::nullopt;
    }
    return RecordKey{field->type.targetRecord(), *id};
}

void collect(std::set<RecordKey>& found, const kernel::FieldDescriptor* field,
             const kernel::Value& value) {
    if (auto key = target(field, value)) {
        found.insert(std::move(*key));
    }
}

std::string valueShown(const kernel::FieldDescriptor* field, const kernel::Value& value,
                       const Presentations& names, const char* empty = kEmpty) {
    if (const auto key = target(field, value)) {
        if (const auto name = names.find(*key); name != names.end()) {
            return kernel::valueText(name->second).value_or(empty);
        }
    }
    return kernel::valueText(value).value_or(empty);
}

// Значение из журнала. Ссылка там записана как id.
kernel::Value historyValue(const kernel::FieldDescriptor* field,
                           const std::optional<std::string>& text) {
    if (!text) {
        return {};
    }
    if (field != nullptr && field->type.kind() == kernel::FieldKind::Reference) {
        if (const auto id = kernel::Uuid::parse(*text)) {
            return *id;
        }
    }
    return *text;
}

// Номер строки с единицы. nullopt - такой строки нет.
std::optional<std::size_t> rowNumber(const kernel::Record& record, const std::string& part,
                                     const kernel::Uuid& id) {
    if (record.descriptor().findTablePart(part) == nullptr) {
        return std::nullopt;
    }
    std::size_t number = 0;
    for (const kernel::Row& row : record.tablePart(part).rows()) {
        ++number;
        if (row.id() == id) {
            return number;
        }
    }
    return std::nullopt;
}

// Правки одной строки табличной части.
void printRowHistory(std::ostream& output, const kernel::RecordDescriptor& record,
                     const std::vector<protocol::HistoryValue>& values,
                     const std::optional<std::size_t>& number, const Presentations& names) {
    const std::string title = partTitle(record, values.front().part);
    const std::string row =
        number ? "строка " + std::to_string(*number) : "строка, которой уже нет";
    const protocol::HistoryValue& first = values.front();
    const bool line = first.field == kLineNumberField;
    if (line && !first.oldValue) {
        output << "    " << title << ": добавлена " << row << '\n';
        return;
    }
    if (line && !first.newValue) {
        output << "    " << title << ": удалена строка";
        for (const protocol::HistoryValue& value : values) {
            if (value.field != kLineNumberField) {
                const kernel::FieldDescriptor* field = findField(record, value.part, value.field);
                output << "  " << (field == nullptr ? value.field : kernel::displayTitle(*field))
                       << '=' << valueShown(field, historyValue(field, value.oldValue), names);
            }
        }
        output << '\n';
        return;
    }
    for (const protocol::HistoryValue& value : values) {
        output << "    " << title << ", " << row;
        if (value.field == kLineNumberField) {
            output << ": изменён порядок\n";
            continue;
        }
        const kernel::FieldDescriptor* field = findField(record, value.part, value.field);
        output << ", " << (field == nullptr ? value.field : kernel::displayTitle(*field))
               << ": было " << valueShown(field, historyValue(field, value.oldValue), names)
               << ", стало " << valueShown(field, historyValue(field, value.newValue), names)
               << '\n';
    }
}

} // namespace

std::set<RecordKey> references(const kernel::Record& record) {
    std::set<RecordKey> found;
    for (const kernel::FieldDescriptor& field : record.descriptor().fields.all()) {
        collect(found, &field, record.get(field.name));
    }
    for (const kernel::TablePartDescriptor& part : record.descriptor().tableParts) {
        for (const kernel::Row& row : record.tablePart(part.name).rows()) {
            for (const kernel::FieldDescriptor& field : part.fields.all()) {
                collect(found, &field, row.get(field.name));
            }
        }
    }
    return found;
}

std::set<RecordKey> references(const kernel::RecordDescriptor& record,
                               const std::vector<Difference>& differences) {
    std::set<RecordKey> found;
    for (const Difference& difference : differences) {
        const kernel::RecordEdit& edit = difference.edit;
        const kernel::FieldDescriptor* field = findField(record, edit.part, edit.field);
        collect(found, field, edit.mine);
        collect(found, field, edit.theirs);
        for (const kernel::FieldValue& value : edit.row) {
            collect(found, findField(record, edit.part, value.field), value.value);
        }
    }
    return found;
}

std::set<RecordKey> references(const kernel::RecordDescriptor& record,
                               const protocol::History& history) {
    std::set<RecordKey> found;
    for (const protocol::HistoryItem& item : history.items) {
        for (const protocol::HistoryValue& value : item.values) {
            const kernel::FieldDescriptor* field = findField(record, value.part, value.field);
            collect(found, field, historyValue(field, value.oldValue));
            collect(found, field, historyValue(field, value.newValue));
        }
    }
    return found;
}

void printValues(std::ostream& output, const kernel::Record& record, const Presentations& names) {
    for (const kernel::FieldDescriptor& field : record.descriptor().fields.all()) {
        output << "  " << namedTitle(field) << " = "
               << valueShown(&field, record.get(field.name), names, "") << '\n';
    }
    for (const kernel::TablePartDescriptor& part : record.descriptor().tableParts) {
        // Имена полей - один раз на всю часть: их набирают в add.
        output << "  " << namedTitle(part) << ": ";
        const char* separator = "";
        for (const kernel::FieldDescriptor& field : part.fields.all()) {
            output << separator << namedTitle(field);
            separator = ", ";
        }
        output << '\n';
        std::size_t number = 0;
        for (const kernel::Row& row : record.tablePart(part.name).rows()) {
            output << "    " << ++number << '.';
            for (const kernel::FieldDescriptor& field : part.fields.all()) {
                output << "  " << kernel::displayTitle(field) << '='
                       << valueShown(&field, row.get(field.name), names, "");
            }
            output << '\n';
        }
    }
}

std::string describe(const kernel::RecordEdit& edit, const kernel::Record& record,
                     const Presentations& names) {
    const kernel::RecordDescriptor& descriptor = record.descriptor();
    const kernel::FieldDescriptor* field = findField(descriptor, edit.part, edit.field);
    std::string row;
    for (const kernel::FieldValue& value : edit.row) {
        const kernel::FieldDescriptor* own = findField(descriptor, edit.part, value.field);
        row += ' ' + (own == nullptr ? value.field : kernel::displayTitle(*own)) + '=' +
               valueShown(own, value.value, names);
    }
    const std::string values = ": у вас " + valueShown(field, edit.mine, names) + ", на сервере " +
                               valueShown(field, edit.theirs, names);
    const std::string part = edit.part.empty() ? std::string() : partTitle(descriptor, edit.part);
    switch (edit.kind) {
    case kernel::RecordEditKind::DeletionMark:
        return kDeletionMark + values;
    case kernel::RecordEditKind::Field: {
        const std::string title = field == nullptr ? edit.field : kernel::displayTitle(*field);
        if (edit.part.empty()) {
            return title + values;
        }
        const std::optional<std::size_t> number = rowNumber(record, edit.part, edit.rowId);
        return part + ", строка " + (number ? std::to_string(*number) : std::string("?")) + ", " +
               title + values;
    }
    case kernel::RecordEditKind::RowAdded:
        return part + ": ваша строка" + row + (edit.clash ? ", на сервере её удалили" : "");
    case kernel::RecordEditKind::RowRemoved:
        return part + ": вы удалили строку" + row + (edit.clash ? ", на сервере её изменили" : "");
    case kernel::RecordEditKind::RowOrder:
        return part + ": ваш порядок строк";
    }
    return {};
}

std::string errorPlace(const kernel::RecordDescriptor& record, const std::string& path) {
    if (path == kDeletedField) {
        return kDeletionMark;
    }
    if (const kernel::FieldDescriptor* field = record.fields.find(path)) {
        return namedTitle(*field);
    }
    const std::size_t open = path.find('[');
    const kernel::TablePartDescriptor* part = record.findTablePart(path.substr(0, open));
    if (part == nullptr) {
        return path;
    }
    if (open == std::string::npos) {
        return namedTitle(*part);
    }
    const std::size_t close = path.find(']', open);
    if (close == std::string::npos) {
        return path;
    }
    const std::string row =
        namedTitle(*part) + ", строка " + path.substr(open + 1, close - open - 1);
    if (close + 1 == path.size()) {
        return row;
    }
    // За скобкой - точка и поле.
    const std::string name = path.substr(close + 2);
    const kernel::FieldDescriptor* field = part->fields.find(name);
    return row + ", " + (field == nullptr ? name : namedTitle(*field));
}

void printHistoryItem(std::ostream& output, const kernel::RecordDescriptor& record,
                      const protocol::HistoryItem& item, const kernel::Record* opened,
                      const Presentations& names) {
    output << "  Версия " << item.version << ", " << kernel::valueText(item.time).value_or("")
           << ", " << (item.userName.empty() ? item.user.toString() : item.userName)
           << (item.version == 1 ? ", создана" : "") << '\n';
    std::size_t index = 0;
    while (index < item.values.size()) {
        const protocol::HistoryValue& value = item.values[index];
        if (value.rowId) {
            std::vector<protocol::HistoryValue> row;
            for (; index < item.values.size() && item.values[index].part == value.part &&
                   item.values[index].rowId == value.rowId;
                 ++index) {
                row.push_back(item.values[index]);
            }
            const std::optional<std::size_t> number =
                opened == nullptr ? std::nullopt : rowNumber(*opened, value.part, *value.rowId);
            printRowHistory(output, record, row, number, names);
            continue;
        }
        ++index;
        if (value.field == kDeletedField) {
            output << "    " << kDeletionMark
                   << (value.newValue == "true" ? " поставлена\n" : " снята\n");
            continue;
        }
        const kernel::FieldDescriptor* field = findField(record, value.part, value.field);
        output << "    " << (field == nullptr ? value.field : kernel::displayTitle(*field))
               << ": было " << valueShown(field, historyValue(field, value.oldValue), names)
               << ", стало " << valueShown(field, historyValue(field, value.newValue), names)
               << '\n';
    }
}

} // namespace platform::client
