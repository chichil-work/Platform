#pragma once

#include <platform/kernel/ChangeSet.hpp>
#include <platform/kernel/RecordSnapshot.hpp>

#include <cstddef>
#include <stdexcept>
#include <string>
#include <string_view>

namespace platform::protocol {

class ProtocolError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

inline constexpr std::size_t kMaxMessageBytes = 16 * 1024 * 1024;

// ProtocolError, если сообщение больше kMaxMessageBytes.
std::string encode(const kernel::RecordSnapshot& snapshot);
std::string encode(const kernel::ChangeSet& changes);

// ProtocolError на любые неверные данные. Имена полей и соответствие типам здесь не проверяются:
// это делают Record::fromSnapshot и Record::applyChanges.
kernel::RecordSnapshot decodeRecordSnapshot(std::string_view bytes);
kernel::ChangeSet decodeChangeSet(std::string_view bytes);

} // namespace platform::protocol
