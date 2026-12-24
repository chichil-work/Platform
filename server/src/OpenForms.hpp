#pragma once

#include "ConnectionPool.hpp"
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/protocol/Protocol.hpp>

#include <vector>

namespace platform::server {

struct WorkspaceForms {
    // Все открытые формы пользователя в порядке открытия.
    std::vector<protocol::Form> forms = {};
    // Список стал другим.
    bool changed = false;
};

// Закрывает и открывает формы user (D-095) и отдаёт, что получилось. Открыть открытое и закрыть
// закрытое - не ошибка. Record каждой формы должен быть в schema.
//
// Формы записи, которой нет, и формы Record, который user не вправе читать, в список не попадают, а
// прежние из него убираются. Сверх protocol::kMaxOpenForms формы тоже не попадают.
// StorageError - ошибка базы.
WorkspaceForms changeOpenForms(ConnectionPool& pool, const kernel::Schema& schema,
                               const kernel::Uuid& user, const protocol::FormChanges& changes);

} // namespace platform::server
