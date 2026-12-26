#pragma once

#include <platform/kernel/Export.hpp>
#include <platform/kernel/Module.hpp>
#include <platform/kernel/PlatformRole.hpp>
#include <platform/kernel/PlatformUser.hpp>
#include <platform/kernel/Uuid.hpp>

#include <array>
#include <string_view>
#include <vector>

namespace platform::kernel {

// Служебный модуль, который есть в каждой базе.
inline constexpr std::string_view kPlatformModuleName = "platform";

// Встроенные пользователи. Их id одинаковы во всех базах и никогда не меняются.
inline constexpr Uuid kAdministratorUserId{
    Uuid::Bytes{0, 0, 0, 0, 0, 0, 0x80, 0, 0x80, 0, 0, 0, 0, 0, 0, 1}};
inline constexpr Uuid kRegularUserId{
    Uuid::Bytes{0, 0, 0, 0, 0, 0, 0x80, 0, 0x80, 0, 0, 0, 0, 0, 0, 2}};
// Обновления базы, фоновые задания, сборщик мусора.
inline constexpr Uuid kSystemUserId{
    Uuid::Bytes{0, 0, 0, 0, 0, 0, 0x80, 0, 0x80, 0, 0, 0, 0, 0, 0, 3}};

struct BuiltinUser {
    Uuid id;
    std::string_view name;
    std::string_view login;
};

PLATFORM_KERNEL_EXPORT const std::array<BuiltinUser, 3>& builtinUsers() noexcept;
// Встроенных пользователей нельзя удалить.
PLATFORM_KERNEL_EXPORT bool isBuiltinUser(const Uuid& id) noexcept;

// Встроенная роль «Администратор информационной базы» (D-066, D-080): все права на данные базы,
// какие бы строки прав в ней ни были. Команд сервера она не даёт (D-081). Её нельзя пометить на
// удаление, а встроенный администратор не может её лишиться.
inline constexpr Uuid kInfobaseAdministratorRoleId{
    Uuid::Bytes{0, 0, 0, 0, 0, 0, 0x80, 0, 0x80, 0, 0, 0, 0, 0, 0x01, 0x01}};

// Служебный модуль: добавляется раньше остальных, все они от него зависят.
class PLATFORM_KERNEL_EXPORT PlatformModule final : public Module {
public:
    ModuleDescriptor descriptor() const override;
    std::vector<RecordDescriptor> records() const override;
};

} // namespace platform::kernel
