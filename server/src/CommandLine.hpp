#pragma once

#include "InfobaseManager.hpp"

#include <iosfwd>
#include <string>
#include <vector>

namespace platform::server {

// Выполняет команду администратора и возвращает код завершения процесса: 0 - успех.
// arguments - без имени программы. Пустой список - обычный запуск сервера.
int runCommand(const std::vector<std::string>& arguments, InfobaseManager& manager,
               std::ostream& output, std::ostream& errors);

} // namespace platform::server
