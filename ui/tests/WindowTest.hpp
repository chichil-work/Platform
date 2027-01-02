#pragma once

#include "Desktop.hpp"
#include "InfobaseTest.hpp"
#include "RunningServer.hpp"
#include "SampleModules.hpp"
#include "Waiting.hpp"
#include <platform/kernel/Record.hpp>
#include <platform/kernel/Value.hpp>

#include <gtest/gtest.h>

#include <QLineEdit>
#include <QPushButton>
#include <QString>
#include <memory>
#include <string>

namespace platform::ui::test {

// Окна вместе с сервером: база с модулем sample, пароль администратора - «секрет».
class WindowTest : public server::test::InfobaseTest {
protected:
    void SetUp() override {
        InfobaseTest::SetUp();
        if (IsSkipped()) {
            return;
        }
        databases_ = std::make_unique<server::InfobaseManager>(sampleManager());
        databases_->create(name_);
        databases_->setPassword(name_, "admin", "секрет");
        server_ =
            std::make_unique<server::test::RunningServer>(sampleManager(), databases_->openAll(1));
    }

    void TearDown() override {
        // Пока сервер подключён к базе, её не удалить.
        server_.reset();
        InfobaseTest::TearDown();
    }

    server::InfobaseManager sampleManager() {
        return manager(server::configurationOf(server::test::sampleModules().modules));
    }

    static void enter(Desktop& desktop, const QString& password) {
        desktop.dialog().findChild<QLineEdit*>(QStringLiteral("password"))->setText(password);
        desktop.dialog().findChild<QPushButton*>(QStringLiteral("primary"))->click();
    }

    static bool reaches(Desktop& desktop, client::SessionState state) {
        return waitFor([&] { return desktop.state() == state; });
    }

    static client::Workspace& workspace(Desktop& desktop) { return desktop.session().workspace(); }

    static void rename(Desktop& desktop, const client::RecordKey& key, const std::string& title) {
        workspace(desktop).edit(
            key, [&title](kernel::Record& record) { record.set("title", kernel::Value(title)); });
    }

    static void save(Desktop& desktop, const client::RecordKey& key) {
        bool saved = false;
        workspace(desktop).save(key, [&saved](client::Result<protocol::SavedRecord> answer) {
            EXPECT_NO_THROW(answer.get());
            saved = true;
        });
        ASSERT_TRUE(waitFor([&saved] { return saved; }));
    }

    std::unique_ptr<server::InfobaseManager> databases_;
    std::unique_ptr<server::test::RunningServer> server_;
};

} // namespace platform::ui::test
