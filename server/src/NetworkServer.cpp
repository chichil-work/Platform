#include "NetworkServer.hpp"

#include "CommitChanges.hpp"
#include "Fetch.hpp"
#include "Login.hpp"
#include <platform/kernel/Error.hpp>
#include <platform/kernel/Version.hpp>
#include <platform/protocol/MessageChannel.hpp>
#include <platform/protocol/Protocol.hpp>
#include <platform/protocol/RecordCodec.hpp>
#include <platform/protocol/RecordMessages.hpp>
#include <platform/storage/RecordStorage.hpp>
#include <platform/storage/StorageError.hpp>

#include <boost/asio/awaitable.hpp>
#include <boost/asio/co_spawn.hpp>
#include <boost/asio/detached.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/address.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/redirect_error.hpp>
#include <boost/asio/ssl/context.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/thread_pool.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/system/error_code.hpp>
#include <boost/system/system_error.hpp>
#include <pthread.h>

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <optional>
#include <set>
#include <sstream>
#include <thread>
#include <utility>
#include <vector>

namespace platform::server {

namespace asio = boost::asio;
namespace v1 = protocol::v1;

using boost::system::error_code;
using protocol::ErrorCode;
using tcp = asio::ip::tcp;

namespace {

constexpr std::size_t kWorkers = 4;

// Пока жив, новые потоки рождаются с заблокированными SIGINT и SIGTERM.
class StopSignalsBlock {
public:
    StopSignalsBlock() noexcept {
        sigset_t signals;
        sigemptyset(&signals);
        sigaddset(&signals, SIGINT);
        sigaddset(&signals, SIGTERM);
        pthread_sigmask(SIG_BLOCK, &signals, &previous_);
    }
    StopSignalsBlock(const StopSignalsBlock&) = delete;
    StopSignalsBlock& operator=(const StopSignalsBlock&) = delete;
    ~StopSignalsBlock() { pthread_sigmask(SIG_SETMASK, &previous_, nullptr); }

private:
    sigset_t previous_{};
};

std::string idBytes(const kernel::Uuid& id) {
    const kernel::Uuid::Bytes& bytes = id.bytes();
    return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

// nullopt, если не 16 байт.
std::optional<kernel::Uuid> readId(const std::string& bytes) {
    kernel::Uuid::Bytes id{};
    if (bytes.size() != id.size()) {
        return std::nullopt;
    }
    std::transform(bytes.begin(), bytes.end(), id.begin(),
                   [](char byte) { return static_cast<std::uint8_t>(byte); });
    return kernel::Uuid(id);
}

void setError(v1::Envelope& reply, ErrorCode code, const std::string& message) {
    v1::Error& error = *reply.mutable_error();
    error.set_code(static_cast<v1::ErrorCode>(code));
    error.set_message(message);
}

void loadCertificate(asio::ssl::context& tls, const NetworkSettings& settings) {
    // Иначе OpenSSL спросил бы пароль ключа в терминале.
    tls.set_password_callback(
        [](std::size_t, asio::ssl::context::password_purpose) { return std::string(); });
    error_code error;
    tls.use_certificate_chain_file(settings.certificate, error);
    if (error) {
        throw NetworkError("Не удалось прочитать сертификат " + settings.certificate + ": " +
                           error.message());
    }
    tls.use_private_key_file(settings.key, asio::ssl::context::pem, error);
    if (error) {
        throw NetworkError("Не удалось прочитать ключ " + settings.key +
                           " или он не от этого сертификата: " + error.message());
    }
}

// "platform 1, trade 2"
std::string moduleVersions(const Configuration& configuration) {
    std::string text;
    for (const kernel::ModuleDescriptor& descriptor : configuration.schema.modules()) {
        const auto updates = std::find_if(
            configuration.modules.begin(), configuration.modules.end(),
            [&](const storage::ModuleUpdates& item) { return item.module == descriptor.name; });
        const int version = updates == configuration.modules.end() ? 1 : updates->version;
        text += (text.empty() ? "" : ", ") + descriptor.name + " " + std::to_string(version);
    }
    return text;
}

} // namespace

struct NetworkServer::State {
    class Session;

    State(const NetworkSettings& settings, InfobaseRegistry& infobases,
          const Configuration& configuration, Log logLine, NetworkTimeouts limits);

    asio::awaitable<void> accept();
    asio::awaitable<InfobaseRegistry::Attempt> openInfobase(std::string name);
    asio::awaitable<LoginCandidate> findCandidate(std::shared_ptr<OpenInfobase> infobase,
                                                  std::string login);
    asio::awaitable<std::optional<LoginUser>> checkPassword(LoginCandidate candidate,
                                                            std::string password);
    asio::awaitable<std::vector<protocol::FetchResult>>
    fetch(std::shared_ptr<OpenInfobase> infobase, kernel::Uuid user,
          std::vector<protocol::FetchItem> items);
    asio::awaitable<std::vector<protocol::SavedRecord>>
    commit(std::shared_ptr<OpenInfobase> infobase, kernel::Uuid user, kernel::Commit changes);

    asio::io_context context{1};
    asio::ssl::context tls{asio::ssl::context::tls_server};
    tcp::acceptor acceptor{context};
    InfobaseRegistry& registry;
    Log log;
    NetworkTimeouts timeouts;
    // Своя копия: конфигурация, переданная в конструктор, может жить меньше сервера.
    kernel::Schema schema;
    std::string fingerprint;
    std::string modules;
    tcp::endpoint endpoint;

    // Всё ниже - только из потока соединений, кроме создания и ожидания в start и stop.
    std::set<std::shared_ptr<Session>> sessions;
    bool stopping = false;
    std::unique_ptr<asio::thread_pool> workers;
    std::thread thread;
};

// Одно соединение. Живёт, пока работает run.
class NetworkServer::State::Session {
public:
    Session(tcp::socket socket, State& server)
        : server_(server), channel_(std::move(socket), server.tls), delay_(server.context),
          greetingDeadline_(std::chrono::steady_clock::now() + server.timeouts.handshake) {}

    asio::awaitable<void> run();
    // Без начатого запроса соединение закрывается сразу, иначе - после ответа. Задержка входа
    // прерывается.
    void stop() noexcept {
        if (!busy_) {
            channel_.close();
        }
        delay_.cancel();
    }

private:
    asio::awaitable<v1::Envelope> answer(const v1::Envelope& request);
    asio::awaitable<void> handshake(const v1::Handshake& request, v1::Envelope& reply);
    asio::awaitable<void> login(const v1::Auth& request, v1::Envelope& reply);
    asio::awaitable<void> fetch(const v1::Fetch& request, v1::Envelope& reply);
    asio::awaitable<void> commit(const v1::Commit& request, v1::Envelope& reply);

    State& server_;
    protocol::MessageChannel channel_;
    asio::steady_timer delay_;
    // До входа срок общий на всё: отказы и Ping его не продлевают.
    std::chrono::steady_clock::time_point greetingDeadline_;
    // Выбирается в Handshake.
    std::shared_ptr<OpenInfobase> infobase_;
    // После входа.
    std::optional<LoginUser> user_;
    // Запрос принят, ответ ещё не отправлен.
    bool busy_ = false;
};

asio::awaitable<void> NetworkServer::State::Session::run() {
    channel_.expiresAt(greetingDeadline_);
    co_await channel_.stream().async_handshake(asio::ssl::stream_base::server, asio::use_awaitable);
    while (!server_.stopping) {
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

asio::awaitable<v1::Envelope> NetworkServer::State::Session::answer(const v1::Envelope& request) {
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

asio::awaitable<void> NetworkServer::State::Session::handshake(const v1::Handshake& request,
                                                               v1::Envelope& reply) {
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
        asio::awaitable<InfobaseRegistry::Attempt> work = server_.openInfobase(request.infobase());
        attempt = co_await asio::co_spawn(*server_.workers, std::move(work), asio::use_awaitable);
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
        infobase_ = std::move(attempt.infobase);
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

asio::awaitable<void> NetworkServer::State::Session::login(const v1::Auth& request,
                                                           v1::Envelope& reply) {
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
    LoginAttempts& attempts = infobase_->loginAttempts();
    const std::chrono::milliseconds firstDelay = server_.timeouts.loginDelay;
    LoginCandidate candidate;
    try {
        candidate = co_await asio::co_spawn(*server_.workers,
                                            server_.findCandidate(infobase_, request.login()),
                                            asio::use_awaitable);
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
        user = co_await asio::co_spawn(*server_.workers,
                                       server_.checkPassword(candidate, request.password()),
                                       asio::use_awaitable);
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
    accepted.set_user_id(idBytes(user->id));
    accepted.set_user_name(user->name);
    user_ = std::move(user);
}

asio::awaitable<void> NetworkServer::State::Session::fetch(const v1::Fetch& request,
                                                           v1::Envelope& reply) {
    if (!user_) {
        setError(reply, ErrorCode::BadRequest, "Сначала войдите");
        co_return;
    }
    if (static_cast<std::size_t>(request.items_size()) > protocol::kMaxFetchItems) {
        setError(reply, ErrorCode::BadRequest,
                 "В одном запросе не больше " + std::to_string(protocol::kMaxFetchItems) +
                     " записей");
        co_return;
    }
    std::vector<protocol::FetchItem> items;
    items.reserve(static_cast<std::size_t>(request.items_size()));
    for (const v1::FetchItem& item : request.items()) {
        const std::optional<kernel::Uuid> id = readId(item.id());
        if (!id || !server_.schema.find(item.record())) {
            setError(reply, ErrorCode::BadRequest,
                     "Неверный id или Record «" + item.record() + "»");
            co_return;
        }
        items.push_back({item.record(), *id, item.known_version()});
    }

    std::vector<protocol::FetchResult> results;
    std::string failure;
    try {
        results = co_await asio::co_spawn(*server_.workers,
                                          server_.fetch(infobase_, user_->id, std::move(items)),
                                          asio::use_awaitable);
    } catch (const std::exception& error) {
        failure = error.what();
    }
    if (!failure.empty()) {
        server_.log("Не удалось прочитать записи: " + failure);
        setError(reply, ErrorCode::Internal, "Ошибка сервера, обратитесь к администратору");
        co_return;
    }
    v1::Fetched& fetched = *reply.mutable_fetched();
    for (const protocol::FetchResult& result : results) {
        v1::FetchResult& message = *fetched.add_results();
        switch (result.status) {
        case protocol::FetchStatus::UpToDate:
            message.mutable_up_to_date();
            break;
        case protocol::FetchStatus::Changed:
            protocol::toMessage(*result.snapshot, *message.mutable_snapshot());
            break;
        case protocol::FetchStatus::Missing:
            message.mutable_missing();
            break;
        }
    }
    if (reply.ByteSizeLong() > protocol::kMaxMessageBytes) {
        reply.clear_fetched();
        setError(reply, ErrorCode::ResponseTooLarge,
                 "Записи не помещаются в один ответ, запросите их по частям");
    }
}

asio::awaitable<void> NetworkServer::State::Session::commit(const v1::Commit& request,
                                                            v1::Envelope& reply) {
    if (!user_) {
        setError(reply, ErrorCode::BadRequest, "Сначала войдите");
        co_return;
    }
    if (static_cast<std::size_t>(request.changes_size()) > protocol::kMaxCommitChanges) {
        setError(reply, ErrorCode::BadRequest,
                 "В одном пакете не больше " + std::to_string(protocol::kMaxCommitChanges) +
                     " записей");
        co_return;
    }
    const std::optional<kernel::Uuid> id = readId(request.id());
    if (!id || id->isNil()) {
        setError(reply, ErrorCode::BadRequest, "У пакета нет id");
        co_return;
    }
    kernel::Commit changes{*id};
    std::set<std::pair<std::string, kernel::Uuid>> seen;
    std::string invalid;
    try {
        for (const v1::ChangeSet& message : request.changes()) {
            kernel::ChangeSet change = protocol::fromMessage(message);
            if (!server_.schema.find(change.record)) {
                invalid = "Неизвестный Record «" + change.record + "»";
                break;
            }
            if (!seen.emplace(change.record, change.id).second) {
                invalid = "Запись " + change.record + " " + change.id.toString() +
                          " встречается в пакете дважды";
                break;
            }
            changes.changes.push_back(std::move(change));
        }
    } catch (const protocol::ProtocolError& error) {
        invalid = error.what();
    }
    if (!invalid.empty()) {
        setError(reply, ErrorCode::BadRequest, invalid);
        co_return;
    }

    std::vector<protocol::SavedRecord> saved;
    std::string failure;
    bool refused = false;
    try {
        saved = co_await asio::co_spawn(*server_.workers,
                                        server_.commit(infobase_, user_->id, std::move(changes)),
                                        asio::use_awaitable);
    } catch (const CommitForbidden& forbidden) {
        refused = true;
        setError(reply, ErrorCode::AccessDenied, forbidden.what());
    } catch (const storage::RecordConflict& conflict) {
        refused = true;
        v1::VersionConflict& message = *reply.mutable_commit_rejected()->mutable_conflict();
        message.set_record(conflict.record());
        message.set_id(idBytes(conflict.id()));
        message.set_expected_version(conflict.expected());
        message.set_actual_version(conflict.actual());
    } catch (const storage::ValidationFailed& validation) {
        refused = true;
        v1::ValidationFailure& message = *reply.mutable_commit_rejected()->mutable_validation();
        message.set_record(validation.record());
        message.set_id(idBytes(validation.id()));
        for (const kernel::ValidationError& error : validation.errors()) {
            v1::FieldError& field = *message.add_errors();
            field.set_path(error.path);
            field.set_message(error.message);
        }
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
    v1::Committed& committed = *reply.mutable_committed();
    for (const protocol::SavedRecord& record : saved) {
        v1::SavedRecord& message = *committed.add_records();
        message.set_version(record.version);
        if (record.stamp) {
            message.set_changed(true);
            message.set_updated_by(idBytes(record.stamp->user));
            message.set_updated_at(record.stamp->time.timePoint().time_since_epoch().count());
        }
    }
}

asio::awaitable<LoginCandidate>
NetworkServer::State::findCandidate(std::shared_ptr<OpenInfobase> infobase, std::string login) {
    co_return findLoginCandidate(infobase->pool(), login);
}

asio::awaitable<std::optional<LoginUser>>
NetworkServer::State::checkPassword(LoginCandidate candidate, std::string password) {
    co_return checkLogin(candidate, password);
}

asio::awaitable<std::vector<protocol::FetchResult>>
NetworkServer::State::fetch(std::shared_ptr<OpenInfobase> infobase, kernel::Uuid user,
                            std::vector<protocol::FetchItem> items) {
    co_return fetchRecords(infobase->pool(), schema, user, items);
}

asio::awaitable<std::vector<protocol::SavedRecord>>
NetworkServer::State::commit(std::shared_ptr<OpenInfobase> infobase, kernel::Uuid user,
                             kernel::Commit changes) {
    co_return commitChanges(infobase->pool(), schema, user, changes);
}

NetworkServer::State::State(const NetworkSettings& settings, InfobaseRegistry& infobases,
                            const Configuration& configuration, Log logLine, NetworkTimeouts limits)
    : registry(infobases), log(std::move(logLine)), timeouts(limits), schema(configuration.schema),
      fingerprint(protocol::schemaFingerprint(configuration.schema)),
      modules(moduleVersions(configuration)) {
    protocol::requireModernTls(tls);
    loadCertificate(tls, settings);

    error_code error;
    const asio::ip::address address = asio::ip::make_address(settings.address, error);
    if (error) {
        throw NetworkError("Неверный адрес сервера \"" + settings.address + "\": нужен IP-адрес");
    }
    try {
        const tcp::endpoint requested(address, settings.port);
        acceptor.open(requested.protocol());
        acceptor.set_option(tcp::acceptor::reuse_address(true));
        acceptor.bind(requested);
        acceptor.listen();
        endpoint = acceptor.local_endpoint();
    } catch (const boost::system::system_error& failure) {
        throw NetworkError("Не удалось занять адрес " + settings.address + ":" +
                           std::to_string(settings.port) + ": " + failure.code().message());
    }
}

asio::awaitable<InfobaseRegistry::Attempt> NetworkServer::State::openInfobase(std::string name) {
    co_return registry.open(name);
}

asio::awaitable<void> NetworkServer::State::accept() {
    asio::steady_timer pause(context);
    while (!stopping) {
        error_code error;
        tcp::socket socket =
            co_await acceptor.async_accept(asio::redirect_error(asio::use_awaitable, error));
        if (stopping) {
            co_return;
        }
        if (error) {
            // Например, кончились дескрипторы: подождать, а не крутиться вхолостую.
            pause.expires_after(std::chrono::milliseconds(100));
            co_await pause.async_wait(asio::redirect_error(asio::use_awaitable, error));
            continue;
        }
        const auto session = std::make_shared<Session>(std::move(socket), *this);
        sessions.insert(session);
        // Ошибка соединения - обычное дело: клиент ушёл, прислал не то или вышел срок.
        asio::co_spawn(context, session->run(),
                       [this, session](std::exception_ptr) { sessions.erase(session); });
    }
}

NetworkServer::NetworkServer(const NetworkSettings& settings, InfobaseRegistry& registry,
                             const Configuration& configuration, Log log, NetworkTimeouts timeouts)
    : state_(std::make_unique<State>(settings, registry, configuration, std::move(log), timeouts)) {
}

NetworkServer::~NetworkServer() {
    stop();
}

std::string NetworkServer::address() const {
    std::ostringstream text;
    text << state_->endpoint;
    return text.str();
}

std::uint16_t NetworkServer::port() const {
    return state_->endpoint.port();
}

void NetworkServer::start() {
    const StopSignalsBlock block;
    State& state = *state_;
    state.workers = std::make_unique<asio::thread_pool>(kWorkers);
    asio::co_spawn(state.context, state.accept(), asio::detached);
    state.thread = std::thread([&state] { state.context.run(); });
}

void NetworkServer::stop() {
    State& state = *state_;
    if (!state.thread.joinable()) {
        return;
    }
    asio::post(state.context, [&state] {
        state.stopping = true;
        error_code ignored;
        state.acceptor.close(ignored);
        for (const auto& session : state.sessions) {
            session->stop();
        }
    });
    // Поток завершится, когда закончится последнее соединение.
    state.thread.join();
    state.workers->join();
}

} // namespace platform::server
