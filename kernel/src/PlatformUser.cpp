#include <platform/kernel/PlatformUser.hpp>

namespace platform::kernel {

RecordDescriptor PlatformUser::describe() {
    return {std::string(kRecordName),
            FieldSet({{std::string(kName.name), FieldType::string(100), true}})};
}

} // namespace platform::kernel
