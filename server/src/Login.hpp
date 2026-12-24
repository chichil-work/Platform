#pragma once

#include "ConnectionPool.hpp"
#include <platform/kernel/Uuid.hpp>

#include <optional>
#include <string>

namespace platform::server {

// Пользователь, который вошёл (D-065).
struct LoginUser {
    kernel::Uuid id;
    std::string name;
};

// Учётная запись, к которой относится попытка входа. Пароль проверяется отдельно, после задержки.
struct LoginCandidate {
    // nullopt - войти нельзя: логина нет, пользователь помечен на удаление, это Система или логин
    // у нескольких пользователей.
    std::optional<LoginUser> user;
    std::optional<std::string> passwordHash;
    // Ключ для LoginAttempts.
    std::string key;
};

// StorageError - ошибка базы.
LoginCandidate findLoginCandidate(ConnectionPool& pool, const std::string& login);
// Пароль сверяется и без пользователя: время ответа одно.
std::optional<LoginUser> checkLogin(const LoginCandidate& candidate, const std::string& password);

// Ключ черновиков пользователя, 32 байта (D-092). Создаётся при первом входе и больше не меняется.
// StorageError - ошибка базы.
std::string draftKey(ConnectionPool& pool, const kernel::Uuid& user);

} // namespace platform::server
