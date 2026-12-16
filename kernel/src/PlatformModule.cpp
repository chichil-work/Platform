#include <platform/kernel/PlatformModule.hpp>

#include <algorithm>

namespace platform::kernel {

const std::array<BuiltinUser, 3>& builtinUsers() noexcept {
    static constexpr std::array<BuiltinUser, 3> kUsers = {{
        {kAdministratorUserId, "Администратор"},
        {kRegularUserId, "Пользователь"},
        {kSystemUserId, "Система"},
    }};
    return kUsers;
}

bool isBuiltinUser(const Uuid& id) noexcept {
    const auto& users = builtinUsers();
    return std::any_of(users.begin(), users.end(),
                       [&id](const BuiltinUser& user) { return user.id == id; });
}

void addPlatformModule(SchemaBuilder& builder) {
    builder.addModule({std::string(kPlatformModuleName), {}});
    builder.addRecord(
        kPlatformModuleName,
        {std::string(PlatformUser::kRecordName),
         FieldSet({{std::string(PlatformUser::kName.name), FieldType::string(100), true}})});
}

} // namespace platform::kernel
