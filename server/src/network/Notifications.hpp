#pragma once

#include <platform/kernel/ChangeSet.hpp>
#include <platform/protocol/Protocol.hpp>

#include <boost/asio/any_io_executor.hpp>

#include <memory>
#include <vector>

// Уведомления об изменениях записей (D-068, D-085) и рабочего места (D-095). Всё - только из потока
// сети.
namespace platform::server {

class ServedInfobase;
class Session;
struct SessionContext;

// Записи пакета в его порядке, версии пока нулевые.
std::vector<protocol::ChangedRecord> recordsOf(const kernel::Commit& commit);

// Забывает права получателей, если в пакете есть роли или пользователи.
void forgetChangedRights(ServedInfobase& infobase,
                         const std::vector<protocol::ChangedRecord>& written);

// Сообщает подписанным на эту базу, кроме author, какие записи пакета изменились. Вызывать после
// успешного Commit; written и saved - в порядке пакета. Ничего не ждёт: права получателей читает и
// рассылает отдельная сопрограмма в network.
void publishChanges(SessionContext& server, const boost::asio::any_io_executor& network,
                    std::shared_ptr<ServedInfobase> infobase, std::shared_ptr<Session> author,
                    std::vector<protocol::ChangedRecord> written,
                    const std::vector<protocol::SavedRecord>& saved);

// Сообщает остальным соединениям того же пользователя в этой базе, что author изменил открытые
// формы или отложенное. author уже вошёл.
void publishWorkspaceChange(const SessionContext& server, const ServedInfobase& infobase,
                            const Session& author);

} // namespace platform::server
