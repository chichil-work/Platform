#include "ValueText.hpp"

#include <platform/kernel/Error.hpp>
#include <platform/kernel/ValueText.hpp>
#include <platform/storage/StorageError.hpp>

namespace platform::storage::detail {

namespace {

kernel::Value parse(const std::optional<std::string>& text, kernel::FieldKind kind) {
    try {
        return kernel::parseValueText(text, kind);
    } catch (const kernel::KernelError& error) {
        throw StorageError(error.what());
    }
}

kernel::FieldKind fieldKind(ColumnKind kind) {
    switch (kind) {
    case ColumnKind::Boolean:
        return kernel::FieldKind::Boolean;
    case ColumnKind::Integer:
        return kernel::FieldKind::Integer;
    case ColumnKind::Decimal:
        return kernel::FieldKind::Decimal;
    case ColumnKind::String:
    case ColumnKind::Text:
        return kernel::FieldKind::Text;
    case ColumnKind::Date:
        return kernel::FieldKind::Date;
    case ColumnKind::DateTime:
        return kernel::FieldKind::DateTime;
    case ColumnKind::Uuid:
        return kernel::FieldKind::Reference;
    case ColumnKind::Other:
        break;
    }
    throw StorageError("Значение колонки типа, которого нет в платформе, не прочитать");
}

} // namespace

kernel::Value parseValueText(const std::optional<std::string>& text, ColumnKind kind) {
    return parse(text, fieldKind(kind));
}

kernel::Value parseValueText(const std::optional<std::string>& text,
                             const kernel::FieldType& type) {
    return parse(text, type.kind());
}

} // namespace platform::storage::detail
