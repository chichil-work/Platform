#pragma once

#include <platform/client/ConnectionTypes.hpp>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace platform::client {

// Порт из текста. std::invalid_argument, если это не число от 1 до 65535.
std::uint16_t parsePort(std::string_view text);

// Адрес сервера из командной строки: КОМАНДА АДРЕС ПОРТ СЕРТИФИКАТ ..., аргументов не меньше
// четырёх. Неверный порт - std::invalid_argument.
ServerAddress commandAddress(const std::vector<std::string>& arguments);

} // namespace platform::client
