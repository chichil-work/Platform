#pragma once

#include <platform/kernel/Uuid.hpp>
#include <platform/storage/Export.hpp>
#include <platform/storage/SqlDialect.hpp>
#include <platform/storage/Transaction.hpp>

#include <functional>
#include <map>
#include <string>
#include <string_view>

// Права пользователя на Record (D-066, D-080).
namespace platform::storage {

struct RecordRights {
    bool read = false;
    bool change = false;
    bool markDeleted = false;
};

class PLATFORM_STORAGE_EXPORT AccessRights {
public:
    // administrator - у пользователя есть роль «Администратор информационной базы»: ему можно всё.
    AccessRights(bool administrator, std::map<std::string, RecordRights, std::less<>> records);

    bool isAdministrator() const noexcept;
    bool canRead(std::string_view record) const;
    // Изменять и помечать на удаление можно только то, что можно читать. Пользователей и роли
    // меняет только администратор: иначе любой выдал бы себе его роль.
    bool canChange(std::string_view record) const;
    bool canMarkDeleted(std::string_view record) const;

private:
    // Пусто, если строки прав нет.
    RecordRights find(std::string_view record) const;
    static bool isAccountRecord(std::string_view record) noexcept;

    bool administrator_;
    std::map<std::string, RecordRights, std::less<>> records_;
};

// Права - объединение прав ролей пользователя. Роли, помеченные на удаление, и пользователь,
// помеченный на удаление, прав не дают.
PLATFORM_STORAGE_EXPORT AccessRights loadAccessRights(Transaction& transaction,
                                                      const SqlDialect& dialect,
                                                      const kernel::Uuid& user);

} // namespace platform::storage
