#include "CommitChanges.hpp"

#include "ConnectionPool.hpp"
#include "InfobaseTest.hpp"
#include <platform/kernel/PlatformModule.hpp>
#include <platform/kernel/Record.hpp>
#include <platform/storage/ServerModule.hpp>

#include <gtest/gtest.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <future>
#include <latch>
#include <string>
#include <vector>

using platform::kernel::Commit;
using platform::kernel::FieldType;
using platform::kernel::kAdministratorUserId;
using platform::kernel::Record;
using platform::kernel::Schema;
using platform::kernel::Uuid;
using platform::server::commitChanges;
using platform::server::Configuration;
using platform::server::ConnectionPool;
using platform::server::InfobaseManager;
using platform::server::test::InfobaseTest;

namespace {

// Ищет по названию и по коду, каждый следующий вызов - в обратном порядке. Первые два вызова
// дожидаются друг друга между поисками, поэтому встают намертво.
class CrossingModule final : public platform::storage::ServerModule {
public:
    const platform::kernel::Module& shared() const override { return shared_; }
    platform::storage::ModuleUpdates updates() const override { return {"trade", 1, {}}; }
    std::vector<platform::kernel::ValidationError>
    afterSave(const platform::storage::AfterSave& event) const override {
        const std::size_t call = calls_++;
        const std::array<const char*, 2> fields = {"title", "code"};
        event.records.findByText("trade_product", fields[call % 2], "Болт");
        if (call < 2) {
            bothStarted_.arrive_and_wait();
        }
        event.records.findByText("trade_product", fields[(call + 1) % 2], "Болт");
        return {};
    }
    std::size_t calls() const { return calls_; }

private:
    class Shared final : public platform::kernel::Module {
    public:
        platform::kernel::ModuleDescriptor descriptor() const override {
            return {"trade", {"platform"}};
        }
        std::vector<platform::kernel::RecordDescriptor> records() const override { return {}; }
    };
    Shared shared_;
    mutable std::atomic<std::size_t> calls_ = 0;
    mutable std::latch bothStarted_{2};
};

} // namespace

// Пакеты, которые ждут друг друга, сохраняются оба: отменённый СУБД сервер повторяет сам.
TEST_F(InfobaseTest, DeadlockedCommitIsRepeated) {
    const Schema schema =
        productSchema({{"title", FieldType::text()}, {"code", FieldType::text()}});
    InfobaseManager databases = manager(schema);
    databases.create(name_);
    const CrossingModule module;
    const Configuration configuration{.schema = schema, .modules = {}, .handlers = {&module}};
    ConnectionPool pool([this] { return server()->connect("infobase_" + name_); }, 2);

    const auto save = [&] {
        Record product = Record::create(schema.get("trade_product"));
        product.set("title", std::string("Болт"));
        return commitChanges(pool, configuration, kAdministratorUserId,
                             Commit{Uuid::generateV7(), {product.collectChanges()}}, {})
            .at(0)
            .version;
    };
    auto first = std::async(std::launch::async, save);
    auto second = std::async(std::launch::async, save);
    EXPECT_EQ(first.get(), 1);
    EXPECT_EQ(second.get(), 1);
    EXPECT_EQ(module.calls(), 3U);
    EXPECT_EQ(query(name_, "SELECT count(*) FROM trade_product"), "2");
}
