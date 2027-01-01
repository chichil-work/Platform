#pragma once

#include <platform/client/ClientSession.hpp>

#include <QDialog>
#include <QString>

class QCloseEvent;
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
    // Esc и крестик: из окна входа - выход, остальные так не закрываются.
    void reject() override;

Q_SIGNALS:
    void signInRequested(const QString& login, const QString& password);
    void restartRequested();
    void exitRequested();

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void submit();

    QLabel* message_;
    QLabel* loginLabel_;
    QLineEdit* login_;
    QLabel* passwordLabel_;
    QLineEdit* password_;
    QPushButton* primary_;
    QPushButton* exit_;
    client::SessionState state_ = client::SessionState::SignedOut;
    bool wasSignedIn_ = false;
};

} // namespace platform::ui
