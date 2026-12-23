#include "Session.hpp"

#include "CommitChanges.hpp"
#include "Fetch.hpp"
#include "Replies.hpp"
#include "RunOnWorkers.hpp"
#include <platform/kernel/Error.hpp>
#include <platform/kernel/Version.hpp>
#include <platform/protocol/Protocol.hpp>
#include <platform/protocol/RecordCodec.hpp>
#include <platform/protocol/UuidBytes.hpp>
#include <platform/storage/RecordStorage.hpp>
#include <platform/storage/StorageError.hpp>

#include <boost/asio/redirect_error.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/system/error_code.hpp>

#include <cstddef>
#include <exception>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

namespace platform::server {

namespace asio = boost::asio;
namespace v1 = protocol::v1;

using boost::system::error_code;
using protocol::ErrorCode;

namespace {

// Пока выполнялся запрос к базе, выяснилось, что она потеряна.
class InfobaseLost : public std::runtime_error {
public:
    InfobaseLost() : std::runtime_error("связь с информационной базой потеряна") {}
};

// Выполняет запрос к базе в рабочем потоке. Ошибка СУБД - повод сразу проверить блокировку
// (D-082): если она потеряна, вместо ошибки бросается InfobaseLost.
template <typename Action>
auto onInfobase(InfobaseRegistry& registry, const std::shared_ptr<OpenInfobase>& infobase,
                Action action) {
    try {
        return action();
    } catch (const storage::ValidationFailed&) {
        // Это отказы в сохранении, а не обрыв связи.
        throw;
    } catch (const storage::MissingReference&) {
        throw;
    } catch (const storage::StorageError&) {
        if (registry.check(infobase)) {
            throw;
        }
        throw InfobaseLost();
    }
}

} // namespace

Session::Session(asio::ip::tcp::socket socket, asio::ssl::context& tls, SessionContext& server)
    : server_(server), channel_(std::move(socket), tls), delay_(channel_.stream().get_executor()),
      greetingDeadline_(std::chrono::steady_clock::now() + server.timeouts.handshake) {}

void Session::stop() noexcept {
    if (!busy_) {
        channel_.close();
    }
    delay_.cancel();
}

void Session::closeIfLost() noexcept {
    if (!busy_ && lost()) {
        channel_.close();
    }
}

bool Session::lost() const noexcept {
    return infobase_ && infobase_->opened()->isLost();
}

void Session::replyLost(v1::Envelope& reply) {
    setError(reply, ErrorCode::InfobaseUnavailable,
             "Связь с информационной базой потеряна, подключитесь ещё раз");
    server_.closeLost();
}

asio::awaitable<void> Session::run() {
    channel_.expiresAt(greetingDeadline_);
    co_await channel_.stream().async_handshake(asio::ssl::stream_base::server, asio::use_awaitable);
    while (!server_.stopping && !lost()) {
        const std::size_t limit = user_ ? protocol::kMaxMessageBytes : protocol::kMaxGreetingBytes;
        const v1::Envelope request = co_await channel_.read(limit);
        busy_ = true;
        // Пока сервер думает или ждёт задержки входа, срок не идёт.
        channel_.cancelDeadline();
        const v1::Envelope reply = co_await answer(request);
        co_await channel_.write(reply);
        busy_ = false;
        if (user_) {
            channel_.expiresAfter(server_.timeouts.idle);
        } else {
            channel_.expiresAt(greetingDeadline_);
        }
    }
}

asio::awaitable<v1::Envelope> Session::answer(const v1::Envelope& request) {
    v1::Envelope reply;
    reply.set_request(request.request());
    switch (request.body_case()) {
    case v1::Envelope::kServerInfoRequest:
        // Файлы клиента сервер начнёт раздавать на этапе 5 (D-071).
        reply.mutable_server_info()->set_platform_version(std::string(kernel::version()));
        break;
    case v1::Envelope::kPing:
        reply.mutable_pong();
        break;
    case v1::Envelope::kHandshake:
        co_await handshake(request.handshake(), reply);
        break;
    case v1::Envelope::kAuth:
        co_await login(request.auth(), reply);
        break;
    case v1::Envelope::kFetch:
        co_await fetch(request.fetch(), reply);
        break;
    case v1::Envelope::kCommit:
        co_await commit(request.commit(), reply);
        break;
    default:
        setError(reply, ErrorCode::BadRequest, "Сервер не знает такого запроса");
        break;
    }
    co_return reply;
}

asio::awaitable<void> Session::handshake(const v1::Handshake& request, v1::Envelope& reply) {
    if (infobase_) {
        setError(reply, ErrorCode::BadRequest, "Информационная база уже выбрана");
        co_return;
    }
    if (request.protocol_version() != protocol::kProtocolVersion ||
        request.platform_version() != kernel::version()) {
        setError(reply, ErrorCode::VersionMismatch,
                 "Клиент другой версии. Версия сервера: " + std::string(kernel::version()));
        co_return;
    }
    if (request.schema_fingerprint() != server_.fingerprint) {
        setError(reply, ErrorCode::SchemaMismatch,
                 "Модули клиента не такие, как на сервере. Модули сервера: " + server_.modules);
        co_return;
    }

    InfobaseRegistry::Attempt attempt;
    std::string failure;
    try {
        auto job = [&registry = server_.registry, name = request.infobase()] {
            return registry.open(name);
        };
        attempt = co_await runOnWorkers(*server_.workers, std::move(job));
        if (attempt.refusal == InfobaseRegistry::Refusal::None) {
            infobase_ = server_.served.serve(std::move(attempt.infobase));
        }
    } catch (const std::exception& error) {
        failure = error.what();
    }
    if (!failure.empty()) {
        // Подробности - администратору, а не клиенту (D-067).
        server_.log("Не удалось открыть информационную базу: " + failure);
        setError(reply, ErrorCode::Internal, "Ошибка сервера, обратитесь к администратору");
        co_return;
    }
    switch (attempt.refusal) {
    case InfobaseRegistry::Refusal::None:
        reply.mutable_handshake_accepted();
        break;
    case InfobaseRegistry::Refusal::NotFound:
        setError(reply, ErrorCode::InfobaseNotFound, "Такой информационной базы на сервере нет");
        break;
    case InfobaseRegistry::Refusal::NotUpdated:
        setError(reply, ErrorCode::InfobaseNotUpdated,
                 "Информационная база не обновлена под версию сервера, обратитесь к "
                 "администратору");
        break;
    case InfobaseRegistry::Refusal::Unavailable:
        setError(reply, ErrorCode::InfobaseUnavailable,
                 "Информационная база сейчас недоступна, обратитесь к администратору");
        break;
    case InfobaseRegistry::Refusal::Checking:
        setError(reply, ErrorCode::InfobaseUnavailable,
                 "Сервер проверяет информационную базу, повторите через минуту");
        break;
    }
}

asio::awaitable<void> Session::login(const v1::Auth& request, v1::Envelope& reply) {
    if (!infobase_) {
        setError(reply, ErrorCode::BadRequest, "Сначала выберите информационную базу");
        co_return;
    }
    if (user_) {
        setError(reply, ErrorCode::BadRequest, "Вход уже выполнен");
        co_return;
    }
    std::optional<LoginUser> user;
    std::string failure;
    LoginAttempts& attempts = infobase_->opened()->loginAttempts();
    const std::chrono::milliseconds firstDelay = server_.timeouts.loginDelay;
    LoginCandidate candidate;
    try {
        auto findJob = [&registry = server_.registry, opened = infobase_->opened(),
                        name = request.login()] {
            return onInfobase(registry, opened,
                              [&] { return findLoginCandidate(opened->pool(), name); });
        };
        candidate = co_await runOnWorkers(infobase_->workers(), std::move(findJob));
        const auto now = LoginAttempts::Clock::now();
        const auto slot = attempts.reserve(candidate.key, firstDelay, now);
        if (slot > now) {
            delay_.expires_at(slot);
            error_code cancelled;
            co_await delay_.async_wait(asio::redirect_error(asio::use_awaitable, cancelled));
        }
        if (server_.stopping) {
            setError(reply, ErrorCode::InfobaseUnavailable, "Сервер останавливается");
            co_return;
        }
        // Базу могли потерять, пока шла задержка.
        if (lost()) {
            replyLost(reply);
            co_return;
        }
        // scrypt долгий и без базы: в общих потоках, не занимая потоки базы.
        auto checkJob = [candidate, password = request.password()] {
            return checkLogin(candidate, password);
        };
        user = co_await runOnWorkers(*server_.workers, std::move(checkJob));
    } catch (const InfobaseLost&) {
        replyLost(reply);
        co_return;
    } catch (const std::exception& error) {
        failure = error.what();
    }
    if (!failure.empty()) {
        server_.log("Не удалось проверить пароль: " + failure);
        setError(reply, ErrorCode::Internal, "Ошибка сервера, обратитесь к администратору");
        co_return;
    }
    if (!user) {
        attempts.failed(candidate.key, firstDelay, LoginAttempts::Clock::now());
        setError(reply, ErrorCode::AuthFailed, "Неверный логин или пароль");
        co_return;
    }
    attempts.succeeded(candidate.key);
    v1::AuthAccepted& accepted = *reply.mutable_auth_accepted();
    accepted.set_user_id(protocol::uuidToBytes(user->id));
    accepted.set_user_name(user->name);
    user_ = std::move(user);
}

asio::awaitable<void> Session::fetch(const v1::Fetch& request, v1::Envelope& reply) {
    if (!user_) {
        setError(reply, ErrorCode::BadRequest, "Сначала войдите");
        co_return;
    }
    std::vector<protocol::FetchItem> items;
    try {
        items = readFetch(request, server_.schema);
    } catch (const InvalidRequest& invalid) {
        setError(reply, ErrorCode::BadRequest, invalid.what());
        co_return;
    }

    std::vector<protocol::FetchResult> results;
    std::string failure;
    try {
        auto job = [&registry = server_.registry, opened = infobase_->opened(),
                    &schema = server_.schema, user = user_->id, items = std::move(items)] {
            return onInfobase(registry, opened,
                              [&] { return fetchRecords(opened->pool(), schema, user, items); });
        };
        results = co_await runOnWorkers(infobase_->workers(), std::move(job));
    } catch (const InfobaseLost&) {
        replyLost(reply);
        co_return;
    } catch (const std::exception& error) {
        failure = error.what();
    }
    if (!failure.empty()) {
        server_.log("Не удалось прочитать записи: " + failure);
        setError(reply, ErrorCode::Internal, "Ошибка сервера, обратитесь к администратору");
        co_return;
    }
    setFetched(reply, results);
}

asio::awaitable<void> Session::commit(const v1::Commit& request, v1::Envelope& reply) {
    if (!user_) {
        setError(reply, ErrorCode::BadRequest, "Сначала войдите");
        co_return;
    }
    kernel::Commit changes;
    try {
        changes = readCommit(request, server_.schema);
    } catch (const InvalidRequest& invalid) {
        setError(reply, ErrorCode::BadRequest, invalid.what());
        co_return;
    }

    std::vector<protocol::SavedRecord> saved;
    std::string failure;
    bool refused = false;
    try {
        auto job = [&registry = server_.registry, opened = infobase_->opened(),
                    &schema = server_.schema, user = user_->id, changes = std::move(changes)] {
            return onInfobase(registry, opened,
                              [&] { return commitChanges(opened->pool(), schema, user, changes); });
        };
        saved = co_await runOnWorkers(infobase_->workers(), std::move(job));
    } catch (const CommitForbidden& forbidden) {
        refused = true;
        setError(reply, ErrorCode::AccessDenied, forbidden.what());
    } catch (const storage::RecordConflict& conflict) {
        refused = true;
        setConflict(reply, conflict);
    } catch (const storage::ValidationFailed& validation) {
        refused = true;
        setValidationFailure(reply, validation);
    } catch (const storage::MissingReference&) {
        refused = true;
        setError(reply, ErrorCode::MissingReference,
                 "Запись пакета ссылается на запись, которой нет в базе");
    } catch (const CommitMismatch& mismatch) {
        refused = true;
        setError(reply, ErrorCode::BadRequest, mismatch.what());
    } catch (const kernel::KernelError& error) {
        // Изменения не подходят к описанию Record: текст платформы, не СУБД.
        refused = true;
        setError(reply, ErrorCode::BadRequest, error.what());
    } catch (const InfobaseLost&) {
        refused = true;
        replyLost(reply);
    } catch (const std::exception& error) {
        failure = error.what();
    }
    if (refused) {
        co_return;
    }
    if (!failure.empty()) {
        server_.log("Не удалось сохранить пакет: " + failure);
        setError(reply, ErrorCode::Internal, "Ошибка сервера, обратитесь к администратору");
        co_return;
    }
    setCommitted(reply, saved);
}

} // namespace platform::server
