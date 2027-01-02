#pragma once

#include <platform/client/ClientSession.hpp>

#include <QDialog>
#include <QString>
#include <QStringList>

class QCloseEvent;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;

namespace platform::ui {

// Окно входа, потери связи, повторного пароля и перезапуска: одно, вид зависит от состояния.
class SessionDialog : public QDialog {
    Q_OBJECT

public:
    explicit SessionDialog(QWidget* parent = nullptr);

    // draftsKept - несохранённые правки есть на этом компьютере. В Online окно не нужно.
    void showState(client::SessionState state, bool wasSignedIn, const QString& message,
                   bool draftsKept);
    void setLogin(const QString& login);
    void clearPassword();
    // Окно выбирает подключение из списка (D-155): строка списка видна до первого входа.
    // current - выбранная строка, -1 - список пуст.
    void showConnections(const QStringList& names, int current);
    // Esc: из окна входа - выход, остальные им не закрываются, чтобы не выйти случайно.
    void reject() override;

Q_SIGNALS:
    void signInRequested(const QString& login, const QString& password);
    void restartRequested();
    void exitRequested();
    void connectionChosen(int index);
    void addRequested();
    void editRequested();
    void removeRequested();

protected:
    // Крестик и Alt+F4 - выход из программы из любого вида окна.
    void closeEvent(QCloseEvent* event) override;

private:
    void submit();
    // Доступность списка и кнопок.
    void updateConnections();

    QLabel* message_;
    QWidget* connectionRow_;
    QComboBox* connections_;
    QPushButton* edit_;
    QPushButton* remove_;
    QLabel* loginLabel_;
    QLineEdit* login_;
    QLabel* passwordLabel_;
    QLineEdit* password_;
    QPushButton* primary_;
    QPushButton* exit_;
    client::SessionState state_ = client::SessionState::SignedOut;
    bool wasSignedIn_ = false;
    // Подключение берётся из списка, а не из аргументов.
    bool listed_ = false;
};

} // namespace platform::ui
