#pragma once

#include "Hash.hpp"
#include "TestDatabase.hpp"
#include <platform/storage/Connection.hpp>
#include <platform/storage/DatabaseServer.hpp>
#include <platform/storage/TableDefinition.hpp>

#include <exception>
#include <functional>
#include <string>
#include <vector>

namespace platform::storage::test {

// База-шаблон для тестов (D-060): копия готовой базы создаётся быстрее, чем таблицы с нуля.
// В шаблоне таблицы tables и то, что запишет fill. Имя - по хешу команд создания таблиц и
// purpose: после изменения схемы строится новый шаблон. Поменяли fill - поменяйте purpose.
// Прежние шаблоны остаются на сервере, как их удалить - в guide.html. К шаблону никто не
// подключается, иначе копия не создастся. Запуски тестов строят его по очереди.
inline std::string templateDatabase(const DatabaseServer& server,
                                    const std::vector<TableDefinition>& tables,
                                    const std::string& purpose,
                                    const std::function<void(Connection&)>& fill) {
    // Блокировка сессии, одна на сервер: отпускается вместе с подключением.
    const auto lock = server.connect("postgres");
    lock->execute({"SELECT pg_advisory_lock(7305812947)"});
    const std::vector<std::string> statements = lock->dialect().createTables(tables);
    std::string text = purpose;
    for (const std::string& statement : statements) {
        text += ";\n" + statement;
    }
    const std::string name = "platform_template_" + detail::hashOf(text);
    if (server.databaseExists(name)) {
        return name;
    }
    // Недостроенный шаблон не должен достаться другим, поэтому строится под временным именем.
    const std::string building = uniqueDatabaseName();
    server.createDatabase(building);
    try {
        {
            const auto connection = server.connect(building);
            connection->execute(statements);
            fill(*connection);
        }
        lock->execute({"ALTER DATABASE " + building + " RENAME TO " + name});
    } catch (const std::exception&) {
        server.dropDatabase(building);
        throw;
    }
    return name;
}

} // namespace platform::storage::test
