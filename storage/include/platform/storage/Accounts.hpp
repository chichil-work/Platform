#pragma once

#include <platform/kernel/Uuid.hpp>
#include <platform/storage/Export.hpp>
#include <platform/storage/SqlDialect.hpp>
#include <platform/storage/Transaction.hpp>

#include <optional>
#include <string>
#include <vector>

// Учётные записи для входа (D-065): пользователи platform_user, хеши их паролей и ключи черновиков.
namespace platform::storage {

// Пароли отдельно от Record: поля Record попадают в кэш клиентов (D-026). Служебная таблица
// реорганизации, её создаёт reorganize.
inline constexpr const char* kPasswordTable = "platform__password";

// Ключи, которыми клиенты шифруют черновики (D-092): свой у каждого пользователя. Отдельно от
// Record и от паролей: смена пароля черновики не трогает.
inline constexpr const char* kDraftKeyTable = "platform__draft_key";

struct Account {
    kernel::Uuid id;
    std::string name;
    bool deleted = false;
    // nullopt - пароль не задан.
    std::optional<std::string> passwordHash = std::nullopt;
};

// Пользователи с таким логином без учёта регистра, по возрастанию id. Больше одного бывает, только
// если логины совпали в одновременных сохранениях.
PLATFORM_STORAGE_EXPORT std::vector<Account>
findAccounts(Transaction& transaction, const SqlDialect& dialect, const std::string& login);

// id пользователей с таким логином без учёта регистра. Нужна только таблица platform_user.
PLATFORM_STORAGE_EXPORT std::vector<kernel::Uuid>
findUsersByLogin(Transaction& transaction, const SqlDialect& dialect, const std::string& login);

// Хеш пароля пользователя. Прежний заменяется.
PLATFORM_STORAGE_EXPORT void setPasswordHash(Transaction& transaction, const SqlDialect& dialect,
                                             const kernel::Uuid& user, const std::string& hash);

// Ключ черновиков текстом, каким его записал addDraftKey. nullopt - ключа ещё нет.
PLATFORM_STORAGE_EXPORT std::optional<std::string>
findDraftKey(Transaction& transaction, const SqlDialect& dialect, const kernel::Uuid& user);
// StorageError, если ключ у пользователя уже есть.
PLATFORM_STORAGE_EXPORT void addDraftKey(Transaction& transaction, const SqlDialect& dialect,
                                         const kernel::Uuid& user, const std::string& key);

} // namespace platform::storage
