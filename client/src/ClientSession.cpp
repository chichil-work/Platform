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
    return {.changed =
                [this](const std::vector<protocol::ChangedRecord>& changes) {
                    std::set<std::string> records;
                    for (const protocol::ChangedRecord& change : changes) {
                        records.insert(change.record);
                    }
                    if (recordsChanged_) {
                        recordsChanged_(records);
                    }
                },
            .updated = [this](const RecordKey&, RecordUpdate) { formsChanged(); },
            .saved =
                [this](const RecordKey&) {
                    if (recordsChanged_) {
                        recordsChanged_({});
                    }
                },
            .formUpdated = [this](const RecordKey&, FormUpdate) { formsChanged(); },
            .formsLimited =
                [this](std::size_t count) {
                    formsNotice_ = "Открыто слишком много: " + std::to_string(count) +
                                   " только на этом компьютере, на других устройствах их не будет";
                    formsChanged();
                },
            .listsChanged = [this] { formsChanged(); },
            .lost = [this](const std::string& reason) { move(SessionState::Reconnecting, reason); },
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

void ClientSession::formsChanged() {
    if (formsChanged_) {
        formsChanged_();
    }
}

} // namespace platform::client
