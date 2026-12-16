#include "FieldTypeText.hpp"

namespace platform::storage::detail {

std::string fieldTypeText(const ColumnDefinition& column) {
    const ColumnType& type = column.type;
    switch (type.kind) {
    case ColumnKind::Boolean:
        return "boolean()";
    case ColumnKind::Integer:
        return "integer()";
    case ColumnKind::Decimal:
        return "decimal(" + std::to_string(type.precision) + ", " + std::to_string(type.scale) +
               ")";
    case ColumnKind::String:
        return "string(" + std::to_string(type.maxLength) + ")";
    case ColumnKind::Text:
        return "text()";
    case ColumnKind::Date:
        return "date()";
    case ColumnKind::DateTime:
        return "dateTime()";
    case ColumnKind::Uuid:
        return column.reference ? "reference(\"" + column.reference->table + "\")" : "uuid";
    case ColumnKind::Other:
        break;
    }
    return "неизвестный тип";
}

} // namespace platform::storage::detail
