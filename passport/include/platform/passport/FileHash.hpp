#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace platform::passport {

// SHA-256 шестнадцатеричными цифрами, строчными, как у sha256sum. nullopt - файл не прочитан.
std::optional<std::string> fileSha256(const std::filesystem::path& path);
std::string textSha256(std::string_view text);

// Байты - по две цифры на каждый - и обратно. В fromHex цифры уже проверены.
std::string toHex(std::string_view bytes);
std::string fromHex(std::string_view digits);

} // namespace platform::passport
