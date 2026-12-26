#pragma once

#include <platform/kernel/Uuid.hpp>
#include <platform/storage/Export.hpp>
#include <platform/storage/SqlDialect.hpp>
#include <platform/storage/Transaction.hpp>

#include <optional>
#include <string>
#include <vector>

// Формы, открытые пользователями (D-095). Здесь только строки таблицы, что они значат, решает
// сервер.
namespace platform::storage {

// Служебная таблица реорганизации, её создаёт reorganize.
inline constexpr const char* kOpenFormTable = "platform__open_form";

struct OpenForm {
    // UUIDv7, поэтому порядок id - порядок открытия.
    kernel::Uuid id;
    // Не длиннее 20 символов.
    std::string kind;
    // Имя Record, каким оно было, когда форму открыли.
    std::string record;
    // nullopt - форма не одной записи, а всего Record.
    std::optional<kernel::Uuid> recordId = {};
};

// Формы пользователя в порядке открытия.
PLATFORM_STORAGE_EXPORT std::vector<OpenForm>
findOpenForms(Transaction& transaction, const SqlDialect& dialect, const kernel::Uuid& user);
PLATFORM_STORAGE_EXPORT void addOpenForm(Transaction& transaction, const SqlDialect& dialect,
                                         const kernel::Uuid& user, const OpenForm& form);
PLATFORM_STORAGE_EXPORT void removeOpenForm(Transaction& transaction, const SqlDialect& dialect,
                                            const kernel::Uuid& id);

} // namespace platform::storage
