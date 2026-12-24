#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace platform::server {

std::string toBase64(const std::vector<unsigned char>& bytes);
// nullopt - пусто или не base64.
std::optional<std::vector<unsigned char>> fromBase64(std::string_view text);

} // namespace platform::server
