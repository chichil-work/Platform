#include <platform/kernel/PlatformRole.hpp>
#include <platform/kernel/PlatformUser.hpp>

#include <string>

namespace platform::kernel {

RecordDescriptor PlatformUser::describe() {
    const std::string name(kName.name);
    const std::string login(kLogin.name);
    return {
        .name = std::string(kRecordName),
        .fields = FieldSet(
            {{.name = name, .type = FieldType::string(100), .required = true, .sortable = true},
             {.name = login, .type = FieldType::string(kMaxLoginLength), .sortable = true}}),
        .tableParts = {{std::string(kRoles),
                        FieldSet({{std::string(kRole.name),
                                   FieldType::reference(std::string(PlatformRole::kRecordName)),
                                   true}})}},
        .listFields = {name, login},
        .presentation = name,
        .title = "Пользователи",
    };
}

} // namespace platform::kernel
