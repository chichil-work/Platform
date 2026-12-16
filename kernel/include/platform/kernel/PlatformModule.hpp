#pragma once

#include <platform/kernel/FieldKey.hpp>
#include <platform/kernel/SchemaBuilder.hpp>

#include <array>
#include <string>
#include <string_view>

namespace platform::kernel {

// Служебный модуль, который есть в каждой базе.
inline constexpr std::string_view kPlatformModuleName = "platform";

// Встроенные пользователи. Их id одинаковы во всех базах и никогда не меняются.
inline constexpr Uuid kAdministratorUserId{
    Uuid::Bytes{0, 0, 0, 0, 0, 0, 0x80, 0, 0x80, 0, 0, 0, 0, 0, 0, 1}};
inline constexpr Uuid kRegularUserId{
    Uuid::Bytes{0, 0, 0, 0, 0, 0, 0x80, 0, 0x80, 0, 0, 0, 0, 0, 0, 2}};
// Миграции, фоновые задания, сборщик мусора.
inline constexpr Uuid kSystemUserId{
    Uuid::Bytes{0, 0, 0, 0, 0, 0, 0x80, 0, 0x80, 0, 0, 0, 0, 0, 0, 3}};

// Паролей здесь нет и быть не должно: поля Record попадают в кэш клиентов.
struct PlatformUser {
    static constexpr std::string_view kRecordName = "platform_user";
    static constexpr FieldKey<std::string> kName{"name"};
};

struct BuiltinUser {
    Uuid id;
    std::string_view name;
};

const std::array<BuiltinUser, 3>& builtinUsers() noexcept;
// Встроенных пользователей нельзя удалить.
bool isBuiltinUser(const Uuid& id) noexcept;

// Вызывается до добавления остальных модулей.
void addPlatformModule(SchemaBuilder& builder);

} // namespace platform::kernel
