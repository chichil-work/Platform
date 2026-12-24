#pragma once

#include <platform/kernel/ChangeSet.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/protocol/Protocol.hpp>
#include <platform/protocol/envelope.pb.h>
#include <platform/storage/RecordStorage.hpp>

#include <cstdint>
#include <map>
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

void setError(protocol::v1::Envelope& reply, protocol::ErrorCode code, const std::string& message);

// InvalidRequest: записей больше предела, неверный id или Record не из schema.
std::vector<protocol::FetchItem> readFetch(const protocol::v1::Fetch& request,
                                           const kernel::Schema& schema);
// InvalidRequest: записей больше предела, нет id пакета, неверные изменения, Record не из schema
// или запись встречается дважды.
kernel::Commit readCommit(const protocol::v1::Commit& request, const kernel::Schema& schema);

// InvalidRequest: Record не из schema.
std::set<std::string> readSubscribe(const protocol::v1::Subscribe& request,
                                    const kernel::Schema& schema);
// InvalidRequest: форм больше предела, неверная форма или Record не из schema.
protocol::FormChanges readChangeForms(const protocol::v1::ChangeForms& request,
                                      const kernel::Schema& schema);
// Notify из начала очереди, не больше protocol::kMaxNotifyRecords записей; они из неё убираются.
protocol::v1::Envelope takeNotify(ChangeQueue& queue);

// Если записи не помещаются в одно сообщение, вместо них - отказ ResponseTooLarge.
void setFetched(protocol::v1::Envelope& reply, const std::vector<protocol::FetchResult>& results);
void setCommitted(protocol::v1::Envelope& reply, const std::vector<protocol::SavedRecord>& saved);
void setOpenForms(protocol::v1::Envelope& reply, const std::vector<protocol::Form>& forms);
// CommitRejected: ни одна запись пакета не сохранена.
void setConflict(protocol::v1::Envelope& reply, const storage::RecordConflict& conflict);
void setValidationFailure(protocol::v1::Envelope& reply,
                          const storage::ValidationFailed& validation);

} // namespace platform::server
