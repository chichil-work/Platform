#pragma once

#include <platform/kernel/Export.hpp>
#include <platform/kernel/FieldKey.hpp>
#include <platform/kernel/RecordDescriptor.hpp>

#include <string>
#include <string_view>

namespace platform::kernel {

// Роль с правами на Record (D-066). Права пользователя - объединение прав его ролей.
struct PlatformRole {
    static constexpr std::string_view kRecordName = "platform_role";
    static constexpr FieldKey<std::string> kName{"name"};

    // Строка прав: Record и что с его записями можно делать.
    static constexpr std::string_view kRights = "rights";
    static constexpr FieldKey<std::string> kRecord{"record"};
    static constexpr FieldKey<bool> kRead{"read"};
    static constexpr FieldKey<bool> kChange{"change"};
    static constexpr FieldKey<bool> kMarkDeleted{"mark_deleted"};

    PLATFORM_KERNEL_EXPORT static RecordDescriptor describe();
};

} // namespace platform::kernel
