#include <platform/kernel/PlatformModule.hpp>

#include <gtest/gtest.h>

#include <string>
#include <utility>
#include <vector>

using namespace platform::kernel;

TEST(PlatformModule, DescribesUsers) {
    SchemaBuilder builder;
    addModule(builder, PlatformModule());
    const Schema schema = std::move(builder).build();

    const auto user = schema.get(PlatformUser::kRecordName);
    EXPECT_EQ(user->module, kPlatformModuleName);
    const auto* name = user->fields.find(PlatformUser::kName.name);
    ASSERT_NE(name, nullptr);
    EXPECT_TRUE(name->required);
    EXPECT_EQ(name->type, FieldType::string(100));
    const auto* login = user->fields.find(PlatformUser::kLogin.name);
    ASSERT_NE(login, nullptr);
    EXPECT_FALSE(login->required);
}

// Эти id попадут в базы заказчиков: менять их нельзя.
TEST(PlatformModule, BuiltinUserIdsAreFixed) {
    EXPECT_EQ(kAdministratorUserId.toString(), "00000000-0000-8000-8000-000000000001");
    EXPECT_EQ(kRegularUserId.toString(), "00000000-0000-8000-8000-000000000002");
    EXPECT_EQ(kSystemUserId.toString(), "00000000-0000-8000-8000-000000000003");
    EXPECT_EQ(kInfobaseAdministratorRoleId.toString(), "00000000-0000-8000-8000-000000000101");

    EXPECT_EQ(builtinUsers()[0].id, kAdministratorUserId);
    EXPECT_EQ(builtinUsers()[1].id, kRegularUserId);
    EXPECT_EQ(builtinUsers()[2].id, kSystemUserId);
    for (const BuiltinUser& user : builtinUsers()) {
        EXPECT_FALSE(user.name.empty());
        EXPECT_FALSE(user.login.empty());
        EXPECT_TRUE(isBuiltinUser(user.id));
    }
    EXPECT_FALSE(isBuiltinUser(Uuid{}));
    EXPECT_FALSE(isBuiltinUser(Uuid::generateV7()));
}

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

TEST(PlatformModule, CustomerModuleExtendsUsers) {
    const PlatformModule platformModule{};
    const AcmeModule acmeModule{};
    const Schema schema = buildSchema({&platformModule, &acmeModule});
    const auto user = schema.get(PlatformUser::kRecordName);
    EXPECT_NE(user->fields.find("acme_phone"), nullptr);
}
