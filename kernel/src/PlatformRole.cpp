#include <platform/kernel/PlatformRole.hpp>

#include <string>

namespace platform::kernel {

RecordDescriptor PlatformRole::describe() {
    const std::string name(kName.name);
    return {
        .name = std::string(kRecordName),
        .fields = FieldSet({{.name = name,
                             .type = FieldType::string(100),
                             .required = true,
                             .sortable = true,
                             .title = "Наименование"}}),
        .tableParts = {{.name = std::string(kRights),
                        .fields = FieldSet({{.name = std::string(kRecord.name),
                                             .type = FieldType::string(kMaxNameLength),
                                             .required = true,
                                             .title = "Картотека"},
                                            {.name = std::string(kRead.name),
                                             .type = FieldType::boolean(),
                                             .title = "Чтение"},
                                            {.name = std::string(kChange.name),
                                             .type = FieldType::boolean(),
                                             .title = "Изменение"},
                                            {.name = std::string(kMarkDeleted.name),
                                             .type = FieldType::boolean(),
                                             .title = "Пометка на удаление"}}),
                        .title = "Права"}},
        .listFields = {name},
        .presentation = name,
        .title = "Роли",
    };
}

} // namespace platform::kernel
