#pragma once

#include <platform/kernel/Uuid.hpp>
#include <platform/storage/SqlDialect.hpp>
#include <platform/storage/Transaction.hpp>

#include <optional>
#include <string>
#include <vector>

// Учётные записи для входа (D-065): пользователи platform_user и хеши их паролей.
namespace platform::storage {

// Пароли отдельно от Record: поля Record попадают в кэш клиентов (D-026). Служебная таблица
// реорганизации, её создаёт reorganize.
inline constexpr const char* kPasswordTable = "platform__password";

struct Account {
    kernel::Uuid id;
    std::string name;
    bool deleted = false;
    // nullopt - пароль не задан.
    std::optional<std::string> passwordHash = std::nullopt;
};

// Пользователи с таким логином без учёта регистра, по возрастанию id. Больше одного бывает, только
// если логины совпали в одновременных сохранениях.
std::vector<Account> findAccounts(Transaction& transaction, const SqlDialect& dialect,
                                  const std::string& login);

// id пользователей с таким логином без учёта регистра. Нужна только таблица platform_user.
std::vector<kernel::Uuid> findUsersByLogin(Transaction& transaction, const SqlDialect& dialect,
                                           const std::string& login);

// Хеш пароля пользователя. Прежний заменяется.
void setPasswordHash(Transaction& transaction, const SqlDialect& dialect, const kernel::Uuid& user,
                     const std::string& hash);

} // namespace platform::storage
