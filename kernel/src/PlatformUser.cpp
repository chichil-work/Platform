#include <platform/kernel/PlatformRole.hpp>
#include <platform/kernel/PlatformUser.hpp>

#include <string>

namespace platform::kernel {

RecordDescriptor PlatformUser::describe() {
    const std::string name(kName.name);
    const std::string login(kLogin.name);
    return {
        .name = std::string(kRecordName),
        .fields = FieldSet({{.name = name,
                             .type = FieldType::string(100),
                             .required = true,
                             .sortable = true,
                             .title = "Имя"},
                            {.name = login,
                             .type = FieldType::string(kMaxLoginLength),
                             .sortable = true,
                             .title = "Логин"}}),
        .tableParts = {{.name = std::string(kRoles),
                        .fields = FieldSet(
                            {{.name = std::string(kRole.name),
                              .type = FieldType::reference(std::string(PlatformRole::kRecordName)),
                              .required = true,
                              .title = "Роль"}}),
                        .title = "Роли"}},
        .listFields = {name, login},
        .presentation = name,
        .title = "Пользователи",
    };
}

} // namespace platform::kernel
