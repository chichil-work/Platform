#include "SampleModule.hpp"

#include <platform/kernel/ChangeSet.hpp>
#include <platform/kernel/ModuleEntry.hpp>

namespace platform::sample {

namespace {

constexpr kernel::FieldKey<std::string> kTitle{"title"};

class Implementation final : public SampleModule {
public:
    kernel::ModuleDescriptor descriptor() const override { return {"sample"}; }

    std::vector<kernel::RecordDescriptor> records() const override {
        return {{.name = "sample_note",
                 .fields = kernel::FieldSet({{"title", kernel::FieldType::string(100), true}})}};
    }

    kernel::Record create(const kernel::Schema& schema) const override {
        kernel::Record note = kernel::Record::create(schema.get("sample_note"));
        note.set(kTitle, "Заметка, которую создал модуль");
        return note;
    }

    void rename(kernel::Record& note, const std::string& title) const override {
        note.set(kTitle, title);
    }

    std::vector<kernel::ValidationError> check(const kernel::Record& note) const override {
        std::vector<kernel::ValidationError> errors = note.validate();
        errors.push_back({"title", "Заголовок не нравится модулю: " + note.get(kTitle).value()});
        return errors;
    }

    kernel::Uuid newId() const override { return kernel::Uuid::generateV7(); }

    void failConflict() const override { throw kernel::VersionConflict(3, 5); }
    void failOwnError() const override { throw SampleError("Ошибка модуля"); }
};

} // namespace

} // namespace platform::sample

PLATFORM_SHARED_MODULE(sample, platform::sample::Implementation)
