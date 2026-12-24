#include "Requests.hpp"

#include <platform/kernel/Version.hpp>
#include <platform/protocol/RecordCodec.hpp>
#include <platform/protocol/RecordMessages.hpp>
#include <platform/protocol/UuidBytes.hpp>

#include <chrono>
#include <optional>
#include <utility>

namespace platform::client {

namespace v1 = protocol::v1;

namespace {

constexpr std::size_t kDraftKeyBytes = 32;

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
    message.mutable_server_info_request();
    return message;
}

ServerInfo readServerInfo(const v1::Envelope& reply) {
    require(reply.has_server_info());
    return {reply.server_info().platform_version()};
}

void requireSameVersion(const ServerInfo& server) {
    const std::string version(kernel::version());
    if (server.platformVersion != version) {
        throw ServerError(protocol::ErrorCode::VersionMismatch,
                          "Версия клиента " + version + ", а сервера " + server.platformVersion +
                              ": нужен клиент той же версии");
    }
}

v1::Envelope handshakeRequest(const std::string& infobase, const kernel::Schema& schema) {
    v1::Envelope message;
    v1::Handshake& handshake = *message.mutable_handshake();
    handshake.set_protocol_version(protocol::kProtocolVersion);
    handshake.set_platform_version(std::string(kernel::version()));
    handshake.set_infobase(infobase);
    handshake.set_schema_fingerprint(protocol::schemaFingerprint(schema));
    return message;
}

kernel::Uuid readHandshakeAccepted(const v1::Envelope& reply) {
    require(reply.has_handshake_accepted());
    return readUuid(reply.handshake_accepted().opening());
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

v1::Envelope commitRequest(const kernel::Commit& commit) {
    v1::Envelope message;
    v1::Commit& request = *message.mutable_commit();
    request.set_id(protocol::uuidToBytes(commit.id));
    for (const kernel::ChangeSet& changes : commit.changes) {
        protocol::toMessage(changes, *request.add_changes());
    }
    return message;
}

std::vector<protocol::SavedRecord> readCommitted(const v1::Envelope& reply, std::size_t size) {
    if (reply.has_commit_rejected()) {
        throwRejected(reply.commit_rejected());
    }
    require(reply.has_committed() &&
            static_cast<std::size_t>(reply.committed().records_size()) == size);
    std::vector<protocol::SavedRecord> saved;
    saved.reserve(size);
    for (const v1::SavedRecord& record : reply.committed().records()) {
        protocol::SavedRecord item{record.version()};
        if (record.changed()) {
            const kernel::DateTime time(
                kernel::DateTime::TimePoint{std::chrono::microseconds{record.updated_at()}});
            item.stamp = kernel::SaveStamp{record.version(), readUuid(record.updated_by()), time};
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
    return message;
}

std::vector<protocol::Form> readOpenForms(const v1::Envelope& reply) {
    require(reply.has_open_forms());
    std::vector<protocol::Form> forms;
    for (const v1::Form& form : reply.open_forms().forms()) {
        forms.push_back(protocol::fromMessage(form));
    }
    return forms;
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
