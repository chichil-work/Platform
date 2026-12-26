#pragma once

#include <platform/client/ConnectionTypes.hpp>
#include <platform/kernel/Schema.hpp>

#include <string>
#include <utility>
#include <vector>

namespace platform::client::test {

// Клиент с готовой схемой, какие бы модули ни назвал сервер.
inline SchemaOf sameSchema(kernel::Schema schema) {
    return [schema = std::move(schema)](const std::vector<std::string>&) { return schema; };
}

} // namespace platform::client::test
