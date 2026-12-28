#include "Session.hpp"

#include "CommitChanges.hpp"
#include "Fetch.hpp"
#include "History.hpp"
#include "List.hpp"
#include "Notifications.hpp"
#include "OpenForms.hpp"
#include "Postponed.hpp"
#include "Replies.hpp"
#include "RunOnWorkers.hpp"
#include <platform/kernel/Error.hpp>
#include <platform/kernel/Version.hpp>
#include <platform/protocol/Protocol.hpp>
#include <platform/protocol/UuidBytes.hpp>
#include <platform/storage/RecordStorage.hpp>
#include <platform/storage/StorageError.hpp>

#include <boost/asio/co_spawn.hpp>
#include <boost/asio/detached.hpp>
#include <boost/asio/redirect_error.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/system/error_code.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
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

// Столько байт файла уходит одним ответом. Больше - и на медленной связи часть не успеет за
// timeouts.filePart.
constexpr std::size_t kFilePartBytes = 256 * 1024;

// nullopt - файл не прочитан. Пусто - offset не меньше размера.
std::optional<std::string> readPart(const std::filesystem::path& path, std::uint64_t offset) {
    std::error_code error;
    const std::uintmax_t size = std::filesystem::file_size(path, error);
    std::ifstream file(path, std::ios::binary);
    if (error || !file) {
        return std::nullopt;
    }
    if (offset >= size) {
        return std::string();
    }
    std::string part(std::min<std::uintmax_t>(kFilePartBytes, size - offset), '\0');
    file.seekg(static_cast<std::streamoff>(offset));
    if (!file.read(part.data(), static_cast<std::streamsize>(part.size()))) {
        return std::nullopt;
    }
    return part;
}

} // namespace

Session::Session(asio::ip::tcp::socket socket, asio::ssl::context& tls, SessionContext& server)
    : server_(server), channel_(std::move(socket), tls), delay_(channel_.stream().get_executor()),
      greetingDeadline_(std::chrono::steady_clock::now() + server.timeouts.handshake),
      written_(channel_.stream().get_executor(), std::chrono::steady_clock::time_point::max()) {}

void Session::stop() noexcept {
    closeAfterReply();
    delay_.cancel();
}

void Session::closeIfLost() noexcept {
    if (lost()) {
        closeAfterReply();
    }
}

void Session::closeAfterReply() noexcept {
    if (!busy_) {
        channel_.close();
    } else if (reply_ != nullptr) {
        // Ответ уже пишется под сроком бездействия, а это слишком долго.
        channel_.expiresAfter(server_.timeouts.reply);
    }
}

bool Session::ending() const noexcept {
    return server_.stopping || lost();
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
    std::exception_ptr failure;
    try {
        co_await serve();
    } catch (...) {
        failure = std::current_exception();
    }
    // Писатель работает с этим объектом: закрыть канал и дождаться его.
    closing_ = true;
    changes_.clear();
    workspaceChanged_ = false;
    channel_.close();
    while (writing_) {
        co_await waitForWriter();
    }
    if (failure) {
        std::rethrow_exception(failure);
    }
}

asio::awaitable<void> Session::serve() {
    while (!ending()) {
        const std::size_t limit = user_ ? protocol::kMaxMessageBytes : protocol::kMaxGreetingBytes;
        const v1::Envelope request = co_await channel_.read(limit);
        busy_ = true;
        // Пока сервер думает или ждёт задержки входа, срок не идёт.
        channel_.cancelDeadline();
        const v1::Envelope reply = co_await answer(request);
        // После входа срок идёт от сообщения клиента, уведомления его не продлевают. Ответ тоже
        // пишется под ним: перед ним может застрять уведомление. До входа задержка могла выйти за
        // greetingDeadline_, а отказ всё равно нужно отправить.
        const bool filePart = reply.has_file_part();
        if (ending()) {
            channel_.expiresAfter(server_.timeouts.reply);
        } else if (user_) {
            channel_.expiresAfter(server_.timeouts.idle);
        } else {
            channel_.expiresAfter(filePart ? server_.timeouts.filePart : server_.timeouts.reply);
        }
        co_await send(reply);
        busy_ = false;
        if (!user_) {
            if (filePart) {
                greetingDeadline_ = std::chrono::steady_clock::now() + server_.timeouts.handshake;
            }
            channel_.expiresAt(greetingDeadline_);
        }
    }
}

asio::awaitable<void> Session::send(const v1::Envelope& reply) {
    reply_ = &reply;
    startWriter();
    while (reply_ != nullptr && !writeFailure_) {
        co_await waitForWriter();
    }
    if (writeFailure_) {
        std::rethrow_exception(writeFailure_);
    }
}

void Session::startWriter() {
    if (writing_ || writeFailure_) {
        return;
    }
    writing_ = true;
    asio::co_spawn(channel_.stream().get_executor(), writeQueued(), asio::detached);
}

asio::awaitable<void> Session::writeQueued() {
    try {
        // При остановке сервера неотправленные уведомления отбрасываются.
        while (reply_ != nullptr ||
               (!server_.stopping && (workspaceChanged_ || !changes_.empty()))) {
            if (reply_ != nullptr) {
                co_await channel_.write(*reply_);
                reply_ = nullptr;
                written_.cancel();
            } else {
                v1::Envelope message;
                if (std::exchange(workspaceChanged_, false)) {
                    message.mutable_workspace_changed();
                } else {
                    message = takeNotify(changes_);
                }
                co_await channel_.write(message);
            }
        }
    } catch (const std::exception&) {
        writeFailure_ = std::current_exception();
        reply_ = nullptr;
        // Начатое чтение тоже закончится.
        channel_.close();
    }
    writing_ = false;
    written_.cancel();
}

asio::awaitable<void> Session::waitForWriter() {
    error_code cancelled;
    co_await written_.async_wait(asio::redirect_error(asio::use_awaitable, cancelled));
}

bool Session::awaits(const ServedInfobase& infobase,
                     const std::vector<protocol::ChangedRecord>& changes) const noexcept {
    return !closing_ && user_ && infobase_.get() == &infobase &&
           std::any_of(changes.begin(), changes.end(),
                       [this](const protocol::ChangedRecord& change) {
                           return subscriptions_.contains(change.record);
                       });
}

bool Session::belongsTo(const ServedInfobase& infobase, const kernel::Uuid& user) const noexcept {
    return !closing_ && user_ && infobase_.get() == &infobase && user_->id == user;
}

void Session::notifyWorkspaceChanged() {
    workspaceChanged_ = true;
    startWriter();
}

void Session::notify(const std::vector<protocol::ChangedRecord>& changes,
                     const storage::AccessRights& rights) {
    for (const protocol::ChangedRecord& change : changes) {
        if (closing_ || !subscriptions_.contains(change.record) || !rights.canRead(change.record)) {
            continue;
        }
        const auto [slot, added] = changes_.try_emplace({change.record, change.id}, change.version);
        if (!added) {
            slot->second = std::max(slot->second, change.version);
        } else if (changes_.size() > protocol::kMaxQueuedChanges) {
            // Клиент не успевает читать.
            closing_ = true;
            changes_.clear();
            channel_.close();
        }
    }
    if (!changes_.empty()) {
        startWriter();
    }
}

asio::awaitable<v1::Envelope> Session::answer(const v1::Envelope& request) {
    v1::Envelope reply;
    reply.set_request(request.request());
    switch (request.body_case()) {
    case v1::Envelope::kServerInfoRequest:
        setServerInfo(reply, request.server_info_request().target(), server_.delivery.get());
        break;
    case v1::Envelope::kFilePartRequest:
        co_await readFilePart(request.file_part_request(), reply);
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
    case v1::Envelope::kSubscribe:
        subscribe(request.subscribe(), reply);
        break;
    case v1::Envelope::kChangeForms:
        co_await changeForms(request.change_forms(), reply);
        break;
    case v1::Envelope::kPostpone:
        co_await postpone(request.postpone(), reply);
        break;
    case v1::Envelope::kFetchPostponed:
        co_await fetchPostponed(request.fetch_postponed(), reply);
        break;
    case v1::Envelope::kList:
        co_await list(request.list(), reply);
        break;
    case v1::Envelope::kFetchCatalog:
        co_await fetchCatalog(reply);
        break;
    case v1::Envelope::kFetchPresentations:
        co_await fetchPresentations(request.fetch_presentations(), reply);
        break;
    case v1::Envelope::kFetchHistory:
        co_await fetchHistory(request.fetch_history(), reply);
        break;
    case v1::Envelope::kFetchVersion:
        co_await fetchVersion(request.fetch_version(), reply);
        break;
    default:
        setError(reply, ErrorCode::BadRequest, "Сервер не знает такого запроса");
        break;
    }
    co_return reply;
}

// Файл ищется по хешу, а не по пути: получить можно только то, что сервер раздаёт.
asio::awaitable<void> Session::readFilePart(const v1::FilePartRequest& request,
                                            v1::Envelope& reply) {
    std::filesystem::path file;
    if (server_.delivery) {
        if (const auto found = server_.delivery->files.find(request.sha256());
            found != server_.delivery->files.end()) {
            file = found->second;
        }
    }
    if (file.empty()) {
        setError(reply, ErrorCode::BadRequest, "Такого файла в поставке сервера нет");
        co_return;
    }
    std::optional<std::string> part;
    auto job = [file, offset = request.offset()] { return readPart(file, offset); };
    part = co_await runOnWorkers(*server_.workers, std::move(job));
    if (!part) {
        server_.log("Не прочитан файл поставки " + file.string());
        setError(reply, ErrorCode::Internal, "Ошибка сервера, обратитесь к администратору");
        co_return;
    }
    reply.mutable_file_part()->set_data(*part);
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
        setHandshakeAccepted(reply, *infobase_->opened());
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
    std::string key;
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
        if (user) {
            auto keyJob = [&registry = server_.registry, opened = infobase_->opened(),
                           id = user->id] {
                return onInfobase(registry, opened, [&] { return draftKey(opened->pool(), id); });
            };
            key = co_await runOnWorkers(infobase_->workers(), std::move(keyJob));
        }
    } catch (const InfobaseLost&) {
        replyLost(reply);
        co_return;
    } catch (const std::exception& error) {
        failure = error.what();
    }
    if (!failure.empty()) {
        server_.log("Не удалось выполнить вход: " + failure);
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
    accepted.set_draft_key(key);
    user_ = std::move(user);
}

asio::awaitable<void> Session::fetch(const v1::Fetch& request, v1::Envelope& reply) {
    if (!user_) {
        setError(reply, ErrorCode::BadRequest, "Сначала войдите");
        co_return;
    }
    std::vector<protocol::FetchItem> items;
    try {
        items = readFetch(request, infobase_->opened()->schema());
    } catch (const InvalidRequest& invalid) {
        setError(reply, ErrorCode::BadRequest, invalid.what());
        co_return;
    }

    std::vector<protocol::FetchResult> results;
    std::string failure;
    try {
        auto job = [&registry = server_.registry, opened = infobase_->opened(),
                    &schema = infobase_->opened()->schema(), user = user_->id,
                    items = std::move(items)] {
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
    std::vector<kernel::Uuid> postponed;
    try {
        changes = readCommit(request, infobase_->opened()->schema());
        postponed = readPostponedOf(request);
    } catch (const InvalidRequest& invalid) {
        setError(reply, ErrorCode::BadRequest, invalid.what());
        co_return;
    }

    const bool finishesPostponed = !postponed.empty();
    // Для уведомлений: сам пакет уходит в задание.
    std::vector<protocol::ChangedRecord> written = recordsOf(changes);
    std::vector<protocol::SavedRecord> saved;
    std::string failure;
    bool refused = false;
    try {
        auto job = [&registry = server_.registry, opened = infobase_->opened(), user = user_->id,
                    changes = std::move(changes), postponed = std::move(postponed)] {
            return onInfobase(registry, opened, [&] {
                const auto save = [&] {
                    return commitChanges(opened->pool(), opened->configuration(), user, changes,
                                         postponed);
                };
                try {
                    return save();
                } catch (const CommitUnknown&) {
                    // Без блокировки базы писать в неё нельзя (D-082).
                    if (!registry.check(opened)) {
                        throw;
                    }
                }
                return save();
            });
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
    } catch (const kernel::ModuleError& error) {
        refused = true;
        server_.log(std::string("Не удалось сохранить пакет. ") + error.what());
        setError(reply, ErrorCode::Internal,
                 "Ошибка в модуле " + error.module() + ", обратитесь к администратору");
    } catch (const InfobaseLost&) {
        refused = true;
        replyLost(reply);
    } catch (const std::exception& error) {
        failure = error.what();
    }
    // После любого исхода: ошибка на COMMIT может скрыть, что пакет всё же сохранён.
    forgetChangedRights(*infobase_, written);
    if (refused) {
        co_return;
    }
    if (!failure.empty()) {
        server_.log("Не удалось сохранить пакет: " + failure);
        setError(reply, ErrorCode::Internal, "Ошибка сервера, обратитесь к администратору");
        co_return;
    }
    // До ответа автору и не дожидаясь его: рассылка будет, даже если автор уже отключился.
    publishChanges(server_, channel_.stream().get_executor(), infobase_, shared_from_this(),
                   std::move(written), saved);
    if (finishesPostponed) {
        publishWorkspaceChange(server_, *infobase_, *this);
    }
    setCommitted(reply, saved);
}

void Session::subscribe(const v1::Subscribe& request, v1::Envelope& reply) {
    if (!user_) {
        setError(reply, ErrorCode::BadRequest, "Сначала войдите");
        return;
    }
    std::set<std::string> records;
    try {
        records = readSubscribe(request, infobase_->opened()->schema());
    } catch (const InvalidRequest& invalid) {
        setError(reply, ErrorCode::BadRequest, invalid.what());
        return;
    }
    subscriptions_ = std::move(records);
    std::erase_if(changes_,
                  [this](const auto& item) { return !subscriptions_.contains(item.first.first); });
    reply.mutable_subscribed();
}

asio::awaitable<void> Session::changeForms(const v1::ChangeForms& request, v1::Envelope& reply) {
    if (!user_) {
        setError(reply, ErrorCode::BadRequest, "Сначала войдите");
        co_return;
    }
    protocol::FormChanges changes;
    try {
        changes = readChangeForms(request, infobase_->opened()->schema());
    } catch (const InvalidRequest& invalid) {
        setError(reply, ErrorCode::BadRequest, invalid.what());
        co_return;
    }

    auto action = [&schema = infobase_->opened()->schema(), user = user_->id,
                   changes = std::move(changes)](ConnectionPool& pool) {
        return changeOpenForms(pool, schema, user, changes);
    };
    const auto result =
        co_await perform(std::move(action), "Не удалось обновить список открытых форм: ", reply);
    if (!result) {
        co_return;
    }
    if (result->changed) {
        publishWorkspaceChange(server_, *infobase_, *this);
    }
    setWorkspace(reply, result->state);
}

asio::awaitable<void> Session::postpone(const v1::Postpone& request, v1::Envelope& reply) {
    if (!user_) {
        setError(reply, ErrorCode::BadRequest, "Сначала войдите");
        co_return;
    }
    PostponeRequest asked;
    try {
        asked = readPostpone(request, infobase_->opened()->schema());
    } catch (const InvalidRequest& invalid) {
        setError(reply, ErrorCode::BadRequest, invalid.what());
        co_return;
    }
    auto action = [&schema = infobase_->opened()->schema(), user = user_->id,
                   asked = std::move(asked)](ConnectionPool& pool) {
        return server::postpone(pool, schema, user, asked.id, asked.draft, asked.replaces);
    };
    const auto result = co_await perform(std::move(action), "Не удалось отложить запись: ", reply);
    if (!result) {
        co_return;
    }
    if (result->accepted) {
        publishWorkspaceChange(server_, *infobase_, *this);
    }
    setPostponeResult(reply, *result);
}

asio::awaitable<void> Session::fetchPostponed(const v1::FetchPostponed& request,
                                              v1::Envelope& reply) {
    if (!user_) {
        setError(reply, ErrorCode::BadRequest, "Сначала войдите");
        co_return;
    }
    kernel::Uuid id;
    try {
        id = readFetchPostponed(request);
    } catch (const InvalidRequest& invalid) {
        setError(reply, ErrorCode::BadRequest, invalid.what());
        co_return;
    }
    auto action = [&schema = infobase_->opened()->schema(), user = user_->id,
                   id](ConnectionPool& pool) { return readPostponed(pool, schema, user, id); };
    const auto found =
        co_await perform(std::move(action), "Не удалось прочитать отложенную запись: ", reply);
    if (found) {
        setPostponedDraft(reply, *found);
    }
}

asio::awaitable<void> Session::list(const v1::List& request, v1::Envelope& reply) {
    if (!user_) {
        setError(reply, ErrorCode::BadRequest, "Сначала войдите");
        co_return;
    }
    kernel::ListQuery query;
    try {
        query = readListQuery(request, infobase_->opened()->schema());
    } catch (const InvalidRequest& invalid) {
        setError(reply, ErrorCode::BadRequest, invalid.what());
        co_return;
    }
    auto action = [&schema = infobase_->opened()->schema(), user = user_->id,
                   query = std::move(query)](ConnectionPool& pool) {
        try {
            return listRecords(pool, schema, user, query);
        } catch (const kernel::KernelError& error) {
            // Запрос не подходит к описанию Record: текст платформы, не СУБД.
            throw InvalidRequest(error.what());
        }
    };
    const auto page = co_await perform(std::move(action), "Не удалось прочитать список: ", reply);
    if (page) {
        setListed(reply, *page);
    }
}

asio::awaitable<void> Session::fetchCatalog(v1::Envelope& reply) {
    if (!user_) {
        setError(reply, ErrorCode::BadRequest, "Сначала войдите");
        co_return;
    }
    auto action = [&schema = infobase_->opened()->schema(), user = user_->id](
                      ConnectionPool& pool) { return readableRecords(pool, schema, user); };
    const auto catalog =
        co_await perform(std::move(action), "Не удалось прочитать каталог картотек: ", reply);
    if (catalog) {
        setCatalog(reply, *catalog);
    }
}

asio::awaitable<void> Session::fetchPresentations(const v1::FetchPresentations& request,
                                                  v1::Envelope& reply) {
    if (!user_) {
        setError(reply, ErrorCode::BadRequest, "Сначала войдите");
        co_return;
    }
    std::vector<protocol::RecordRef> asked;
    try {
        asked = readRecordRefs(request, infobase_->opened()->schema());
    } catch (const InvalidRequest& invalid) {
        setError(reply, ErrorCode::BadRequest, invalid.what());
        co_return;
    }
    auto action = [&schema = infobase_->opened()->schema(), asked = std::move(asked)](
                      ConnectionPool& pool) { return readPresentations(pool, schema, asked); };
    const auto found =
        co_await perform(std::move(action), "Не удалось прочитать представления записей: ", reply);
    if (found) {
        setPresentations(reply, *found);
    }
}

asio::awaitable<void> Session::fetchHistory(const v1::FetchHistory& request, v1::Envelope& reply) {
    if (!user_) {
        setError(reply, ErrorCode::BadRequest, "Сначала войдите");
        co_return;
    }
    protocol::HistoryQuery asked;
    try {
        asked = readHistoryQuery(request, infobase_->opened()->schema());
    } catch (const InvalidRequest& invalid) {
        setError(reply, ErrorCode::BadRequest, invalid.what());
        co_return;
    }
    auto action = [&schema = infobase_->opened()->schema(), user = user_->id,
                   asked = std::move(asked)](ConnectionPool& pool) {
        return readHistory(pool, schema, user, asked);
    };
    const auto found =
        co_await perform(std::move(action), "Не удалось прочитать историю записи: ", reply);
    if (found) {
        setHistory(reply, *found);
    }
}

asio::awaitable<void> Session::fetchVersion(const v1::FetchVersion& request, v1::Envelope& reply) {
    if (!user_) {
        setError(reply, ErrorCode::BadRequest, "Сначала войдите");
        co_return;
    }
    VersionRequest asked;
    try {
        asked = readVersionRequest(request, infobase_->opened()->schema());
    } catch (const InvalidRequest& invalid) {
        setError(reply, ErrorCode::BadRequest, invalid.what());
        co_return;
    }
    auto action = [&schema = infobase_->opened()->schema(), user = user_->id,
                   asked = std::move(asked)](ConnectionPool& pool) {
        return readVersion(pool, schema, user, asked.record, asked.id, asked.version);
    };
    const auto found =
        co_await perform(std::move(action), "Не удалось прочитать прежнюю версию записи: ", reply);
    if (found) {
        setRecordVersion(reply, *found);
    }
}

template <typename Action>
asio::awaitable<std::optional<std::invoke_result_t<const Action&, ConnectionPool&>>>
Session::perform(Action action, const char* failed, v1::Envelope& reply) {
    std::optional<std::invoke_result_t<const Action&, ConnectionPool&>> result;
    std::string failure;
    try {
        auto job = [&registry = server_.registry, opened = infobase_->opened(),
                    action = std::move(action)] {
            return onInfobase(registry, opened, [&] { return action(opened->pool()); });
        };
        result.emplace(co_await runOnWorkers(infobase_->workers(), std::move(job)));
        co_return result;
    } catch (const PostponeRefused& refused) {
        setError(reply, refused.code(), refused.what());
        co_return std::nullopt;
    } catch (const InvalidRequest& invalid) {
        setError(reply, ErrorCode::BadRequest, invalid.what());
        co_return std::nullopt;
    } catch (const InfobaseLost&) {
        replyLost(reply);
        co_return std::nullopt;
    } catch (const std::exception& error) {
        failure = error.what();
    }
    server_.log(failed + failure);
    setError(reply, ErrorCode::Internal, "Ошибка сервера, обратитесь к администратору");
    co_return std::nullopt;
}

} // namespace platform::server
