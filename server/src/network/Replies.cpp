#include "Replies.hpp"

#include <platform/kernel/Version.hpp>
#include <platform/passport/FileHash.hpp>
#include <platform/protocol/Protocol.hpp>
#include <platform/protocol/RecordMessages.hpp>
#include <platform/protocol/UuidBytes.hpp>

#include <cstddef>
#include <optional>
#include <set>
#include <utility>

namespace platform::server {

namespace v1 = protocol::v1;

using protocol::ErrorCode;

namespace {

kernel::Uuid readId(const std::string& bytes) {
    const std::optional<kernel::Uuid> id = protocol::uuidFromBytes(bytes);
    if (!id || id->isNil()) {
        throw InvalidRequest("Неверный id");
    }
    return *id;
}

// Record из schema.
const std::string& readRecord(const std::string& record, const kernel::Schema& schema) {
    if (!schema.find(record)) {
        throw InvalidRequest("Неизвестный Record «" + record + "»");
    }
    return record;
}

template <typename Ids>
std::vector<kernel::Uuid> readPostponedIds(const Ids& ids, std::size_t limit) {
    if (static_cast<std::size_t>(ids.size()) > limit) {
        throw InvalidRequest("В одном запросе не больше " + std::to_string(limit) +
                             " отложенных записей");
    }
    std::vector<kernel::Uuid> read;
    for (const std::string& id : ids) {
        read.push_back(readId(id));
    }
    return read;
}

} // namespace

void setServerInfo(v1::Envelope& reply, const std::string& target, const Delivery* delivery) {
    v1::ServerInfo& info = *reply.mutable_server_info();
    info.set_platform_version(std::string(kernel::version()));
    const DeliveredClient* const client = delivery == nullptr ? nullptr : delivery->find(target);
    if (client == nullptr) {
        return;
    }
    info.set_delivery_hash(passport::fromHex(client->hash));
    for (const DeliveredFile& file : client->files) {
        v1::DeliveryFile& added = *info.add_files();
        added.set_path(file.path);
        added.set_size(file.size);
        added.set_sha256(passport::fromHex(file.sha256));
    }
}

void setHandshakeAccepted(v1::Envelope& reply, const OpenInfobase& infobase) {
    v1::HandshakeAccepted& accepted = *reply.mutable_handshake_accepted();
    accepted.set_opening(protocol::uuidToBytes(infobase.opening()));
    for (const kernel::ModuleDescriptor& module : infobase.schema().modules()) {
        accepted.add_modules(module.name);
    }
    accepted.set_schema_fingerprint(infobase.fingerprint());
}

void setError(v1::Envelope& reply, ErrorCode code, const std::string& message) {
    v1::Error& error = *reply.mutable_error();
    error.set_code(static_cast<v1::ErrorCode>(code));
    error.set_message(message);
}

std::vector<protocol::FetchItem> readFetch(const v1::Fetch& request, const kernel::Schema& schema) {
    if (static_cast<std::size_t>(request.items_size()) > protocol::kMaxFetchItems) {
        throw InvalidRequest("В одном запросе не больше " +
                             std::to_string(protocol::kMaxFetchItems) + " записей");
    }
    std::vector<protocol::FetchItem> items;
    items.reserve(static_cast<std::size_t>(request.items_size()));
    for (const v1::FetchItem& item : request.items()) {
        const std::optional<kernel::Uuid> id = protocol::uuidFromBytes(item.id());
        if (!id || !schema.find(item.record())) {
            throw InvalidRequest("Неверный id или Record «" + item.record() + "»");
        }
        items.push_back({item.record(), *id, item.known_version()});
    }
    return items;
}

kernel::Commit readCommit(const v1::Commit& request, const kernel::Schema& schema) {
    if (static_cast<std::size_t>(request.changes_size()) > protocol::kMaxCommitChanges) {
        throw InvalidRequest("В одном пакете не больше " +
                             std::to_string(protocol::kMaxCommitChanges) + " записей");
    }
    const std::optional<kernel::Uuid> id = protocol::uuidFromBytes(request.id());
    if (!id || id->isNil()) {
        throw InvalidRequest("У пакета нет id");
    }
    kernel::Commit commit{*id};
    std::set<std::pair<std::string, kernel::Uuid>> seen;
    try {
        for (const v1::ChangeSet& message : request.changes()) {
            kernel::ChangeSet change = protocol::fromMessage(message);
            if (!schema.find(change.record)) {
                throw InvalidRequest("Неизвестный Record «" + change.record + "»");
            }
            if (!seen.emplace(change.record, change.id).second) {
                throw InvalidRequest("Запись " + change.record + " " + change.id.toString() +
                                     " встречается в пакете дважды");
            }
            commit.changes.push_back(std::move(change));
        }
    } catch (const protocol::ProtocolError& error) {
        throw InvalidRequest(error.what());
    }
    return commit;
}

std::vector<kernel::Uuid> readPostponedOf(const v1::Commit& request) {
    return readPostponedIds(request.postponed(), protocol::kMaxCommitChanges);
}

std::set<std::string> readSubscribe(const v1::Subscribe& request, const kernel::Schema& schema) {
    std::set<std::string> records;
    for (const std::string& record : request.records()) {
        if (!schema.find(record)) {
            throw InvalidRequest("Неизвестный Record «" + record + "»");
        }
        records.insert(record);
    }
    return records;
}

protocol::FormChanges readChangeForms(const v1::ChangeForms& request,
                                      const kernel::Schema& schema) {
    const auto read = [&schema](const auto& messages) {
        if (static_cast<std::size_t>(messages.size()) > protocol::kMaxFormChanges) {
            throw InvalidRequest("В одном запросе не больше " +
                                 std::to_string(protocol::kMaxFormChanges) + " форм");
        }
        std::vector<protocol::Form> forms;
        for (const v1::Form& message : messages) {
            forms.push_back(protocol::fromMessage(message));
            if (!schema.find(forms.back().record)) {
                throw InvalidRequest("Неизвестный Record «" + forms.back().record + "»");
            }
        }
        return forms;
    };
    try {
        return {read(request.closed()), read(request.opened()),
                readPostponedIds(request.dropped(), protocol::kMaxFormChanges)};
    } catch (const protocol::ProtocolError& error) {
        throw InvalidRequest(error.what());
    }
}

PostponeRequest readPostpone(const v1::Postpone& request, const kernel::Schema& schema) {
    PostponeRequest read{readId(request.id())};
    if (!request.replaces().empty()) {
        read.replaces = readId(request.replaces());
    }
    try {
        read.draft = protocol::fromMessage(request.draft());
    } catch (const protocol::ProtocolError& error) {
        throw InvalidRequest(error.what());
    }
    const kernel::ChangeSet& changes = read.draft.changes;
    if (!schema.find(changes.record)) {
        throw InvalidRequest("Неизвестный Record «" + changes.record + "»");
    }
    const std::optional<kernel::RecordSnapshot>& base = read.draft.base;
    const bool matches = base ? base->record == changes.record && base->id == changes.id &&
                                    base->version == changes.baseVersion
                              : changes.baseVersion == 0;
    if (!matches) {
        throw InvalidRequest("Правки сделаны не от этого снимка записи");
    }
    // Это дело клиента, на сервере им нечего делать.
    read.draft.commit.reset();
    read.draft.postponed.reset();
    return read;
}

kernel::Uuid readFetchPostponed(const v1::FetchPostponed& request) {
    return readId(request.id());
}

kernel::ListQuery readListQuery(const v1::List& request, const kernel::Schema& schema) {
    readRecord(request.record(), schema);
    try {
        return protocol::fromMessage(request);
    } catch (const protocol::ProtocolError& error) {
        throw InvalidRequest(error.what());
    }
}

std::vector<protocol::RecordRef> readRecordRefs(const v1::FetchPresentations& request,
                                                const kernel::Schema& schema) {
    if (static_cast<std::size_t>(request.records_size()) > protocol::kMaxPresentations) {
        throw InvalidRequest("В одном запросе не больше " +
                             std::to_string(protocol::kMaxPresentations) + " записей");
    }
    std::vector<protocol::RecordRef> records;
    for (const v1::RecordRef& item : request.records()) {
        records.push_back({readRecord(item.record(), schema), readId(item.id())});
    }
    return records;
}

protocol::HistoryQuery readHistoryQuery(const v1::FetchHistory& request,
                                        const kernel::Schema& schema) {
    if (request.limit() < 1 || request.limit() > protocol::kMaxHistoryItems ||
        request.before() < 0) {
        throw InvalidRequest("В одном запросе от 1 до " +
                             std::to_string(protocol::kMaxHistoryItems) + " сохранений");
    }
    return {readRecord(request.record(), schema), readId(request.id()), request.before(),
            request.limit()};
}

VersionRequest readVersionRequest(const v1::FetchVersion& request, const kernel::Schema& schema) {
    return {readRecord(request.record(), schema), readId(request.id()), request.version()};
}

v1::Envelope takeNotify(ChangeQueue& queue) {
    v1::Envelope message;
    v1::Notify& notify = *message.mutable_notify();
    auto item = queue.begin();
    while (item != queue.end() &&
           static_cast<std::size_t>(notify.records_size()) < protocol::kMaxNotifyRecords) {
        v1::ChangedRecord& record = *notify.add_records();
        record.set_record(item->first.first);
        record.set_id(protocol::uuidToBytes(item->first.second));
        record.set_version(item->second);
        item = queue.erase(item);
    }
    return message;
}

void setFetched(v1::Envelope& reply, const std::vector<protocol::FetchResult>& results) {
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

void setCommitted(v1::Envelope& reply, const std::vector<protocol::SavedRecord>& saved) {
    v1::Committed& committed = *reply.mutable_committed();
    for (const protocol::SavedRecord& record : saved) {
        v1::SavedRecord& message = *committed.add_records();
        message.set_version(record.version);
        if (record.stamp) {
            message.set_changed(true);
            message.set_updated_by(protocol::uuidToBytes(record.stamp->user));
            message.set_updated_at(record.stamp->time.timePoint().time_since_epoch().count());
        }
        if (record.snapshot) {
            protocol::toMessage(*record.snapshot, *message.mutable_snapshot());
        }
    }
    if (reply.ByteSizeLong() > protocol::kMaxMessageBytes) {
        reply.clear_committed();
        setError(
            reply, ErrorCode::ResponseTooLarge,
            "Записи сохранены, но не помещаются в один ответ. Сохраняйте их меньшими пакетами");
    }
}

void setWorkspace(v1::Envelope& reply, const protocol::WorkspaceState& state) {
    v1::OpenForms& message = *reply.mutable_open_forms();
    for (const protocol::Form& form : state.forms) {
        protocol::toMessage(form, *message.add_forms());
    }
    for (const protocol::Postponed& item : state.postponed) {
        protocol::toMessage(item, *message.add_postponed());
    }
}

void setPostponeResult(v1::Envelope& reply, const protocol::PostponeResult& result) {
    v1::PostponeResult& message = *reply.mutable_postpone_result();
    protocol::toMessage(result.postponed, result.accepted ? *message.mutable_accepted()
                                                          : *message.mutable_existing());
}

void setPostponedDraft(v1::Envelope& reply, const std::optional<protocol::Draft>& draft) {
    v1::PostponedDraft& message = *reply.mutable_postponed_draft();
    if (draft) {
        protocol::toMessage(*draft, *message.mutable_draft());
    }
}

void setListed(v1::Envelope& reply, const kernel::ListPage& page) {
    protocol::toMessage(page, *reply.mutable_listed());
    if (reply.ByteSizeLong() > protocol::kMaxMessageBytes) {
        reply.clear_listed();
        setError(reply, ErrorCode::ResponseTooLarge,
                 "Строки списка не помещаются в один ответ, запросите меньше строк");
    }
}

void setCatalog(v1::Envelope& reply, const protocol::Catalog& catalog) {
    v1::Catalog& message = *reply.mutable_catalog();
    message.set_all(catalog.all);
    for (const protocol::CatalogRecord& item : catalog.records) {
        v1::CatalogRecord& record = *message.add_records();
        record.set_record(item.record);
        record.set_change(item.change);
        record.set_mark_deleted(item.markDeleted);
    }
    if (reply.ByteSizeLong() > protocol::kMaxMessageBytes) {
        reply.clear_catalog();
        setError(reply, ErrorCode::ResponseTooLarge,
                 "Перечень картотек не помещается в один ответ");
    }
}

void setPresentations(v1::Envelope& reply, const std::vector<kernel::Value>& presentations) {
    protocol::toMessage(presentations, *reply.mutable_presentations());
    if (reply.ByteSizeLong() > protocol::kMaxMessageBytes) {
        reply.clear_presentations();
        setError(reply, ErrorCode::ResponseTooLarge,
                 "Представления записей не помещаются в один ответ");
    }
}

void setHistory(v1::Envelope& reply, const protocol::History& history) {
    // Тег и длина у каждого сохранения, номер запроса и more.
    constexpr std::size_t kOverhead = 16;
    v1::History& message = *reply.mutable_history();
    message.set_more(history.more);
    std::size_t size = kOverhead;
    for (const protocol::HistoryItem& item : history.items) {
        v1::HistoryItem converted;
        protocol::toMessage(item, converted);
        size += converted.ByteSizeLong() + kOverhead;
        if (size > protocol::kMaxMessageBytes) {
            if (message.items_size() == 0) {
                reply.clear_history();
                setError(reply, ErrorCode::ResponseTooLarge,
                         "Изменения версии " + std::to_string(item.version) +
                             " не помещаются в один ответ");
            } else {
                message.set_more(true);
            }
            return;
        }
        *message.add_items() = std::move(converted);
    }
}

void setRecordVersion(v1::Envelope& reply, const std::optional<kernel::RecordSnapshot>& snapshot) {
    v1::RecordVersion& message = *reply.mutable_record_version();
    if (snapshot) {
        protocol::toMessage(*snapshot, *message.mutable_snapshot());
    }
    if (reply.ByteSizeLong() > protocol::kMaxMessageBytes) {
        reply.clear_record_version();
        setError(reply, ErrorCode::ResponseTooLarge, "Запись не помещается в один ответ");
    }
}

void setConflict(v1::Envelope& reply, const storage::RecordConflict& conflict) {
    v1::VersionConflict& message = *reply.mutable_commit_rejected()->mutable_conflict();
    message.set_record(conflict.record());
    message.set_id(protocol::uuidToBytes(conflict.id()));
    message.set_expected_version(conflict.expected());
    message.set_actual_version(conflict.actual());
}

void setValidationFailure(v1::Envelope& reply, const storage::ValidationFailed& validation) {
    v1::ValidationFailure& message = *reply.mutable_commit_rejected()->mutable_validation();
    message.set_record(validation.record());
    message.set_id(protocol::uuidToBytes(validation.id()));
    for (const kernel::ValidationError& error : validation.errors()) {
        v1::FieldError& field = *message.add_errors();
        field.set_path(error.path);
        field.set_message(error.message);
    }
}

} // namespace platform::server
