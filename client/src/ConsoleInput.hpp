#pragma once

#include <platform/kernel/RecordDescriptor.hpp>
#include <platform/kernel/RecordList.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/Value.hpp>

#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

// Разбор того, что набрано в консоли.
namespace platform::client {

// Команду выполнить нельзя: она набрана неверно или не к месту. Текст - для пользователя.
class UsageError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Слова строки. В двойных кавычках пробелы - часть слова, "" - пустое слово. \" и \\ - кавычка и
// обратная черта.
std::vector<std::string> words(const std::string& line);

void requireArguments(const std::vector<std::string>& arguments, std::size_t count,
                      const char* usage);

// Целое от 1 до maximum.
std::size_t parseNumber(const std::string& text, std::size_t maximum);

// Значение поля name из fields, набранное текстом. nullopt - пустое.
kernel::Value fieldValue(const kernel::FieldSet& fields, const std::string& name,
                         const std::optional<std::string>& text);

// Запрос команды list. Без указаний - поля списка из описания Record, созданные последними -
// первыми (D-102). KernelError, если такого Record нет или значение не подходит к полю.
kernel::ListQuery parseList(const std::vector<std::string>& arguments,
                            const kernel::Schema& schema);

} // namespace platform::client
