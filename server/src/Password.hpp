#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace platform::server {

// Хеш пароля scrypt OpenSSL со случайной солью (D-065), текстом с параметрами:
// "scrypt$15$8$1$СОЛЬ$ХЕШ", соль и хеш в base64. Параметры в тексте, чтобы их можно было усилить,
// не трогая старые хеши. Около 0,1 секунды и 32 МиБ памяти на вызов.
std::string hashPassword(std::string_view password);

// Совпадает ли пароль с хешем. Без хеша или с испорченным хешем - false, но время то же: по
// времени ответа нельзя узнать, есть ли такой пользователь.
bool verifyPassword(std::string_view password, const std::optional<std::string>& hash);

} // namespace platform::server
