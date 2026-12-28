#include <platform/kernel/PlatformRole.hpp>

#include <string>

namespace platform::kernel {

RecordDescriptor PlatformRole::describe() {
    const std::string name(kName.name);
    return {
        .name = std::string(kRecordName),
        .fields = FieldSet(
            {{.name = name, .type = FieldType::string(100), .required = true, .sortable = true}}),
        .tableParts = {{std::string(kRights),
                        FieldSet(
                            {{std::string(kRecord.name), FieldType::string(kMaxNameLength), true},
                             {std::string(kRead.name), FieldType::boolean()},
                             {std::string(kChange.name), FieldType::boolean()},
                             {std::string(kMarkDeleted.name), FieldType::boolean()}})}},
        .listFields = {name},
        .presentation = name,
        .title = "Роли",
    };
}

} // namespace platform::kernel
