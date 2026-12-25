#pragma once

#include <iosfwd>
#include <memory>
#include <optional>
#include <string>

namespace platform::client {

// Клавиатура и экран (D-110), реализация - в TerminalLinux.cpp и TerminalWindows.cpp. Пока объект
// жив, std::cout и std::cerr принимают UTF-8. Нужен один на программу, до первого вывода.
class Terminal {
public:
    Terminal();
    Terminal(const Terminal&) = delete;
    Terminal& operator=(const Terminal&) = delete;
    ~Terminal();

    // Вводит человек, а не файл или другая программа.
    bool isInteractive() const;
    // Ввод программы, тоже в UTF-8.
    std::istream& input();
    // Следующая строка input. На экране её не видно. nullopt - конец ввода.
    std::optional<std::string> readHiddenLine();

private:
    struct State;

    std::unique_ptr<State> state_;
};

} // namespace platform::client
