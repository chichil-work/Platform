#pragma once

#include <platform/client/ConnectionTypes.hpp>

#include <string>
#include <vector>

namespace platform::client {

// Адрес сервера из командной строки: КОМАНДА АДРЕС ПОРТ СЕРТИФИКАТ ..., аргументов не меньше
// четырёх. Неверный порт - std::invalid_argument.
ServerAddress commandAddress(const std::vector<std::string>& arguments);

} // namespace platform::client
