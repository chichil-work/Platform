#include <platform/client/ClientSession.hpp>

#include <exception>
#include <utility>

namespace platform::client {

bool needsNewClient(protocol::ErrorCode code, bool working) noexcept {
    return code == protocol::ErrorCode::VersionMismatch ||
           (working && code == protocol::ErrorCode::SchemaMismatch);
}

ClientSession::ClientSession(ServerAddress address, const std::string& infobase, SchemaOf schemaOf,
                             const std::filesystem::path& drafts, Executor executor,
                             std::function<void()> changed, ConnectionTimeouts timeouts)
    : changed_(std::move(changed)), workspace_(std::move(address), infobase, std::move(schemaOf),
                                               drafts, std::move(executor), events(), timeouts) {}

WorkspaceEvents ClientSession::events() {
    return {.lost = [this](const std::string& reason) { move(SessionState::Reconnecting, reason); },
            .restored = [this] { move(SessionState::Online, {}); },
            .refused = [this](const ServerError& error) { refused(error); },
            .draftsFailed =
                [this](const std::string& reason) {
                    draftsProblem_ = reason;
                    changed_();
                }};
}

void ClientSession::signIn(const std::string& login, const std::string& password) {
    if (state_ != SessionState::SignedOut && state_ != SessionState::PasswordNeeded) {
        throw WorkspaceError("Вход уже выполнен или идёт");
    }
    workspace_.login(login, password, [this](Result<User> answer) { signedIn(std::move(answer)); });
    move(SessionState::SigningIn, {});
}

void ClientSession::signedIn(Result<User> answer) {
    try {
        userName_ = answer.get().name;
    } catch (const ServerError& error) {
        refused(error);
        return;
    } catch (const std::exception& error) {
        move(wasSignedIn_ ? SessionState::PasswordNeeded : SessionState::SignedOut, error.what());
        return;
    }
    // Снаружи try: сбой в окнах - не отказ во входе.
    wasSignedIn_ = true;
    move(SessionState::Online, {});
}

void ClientSession::refused(const ServerError& error) {
    if (needsNewClient(error.code(), wasSignedIn_)) {
        move(SessionState::RestartNeeded, error.what());
    } else {
        move(wasSignedIn_ ? SessionState::PasswordNeeded : SessionState::SignedOut, error.what());
    }
}

void ClientSession::move(SessionState state, std::string message) {
    state_ = state;
    message_ = std::move(message);
    changed_();
}

} // namespace platform::client
