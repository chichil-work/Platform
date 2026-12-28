#include <platform/kernel/PlatformModule.hpp>

#include <algorithm>
#include <string>

namespace platform::kernel {

const std::array<BuiltinUser, 3>& builtinUsers() noexcept {
    static constexpr std::array<BuiltinUser, 3> kUsers = {{
        {kAdministratorUserId, "Администратор", "admin"},
        {kRegularUserId, "Пользователь", "user"},
        // По сети не входит (D-065), логин - чтобы его не занял другой пользователь.
        {kSystemUserId, "Система", "system"},
    }};
    return kUsers;
}

bool isBuiltinUser(const Uuid& id) noexcept {
    const auto& users = builtinUsers();
    return std::any_of(users.begin(), users.end(),
                       [&id](const BuiltinUser& user) { return user.id == id; });
}

ModuleDescriptor PlatformModule::descriptor() const {
    return {std::string(kPlatformModuleName), {}, "Администрирование"};
}

std::vector<RecordDescriptor> PlatformModule::records() const {
    return {PlatformUser::describe(), PlatformRole::describe()};
}

} // namespace platform::kernel
