#include "SampleModule.hpp"

#include <platform/kernel/ChangeSet.hpp>
#include <platform/kernel/ModuleEntry.hpp>

namespace platform::sample {

namespace {

constexpr kernel::FieldKey<std::string> kTitle{"title"};

class Implementation final : public SampleModule {
public:
    kernel::ModuleDescriptor descriptor() const override {
        return {"sample", {"platform"}, "Образец"};
    }

    std::vector<kernel::RecordDescriptor> records() const override {
        using kernel::FieldType;
        const kernel::FieldDescriptor title{.name = "title",
                                            .type = FieldType::string(200),
                                            .required = true,
                                            .sortable = true,
                                            .title = "Наименование"};
        return {
            // Без названия: в каталоге видно имя.
            {.name = "sample_note",
             .fields = kernel::FieldSet({{"title", FieldType::string(200), true}})},
            {.name = "sample_unit",
             .fields = kernel::FieldSet({title}),
             .listFields = {"title"},
             .title = "Единицы"},
            {.name = "sample_product",
             .fields = kernel::FieldSet({title,
                                         {.name = "unit",
                                          .type = FieldType::reference("sample_unit"),
                                          .required = true,
                                          .title = "Единица"}}),
             .listFields = {"title", "unit"},
             .presentation = "title",
             .title = "Товары"},
        };
    }

    kernel::Record create(const kernel::Schema& schema) const override {
        kernel::Record note = kernel::Record::create(schema.get("sample_note"));
        note.set(kTitle, "Заметка, которую создал модуль");
        return note;
    }

    void rename(kernel::Record& note, const std::string& title) const override {
        note.set(kTitle, title);
    }

    std::vector<kernel::ValidationError> check(const kernel::Record& record) const override {
        if (record.descriptor().module == "sample" && record.get(kTitle) == "плохое название") {
            return {{"title", "Название не нравится модулю: " + record.get(kTitle).value()}};
        }
        return {};
    }

    kernel::Uuid newId() const override { return kernel::Uuid::generateV7(); }

    void failConflict() const override { throw kernel::VersionConflict(3, 5); }
    void failOwnError() const override { throw SampleError("Ошибка модуля"); }
};

} // namespace

} // namespace platform::sample

PLATFORM_SHARED_MODULE(sample, platform::sample::Implementation)
