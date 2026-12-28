#include "DeliveryRequests.hpp"

#include <platform/passport/FileHash.hpp>
#include <platform/protocol/Protocol.hpp>

#include <cstddef>

namespace platform::client {

namespace v1 = protocol::v1;

namespace {

// Сколько цифр хеша видно в версии поставки, как у сервера.
constexpr std::size_t kShownDigits = 8;

void require(bool expected) {
    if (!expected) {
        throw protocol::ProtocolError("Сервер прислал не то, что просили");
    }
}

} // namespace

void throwIfRefused(const v1::Envelope& reply) {
    if (reply.has_error()) {
        throw ServerError(static_cast<protocol::ErrorCode>(reply.error().code()),
                          reply.error().message());
    }
}

std::string clientTarget() {
    return PLATFORM_CLIENT_TARGET;
}

v1::Envelope serverInfoRequest() {
    v1::Envelope message;
    message.mutable_server_info_request()->set_target(clientTarget());
    return message;
}

ServerInfo readServerInfo(const v1::Envelope& reply) {
    require(reply.has_server_info());
    const v1::ServerInfo& message = reply.server_info();
    ServerInfo info{message.platform_version()};
    if (message.delivery_hash().empty()) {
        return info;
    }
    info.clientVersion = message.platform_version() + "-" +
                         passport::toHex(message.delivery_hash()).substr(0, kShownDigits);
    for (const v1::DeliveryFile& file : message.files()) {
        info.files.push_back({file.path(), file.size(), file.sha256()});
    }
    return info;
}

v1::Envelope filePartRequest(const DeliveryFile& file, std::uint64_t offset) {
    v1::Envelope message;
    v1::FilePartRequest& request = *message.mutable_file_part_request();
    request.set_sha256(file.sha256);
    request.set_offset(offset);
    return message;
}

std::string readFilePart(const v1::Envelope& reply) {
    require(reply.has_file_part());
    return reply.file_part().data();
}

} // namespace platform::client
