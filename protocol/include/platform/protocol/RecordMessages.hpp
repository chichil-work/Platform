#pragma once

#include <platform/kernel/ChangeSet.hpp>
#include <platform/kernel/RecordList.hpp>
#include <platform/kernel/RecordSnapshot.hpp>
#include <platform/protocol/Protocol.hpp>
#include <platform/protocol/envelope.pb.h>
#include <platform/protocol/records.pb.h>

#include <vector>

namespace platform::protocol {

// Записи, их изменения и списки внутри других сообщений. Заголовок виден через platform::transport:
// он подключает сгенерированные сообщения.
//
void toMessage(const kernel::RecordSnapshot& snapshot, v1::RecordSnapshot& message);
// ProtocolError на любые неверные данные. Имена полей и соответствие типам здесь не проверяются:
// это делают Record::fromSnapshot и Record::applyChanges.
kernel::RecordSnapshot fromMessage(const v1::RecordSnapshot& message);

void toMessage(const kernel::ChangeSet& changes, v1::ChangeSet& message);
// Так же, как у снимка.
kernel::ChangeSet fromMessage(const v1::ChangeSet& message);

void toMessage(const Form& form, v1::Form& message);
// ProtocolError, если вид неизвестен или id не соответствует виду.
Form fromMessage(const v1::Form& message);

void toMessage(const Draft& draft, v1::Draft& message);
// ProtocolError на любые неверные данные.
Draft fromMessage(const v1::Draft& message);

void toMessage(const Postponed& postponed, v1::Postponed& message);
// ProtocolError на любые неверные данные.
Postponed fromMessage(const v1::Postponed& message);

void toMessage(const kernel::ListQuery& query, v1::List& message);
// ProtocolError на любые неверные данные. Соответствие описанию Record проверяет storage::readList.
kernel::ListQuery fromMessage(const v1::List& message);

void toMessage(const kernel::ListPage& page, v1::Listed& message);
// ProtocolError на любые неверные данные.
kernel::ListPage fromMessage(const v1::Listed& message);

// Пустое значение - представления нет.
void toMessage(const std::vector<kernel::Value>& presentations, v1::Presentations& message);
// ProtocolError на любые неверные данные.
std::vector<kernel::Value> fromMessage(const v1::Presentations& message);

void toMessage(const HistoryItem& item, v1::HistoryItem& message);
// ProtocolError на любые неверные данные.
HistoryItem fromMessage(const v1::HistoryItem& message);

} // namespace platform::protocol
