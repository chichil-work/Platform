#pragma once

#include <platform/kernel/Export.hpp>
#include <platform/kernel/FieldType.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace platform::kernel {

// Предел длины имени в PostgreSQL, в байтах.
inline constexpr std::size_t kMaxNameLength = 63;
// Самая длинная строка, по которой можно сортировать, в символах: длиннее не поместится в индекс.
inline constexpr std::size_t kMaxSortableLength = 500;

// Имя Record, поля или табличной части: ^[a-z][a-z0-9_]{0,62}$ без двух подчёркиваний подряд.
// Двойное подчёркивание отделяет части составных имён, см. tablePartTableName.
PLATFORM_KERNEL_EXPORT bool isValidName(std::string_view name) noexcept;

// Поле, которое платформа добавляет и заполняет сама: id, version, created_at и другие. Модуль так
// своё поле назвать не может, поэтому в FieldSet таких нет.
PLATFORM_KERNEL_EXPORT bool isServiceField(std::string_view name) noexcept;

// Имя модуля: ^[a-z][a-z0-9]{0,15}$ - без подчёркиваний.
PLATFORM_KERNEL_EXPORT bool isValidModuleName(std::string_view name) noexcept;

// Имя таблицы для строк табличной части: "trade_receipt__lines".
PLATFORM_KERNEL_EXPORT std::string tablePartTableName(std::string_view record,
                                                      std::string_view part);

// Имя принадлежит модулю: "acme_discount" для "acme". Одного префикса "acme_" мало.
PLATFORM_KERNEL_EXPORT bool hasModulePrefix(std::string_view name,
                                            std::string_view module) noexcept;

struct FieldDescriptor {
    std::string name;
    FieldType type;
    // Проверяется при сохранении записи.
    bool required = false;
    // Модуль-владелец, заполняется при сборке схемы.
    std::string module = {};
    // Прежние имена, от старых к новым (D-051). Не удаляются, пока есть базы со старым именем.
    std::vector<std::string> previousNames = {};
    // По полю можно сортировать список (D-097): реорганизация создаёт для этого индекс. Только у
    // полей самого Record, кроме ссылок, текста и строк длиннее kMaxSortableLength.
    bool sortable = false;
    // Название для пользователя: «Наименование» (D-135). Пусто - показывается имя.
    std::string title = {};

    friend bool operator==(const FieldDescriptor&, const FieldDescriptor&) = default;
};

// Упорядоченный набор полей с поиском по имени.
class PLATFORM_KERNEL_EXPORT FieldSet {
public:
    FieldSet() = default;
    explicit FieldSet(std::vector<FieldDescriptor> fields);

    // KernelError, если имя или прежнее имя неверное, зарезервировано платформой или уже занято.
    void add(FieldDescriptor field);

    const std::vector<FieldDescriptor>& all() const noexcept;
    std::size_t size() const noexcept;
    std::optional<std::size_t> indexOf(std::string_view name) const noexcept;
    // nullptr, если поля нет.
    const FieldDescriptor* find(std::string_view name) const noexcept;

private:
    // Имя занято прежним именем одного из полей.
    bool isPreviousName(std::string_view name) const noexcept;

    std::vector<FieldDescriptor> fields_;
};

// Вложенный список строк, например товары в накладной.
struct TablePartDescriptor {
    std::string name;
    FieldSet fields;
    std::string module = {};
    std::vector<std::string> previousNames = {};
    // Как у поля: «Товары».
    std::string title = {};
};

// Описание сущности: справочника, документа. Один Record - одна таблица в БД.
struct RecordDescriptor {
    std::string name;
    FieldSet fields;
    std::vector<TablePartDescriptor> tableParts = {};
    std::string module = {};
    std::vector<std::string> previousNames = {};
    // Поля, которые список показывает, если не выбраны другие (D-102).
    std::vector<std::string> listFields = {};
    // Поле, по которому запись узнают: его показывают вместо id в ссылках на неё (D-102). Не ссылка
    // и не текст. Видно каждому, кто видит ссылку, даже без права читать саму запись (D-138). Пусто
    // - SchemaBuilder возьмёт поле name или title, а без них записи показываются по id.
    std::string presentation = {};
    // Название картотеки для пользователя: «Товары» (D-133). Пусто - показывается имя.
    std::string title = {};

    // nullptr, если табличной части нет.
    PLATFORM_KERNEL_EXPORT const TablePartDescriptor*
    findTablePart(std::string_view partName) const noexcept;
};

// Как показать пользователю модуль, Record, часть или поле: название, а без него - имя.
template <typename Described> const std::string& displayTitle(const Described& described) noexcept {
    return described.title.empty() ? described.name : described.title;
}

} // namespace platform::kernel
