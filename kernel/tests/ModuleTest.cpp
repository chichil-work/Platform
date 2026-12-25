#include <platform/kernel/Error.hpp>
#include <platform/kernel/Module.hpp>
#include <platform/kernel/PlatformModule.hpp>

#include <gtest/gtest.h>

#include <cstddef>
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

// Списки модулей собирает CMake в любом порядке, зависимости раньше зависящих они ставят сами
// (D-058).
TEST(Module, BuildsSchemaInDependencyOrder) {
    // acme, trade, platform, reports.
    EXPECT_EQ(dependencyOrder({{"acme", {"trade", "platform"}},
                               {"trade", {"platform"}},
                               {"platform"},
                               {"reports", {"platform"}}}),
              (std::vector<std::size_t>{2, 1, 0, 3}));
    EXPECT_THROW(dependencyOrder({{"platform"}, {"lonely", {"missing"}}}), KernelError);
    EXPECT_THROW(dependencyOrder({{"platform"}, {"first", {"second"}}, {"second", {"first"}}}),
                 KernelError);

    const PlatformModule platformModule{};
    const AcmeModule acmeModule{};
    const Schema schema = buildSchema({&platformModule, &acmeModule});
    EXPECT_NE(schema.get(PlatformUser::kRecordName)->fields.find("acme_phone"), nullptr);
}
