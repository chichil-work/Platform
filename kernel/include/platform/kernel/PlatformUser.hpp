#pragma once

#include <platform/kernel/Export.hpp>
#include <platform/kernel/FieldKey.hpp>
#include <platform/kernel/RecordDescriptor.hpp>
#include <platform/kernel/Uuid.hpp>

#include <cstddef>
#include <string>
#include <string_view>

namespace platform::kernel {

// Пользователь. Паролей здесь нет и быть не должно: поля Record попадают в кэш клиентов.
struct PlatformUser {
    static constexpr std::string_view kRecordName = "platform_user";
    static constexpr FieldKey<std::string> kName{"name"};
    // Для входа (D-065). Сравнивается без учёта регистра и должен быть единственным в базе.
    // Пусто - пользователь не входит.
    static constexpr FieldKey<std::string> kLogin{"login"};
    static constexpr std::size_t kMaxLoginLength = 64;

    // Роли пользователя (D-066): в строке - ссылка на platform_role.
    static constexpr std::string_view kRoles = "roles";
    static constexpr FieldKey<Uuid> kRole{"role"};

    PLATFORM_KERNEL_EXPORT static RecordDescriptor describe();
};

} // namespace platform::kernel
