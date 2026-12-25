#include "Terminal.hpp"

#include <windows.h>

#include <cstddef>
#include <iostream>
#include <streambuf>
#include <string_view>

namespace platform::client {

namespace {

using Traits = std::char_traits<char>;

// Длиннее строку набрать нельзя: консоль не принимает больше, чем помещается в буфер чтения.
constexpr std::size_t kMaxLine = 16384;

std::wstring toUtf16(std::string_view text) {
    const int size = static_cast<int>(text.size());
    std::wstring wide(
        static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, 0, text.data(), size, nullptr, 0)),
        L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), size, wide.data(), static_cast<int>(wide.size()));
    return wide;
}

std::string toUtf8(std::wstring_view wide) {
    const int size = static_cast<int>(wide.size());
    std::string text(static_cast<std::size_t>(WideCharToMultiByte(CP_UTF8, 0, wide.data(), size,
                                                                  nullptr, 0, nullptr, nullptr)),
                     '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), size, text.data(), static_cast<int>(text.size()),
                        nullptr, nullptr);
    return text;
}

// Обычное чтение консоли теряет русские буквы, если её кодировка - UTF-8.
class KeyboardBuffer : public std::streambuf {
public:
    explicit KeyboardBuffer(HANDLE console) : console_(console) {}

protected:
    int_type underflow() override {
        std::wstring line(kMaxLine, L'\0');
        DWORD size = 0;
        ReadConsoleW(console_, line.data(), static_cast<DWORD>(line.size()), &size, nullptr);
        line.resize(size);
        std::erase(line, L'\r');
        // Ctrl+Z в начале строки - конец ввода, как Ctrl+D в Linux.
        if (line.empty() || line.front() == L'\x1A') {
            return Traits::eof();
        }
        text_ = toUtf8(line);
        setg(text_.data(), text_.data(), text_.data() + text_.size());
        return Traits::to_int_type(text_.front());
    }

private:
    const HANDLE console_;
    std::string text_;
};

// Вид обычного вывода зависит от кодировки, выбранной в консоли, а её делят все программы окна.
class ScreenBuffer : public std::streambuf {
public:
    explicit ScreenBuffer(HANDLE console) : console_(console) {}

protected:
    int_type overflow(int_type symbol) override {
        if (!Traits::eq_int_type(symbol, Traits::eof())) {
            const char text = Traits::to_char_type(symbol);
            xsputn(&text, 1);
        }
        return Traits::not_eof(symbol);
    }

    std::streamsize xsputn(const char* text, std::streamsize size) override {
        const std::string_view added(text, static_cast<std::size_t>(size));
        for (const char symbol : added) {
            if (symbol == '\n') {
                text_ += '\r';
            }
            text_ += symbol;
        }
        // Как в Linux: готовая строка видна сразу.
        if (added.find('\n') != std::string_view::npos) {
            sync();
        }
        return size;
    }

    int sync() override {
        const std::wstring wide = toUtf16(text_);
        text_.clear();
        for (std::size_t start = 0; start < wide.size();) {
            DWORD written = 0;
            if (WriteConsoleW(console_, wide.data() + start,
                              static_cast<DWORD>(wide.size() - start), &written, nullptr) == 0 ||
                written == 0) {
                return -1;
            }
            start += written;
        }
        return 0;
    }

private:
    const HANDLE console_;
    std::string text_;
};

// nullopt - это не консоль, а файл или канал.
std::optional<HANDLE> consoleOf(DWORD stream) {
    const HANDLE handle = GetStdHandle(stream);
    DWORD mode = 0;
    return GetConsoleMode(handle, &mode) != 0 ? std::optional(handle) : std::nullopt;
}

// Пока объект жив, stream пишет в консоль сам. Файлу и каналу достаются байты как есть.
class Screen {
public:
    Screen(std::ostream& stream, DWORD target) : stream_(stream) {
        if (const std::optional<HANDLE> console = consoleOf(target)) {
            buffer_.emplace(*console);
            previous_ = stream_.rdbuf(&*buffer_);
        }
    }
    Screen(const Screen&) = delete;
    Screen& operator=(const Screen&) = delete;
    ~Screen() {
        stream_.flush();
        if (previous_ != nullptr) {
            stream_.rdbuf(previous_);
        }
    }

private:
    std::ostream& stream_;
    std::optional<ScreenBuffer> buffer_;
    std::streambuf* previous_ = nullptr;
};

} // namespace

struct Terminal::State {
    Screen output{std::cout, STD_OUTPUT_HANDLE};
    Screen errors{std::cerr, STD_ERROR_HANDLE};
    std::optional<HANDLE> console = consoleOf(STD_INPUT_HANDLE);
    KeyboardBuffer buffer{console.value_or(nullptr)};
    std::istream keyboard{&buffer};
};

Terminal::Terminal() : state_(std::make_unique<State>()) {}

Terminal::~Terminal() = default;

bool Terminal::isInteractive() const {
    return state_->console.has_value();
}

std::istream& Terminal::input() {
    return state_->console ? state_->keyboard : std::cin;
}

std::optional<std::string> Terminal::readHiddenLine() {
    DWORD previous = 0;
    if (state_->console) {
        GetConsoleMode(*state_->console, &previous);
        SetConsoleMode(*state_->console, previous & ~static_cast<DWORD>(ENABLE_ECHO_INPUT));
    }
    std::string line;
    const bool read = static_cast<bool>(std::getline(input(), line));
    if (state_->console) {
        SetConsoleMode(*state_->console, previous);
    }
    return read ? std::optional(line) : std::nullopt;
}

} // namespace platform::client
