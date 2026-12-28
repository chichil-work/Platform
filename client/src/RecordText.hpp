#pragma once

#include <platform/client/Workspace.hpp>
#include <platform/kernel/Record.hpp>
#include <platform/kernel/RecordDescriptor.hpp>
#include <platform/kernel/RecordEdits.hpp>
#include <platform/protocol/Protocol.hpp>

#include <iosfwd>
#include <set>
#include <string>
#include <vector>

// Запись, правки и история текстом для консоли (D-135): названия вместо имён полей, представления
// вместо id.
namespace platform::client {

// «Наименование (title)»: имя набирают в командах. Без названия - одно имя.
template <typename Described> std::string namedTitle(const Described& described) {
    return described.title.empty() ? described.name : described.title + " (" + described.name + ")";
}

// На какие записи ведут ссылки: их представления нужны, чтобы это напечатать.
std::set<RecordKey> references(const kernel::Record& record);
std::set<RecordKey> references(const kernel::RecordDescriptor& record,
                               const std::vector<Difference>& differences);
std::set<RecordKey> references(const kernel::RecordDescriptor& record,
                               const protocol::History& history);

// Поля и строки табличных частей.
void printValues(std::ostream& output, const kernel::Record& record, const Presentations& names);
// Правка пользователя и то, что вместо неё на сервере. Номер строки - как в record.
std::string describe(const kernel::RecordEdit& edit, const kernel::Record& record,
                     const Presentations& names);
// Место ошибки проверки: «Товары (lines), строка 2, Количество (quantity)» вместо
// "lines[2].quantity".
std::string errorPlace(const kernel::RecordDescriptor& record, const std::string& path);
// Одно сохранение. opened - эта же запись, если она открыта: из неё номера строк.
void printHistoryItem(std::ostream& output, const kernel::RecordDescriptor& record,
                      const protocol::HistoryItem& item, const kernel::Record* opened,
                      const Presentations& names);

} // namespace platform::client
