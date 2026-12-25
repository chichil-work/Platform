#include "Terminal.hpp"

#include <termios.h>
#include <unistd.h>

#include <iostream>

namespace platform::client {

struct Terminal::State {
    bool interactive = false;
};

Terminal::Terminal()
    : state_(std::make_unique<State>(State{.interactive = isatty(STDIN_FILENO) != 0})) {}

Terminal::~Terminal() = default;

bool Terminal::isInteractive() const {
    return state_->interactive;
}

std::istream& Terminal::input() {
    return std::cin;
}

std::optional<std::string> Terminal::readHiddenLine() {
    termios previous{};
    if (state_->interactive) {
        tcgetattr(STDIN_FILENO, &previous);
        termios silent = previous;
        silent.c_lflag &= ~static_cast<tcflag_t>(ECHO);
        tcsetattr(STDIN_FILENO, TCSANOW, &silent);
    }
    std::string line;
    const bool read = static_cast<bool>(std::getline(std::cin, line));
    if (state_->interactive) {
        tcsetattr(STDIN_FILENO, TCSANOW, &previous);
    }
    return read ? std::optional(line) : std::nullopt;
}

} // namespace platform::client
