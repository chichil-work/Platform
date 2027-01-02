#pragma once

#include <platform/client/Workspace.hpp>
#include <platform/protocol/Protocol.hpp>

#include <string>
#include <vector>

// Вкладки рабочего места (D-150), без окон (D-145).
namespace platform::client {

// Одна вкладка: список записей или запись.
struct Tab {
    protocol::FormKind kind = protocol::FormKind::Record;
    std::string record = {};
    // Только у записи.
    kernel::Uuid id = {};

    RecordKey key() const { return {record, id}; }

    friend auto operator<=>(const Tab&, const Tab&) = default;
};

// Вкладки после изменения: прежние из shown, что ещё открыты, на своих местах, новые - в конце.
// lists, opened и elsewhere - то же, что у Workspace.
std::vector<Tab> arrangeTabs(const std::vector<Tab>& shown, const std::vector<std::string>& lists,
                             const std::vector<RecordKey>& opened,
                             const std::vector<RecordKey>& elsewhere);

} // namespace platform::client
