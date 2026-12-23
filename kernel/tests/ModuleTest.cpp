#include <platform/kernel/Error.hpp>
#include <platform/kernel/Module.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <vector>

using platform::kernel::dependencyOrder;
using platform::kernel::KernelError;

// Списки модулей собирает CMake в любом порядке, зависимости раньше зависящих они ставят сами
// (D-058).
TEST(Module, OrdersByDependencies) {
    // acme, trade, platform, reports.
    EXPECT_EQ(dependencyOrder({{"acme", {"trade", "platform"}},
                               {"trade", {"platform"}},
                               {"platform"},
                               {"reports", {"platform"}}}),
              (std::vector<std::size_t>{2, 1, 0, 3}));

    EXPECT_THROW(dependencyOrder({{"platform"}, {"lonely", {"missing"}}}), KernelError);
    EXPECT_THROW(dependencyOrder({{"platform"}, {"first", {"second"}}, {"second", {"first"}}}),
                 KernelError);
}
