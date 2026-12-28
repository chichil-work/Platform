#include <platform/kernel/Error.hpp>
#include <platform/kernel/Module.hpp>
#include <platform/kernel/PlatformModule.hpp>

#include <gtest/gtest.h>

#include <optional>
#include <string>
#include <vector>

using namespace platform::kernel;

namespace {

constexpr FieldKey<std::string> kPhone{"acme_phone"};

// Модуль заказчика (D-020): своих Record нет, только поле в пользователе и его проверка.
class AcmeModule final : public Module {
public:
    ModuleDescriptor descriptor() const override {
        return {"acme", {std::string(kPlatformModuleName)}};
    }
    std::vector<RecordDescriptor> records() const override { return {}; }
    void extend(SchemaBuilder& builder) const override {
        builder.extendRecord("acme", PlatformUser::kRecordName,
                             {{std::string(kPhone.name), FieldType::string(20)}});
        builder.extendList("acme", PlatformUser::kRecordName, {std::string(kPhone.name)});
    }
    std::vector<ValidationError> check(const Record& record) const override {
        const std::optional<std::string> phone =
            record.descriptor().name == PlatformUser::kRecordName ? record.get(kPhone)
                                                                  : std::nullopt;
        // Номер не из цифр - исключение: ошибка в самом модуле.
        if (!phone || std::stoll(*phone) > 0) {
            return {};
        }
        return {{std::string(kPhone.name), "Номер не может быть отрицательным"}};
    }
};

} // namespace

// Модуль добавляет поля в чужой Record, поэтому зависимости идут раньше зависящих.
TEST(Module, BuildsSchemaWithExtensions) {
    const PlatformModule platformModule{};
    const AcmeModule acmeModule{};
    const Schema schema = buildSchema({&platformModule, &acmeModule});
    EXPECT_NE(schema.get(PlatformUser::kRecordName)->fields.find("acme_phone"), nullptr);
    EXPECT_EQ(schema.get(PlatformUser::kRecordName)->listFields.back(), "acme_phone");
    EXPECT_THROW(buildSchema({&acmeModule, &platformModule}), KernelError);
}

// Проверка схемы: обязательные поля, а когда они заполнены - модули (D-119).
TEST(Module, ChecksRecords) {
    const PlatformModule platformModule{};
    const AcmeModule acmeModule{};
    const Schema schema = buildSchema({&platformModule, &acmeModule});
    Record user = Record::create(schema.get(PlatformUser::kRecordName));
    user.set(kPhone, "-7");
    ASSERT_EQ(schema.check(user).size(), 1U);
    EXPECT_EQ(schema.check(user)[0].path, "name");
    user.set(PlatformUser::kName, "Иванов");
    ASSERT_EQ(schema.check(user).size(), 1U);
    EXPECT_EQ(schema.check(user)[0].path, "acme_phone");
    user.set(kPhone, "+7");
    EXPECT_TRUE(schema.check(user).empty());

    user.set(kPhone, "нет");
    try {
        schema.check(user);
        FAIL() << "ошибка модуля не замечена";
    } catch (const ModuleError& error) {
        EXPECT_EQ(error.module(), "acme");
        EXPECT_NE(std::string(error.what()).find(user.id().toString()), std::string::npos);
    }
}
