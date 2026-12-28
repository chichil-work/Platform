#pragma once

#include <platform/client/ConnectionTypes.hpp>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

namespace platform::client {

// Байты файла с места offset, как ServerConnection::readFilePart.
using ReadPart = std::function<std::string(const DeliveryFile& file, std::uint64_t offset)>;
using Report = std::function<void(const std::string& line)>;

// Ставит клиента из поставки сервера в каталог versions и возвращает каталог его версии (D-121).
// Все файлы в нём уже сверены. Стоит с прошлого раза - ничего не скачивает и никого не ждёт.
//
// Скачанное копится в "ВЕРСИЯ.part": после обрыва следующий вызов продолжит с того же места. Другой
// загрузчик ставит что-то в этот же каталог - ждёт его. Файлы, которые уже есть в другой версии, не
// скачиваются. Версии остаются навсегда: на прежнюю возвращаются без скачивания.
//
// server.clientVersion не пуст. Ошибки файлов и испорченное скачивание - std::runtime_error, ошибки
// readPart проходят как есть.
std::filesystem::path installClient(const std::filesystem::path& versions, const ServerInfo& server,
                                    const ReadPart& readPart, const Report& report);

} // namespace platform::client
