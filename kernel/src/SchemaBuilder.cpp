#include <platform/kernel/Error.hpp>
#include <platform/kernel/SchemaBuilder.hpp>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <utility>

namespace platform::kernel {

namespace {

[[noreturn]] void fail(std::string_view module, const std::string& message) {
    throw KernelError("Модуль \"" + std::string(module) + "\": " + message);
}

std::string inQuotes(std::string_view name) {
    return "\"" + std::string(name) + "\"";
}

bool contains(const std::vector<std::string>& names, std::string_view name) noexcept {
    return std::find(names.begin(), names.end(), name) != names.end();
}

// Имя или прежнее имя одного из items.
template <typename Item>
bool isNameTaken(const std::vector<Item>& items, std::string_view name) noexcept {
    return std::any_of(items.begin(), items.end(), [name](const Item& item) {
        return item.name == name || contains(item.previousNames, name);
    });
}

// Прежние имена Record или табличной части (D-051). others - соседи, с которыми имена не должны
// совпадать. prefixed - имена должны начинаться с имени модуля.
template <typename Item>
void checkPreviousNames(std::string_view module, const std::string& place, const Item& item,
                        const std::vector<Item>& others, bool prefixed) {
    for (const std::string& name : item.previousNames) {
        const std::string text = "прежнее имя " + inQuotes(name) + " у " + inQuotes(place);
        if (!isValidName(name)) {
            fail(module, "неверное " + text);
        }
        if (prefixed && !hasModulePrefix(name, module)) {
            fail(module, text + " должно начинаться с " + inQuotes(std::string(module) + "_"));
        }
        if (name == item.name || isNameTaken(others, name) ||
            std::count(item.previousNames.begin(), item.previousNames.end(), name) > 1) {
            fail(module, text + " уже занято");
        }
    }
    if (isNameTaken(others, item.name)) {
        fail(module, "имя " + inQuotes(place) + " уже занято");
    }
}

// Копия existing с добавленными полями модуля. place - куда добавляем, для текста ошибки.
FieldSet withFields(const FieldSet& existing, const std::vector<FieldDescriptor>& added,
                    std::string_view module, const std::string& place, bool isForeign) {
    FieldSet result = existing;
    for (FieldDescriptor field : added) {
        if (isForeign && !hasModulePrefix(field.name, module)) {
            fail(module, "поле " + inQuotes(field.name) + " в чужом " + inQuotes(place) +
                             " должно начинаться с " + inQuotes(std::string(module) + "_"));
        }
        for (const std::string& previous : field.previousNames) {
            if (isForeign && !hasModulePrefix(previous, module)) {
                fail(module, "прежнее имя " + inQuotes(previous) + " поля " + inQuotes(field.name) +
                                 " в чужом " + inQuotes(place) + " должно начинаться с " +
                                 inQuotes(std::string(module) + "_"));
            }
        }
        if (isForeign && field.required) {
            fail(module, "поле " + inQuotes(field.name) + " в чужом " + inQuotes(place) +
                             " не может быть обязательным: у существующих записей его нет");
        }
        field.module = module;
        try {
            result.add(std::move(field));
        } catch (const KernelError& error) {
            fail(module, inQuotes(place) + ": " + error.what());
        }
    }
    return result;
}

// "deleted", "deleted_2": так сервер называет удалённую таблицу Record (D-050), и таблица части
// с таким именем совпала бы с ней.
bool isDeletedMark(std::string_view name) noexcept {
    constexpr std::string_view kMark = "deleted";
    if (!name.starts_with(kMark)) {
        return false;
    }
    const std::string_view number = name.substr(kMark.size());
    return number.empty() || (number.size() > 1 && number.front() == '_' &&
                              std::all_of(number.begin() + 1, number.end(), [](char symbol) {
                                  return symbol >= '0' && symbol <= '9';
                              }));
}

// Добавляет в record новую табличную часть модуля.
void appendTablePart(RecordDescriptor& record, const TablePartDescriptor& part,
                     std::string_view module) {
    const std::string place = record.name + "." + part.name;
    if (!isValidName(part.name)) {
        fail(module, "неверное имя табличной части " + inQuotes(place));
    }
    if (isDeletedMark(part.name) ||
        std::any_of(part.previousNames.begin(), part.previousNames.end(), isDeletedMark)) {
        fail(module, "табличная часть " + inQuotes(place) +
                         " не может называться deleted или deleted_N: так сервер называет "
                         "удалённые таблицы");
    }
    if (tablePartTableName(record.name, part.name).size() > kMaxNameLength) {
        fail(module, "слишком длинное имя: " + inQuotes(place) +
                         ", имена Record и части вместе не длиннее 61 символа");
    }
    if (record.module != module && !hasModulePrefix(part.name, module)) {
        fail(module, "табличная часть " + inQuotes(part.name) + " в чужом " +
                         inQuotes(record.name) + " должна начинаться с " +
                         inQuotes(std::string(module) + "_"));
    }
    if (record.findTablePart(part.name) != nullptr) {
        fail(module, "табличная часть уже есть: " + inQuotes(place));
    }
    checkPreviousNames(module, place, part, record.tableParts, record.module != module);

    TablePartDescriptor owned{part.name,
                              withFields(FieldSet{}, part.fields.all(), module, place, false),
                              std::string(module), part.previousNames, part.title};
    record.tableParts.push_back(std::move(owned));
}

bool canPresent(const FieldDescriptor& field) noexcept {
    return field.type.kind() != FieldKind::Reference && field.type.kind() != FieldKind::Text;
}

// По чему узнают записи, если Record этого не сказал (D-138). Пусто - по id.
std::string defaultPresentation(const FieldSet& fields) {
    for (const char* name : {"name", "title"}) {
        const FieldDescriptor* field = fields.find(name);
        if (field != nullptr && canPresent(*field)) {
            return name;
        }
    }
    return {};
}

} // namespace

void SchemaBuilder::addModule(ModuleDescriptor module) {
    if (!isValidModuleName(module.name)) {
        fail(module.name, "неверное имя модуля");
    }
    if (findModule(module.name) != nullptr) {
        fail(module.name, "модуль уже добавлен");
    }

    std::vector<std::string> allDependencies;
    const auto addDependency = [&allDependencies](const std::string& name) {
        if (!contains(allDependencies, name)) {
            allDependencies.push_back(name);
        }
    };
    for (const std::string& name : module.dependencies) {
        const ModuleEntry* dependency = findModule(name);
        if (dependency == nullptr) {
            fail(module.name, "зависимость " + inQuotes(name) + " не добавлена раньше него");
        }
        addDependency(name);
        std::for_each(dependency->allDependencies.begin(), dependency->allDependencies.end(),
                      addDependency);
    }
    modules_.push_back({std::move(module), std::move(allDependencies)});
}

void SchemaBuilder::addRecord(std::string_view module, RecordDescriptor record) {
    requireModule(module);
    if (!isValidName(record.name)) {
        fail(module, "неверное имя Record " + inQuotes(record.name));
    }
    if (!hasModulePrefix(record.name, module)) {
        fail(module, "имя Record " + inQuotes(record.name) + " должно начинаться с " +
                         inQuotes(std::string(module) + "_"));
    }
    for (const RecordDescriptor& existing : records_) {
        if (existing.name == record.name) {
            fail(module, "Record уже есть: " + inQuotes(record.name));
        }
    }
    checkPreviousNames(module, record.name, record, records_, true);

    RecordDescriptor owned{
        record.name,
        withFields(FieldSet{}, record.fields.all(), module, record.name, false),
        {},
        std::string(module),
        record.previousNames,
        record.listFields,
        record.presentation.empty() ? defaultPresentation(record.fields) : record.presentation,
        record.title,
    };
    for (const TablePartDescriptor& part : record.tableParts) {
        appendTablePart(owned, part, module);
    }
    records_.push_back(std::move(owned));
}

void SchemaBuilder::extendRecord(std::string_view module, std::string_view record,
                                 std::vector<FieldDescriptor> fields) {
    RecordDescriptor& target = requireRecord(module, record);
    target.fields = withFields(target.fields, fields, module, target.name, target.module != module);
}

void SchemaBuilder::addTablePart(std::string_view module, std::string_view record,
                                 TablePartDescriptor part) {
    appendTablePart(requireRecord(module, record), part, module);
}

void SchemaBuilder::extendTablePart(std::string_view module, std::string_view record,
                                    std::string_view part, std::vector<FieldDescriptor> fields) {
    RecordDescriptor& owner = requireRecord(module, record);
    const std::string place = owner.name + "." + std::string(part);
    const auto target =
        std::find_if(owner.tableParts.begin(), owner.tableParts.end(),
                     [part](const TablePartDescriptor& item) { return item.name == part; });
    if (target == owner.tableParts.end()) {
        fail(module, "табличная часть не найдена: " + inQuotes(place));
    }
    // Часть мог добавить не владелец Record, а третий модуль.
    if (!canUse(module, target->module)) {
        fail(module, "нет зависимости от модуля " + inQuotes(target->module) +
                         ", которому принадлежит " + inQuotes(place));
    }
    target->fields = withFields(target->fields, fields, module, place, target->module != module);
}

void SchemaBuilder::extendList(std::string_view module, std::string_view record,
                               const std::vector<std::string>& fields) {
    RecordDescriptor& target = requireRecord(module, record);
    std::vector<std::string> list = target.listFields;
    for (const std::string& name : fields) {
        if (target.fields.find(name) == nullptr || contains(list, name)) {
            fail(module, "поле списка " + inQuotes(name) + " у " + inQuotes(target.name) +
                             " не найдено или повторяется");
        }
        list.push_back(name);
    }
    target.listFields = std::move(list);
}

void SchemaBuilder::addChecks(const Module& module) {
    checks_.push_back(&module);
}

Schema SchemaBuilder::build() && {
    for (const RecordDescriptor& record : records_) {
        checkReferences(record, record.fields);
        for (const TablePartDescriptor& part : record.tableParts) {
            checkReferences(record, part.fields);
        }
        checkList(record);
    }

    Schema schema;
    schema.modules_.reserve(modules_.size());
    for (ModuleEntry& entry : modules_) {
        schema.modules_.push_back(std::move(entry.descriptor));
    }
    schema.records_.reserve(records_.size());
    for (RecordDescriptor& record : records_) {
        schema.records_.push_back(std::make_shared<const RecordDescriptor>(std::move(record)));
    }
    schema.checks_ = std::move(checks_);
    modules_.clear();
    records_.clear();
    checks_.clear();
    return schema;
}

const SchemaBuilder::ModuleEntry* SchemaBuilder::findModule(std::string_view name) const noexcept {
    for (const ModuleEntry& entry : modules_) {
        if (entry.descriptor.name == name) {
            return &entry;
        }
    }
    return nullptr;
}

void SchemaBuilder::requireModule(std::string_view name) const {
    if (findModule(name) == nullptr) {
        fail(name, "модуль не добавлен");
    }
}

bool SchemaBuilder::canUse(std::string_view module, std::string_view owner) const noexcept {
    if (module == owner) {
        return true;
    }
    const ModuleEntry* entry = findModule(module);
    return entry != nullptr && contains(entry->allDependencies, owner);
}

RecordDescriptor& SchemaBuilder::requireRecord(std::string_view module, std::string_view name) {
    requireModule(module);
    const auto record =
        std::find_if(records_.begin(), records_.end(),
                     [name](const RecordDescriptor& item) { return item.name == name; });
    if (record == records_.end()) {
        fail(module, "Record не найден: " + inQuotes(name));
    }
    if (!canUse(module, record->module)) {
        fail(module, "нет зависимости от модуля " + inQuotes(record->module) +
                         ", которому принадлежит " + inQuotes(name));
    }
    return *record;
}

// Что объявлено для списков (D-097, D-102).
void SchemaBuilder::checkList(const RecordDescriptor& record) {
    for (const FieldDescriptor& field : record.fields.all()) {
        const FieldKind kind = field.type.kind();
        if (field.sortable && (kind == FieldKind::Reference || kind == FieldKind::Text ||
                               field.type.maxLength() > kMaxSortableLength)) {
            fail(field.module, "по полю " + inQuotes(field.name) + " в " + inQuotes(record.name) +
                                   " нельзя сортировать: это ссылка, текст или строка длиннее " +
                                   std::to_string(kMaxSortableLength));
        }
    }
    for (const TablePartDescriptor& part : record.tableParts) {
        for (const FieldDescriptor& field : part.fields.all()) {
            if (field.sortable) {
                fail(field.module, "поле " + inQuotes(field.name) + " табличной части " +
                                       inQuotes(record.name + "." + part.name) +
                                       " не может быть сортируемым: списков строк нет");
            }
        }
    }
    for (const std::string& name : record.listFields) {
        if (record.fields.find(name) == nullptr ||
            std::count(record.listFields.begin(), record.listFields.end(), name) > 1) {
            fail(record.module, "поле списка " + inQuotes(name) + " у " + inQuotes(record.name) +
                                    " не найдено или повторяется");
        }
    }
    if (record.presentation.empty()) {
        return;
    }
    const FieldDescriptor* field = record.fields.find(record.presentation);
    if (field == nullptr || !canPresent(*field)) {
        fail(record.module, "представление " + inQuotes(record.presentation) + " у " +
                                inQuotes(record.name) +
                                " должно быть полем этого Record, не ссылкой и не текстом");
    }
}

void SchemaBuilder::checkReferences(const RecordDescriptor& record, const FieldSet& fields) const {
    for (const FieldDescriptor& field : fields.all()) {
        if (field.type.kind() != FieldKind::Reference) {
            continue;
        }
        const std::string& targetName = field.type.targetRecord();
        const std::string link =
            "поле " + inQuotes(field.name) + " в " + inQuotes(record.name) + " ссылается на ";
        const auto target = std::find_if(
            records_.begin(), records_.end(),
            [&targetName](const RecordDescriptor& item) { return item.name == targetName; });
        if (target == records_.end()) {
            fail(field.module, link + "несуществующий Record " + inQuotes(targetName));
        }
        if (!canUse(field.module, target->module)) {
            fail(field.module, link + inQuotes(targetName) + ", но зависимости от модуля " +
                                   inQuotes(target->module) + " нет");
        }
    }
}

} // namespace platform::kernel
