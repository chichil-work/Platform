#include <platform/client/ConnectionTypes.hpp>

#include <utility>

namespace platform::client {

CommitConflict::CommitConflict(std::string record, const kernel::Uuid& id, std::int64_t expected,
                               std::int64_t actual)
    : ServerError(protocol::ErrorCode::Conflict,
                  "Запись уже изменил другой пользователь, обновите её и повторите"),
      record_(std::move(record)), id_(id), expected_(expected), actual_(actual) {}

CommitInvalid::CommitInvalid(std::string record, const kernel::Uuid& id,
                             std::vector<kernel::ValidationError> errors)
    : ServerError(protocol::ErrorCode::ValidationFailed,
                  errors.empty() ? "Запись не прошла проверку" : errors.front().message),
      record_(std::move(record)), id_(id), errors_(std::move(errors)) {}

} // namespace platform::client
