#include <platform/kernel/DateTime.hpp>
#include <platform/kernel/PlatformModule.hpp>
#include <platform/kernel/Record.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/storage/ModuleEntry.hpp>

#include <string>
#include <utility>
#include <vector>

// Общая часть - в своей библиотеке, kernel/tests/sample.
extern "C" const platform::kernel::Module* platform_shared_module_sample();

namespace platform::sample {

namespace {

// Постоянные id: по первой записи сервер узнаёт, что демо-данные уже добавлены.
constexpr kernel::Uuid kUnitId(kernel::Uuid::Bytes{0, 0, 0, 0, 0, 0, 0x70, 0, 0x80, 0, 0, 0, 0, 0,
                                                   0, 1});
constexpr kernel::Uuid kProductId(kernel::Uuid::Bytes{0, 0, 0, 0, 0, 0, 0x70, 0, 0x80, 0, 0, 0, 0,
                                                      0, 0, 2});

// Серверная часть маленького модуля для тестов платформы.
class SampleServerModule final : public storage::ServerModule {
public:
    const kernel::Module& shared() const override { return *platform_shared_module_sample(); }

    storage::ModuleUpdates updates() const override { return {"sample", 1, {}}; }

    // Единица, товар и его правка другим пользователем.
    std::vector<storage::AuthoredCommit> demoData(const kernel::Schema& schema) const override {
        std::vector<storage::AuthoredCommit> commits;
        const auto save = [&commits](const kernel::Uuid& user, kernel::Record& record) {
            storage::AuthoredCommit step{user, {kernel::Uuid::generateV7()}};
            step.commit.changes.push_back(record.collectChanges());
            record.acceptChanges({record.version() + 1, user, kernel::DateTime::now()});
            commits.push_back(std::move(step));
        };
        kernel::Record unit = kernel::Record::create(schema.get("sample_unit"), kUnitId);
        unit.set("title", std::string("шт"));
        save(kernel::kAdministratorUserId, unit);
        kernel::Record product = kernel::Record::create(schema.get("sample_product"), kProductId);
        product.set("title", std::string("Болт"));
        product.set("unit", unit.id());
        save(kernel::kAdministratorUserId, product);
        product.set("title", std::string("Болт М8"));
        save(kernel::kRegularUserId, product);
        return commits;
    }
};

} // namespace

} // namespace platform::sample

PLATFORM_SERVER_MODULE(sample, platform::sample::SampleServerModule)
