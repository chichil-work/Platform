#include "PlatformServerModule.hpp"

#include "PlatformUpdates.hpp"
#include <platform/kernel/PlatformModule.hpp>

#include <algorithm>
#include <string>

namespace platform::server {

namespace {

using kernel::PlatformRole;
using kernel::PlatformUser;

bool isAdministrator(const kernel::Record& user) {
    const std::vector<kernel::Row>& roles = user.tablePart(PlatformUser::kRoles).rows();
    return std::any_of(roles.begin(), roles.end(), [](const kernel::Row& row) {
        return row.get(PlatformUser::kRole) == kernel::kInfobaseAdministratorRoleId;
    });
}

} // namespace

const kernel::Module& PlatformServerModule::shared() const {
    static const kernel::PlatformModule instance{};
    return instance;
}

storage::ModuleUpdates PlatformServerModule::updates() const {
    return platformUpdates();
}

std::vector<kernel::ValidationError>
PlatformServerModule::beforeSave(const storage::BeforeSave& event) const {
    const kernel::Record& record = event.record;
    const std::string& name = record.descriptor().name;
    const bool deletes = record.isDeleted() && !event.previous.isDeleted();
    if (name == PlatformRole::kRecordName && deletes &&
        record.id() == kernel::kInfobaseAdministratorRoleId) {
        return {{"deleted", "Встроенную роль нельзя пометить на удаление"}};
    }
    if (name != PlatformUser::kRecordName) {
        return {};
    }
    if (deletes && kernel::isBuiltinUser(record.id())) {
        return {{"deleted", "Встроенного пользователя нельзя пометить на удаление"}};
    }
    if (record.id() == kernel::kAdministratorUserId && isAdministrator(event.previous) &&
        !isAdministrator(record)) {
        return {{std::string(PlatformUser::kRoles),
                 "Встроенного администратора нельзя лишить роли «Администратор информационной "
                 "базы»"}};
    }
    return {};
}

std::vector<kernel::ValidationError>
PlatformServerModule::afterSave(const storage::AfterSave& event) const {
    const kernel::Record& record = event.record;
    if (record.descriptor().name != PlatformUser::kRecordName) {
        return {};
    }
    const std::string login = record.get(PlatformUser::kLogin).value_or("");
    if (login.empty() || event.previous.get(PlatformUser::kLogin) == login) {
        return {};
    }
    const std::vector<kernel::Uuid> users =
        event.records.findByText(PlatformUser::kRecordName, PlatformUser::kLogin.name, login);
    if (std::any_of(users.begin(), users.end(),
                    [&record](const kernel::Uuid& user) { return user != record.id(); })) {
        return {{std::string(PlatformUser::kLogin.name), "Логин «" + login + "» уже занят"}};
    }
    return {};
}

} // namespace platform::server
