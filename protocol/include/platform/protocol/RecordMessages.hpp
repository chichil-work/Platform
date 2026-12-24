#pragma once

#include <platform/kernel/ChangeSet.hpp>
#include <platform/kernel/RecordSnapshot.hpp>
#include <platform/protocol/Protocol.hpp>
#include <platform/protocol/envelope.pb.h>
#include <platform/protocol/records.pb.h>

namespace platform::protocol {

// Снимок записи внутри других сообщений. Заголовок виден через platform::transport: он подключает
// сгенерированные сообщения.
void toMessage(const kernel::RecordSnapshot& snapshot, v1::RecordSnapshot& message);
// ProtocolError на любые неверные данные, как decodeRecordSnapshot.
kernel::RecordSnapshot fromMessage(const v1::RecordSnapshot& message);

void toMessage(const kernel::ChangeSet& changes, v1::ChangeSet& message);
// ProtocolError на любые неверные данные, как decodeChangeSet.
kernel::ChangeSet fromMessage(const v1::ChangeSet& message);

void toMessage(const Form& form, v1::Form& message);
// ProtocolError, если вид неизвестен или id не соответствует виду.
Form fromMessage(const v1::Form& message);

} // namespace platform::protocol
