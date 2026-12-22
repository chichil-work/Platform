#include <platform/kernel/PlatformUser.hpp>

namespace platform::kernel {

RecordDescriptor PlatformUser::describe() {
    return {std::string(kRecordName),
            FieldSet({{std::string(kName.name), FieldType::string(100), true},
                      {std::string(kLogin.name), FieldType::string(kMaxLoginLength)}})};
}

} // namespace platform::kernel
