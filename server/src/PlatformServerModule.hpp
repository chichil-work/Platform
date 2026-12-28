#pragma once

#include <platform/storage/ServerModule.hpp>

#include <vector>

namespace platform::server {

// Серверная часть служебного модуля platform: обновления - в PlatformUpdates.cpp, здесь правила
// пользователей и ролей.
class PlatformServerModule final : public storage::ServerModule {
public:
    const kernel::Module& shared() const override;
    storage::ModuleUpdates updates() const override;
    // Встроенных пользователей и роль администратора нельзя пометить на удаление (D-026, D-066),
    // встроенный администратор не лишается этой роли.
    std::vector<kernel::ValidationError>
    beforeSave(const storage::BeforeSave& event) const override;
    // Логин не занят другим пользователем (D-065).
    std::vector<kernel::ValidationError> afterSave(const storage::AfterSave& event) const override;
};

} // namespace platform::server
