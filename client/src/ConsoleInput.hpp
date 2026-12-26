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

constexpr const char* kCloseUsage =
    "Формат команды: close [yes], close RECORD или close all, close records, close lists "
    "[except:RECORD,RECORD]";

// Целое от 1 до maximum.
std::size_t parseNumber(const std::string& text, std::size_t maximum);

// Значение поля name из fields, набранное текстом. nullopt - пустое. UsageError, если такого поля
// нет, оно служебное или значение ему не подходит.
kernel::Value fieldValue(const kernel::FieldSet& fields, const std::string& name,
                         const std::optional<std::string>& text);

// Запрос команды list. Без указаний - поля списка из описания Record, созданные последними -
// первыми (D-102). KernelError, если такого Record нет.
kernel::ListQuery parseList(const std::vector<std::string>& arguments,
                            const kernel::Schema& schema);

// Имена из except:RECORD,RECORD команд close all, close records и close lists. KernelError, если
// такого Record нет.
std::vector<std::string> parseExcept(const std::string& argument, const kernel::Schema& schema);

} // namespace platform::client
