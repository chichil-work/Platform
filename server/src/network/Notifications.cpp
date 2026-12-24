#include "Notifications.hpp"

#include "ConnectionPool.hpp"
#include "RunOnWorkers.hpp"
#include "ServedInfobase.hpp"
#include "Session.hpp"
#include <platform/kernel/PlatformRole.hpp>
#include <platform/kernel/PlatformUser.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/storage/AccessRights.hpp>

#include <boost/asio/awaitable.hpp>
#include <boost/asio/co_spawn.hpp>
#include <boost/asio/detached.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <string>
#include <utility>

namespace platform::server {

namespace asio = boost::asio;

namespace {

using LoadedRights = std::vector<std::pair<kernel::Uuid, storage::AccessRights>>;

// Права пользователей из одной транзакции. Только чтение: транзакция откатывается.
LoadedRights loadRights(ConnectionPool& pool, const std::vector<kernel::Uuid>& users) {
    const ConnectionPool::Lease connection = pool.acquire();
    const std::unique_ptr<storage::Transaction> transaction = connection->begin();
    LoadedRights loaded;
    loaded.reserve(users.size());
    for (const kernel::Uuid& user : users) {
        loaded.emplace_back(user,
                            storage::loadAccessRights(*transaction, connection->dialect(), user));
    }
    return loaded;
}

// server живёт дольше потока сети, остальное сопрограмма держит сама.
asio::awaitable<void> deliver(SessionContext& server, std::shared_ptr<ServedInfobase> infobase,
                              std::shared_ptr<Session> author,
                              std::vector<protocol::ChangedRecord> changes) {
    try {
        while (!server.stopping) {
            // Заново после каждого чтения прав: сессии могли закрыться или сменить подписки.
            std::vector<std::shared_ptr<Session>> recipients;
            std::vector<kernel::Uuid> missing;
            for (const std::shared_ptr<Session>& session : server.sessions) {
                if (session == author || !session->awaits(*infobase, changes)) {
                    continue;
                }
                recipients.push_back(session);
                if (!infobase->rights().contains(session->userId())) {
                    missing.push_back(session->userId());
                }
            }
            if (missing.empty()) {
                for (const std::shared_ptr<Session>& session : recipients) {
                    session->notify(changes, infobase->rights().at(session->userId()));
                }
                co_return;
            }
            std::sort(missing.begin(), missing.end());
            missing.erase(std::unique(missing.begin(), missing.end()), missing.end());

            const std::uint64_t generation = infobase->rightsGeneration();
            // Задание держит OpenInfobase: ServedInfobase ждёт эти потоки в деструкторе.
            auto job = [opened = infobase->opened(), users = std::move(missing)] {
                return loadRights(opened->pool(), users);
            };
            LoadedRights loaded = co_await runOnWorkers(infobase->workers(), std::move(job));
            // Пока читали, могли сохранить роль или пользователя: тогда прочитать заново.
            if (generation == infobase->rightsGeneration()) {
                for (auto& [user, rights] : loaded) {
                    infobase->rights().insert_or_assign(user, std::move(rights));
                }
            }
        }
    } catch (const std::exception& error) {
        server.log(std::string("Не удалось разослать уведомления: ") + error.what());
    }
}

} // namespace

std::vector<protocol::ChangedRecord> recordsOf(const kernel::Commit& commit) {
    std::vector<protocol::ChangedRecord> records;
    records.reserve(commit.changes.size());
    for (const kernel::ChangeSet& changes : commit.changes) {
        records.push_back({changes.record, changes.id});
    }
    return records;
}

void forgetChangedRights(ServedInfobase& infobase,
                         const std::vector<protocol::ChangedRecord>& written) {
    const bool accounts =
        std::any_of(written.begin(), written.end(), [](const protocol::ChangedRecord& item) {
            return item.record == kernel::PlatformUser::kRecordName ||
                   item.record == kernel::PlatformRole::kRecordName;
        });
    if (accounts) {
        infobase.forgetRights();
    }
}

void publishChanges(SessionContext& server, const asio::any_io_executor& network,
                    std::shared_ptr<ServedInfobase> infobase, std::shared_ptr<Session> author,
                    std::vector<protocol::ChangedRecord> written,
                    const std::vector<protocol::SavedRecord>& saved) {
    std::vector<protocol::ChangedRecord> changes;
    for (std::size_t i = 0; i < written.size(); ++i) {
        // Без отметки сохранения запись не изменилась.
        if (saved.at(i).stamp) {
            written[i].version = saved[i].version;
            changes.push_back(std::move(written[i]));
        }
    }
    if (changes.empty()) {
        return;
    }
    asio::co_spawn(network,
                   deliver(server, std::move(infobase), std::move(author), std::move(changes)),
                   asio::detached);
}

void publishWorkspaceChange(const SessionContext& server, const ServedInfobase& infobase,
                            const Session& author) {
    for (const std::shared_ptr<Session>& session : server.sessions) {
        if (session.get() != &author && session->belongsTo(infobase, author.userId())) {
            session->notifyWorkspaceChanged();
        }
    }
}

} // namespace platform::server
