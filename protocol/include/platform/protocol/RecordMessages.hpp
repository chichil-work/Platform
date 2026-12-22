#pragma once

#include <platform/kernel/RecordSnapshot.hpp>
#include <platform/protocol/records.pb.h>

namespace platform::protocol {

// Снимок записи внутри других сообщений. Заголовок виден через platform::transport: он подключает
// сгенерированные сообщения.
void toMessage(const kernel::RecordSnapshot& snapshot, v1::RecordSnapshot& message);
// ProtocolError на любые неверные данные, как decodeRecordSnapshot.
kernel::RecordSnapshot fromMessage(const v1::RecordSnapshot& message);

} // namespace platform::protocol
