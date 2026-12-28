#pragma once

#include <platform/kernel/Export.hpp>
#include <platform/kernel/RecordDescriptor.hpp>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace platform::kernel {

class Module;
class Record;
struct ValidationError;

struct ModuleDescriptor {
    // ^[a-z][a-z0-9]{0,15}$ - без подчёркиваний: по первому из них имя модуля отделяется от имени.
    std::string name;
    std::vector<std::string> dependencies = {};
    // Название раздела, в котором пользователь видит картотеки модуля: «Торговля» (D-133). Пусто -
    // показывается имя.
    std::string title = {};
};

// Неизменяемый набор описаний Record из всех установленных модулей. Создаётся SchemaBuilder.
class PLATFORM_KERNEL_EXPORT Schema {
public:
    // В порядке добавления: зависимости раньше зависящих от них модулей.
    const std::vector<ModuleDescriptor>& modules() const noexcept;
    const std::vector<std::shared_ptr<const RecordDescriptor>>& records() const noexcept;

    // nullptr, если Record нет.
    std::shared_ptr<const RecordDescriptor> find(std::string_view name) const noexcept;
    // Как find, а если такого имени нет - Record, у которого оно прежнее (D-051).
    std::shared_ptr<const RecordDescriptor> findRenamed(std::string_view name) const noexcept;
    // KernelError, если Record нет.
    std::shared_ptr<const RecordDescriptor> get(std::string_view name) const;

    // Можно ли сохранить запись: пустые обязательные поля, а если их нет - ошибки, которые нашли
    // проверки модулей (D-119). ModuleError, если сломалась сама проверка.
    std::vector<ValidationError> check(const Record& record) const;

private:
    friend class SchemaBuilder;
    Schema() = default;

    std::vector<ModuleDescriptor> modules_;
    std::vector<std::shared_ptr<const RecordDescriptor>> records_;
    // Модули, чьи проверки входят в схему. Зависимости раньше зависящих.
    std::vector<const Module*> checks_;
};

// Описание всех Record текстом: имена, типы, обязательность, сортировка, табличные части. Всё по
// алфавиту: порядок модулей и полей на текст не влияет. По нему клиент и сервер сверяют схемы
// (D-064). Поля списка, представление и названия не входят: на данные они не влияют (D-102, D-133).
PLATFORM_KERNEL_EXPORT std::string describeSchema(const Schema& schema);

} // namespace platform::kernel
