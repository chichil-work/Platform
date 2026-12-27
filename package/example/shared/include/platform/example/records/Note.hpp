#pragma once

#include <platform/kernel/FieldKey.hpp>
#include <platform/kernel/RecordDescriptor.hpp>

#include <string>
#include <string_view>

namespace platform::example {

// Заметка. Имя таблицы начинается с имени модуля.
struct Note {
    static constexpr std::string_view kRecordName = "example_note";
    static constexpr kernel::FieldKey<std::string> kTitle{"title"};
    static constexpr kernel::FieldKey<std::string> kText{"text"};

    static kernel::RecordDescriptor describe();
};

} // namespace platform::example
