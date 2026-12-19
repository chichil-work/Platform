#pragma once

#include <platform/kernel/Uuid.hpp>
#include <platform/storage/DatabaseServer.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <memory>
#include <string>
#include <utility>

namespace platform::storage::test {

inline std::string uniqueDatabaseName() {
    std::string id = kernel::Uuid::generateV7().toString();
    id.erase(std::remove(id.begin(), id.end(), '-'), id.end());
    return "platform_test_" + id;
}

// Тесты с настоящим PostgreSQL. Без PLATFORM_TEST_POSTGRES пропускаются.
class DatabaseTest : public ::testing::Test {
protected:
    void SetUp() override {
        const char* address = std::getenv("PLATFORM_TEST_POSTGRES");
        if (address == nullptr) {
            GTEST_SKIP() << "не задана переменная PLATFORM_TEST_POSTGRES";
        }
        address_ = address;
    }

    std::unique_ptr<DatabaseServer> server() const {
        return DatabaseServer::create(DatabaseEngine::PostgreSql, address_);
    }

private:
    std::string address_;
};

// Новая база, которая удаляется вместе с объектом. Подключения к ней нужно закрыть раньше.
// С переменной PLATFORM_TEST_KEEP_DATABASES остаётся, чтобы посмотреть её в psql.
class TemporaryDatabase {
public:
    // С templateDatabase - копия шаблона.
    explicit TemporaryDatabase(std::unique_ptr<DatabaseServer> server,
                               const std::string& templateDatabase = {})
        : server_(std::move(server)), name_(uniqueDatabaseName()) {
        server_->createDatabase(name_, templateDatabase);
    }
    TemporaryDatabase(const TemporaryDatabase&) = delete;
    TemporaryDatabase& operator=(const TemporaryDatabase&) = delete;
    ~TemporaryDatabase() {
        if (std::getenv("PLATFORM_TEST_KEEP_DATABASES") != nullptr) {
            std::cout << "База оставлена: " << name_ << '\n';
            return;
        }
        try {
            server_->dropDatabase(name_);
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
        }
    }

    const std::string& name() const noexcept { return name_; }
    std::unique_ptr<Connection> connect() const { return server_->connect(name_); }

private:
    std::unique_ptr<DatabaseServer> server_;
    std::string name_;
};

} // namespace platform::storage::test
