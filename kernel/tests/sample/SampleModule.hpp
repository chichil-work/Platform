#pragma once

#include <platform/kernel/Module.hpp>
#include <platform/kernel/Record.hpp>
#include <platform/kernel/Uuid.hpp>

#include <stdexcept>
#include <string>
#include <vector>

// Маленький модуль для тестов платформы: они не зависят от прикладных модулей. Собран и загружается
// как настоящий. Серверная часть - в server/tests/sample.
namespace platform::sample {

// Исключение, о котором платформа не знает: видит она только std::runtime_error.
class SampleError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// То, что модуль делает с объектами платформы.
class SampleModule : public kernel::Module {
public:
    // Записи создаёт и меняет код модуля.
    virtual kernel::Record create(const kernel::Schema& schema) const = 0;
    virtual void rename(kernel::Record& note, const std::string& title) const = 0;
    virtual std::vector<kernel::ValidationError> check(const kernel::Record& note) const = 0;
    virtual kernel::Uuid newId() const = 0;

    [[noreturn]] virtual void failConflict() const = 0;
    [[noreturn]] virtual void failOwnError() const = 0;
};

} // namespace platform::sample
