#include "Login.hpp"

#include "Password.hpp"
#include <platform/kernel/PlatformModule.hpp>
#include <platform/storage/Accounts.hpp>

#include <openssl/crypto.h>
#include <openssl/rand.h>

#include <array>
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

namespace platform::server {

namespace {

constexpr std::size_t kDraftKeyBytes = 32;
using DraftKey = std::array<unsigned char, kDraftKeyBytes>;

DraftKey newDraftKey() {
    DraftKey key{};
    if (RAND_bytes(key.data(), static_cast<int>(key.size())) != 1) {
        throw std::runtime_error("OpenSSL не выдал случайные байты для ключа черновиков");
    }
    return key;
}

std::string toHex(const DraftKey& key) {
    // OpenSSL дописывает в конец нулевой байт.
    std::string text(2 * key.size() + 1, '\0');
    if (OPENSSL_buf2hexstr_ex(text.data(), text.size(), nullptr, key.data(), key.size(), '\0') !=
        1) {
        throw std::runtime_error("Не удалось записать ключ черновиков");
    }
    text.pop_back();
    return text;
}

DraftKey fromHex(const std::string& text) {
    DraftKey key{};
    std::size_t size = 0;
    if (OPENSSL_hexstr2buf_ex(key.data(), key.size(), &size, text.c_str(), '\0') != 1 ||
        size != key.size()) {
        throw std::runtime_error("Ключ черновиков в базе повреждён");
    }
    return key;
}

} // namespace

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

std::string draftKey(ConnectionPool& pool, const kernel::Uuid& user) {
    const ConnectionPool::Lease connection = pool.acquire();
    const std::unique_ptr<storage::Transaction> transaction = connection->begin();
    const storage::SqlDialect& dialect = connection->dialect();
    std::optional<std::string> text = storage::findDraftKey(*transaction, dialect, user);
    if (!text) {
        // Два первых входа сразу не должны получить разные ключи.
        transaction->lockKey("draft_key " + user.toString());
        text = storage::findDraftKey(*transaction, dialect, user);
    }
    if (!text) {
        text = toHex(newDraftKey());
        storage::addDraftKey(*transaction, dialect, user, *text);
        transaction->commit();
    }
    const DraftKey key = fromHex(*text);
    return {key.begin(), key.end()};
}

} // namespace platform::server
