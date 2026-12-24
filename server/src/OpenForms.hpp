#pragma once

#include "ConnectionPool.hpp"
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/protocol/Protocol.hpp>

namespace platform::server {

struct ChangedWorkspace {
    protocol::WorkspaceState state = {};
    // Состояние стало другим.
    bool changed = false;
};

// Закрывает и открывает формы user (D-095), удаляет ненужное отложенное (D-091) и отдаёт, что
// получилось. Открыть открытое, закрыть закрытое и удалить то, чего нет, - не ошибка. Record каждой
// формы должен быть в schema.
//
// Формы записи, которой нет, и формы Record, который user не вправе читать, в список не попадают, а
// прежние из него убираются. Сверх protocol::kMaxOpenForms формы тоже не попадают.
// StorageError - ошибка базы.
ChangedWorkspace changeOpenForms(ConnectionPool& pool, const kernel::Schema& schema,
                                 const kernel::Uuid& user, const protocol::FormChanges& changes);

} // namespace platform::server
