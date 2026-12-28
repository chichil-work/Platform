#pragma once

#include <platform/client/ConnectionTypes.hpp>
#include <platform/kernel/ChangeSet.hpp>
#include <platform/kernel/RecordList.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/protocol/Protocol.hpp>
#include <platform/protocol/envelope.pb.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// Запросы клиента и разбор ответов, общие для ServerConnection и AsyncConnection. Номер запроса
// ставит соединение. Ответ не на тот вопрос или с неверными данными - protocol::ProtocolError.
namespace platform::client {

// Отказ сервера - ServerError. Вызывать до разбора ответа.
void throwIfRefused(const protocol::v1::Envelope& reply);

protocol::v1::Envelope serverInfoRequest();
ServerInfo readServerInfo(const protocol::v1::Envelope& reply);
// Клиент другой версии или не из поставки сервера не работает: ServerError с кодом VersionMismatch
// (D-071, D-139).
void requireSameVersion(const ServerInfo& server);

protocol::v1::Envelope filePartRequest(const DeliveryFile& file, std::uint64_t offset);
std::string readFilePart(const protocol::v1::Envelope& reply);

protocol::v1::Envelope handshakeRequest(const std::string& infobase);
// Собирает схему базы и сверяет её отпечаток: ServerError с кодом SchemaMismatch (D-064).
OpenedInfobase readHandshakeAccepted(const protocol::v1::Envelope& reply, const SchemaOf& schemaOf);

protocol::v1::Envelope authRequest(const std::string& login, const std::string& password);
User readUser(const protocol::v1::Envelope& reply);

protocol::v1::Envelope fetchRequest(const std::vector<protocol::FetchItem>& items);
// items - из того же запроса.
std::vector<protocol::FetchResult> readFetched(const protocol::v1::Envelope& reply,
                                               const std::vector<protocol::FetchItem>& items);

protocol::v1::Envelope commitRequest(const kernel::Commit& commit,
                                     const std::vector<kernel::Uuid>& postponed);
// Ответ на commit. Пакет не сохранён - CommitConflict или CommitInvalid.
std::vector<protocol::SavedRecord> readCommitted(const protocol::v1::Envelope& reply,
                                                 const kernel::Commit& commit);

protocol::v1::Envelope subscribeRequest(const std::vector<std::string>& records);
void readSubscribed(const protocol::v1::Envelope& reply);

protocol::v1::Envelope changeFormsRequest(const protocol::FormChanges& changes);
protocol::WorkspaceState readWorkspace(const protocol::v1::Envelope& reply);

protocol::v1::Envelope postponeRequest(const kernel::Uuid& id, const protocol::Draft& draft,
                                       const std::optional<kernel::Uuid>& replaces);
protocol::PostponeResult readPostponeResult(const protocol::v1::Envelope& reply);

protocol::v1::Envelope fetchPostponedRequest(const kernel::Uuid& id);
std::optional<protocol::Draft> readPostponedDraft(const protocol::v1::Envelope& reply);

protocol::v1::Envelope listRequest(const kernel::ListQuery& query);
// fields и limit - из того же запроса.
kernel::ListPage readListed(const protocol::v1::Envelope& reply, std::size_t fields,
                            std::size_t limit);

protocol::v1::Envelope fetchCatalogRequest();
protocol::Catalog readCatalog(const protocol::v1::Envelope& reply);

protocol::v1::Envelope presentationsRequest(const std::vector<protocol::RecordRef>& records);
// count - сколько записей было в запросе.
std::vector<kernel::Value> readPresentations(const protocol::v1::Envelope& reply,
                                             std::size_t count);

protocol::v1::Envelope historyRequest(const protocol::HistoryQuery& query);
protocol::History readHistory(const protocol::v1::Envelope& reply);

protocol::v1::Envelope versionRequest(const std::string& record, const kernel::Uuid& id,
                                      std::int64_t version);
// record и id - из того же запроса.
std::optional<kernel::RecordSnapshot> readRecordVersion(const protocol::v1::Envelope& reply,
                                                        const std::string& record,
                                                        const kernel::Uuid& id);

protocol::v1::Envelope pingRequest();
void readPong(const protocol::v1::Envelope& reply);

std::vector<protocol::ChangedRecord> readNotify(const protocol::v1::Notify& notify);

} // namespace platform::client
