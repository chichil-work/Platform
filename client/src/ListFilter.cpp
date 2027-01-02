#include <platform/client/ListFilter.hpp>
#include <platform/kernel/Error.hpp>
#include <platform/kernel/ValueText.hpp>

#include <algorithm>

namespace platform::client {

using kernel::Comparison;
using kernel::FieldKind;

std::vector<Comparison> comparisonsFor(FieldKind kind) {
    switch (kind) {
    case FieldKind::Boolean:
        return {Comparison::Equal, Comparison::NotEqual, Comparison::Empty, Comparison::NotEmpty};
    case FieldKind::Integer:
    case FieldKind::Decimal:
    case FieldKind::Date:
        return {Comparison::Equal, Comparison::NotEqual, Comparison::Greater,
                Comparison::Less,  Comparison::Empty,    Comparison::NotEmpty};
    case FieldKind::String:
    case FieldKind::Text:
        return {Comparison::Contains, Comparison::Equal, Comparison::NotEqual, Comparison::Empty,
                Comparison::NotEmpty};
    case FieldKind::DateTime:
        // Равенство до микросекунды человеку не набрать.
        return {Comparison::Greater, Comparison::Less, Comparison::Empty, Comparison::NotEmpty};
    case FieldKind::Reference:
        break;
    }
    return {Comparison::Empty, Comparison::NotEmpty};
}

std::optional<kernel::Value> parseFilterValue(const kernel::FieldType& type,
                                              const std::string& text) {
    const FieldKind kind = type.kind();
    if (text.empty() || kind == FieldKind::Reference || kind == FieldKind::DateTime) {
        return std::nullopt;
    }
    std::string written = text;
    if (kind == FieldKind::Boolean) {
        if (text == "да" || text == "Да") {
            return kernel::Value(true);
        }
        if (text == "нет" || text == "Нет") {
            return kernel::Value(false);
        }
        return std::nullopt;
    }
    if (kind == FieldKind::Decimal) {
        std::replace(written.begin(), written.end(), ',', '.');
    }
    if (kind == FieldKind::Date && written.size() == 10 && written[2] == '.' && written[5] == '.') {
        written = written.substr(6) + '-' + written.substr(3, 2) + '-' + written.substr(0, 2);
    }
    try {
        return kernel::parseValueText(written, kind);
    } catch (const kernel::KernelError&) {
        return std::nullopt;
    }
}

} // namespace platform::client
