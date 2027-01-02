#include "SessionDialog.hpp"

#include <QCloseEvent>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

namespace platform::ui {

using client::SessionState;

SessionDialog::SessionDialog(QWidget* parent)
    : QDialog(parent), message_(new QLabel), connectionRow_(new QWidget),
      connections_(new QComboBox), edit_(new QPushButton(tr("Изменить"))),
      remove_(new QPushButton(tr("Удалить"))), loginLabel_(new QLabel(tr("Логин"))),
      login_(new QLineEdit), passwordLabel_(new QLabel(tr("Пароль"))), password_(new QLineEdit),
      primary_(new QPushButton), exit_(new QPushButton(tr("Выйти"))) {
    setModal(true);
    setMinimumWidth(420);
    message_->setObjectName(QStringLiteral("message"));
    message_->setTextFormat(Qt::PlainText);
    message_->setWordWrap(true);
    login_->setObjectName(QStringLiteral("login"));
    password_->setObjectName(QStringLiteral("password"));
    password_->setEchoMode(QLineEdit::Password);
    primary_->setObjectName(QStringLiteral("primary"));
    primary_->setDefault(true);
    exit_->setObjectName(QStringLiteral("exit"));
    exit_->setAutoDefault(false);

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(message_);
    connections_->setObjectName(QStringLiteral("connections"));
    // Название видно целиком, а не по ширине пустого списка.
    connections_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    connections_->setMinimumContentsLength(24);
    auto* add = new QPushButton(tr("Добавить"));
    add->setObjectName(QStringLiteral("add"));
    edit_->setObjectName(QStringLiteral("edit"));
    remove_->setObjectName(QStringLiteral("remove"));
    auto* row = new QHBoxLayout(connectionRow_);
    row->setContentsMargins(0, 0, 0, 0);
    row->addWidget(new QLabel(tr("Подключение")));
    row->addWidget(connections_, 1);
    for (QPushButton* button : {add, edit_, remove_}) {
        button->setAutoDefault(false);
        row->addWidget(button);
    }
    connectionRow_->setVisible(false);
    layout->addWidget(connectionRow_);
    connect(connections_, &QComboBox::currentIndexChanged, this,
            [this](int index) { Q_EMIT connectionChosen(index); });
    connect(add, &QPushButton::clicked, this, [this] { Q_EMIT addRequested(); });
    connect(edit_, &QPushButton::clicked, this, [this] { Q_EMIT editRequested(); });
    connect(remove_, &QPushButton::clicked, this, [this] { Q_EMIT removeRequested(); });
    auto* fields = new QFormLayout;
    fields->addRow(loginLabel_, login_);
    fields->addRow(passwordLabel_, password_);
    layout->addLayout(fields);
    auto* buttons = new QHBoxLayout;
    buttons->addStretch();
    buttons->addWidget(primary_);
    buttons->addWidget(exit_);
    layout->addLayout(buttons);

    connect(primary_, &QPushButton::clicked, this, &SessionDialog::submit);
    connect(exit_, &QPushButton::clicked, this, [this] { Q_EMIT exitRequested(); });
}

void SessionDialog::showState(SessionState state, bool wasSignedIn, const QString& message,
                              bool draftsKept) {
    state_ = state;
    wasSignedIn_ = wasSignedIn;
    if (state == SessionState::Online) {
        password_->clear();
        hide();
        return;
    }
    QString title = tr("Вход");
    QString text = message;
    QString action = tr("Войти");
    bool asks = true;
    switch (state) {
    case SessionState::SigningIn:
        text = tr("Подключаемся…");
        break;
    case SessionState::Reconnecting:
        title = tr("Нет связи с сервером");
        text = message + QStringLiteral("\n") + tr("Подключаемся заново.");
        if (draftsKept) {
            text += QStringLiteral(" ") + tr("Правки сохранены на этом компьютере.");
        }
        asks = false;
        action.clear();
        break;
    case SessionState::PasswordNeeded:
        title = tr("Нужен пароль");
        break;
    case SessionState::RestartNeeded:
        title = tr("Нужна новая версия");
        asks = false;
        action = tr("Перезапустить");
        break;
    default:
        break;
    }
    setWindowTitle(title);
    message_->setText(text);
    message_->setVisible(!text.isEmpty());
    for (QWidget* field :
         {static_cast<QWidget*>(loginLabel_), static_cast<QWidget*>(login_),
          static_cast<QWidget*>(passwordLabel_), static_cast<QWidget*>(password_)}) {
        field->setVisible(asks);
    }
    const bool busy = state == SessionState::SigningIn;
    // После входа продолжить может только тот же пользователь.
    login_->setReadOnly(wasSignedIn || busy);
    password_->setReadOnly(busy);
    primary_->setVisible(!action.isEmpty());
    primary_->setText(action);
    updateConnections();
    adjustSize();
    show();
    if (asks && !busy) {
        (login_->text().isEmpty() ? login_ : password_)->setFocus();
        password_->selectAll();
    }
}

void SessionDialog::clearPassword() {
    password_->clear();
}

void SessionDialog::showConnections(const QStringList& names, int current) {
    listed_ = true;
    const QSignalBlocker quiet(connections_);
    connections_->clear();
    connections_->addItems(names);
    connections_->setCurrentIndex(current);
    updateConnections();
}

void SessionDialog::updateConnections() {
    const bool shown = listed_ && !wasSignedIn_ &&
                       (state_ == SessionState::SignedOut || state_ == SessionState::SigningIn);
    connectionRow_->setVisible(shown);
    connectionRow_->setEnabled(state_ == SessionState::SignedOut);
    const bool chosen = connections_->currentIndex() >= 0;
    edit_->setEnabled(chosen);
    remove_->setEnabled(chosen);
    primary_->setEnabled(state_ != SessionState::SigningIn && (!shown || chosen));
}

void SessionDialog::setLogin(const QString& login) {
    login_->setText(login);
}

void SessionDialog::reject() {
    if (!wasSignedIn_ && (state_ == SessionState::SignedOut || state_ == SessionState::SigningIn)) {
        Q_EMIT exitRequested();
    }
}

void SessionDialog::closeEvent(QCloseEvent* event) {
    // Окно не закрывается само: его прячет конец программы. Несохранённое остаётся в черновиках.
    event->ignore();
    Q_EMIT exitRequested();
}

void SessionDialog::submit() {
    if (state_ == SessionState::RestartNeeded) {
        Q_EMIT restartRequested();
    } else if (!login_->text().isEmpty()) {
        Q_EMIT signInRequested(login_->text(), password_->text());
    }
}

} // namespace platform::ui
