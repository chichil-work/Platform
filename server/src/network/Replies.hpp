#pragma once

#include "Delivery.hpp"
#include "InfobaseManager.hpp"
#include <platform/kernel/ChangeSet.hpp>
#include <platform/kernel/RecordList.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/protocol/Protocol.hpp>
#include <platform/protocol/envelope.pb.h>
#include <platform/storage/RecordStorage.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

// Перевод запросов в типы платформы, а результатов - в ответы.
namespace platform::server {

// Запрос неверен: клиент получает BadRequest с этим текстом.
class InvalidRequest : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Неотправленные уведомления соединения: (Record, id) и самая новая версия.
using ChangeQueue = std::map<std::pair<std::string, kernel::Uuid>, std::int64_t>;

// Файлы - клиента под ОС target. Нет поставки или такого клиента в ней - только номер версии.
void setServerInfo(protocol::v1::Envelope& reply, const std::string& target,
                   const Delivery* delivery);
void setHandshakeAccepted(protocol::v1::Envelope& reply, const OpenInfobase& infobase);
void setError(protocol::v1::Envelope& reply, protocol::ErrorCode code, const std::string& message);

// InvalidRequest: записей больше предела, неверный id или Record не из schema.
std::vector<protocol::FetchItem> readFetch(const protocol::v1::Fetch& request,
                                           const kernel::Schema& schema);
// InvalidRequest: записей больше предела, нет id пакета, неверные изменения, Record не из schema
// или запись встречается дважды.
kernel::Commit readCommit(const protocol::v1::Commit& request, const kernel::Schema& schema);
// Отложенное, которое удаляется вместе с сохранением. InvalidRequest: больше предела или неверный
// id.
std::vector<kernel::Uuid> readPostponedOf(const protocol::v1::Commit& request);

// InvalidRequest: Record не из schema.
std::set<std::string> readSubscribe(const protocol::v1::Subscribe& request,
                                    const kernel::Schema& schema);
// InvalidRequest: форм больше предела, неверная форма или Record не из schema.
protocol::FormChanges readChangeForms(const protocol::v1::ChangeForms& request,
                                      const kernel::Schema& schema);

struct PostponeRequest {
    kernel::Uuid id;
    protocol::Draft draft = {};
    std::optional<kernel::Uuid> replaces = {};
};
// InvalidRequest: нет id, неверные правки, Record не из schema или исходный снимок не от той
// версии, от которой сделаны правки.
PostponeRequest readPostpone(const protocol::v1::Postpone& request, const kernel::Schema& schema);
// InvalidRequest: неверный id.
kernel::Uuid readFetchPostponed(const protocol::v1::FetchPostponed& request);
// InvalidRequest: неверные значения или Record не из schema.
kernel::ListQuery readListQuery(const protocol::v1::List& request, const kernel::Schema& schema);

// InvalidRequest: записей больше предела, неверный id или Record не из schema.
std::vector<protocol::RecordRef> readRecordRefs(const protocol::v1::FetchPresentations& request,
                                                const kernel::Schema& schema);
// InvalidRequest: неверный id, версия или число сохранений или Record не из schema.
protocol::HistoryQuery readHistoryQuery(const protocol::v1::FetchHistory& request,
                                        const kernel::Schema& schema);

struct VersionRequest {
    std::string record;
    kernel::Uuid id;
    std::int64_t version = 0;
};
// InvalidRequest: неверный id или Record не из schema.
VersionRequest readVersionRequest(const protocol::v1::FetchVersion& request,
                                  const kernel::Schema& schema);

// Notify из начала очереди, не больше protocol::kMaxNotifyRecords записей; они из неё убираются.
protocol::v1::Envelope takeNotify(ChangeQueue& queue);

// Если записи не помещаются в одно сообщение, вместо них - отказ ResponseTooLarge.
void setFetched(protocol::v1::Envelope& reply, const std::vector<protocol::FetchResult>& results);
void setCommitted(protocol::v1::Envelope& reply, const std::vector<protocol::SavedRecord>& saved);
void setWorkspace(protocol::v1::Envelope& reply, const protocol::WorkspaceState& state);
void setPostponeResult(protocol::v1::Envelope& reply, const protocol::PostponeResult& result);
void setPostponedDraft(protocol::v1::Envelope& reply, const std::optional<protocol::Draft>& draft);
// Если строки не помещаются в одно сообщение, вместо них - отказ ResponseTooLarge.
void setListed(protocol::v1::Envelope& reply, const kernel::ListPage& page);
// То же, если не помещается перечень.
void setCatalog(protocol::v1::Envelope& reply, const protocol::Catalog& catalog);
void setPresentations(protocol::v1::Envelope& reply,
                      const std::vector<kernel::Value>& presentations);
// Сохранения, которые не помещаются, остаются на следующий запрос. Не помещается и одно - отказ
// ResponseTooLarge.
void setHistory(protocol::v1::Envelope& reply, const protocol::History& history);
void setRecordVersion(protocol::v1::Envelope& reply,
                      const std::optional<kernel::RecordSnapshot>& snapshot);
// CommitRejected: ни одна запись пакета не сохранена.
void setConflict(protocol::v1::Envelope& reply, const storage::RecordConflict& conflict);
void setValidationFailure(protocol::v1::Envelope& reply,
                          const storage::ValidationFailed& validation);

} // namespace platform::server
