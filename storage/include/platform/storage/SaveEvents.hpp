#pragma once

#include <platform/kernel/DateTime.hpp>
#include <platform/kernel/Record.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/storage/Export.hpp>

#include <chrono>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// События сохранения для серверной части модуля (D-119, D-131).
namespace platform::storage {

// Сколько может работать один обработчик, не считая обращений к базе. Дольше - ошибка модуля.
// Зависшего СУБД отключает сама: его транзакция столько простояла без запросов, и блокировки
// записей освобождаются.
inline constexpr std::chrono::seconds kHandlerTimeLimit{30};

// Другие записи, которые обработчик может прочитать.
class PLATFORM_STORAGE_EXPORT RecordReader {
public:
    virtual ~RecordReader() = default;

    // Запись этого же пакета - уже с его изменениями, остальные - из базы. nullopt - записи нет.
    // kernel::KernelError, если такого Record нет.
    virtual std::optional<kernel::Record> load(std::string_view record, const kernel::Uuid& id) = 0;
};

// То же после записи пакета в базу, но до фиксации.
class PLATFORM_STORAGE_EXPORT RecordFinder : public RecordReader {
public:
    // id записей, в том числе помеченных на удаление, у которых в строковом поле field этот текст
    // без учёта регистра. Так проверяют, что значение не занято: другое сохранение, которое ищет
    // по тому же полю, ждёт конца этого. Просматривает всю таблицу, поэтому искать стоит, только
    // когда поле изменилось. kernel::KernelError, если такого строкового поля нет.
    virtual std::vector<kernel::Uuid> findByText(std::string_view record, std::string_view field,
                                                 const std::string& text) = 0;
};

// Перед записью: запись проверена, но в базу ещё не попала.
struct BeforeSave {
    // Какой запись была до пакета. У новой - пустая, isNew().
    const kernel::Record& previous;
    // Какой она будет. Поля и строки можно менять: после обработчиков запись проверяется ещё раз.
    kernel::Record& record;
    // Кто и когда сохраняет.
    const kernel::Uuid& user;
    const kernel::DateTime& time;
    RecordReader& records;
};

// После записи всего пакета, в той же транзакции: отказ отменяет пакет целиком.
struct AfterSave {
    const kernel::Record& previous;
    // Как она записана, с новой версией.
    const kernel::Record& record;
    const kernel::Uuid& user;
    const kernel::DateTime& time;
    RecordFinder& records;
};

} // namespace platform::storage
