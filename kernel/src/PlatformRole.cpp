#include <platform/kernel/PlatformRole.hpp>

#include <string>

namespace platform::kernel {

RecordDescriptor PlatformRole::describe() {
    return {std::string(kRecordName),
            FieldSet({{std::string(kName.name), FieldType::string(100), true}}),
            {{std::string(kRights),
              FieldSet({{std::string(kRecord.name), FieldType::string(kMaxNameLength), true},
                        {std::string(kRead.name), FieldType::boolean()},
                        {std::string(kChange.name), FieldType::boolean()},
                        {std::string(kMarkDeleted.name), FieldType::boolean()}})}}};
}

} // namespace platform::kernel
