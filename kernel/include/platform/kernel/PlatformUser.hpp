#pragma once

#include <platform/kernel/FieldKey.hpp>
#include <platform/kernel/RecordDescriptor.hpp>

#include <string>
#include <string_view>

namespace platform::kernel {

// Пользователь. Паролей здесь нет и быть не должно: поля Record попадают в кэш клиентов.
struct PlatformUser {
    static constexpr std::string_view kRecordName = "platform_user";
    static constexpr FieldKey<std::string> kName{"name"};

    static RecordDescriptor describe();
};

} // namespace platform::kernel
