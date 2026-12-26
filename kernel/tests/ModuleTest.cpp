#include <platform/kernel/Error.hpp>
#include <platform/kernel/Module.hpp>
#include <platform/kernel/PlatformModule.hpp>

#include <gtest/gtest.h>

#include <string>
#include <vector>

using namespace platform::kernel;

namespace {

// Модуль заказчика (D-020): своих Record нет, только поле в пользователе.
class AcmeModule final : public Module {
public:
    ModuleDescriptor descriptor() const override {
        return {"acme", {std::string(kPlatformModuleName)}};
    }
    std::vector<RecordDescriptor> records() const override { return {}; }
    void extend(SchemaBuilder& builder) const override {
        builder.extendRecord("acme", PlatformUser::kRecordName,
                             {{"acme_phone", FieldType::string(20)}});
    }
};

} // namespace

// Модуль добавляет поля в чужой Record, поэтому зависимости идут раньше зависящих.
TEST(Module, BuildsSchemaWithExtensions) {
    const PlatformModule platformModule{};
    const AcmeModule acmeModule{};
    const Schema schema = buildSchema({&platformModule, &acmeModule});
    EXPECT_NE(schema.get(PlatformUser::kRecordName)->fields.find("acme_phone"), nullptr);
    EXPECT_THROW(buildSchema({&acmeModule, &platformModule}), KernelError);
}
