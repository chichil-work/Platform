#pragma once

#include <platform/kernel/Export.hpp>
#include <platform/kernel/Schema.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace platform::kernel {

// Собирает схему из модулей. Модуль может расширять Record модулей, от которых зависит,
// не меняя их код: его поля и табличные части там начинаются с имени модуля ("acme_discount")
// и не бывают обязательными.
//
// Нарушение правил - KernelError, состояние при этом не меняется.
// Владельца (module) у Record, полей и табличных частей заполняет сам.
class PLATFORM_KERNEL_EXPORT SchemaBuilder {
public:
    // Зависимости должны быть добавлены раньше.
    void addModule(ModuleDescriptor module);

    // Имя Record начинается с имени модуля: "trade_product".
    void addRecord(std::string_view module, RecordDescriptor record);
    void extendRecord(std::string_view module, std::string_view record,
                      std::vector<FieldDescriptor> fields);
    void addTablePart(std::string_view module, std::string_view record, TablePartDescriptor part);
    void extendTablePart(std::string_view module, std::string_view record, std::string_view part,
                         std::vector<FieldDescriptor> fields);
    // Добавляет поля в конец списка, который Record показывает по умолчанию (D-102): обычно те,
    // что модуль сам добавил в чужой Record.
    void extendList(std::string_view module, std::string_view record,
                    const std::vector<std::string>& fields);
    // Проверки записей этого модуля войдут в схему (D-119). Он должен жить дольше неё.
    void addChecks(const Module& module);

    // Проверяет ссылки между Record и то, что объявлено для списков, и отдаёт готовую схему.
    Schema build() &&;

private:
    struct ModuleEntry {
        ModuleDescriptor descriptor;
        // Прямые и через другие модули.
        std::vector<std::string> allDependencies;
    };

    const ModuleEntry* findModule(std::string_view name) const noexcept;
    void requireModule(std::string_view name) const;
    // Сам модуль или любая его зависимость.
    bool canUse(std::string_view module, std::string_view owner) const noexcept;
    RecordDescriptor& requireRecord(std::string_view module, std::string_view name);
    void checkReferences(const RecordDescriptor& record, const FieldSet& fields) const;
    static void checkList(const RecordDescriptor& record);

    std::vector<ModuleEntry> modules_;
    std::vector<RecordDescriptor> records_;
    std::vector<const Module*> checks_;
};

} // namespace platform::kernel
