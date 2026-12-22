#include "Login.hpp"

#include "Password.hpp"
#include <platform/kernel/PlatformModule.hpp>
#include <platform/storage/Accounts.hpp>

#include <utility>
#include <vector>

namespace platform::server {

LoginCandidate findLoginCandidate(ConnectionPool& pool, const std::string& login) {
    LoginCandidate candidate{std::nullopt, std::nullopt, "?" + login};
    if (login.empty()) {
        return candidate;
    }
    const ConnectionPool::Lease connection = pool.acquire();
    std::vector<storage::Account> accounts =
        storage::findAccounts(*connection->begin(), connection->dialect(), login);
    if (accounts.size() != 1) {
        return candidate;
    }
    storage::Account& account = accounts.front();
    // Попытки к одной учётной записи считаются вместе, как бы ни был набран логин.
    candidate.key = account.id.toString();
    if (account.deleted || account.id == kernel::kSystemUserId) {
        return candidate;
    }
    candidate.user = LoginUser{account.id, std::move(account.name)};
    candidate.passwordHash = std::move(account.passwordHash);
    return candidate;
}

std::optional<LoginUser> checkLogin(const LoginCandidate& candidate, const std::string& password) {
    const bool matches = verifyPassword(password, candidate.passwordHash);
    if (!matches || !candidate.user) {
        return std::nullopt;
    }
    return candidate.user;
}

} // namespace platform::server
