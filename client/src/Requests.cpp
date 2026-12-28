#include "Requests.hpp"

#include "OwnFiles.hpp"
#include <platform/kernel/Error.hpp>
#include <platform/kernel/Version.hpp>
#include <platform/passport/FileHash.hpp>
#include <platform/passport/ModuleLoader.hpp>
#include <platform/protocol/Protocol.hpp>
#include <platform/protocol/RecordMessages.hpp>
#include <platform/protocol/UuidBytes.hpp>

#include <algorithm>
#include <chrono>
#include <mutex>
#include <utility>

namespace platform::client {

namespace v1 = protocol::v1;

namespace {

constexpr std::size_t kDraftKeyBytes = 32;
// Сколько цифр хеша видно в версии поставки, как у сервера.
constexpr std::size_t kShownDigits = 8;

void require(bool expected) {
    if (!expected) {
        throw protocol::ProtocolError("Сервер прислал не то, что просили");
    }
}

kernel::Uuid readUuid(const std::string& bytes) {
    const std::optional<kernel::Uuid> id = protocol::uuidFromBytes(bytes);
    if (!id) {
        throw protocol::ProtocolError("Сервер прислал не то, что просили");
    }
    return *id;
}

[[noreturn]] void throwRejected(const v1::CommitRejected& rejected) {
    if (rejected.has_conflict()) {
        const v1::VersionConflict& conflict = rejected.conflict();
        throw CommitConflict(conflict.record(), readUuid(conflict.id()),
                             conflict.expected_version(), conflict.actual_version());
    }
    if (rejected.has_validation()) {
        const v1::ValidationFailure& validation = rejected.validation();
        std::vector<kernel::ValidationError> errors;
        for (const v1::FieldError& error : validation.errors()) {
            errors.push_back({error.path(), error.message()});
        }
        throw CommitInvalid(validation.record(), readUuid(validation.id()), std::move(errors));
    }
    throw protocol::ProtocolError("Сервер прислал не то, что просили");
}

} // namespace

void throwIfRefused(const v1::Envelope& reply) {
    if (reply.has_error()) {
        throw ServerError(static_cast<protocol::ErrorCode>(reply.error().code()),
                          reply.error().message());
    }
}

v1::Envelope serverInfoRequest() {
    v1::Envelope message;
    message.mutable_server_info_request()->set_target(PLATFORM_CLIENT_TARGET);
    return message;
}

ServerInfo readServerInfo(const v1::Envelope& reply) {
    require(reply.has_server_info());
    const v1::ServerInfo& message = reply.server_info();
    ServerInfo info{message.platform_version()};
    if (message.delivery_hash().empty()) {
        return info;
    }
    info.clientVersion = message.platform_version() + "-" +
                         passport::toHex(message.delivery_hash()).substr(0, kShownDigits);
    for (const v1::DeliveryFile& file : message.files()) {
        info.files.push_back({file.path(), file.size(), file.sha256()});
    }
    return info;
}

void requireSameVersion(const ServerInfo& server) {
    const std::string version(kernel::version());
    if (server.platformVersion != version) {
        throw ServerError(protocol::ErrorCode::VersionMismatch,
                          "Версия клиента " + version + ", а сервера " + server.platformVersion +
                              ": нужен клиент той же версии");
    }
    if (server.clientVersion.empty()) {
        return;
    }
    // Читать все свои файлы при каждом подключении незачем: у запущенной программы они те же.
    static std::mutex mutex;
    static std::string checked;
    const std::lock_guard lock(mutex);
    if (checked == server.clientVersion) {
        return;
    }
    if (const std::optional<std::string> file =
            differentFile(passport::programRoot(), server.files)) {
        throw ServerError(protocol::ErrorCode::VersionMismatch,
                          "Этот клиент не из поставки сервера: другой файл " + *file +
                              ". Нужен клиент " + server.clientVersion +
                              " из её каталога clients/" + PLATFORM_CLIENT_TARGET);
    }
    checked = server.clientVersion;
}

v1::Envelope filePartRequest(const DeliveryFile& file, std::uint64_t offset) {
    v1::Envelope message;
    v1::FilePartRequest& request = *message.mutable_file_part_request();
    request.set_sha256(file.sha256);
    request.set_offset(offset);
    return message;
}

std::string readFilePart(const v1::Envelope& reply) {
    require(reply.has_file_part());
    return reply.file_part().data();
}

v1::Envelope handshakeRequest(const std::string& infobase) {
    v1::Envelope message;
    v1::Handshake& handshake = *message.mutable_handshake();
    handshake.set_protocol_version(protocol::kProtocolVersion);
    handshake.set_platform_version(std::string(kernel::version()));
    handshake.set_infobase(infobase);
    return message;
}

OpenedInfobase readHandshakeAccepted(const v1::Envelope& reply, const SchemaOf& schemaOf) {
    require(reply.has_handshake_accepted());
    const v1::HandshakeAccepted& accepted = reply.handshake_accepted();
    const std::vector<std::string> modules(accepted.modules().begin(), accepted.modules().end());
    try {
        kernel::Schema schema = schemaOf(modules);
        std::string fingerprint = protocol::schemaFingerprint(schema);
        if (fingerprint == accepted.schema_fingerprint()) {
            return {readUuid(accepted.opening()), std::move(schema), std::move(fingerprint)};
        }
    } catch (const kernel::KernelError&) {
        // Модули клиента не подходят друг к другу: у базы их сборки другие.
    }
    std::string names;
    for (const std::string& module : modules) {
        names += (names.empty() ? "" : ", ") + module;
    }
    throw ServerError(protocol::ErrorCode::SchemaMismatch,
                      "Модули клиента не такие, как на сервере: нужен клиент из поставки этого "
                      "сервера. Модули базы: " +
                          names);
}

v1::Envelope authRequest(const std::string& login, const std::string& password) {
    v1::Envelope message;
    v1::Auth& auth = *message.mutable_auth();
    auth.set_login(login);
    auth.set_password(password);
    return message;
}

User readUser(const v1::Envelope& reply) {
    require(reply.has_auth_accepted());
    const v1::AuthAccepted& accepted = reply.auth_accepted();
    require(accepted.draft_key().size() == kDraftKeyBytes);
    return {readUuid(accepted.user_id()), accepted.user_name(), accepted.draft_key()};
}

v1::Envelope fetchRequest(const std::vector<protocol::FetchItem>& items) {
    v1::Envelope message;
    v1::Fetch& request = *message.mutable_fetch();
    for (const protocol::FetchItem& item : items) {
        v1::FetchItem& itemMessage = *request.add_items();
        itemMessage.set_record(item.record);
        itemMessage.set_id(protocol::uuidToBytes(item.id));
        itemMessage.set_known_version(item.knownVersion);
    }
    return message;
}

std::vector<protocol::FetchResult> readFetched(const v1::Envelope& reply,
                                               const std::vector<protocol::FetchItem>& items) {
    require(reply.has_fetched() &&
            static_cast<std::size_t>(reply.fetched().results_size()) == items.size());
    std::vector<protocol::FetchResult> results;
    results.reserve(items.size());
    for (std::size_t i = 0; i < items.size(); ++i) {
        const v1::FetchResult& result = reply.fetched().results(static_cast<int>(i));
        switch (result.result_case()) {
        case v1::FetchResult::kUpToDate:
            results.push_back({protocol::FetchStatus::UpToDate});
            break;
        case v1::FetchResult::kMissing:
            results.push_back({protocol::FetchStatus::Missing});
            break;
        case v1::FetchResult::kSnapshot: {
            kernel::RecordSnapshot snapshot = protocol::fromMessage(result.snapshot());
            if (snapshot.record != items[i].record || snapshot.id != items[i].id) {
                throw protocol::ProtocolError("Сервер прислал не ту запись");
            }
            results.push_back({protocol::FetchStatus::Changed, std::move(snapshot)});
            break;
        }
        case v1::FetchResult::RESULT_NOT_SET:
            require(false);
            break;
        }
    }
    return results;
}

v1::Envelope commitRequest(const kernel::Commit& commit,
                           const std::vector<kernel::Uuid>& postponed) {
    v1::Envelope message;
    v1::Commit& request = *message.mutable_commit();
    request.set_id(protocol::uuidToBytes(commit.id));
    for (const kernel::ChangeSet& changes : commit.changes) {
        protocol::toMessage(changes, *request.add_changes());
    }
    for (const kernel::Uuid& id : postponed) {
        request.add_postponed(protocol::uuidToBytes(id));
    }
    return message;
}

std::vector<protocol::SavedRecord> readCommitted(const v1::Envelope& reply,
                                                 const kernel::Commit& commit) {
    if (reply.has_commit_rejected()) {
        throwRejected(reply.commit_rejected());
    }
    require(reply.has_committed() &&
            static_cast<std::size_t>(reply.committed().records_size()) == commit.changes.size());
    std::vector<protocol::SavedRecord> saved;
    saved.reserve(commit.changes.size());
    for (const v1::SavedRecord& record : reply.committed().records()) {
        protocol::SavedRecord item{record.version()};
        if (record.changed()) {
            const kernel::DateTime time(
                kernel::DateTime::TimePoint{std::chrono::microseconds{record.updated_at()}});
            item.stamp = kernel::SaveStamp{record.version(), readUuid(record.updated_by()), time};
        }
        if (record.has_snapshot()) {
            item.snapshot = protocol::fromMessage(record.snapshot());
            const kernel::ChangeSet& sent = commit.changes[saved.size()];
            if (item.snapshot->record != sent.record || item.snapshot->id != sent.id) {
                throw protocol::ProtocolError("Сервер прислал не ту запись");
            }
        }
        saved.push_back(std::move(item));
    }
    return saved;
}

v1::Envelope subscribeRequest(const std::vector<std::string>& records) {
    v1::Envelope message;
    // И пустой список - Subscribe: им отписываются.
    v1::Subscribe& request = *message.mutable_subscribe();
    for (const std::string& record : records) {
        request.add_records(record);
    }
    return message;
}

void readSubscribed(const v1::Envelope& reply) {
    require(reply.has_subscribed());
}

v1::Envelope changeFormsRequest(const protocol::FormChanges& changes) {
    v1::Envelope message;
    // И без изменений - ChangeForms: так запрашивают список.
    v1::ChangeForms& request = *message.mutable_change_forms();
    for (const protocol::Form& form : changes.closed) {
        protocol::toMessage(form, *request.add_closed());
    }
    for (const protocol::Form& form : changes.opened) {
        protocol::toMessage(form, *request.add_opened());
    }
    for (const kernel::Uuid& id : changes.dropped) {
        request.add_dropped(protocol::uuidToBytes(id));
    }
    return message;
}

protocol::WorkspaceState readWorkspace(const v1::Envelope& reply) {
    require(reply.has_open_forms());
    protocol::WorkspaceState state;
    for (const v1::Form& form : reply.open_forms().forms()) {
        state.forms.push_back(protocol::fromMessage(form));
    }
    for (const v1::Postponed& item : reply.open_forms().postponed()) {
        state.postponed.push_back(protocol::fromMessage(item));
    }
    return state;
}

v1::Envelope postponeRequest(const kernel::Uuid& id, const protocol::Draft& draft,
                             const std::optional<kernel::Uuid>& replaces) {
    v1::Envelope message;
    v1::Postpone& request = *message.mutable_postpone();
    request.set_id(protocol::uuidToBytes(id));
    protocol::toMessage(draft, *request.mutable_draft());
    if (replaces) {
        request.set_replaces(protocol::uuidToBytes(*replaces));
    }
    return message;
}

protocol::PostponeResult readPostponeResult(const v1::Envelope& reply) {
    const v1::PostponeResult& result = reply.postpone_result();
    require(result.has_accepted() || result.has_existing());
    return {result.has_accepted(),
            protocol::fromMessage(result.has_accepted() ? result.accepted() : result.existing())};
}

v1::Envelope fetchPostponedRequest(const kernel::Uuid& id) {
    v1::Envelope message;
    message.mutable_fetch_postponed()->set_id(protocol::uuidToBytes(id));
    return message;
}

std::optional<protocol::Draft> readPostponedDraft(const v1::Envelope& reply) {
    require(reply.has_postponed_draft());
    if (!reply.postponed_draft().has_draft()) {
        return std::nullopt;
    }
    return protocol::fromMessage(reply.postponed_draft().draft());
}

v1::Envelope listRequest(const kernel::ListQuery& query) {
    v1::Envelope message;
    protocol::toMessage(query, *message.mutable_list());
    return message;
}

kernel::ListPage readListed(const v1::Envelope& reply, std::size_t fields, std::size_t limit) {
    require(reply.has_listed());
    kernel::ListPage page = protocol::fromMessage(reply.listed());
    require(page.rows.size() <= limit);
    for (const kernel::ListRow& row : page.rows) {
        require(row.cells.size() == fields);
    }
    return page;
}

v1::Envelope fetchCatalogRequest() {
    v1::Envelope message;
    message.mutable_fetch_catalog();
    return message;
}

protocol::Catalog readCatalog(const v1::Envelope& reply) {
    require(reply.has_catalog());
    const v1::Catalog& catalog = reply.catalog();
    return {catalog.all(), {catalog.records().begin(), catalog.records().end()}};
}

v1::Envelope presentationsRequest(const std::vector<protocol::RecordRef>& records) {
    v1::Envelope message;
    v1::FetchPresentations& request = *message.mutable_fetch_presentations();
    for (const protocol::RecordRef& item : records) {
        v1::RecordRef& ref = *request.add_records();
        ref.set_record(item.record);
        ref.set_id(protocol::uuidToBytes(item.id));
    }
    return message;
}

std::vector<kernel::Value> readPresentations(const v1::Envelope& reply, std::size_t count) {
    require(reply.has_presentations());
    std::vector<kernel::Value> presentations = protocol::fromMessage(reply.presentations());
    require(presentations.size() == count);
    return presentations;
}

v1::Envelope historyRequest(const protocol::HistoryQuery& query) {
    v1::Envelope message;
    v1::FetchHistory& request = *message.mutable_fetch_history();
    request.set_record(query.record);
    request.set_id(protocol::uuidToBytes(query.id));
    request.set_before(query.before);
    // Слишком большое число сервер отвергнет, а не примет за другое.
    request.set_limit(static_cast<std::uint32_t>(
        std::min<std::size_t>(query.limit, protocol::kMaxHistoryItems + 1)));
    return message;
}

protocol::History readHistory(const v1::Envelope& reply) {
    require(reply.has_history());
    protocol::History history{.more = reply.history().more()};
    for (const v1::HistoryItem& item : reply.history().items()) {
        history.items.push_back(protocol::fromMessage(item));
    }
    // Следующую часть просят от последней версии этой.
    require(!history.more || !history.items.empty());
    return history;
}

v1::Envelope versionRequest(const std::string& record, const kernel::Uuid& id,
                            std::int64_t version) {
    v1::Envelope message;
    v1::FetchVersion& request = *message.mutable_fetch_version();
    request.set_record(record);
    request.set_id(protocol::uuidToBytes(id));
    request.set_version(version);
    return message;
}

std::optional<kernel::RecordSnapshot>
readRecordVersion(const v1::Envelope& reply, const std::string& record, const kernel::Uuid& id) {
    require(reply.has_record_version());
    if (!reply.record_version().has_snapshot()) {
        return std::nullopt;
    }
    kernel::RecordSnapshot snapshot = protocol::fromMessage(reply.record_version().snapshot());
    if (snapshot.record != record || snapshot.id != id) {
        throw protocol::ProtocolError("Сервер прислал не ту запись");
    }
    return snapshot;
}

v1::Envelope pingRequest() {
    v1::Envelope message;
    message.mutable_ping();
    return message;
}

void readPong(const v1::Envelope& reply) {
    require(reply.has_pong());
}

std::vector<protocol::ChangedRecord> readNotify(const v1::Notify& notify) {
    std::vector<protocol::ChangedRecord> changes;
    for (const v1::ChangedRecord& record : notify.records()) {
        changes.push_back({record.record(), readUuid(record.id()), record.version()});
    }
    return changes;
}

} // namespace platform::client
