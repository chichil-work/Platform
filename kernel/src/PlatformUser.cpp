#include <platform/kernel/PlatformRole.hpp>
#include <platform/kernel/PlatformUser.hpp>

namespace platform::kernel {

RecordDescriptor PlatformUser::describe() {
    return {std::string(kRecordName),
            FieldSet({{std::string(kName.name), FieldType::string(100), true},
                      {std::string(kLogin.name), FieldType::string(kMaxLoginLength)}}),
            {{std::string(kRoles),
              FieldSet({{std::string(kRole.name),
                         FieldType::reference(std::string(PlatformRole::kRecordName)), true}})}}};
}

} // namespace platform::kernel
