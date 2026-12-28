#pragma once

#include <platform/client/ConnectionTypes.hpp>
#include <platform/protocol/envelope.pb.h>

#include <cstdint>
#include <string>

// Запросы, которыми пользуется и загрузчик. Он не компонуется с kernel, поэтому здесь нет ничего из
// этой библиотеки (D-140).
namespace platform::client {

// Отказ сервера - ServerError. Вызывать до разбора ответа.
void throwIfRefused(const protocol::v1::Envelope& reply);

// Имя клиента этой ОС в поставке сервера, например "linux-x86_64".
std::string clientTarget();

protocol::v1::Envelope serverInfoRequest();
ServerInfo readServerInfo(const protocol::v1::Envelope& reply);

protocol::v1::Envelope filePartRequest(const DeliveryFile& file, std::uint64_t offset);
std::string readFilePart(const protocol::v1::Envelope& reply);

} // namespace platform::client
