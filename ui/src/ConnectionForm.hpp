#pragma once

#include <platform/client/ConnectionList.hpp>

#include <QDialog>
#include <filesystem>
#include <functional>

class QLabel;
class QLineEdit;

namespace platform::ui {

// Название, адрес, порт, сертификат и база одного подключения. Проверяет значения тот, кто
// сохраняет.
class ConnectionForm : public QDialog {
    Q_OBJECT

public:
    // certificate пуст - остаётся прежний. Бросает - ошибка видна в форме, и форма не закрывается.
    using Save = std::function<void(const client::SavedConnection& connection,
                                    const std::filesystem::path& certificate)>;

    // connection с нулевым id - новое подключение.
    ConnectionForm(QWidget* parent, client::SavedConnection connection, Save save);

    void accept() override;

private:
    void browse();
    // Черновики привязаны к адресу, порту и базе.
    void warnAboutDrafts();

    const client::SavedConnection connection_;
    const Save save_;
    QLineEdit* name_;
    QLineEdit* host_;
    QLineEdit* port_;
    QLineEdit* certificate_;
    QLineEdit* infobase_;
    QLabel* warning_;
    QLabel* error_;
};

} // namespace platform::ui
