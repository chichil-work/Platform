#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace platform::client {

// Запускает программу в этом же терминале, ждёт её и возвращает код завершения. Ctrl+C достаётся
// только ей. Не запустилась - std::runtime_error.
int runProgram(const std::filesystem::path& program, const std::vector<std::string>& arguments);

} // namespace platform::client
