#pragma once

#include <platform/kernel/Schema.hpp>

#include <cstddef>
#include <cstdint>
#include <string>

namespace platform::protocol {

// Растёт, когда старый клиент перестаёт понимать сервер.
inline constexpr std::uint32_t kProtocolVersion = 1;

inline constexpr std::uint16_t kDefaultPort = 7430;

// Предел сообщения до входа пользователя: незнакомому клиенту большие сообщения не нужны.
inline constexpr std::size_t kMaxGreetingBytes = 64 * 1024;

// Почему сервер отказал. Те же числа - в envelope.proto.
enum class ErrorCode : int {
    Unspecified = 0,
    BadRequest = 1,
    // Клиент и сервер разных версий (D-071).
    VersionMismatch = 2,
    // Разные описания Record (D-064).
    SchemaMismatch = 3,
    InfobaseNotFound = 4,
    // Таблицы базы ещё не обновлены под версию сервера (D-072).
    InfobaseNotUpdated = 5,
    InfobaseUnavailable = 6,
    Internal = 7,
    // Неверный логин или пароль. Других подробностей нет: по ним подбирают логины.
    AuthFailed = 8
};

// SHA-256 описания схемы, 32 байта (D-064).
std::string schemaFingerprint(const kernel::Schema& schema);

} // namespace platform::protocol
