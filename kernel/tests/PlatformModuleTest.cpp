#include <platform/kernel/PlatformModule.hpp>

#include <gtest/gtest.h>

using namespace platform::kernel;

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
