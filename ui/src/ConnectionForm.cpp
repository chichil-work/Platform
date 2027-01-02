#include "ConnectionForm.hpp"

#include <platform/client/CommandAddress.hpp>

#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QString>
#include <QVBoxLayout>
#include <exception>
#include <string>
#include <utility>

namespace platform::ui {

namespace {

QLineEdit* edit(const char* name, const std::string& text) {
    auto* result = new QLineEdit(QString::fromStdString(text));
    result->setObjectName(QString::fromLatin1(name));
    return result;
}

QLabel* note(const char* name) {
    auto* result = new QLabel;
    result->setObjectName(QString::fromLatin1(name));
    result->setTextFormat(Qt::PlainText);
    result->setWordWrap(true);
    result->setVisible(false);
    return result;
}

} // namespace

ConnectionForm::ConnectionForm(QWidget* parent, client::SavedConnection connection, Save save)
    : QDialog(parent), connection_(std::move(connection)), save_(std::move(save)),
      name_(edit("name", connection_.name)), host_(edit("host", connection_.host)),
      port_(edit("port", std::to_string(connection_.port))), certificate_(edit("certificate", {})),
      infobase_(edit("infobase", connection_.infobase)), warning_(note("warning")),
      error_(note("error")) {
    const bool adding = connection_.id.isNil();
    setWindowTitle(adding ? tr("Новое подключение") : tr("Подключение"));
    setModal(true);
    setMinimumWidth(460);
    certificate_->setPlaceholderText(adding ? tr("Файл server.crt сервера")
                                            : tr("Пусто — остаётся прежний"));

    auto* certificate = new QHBoxLayout;
    certificate->addWidget(certificate_);
    auto* browse = new QPushButton(tr("Обзор…"));
    browse->setAutoDefault(false);
    certificate->addWidget(browse);

    auto* fields = new QFormLayout;
    fields->addRow(tr("Название"), name_);
    fields->addRow(tr("Адрес"), host_);
    fields->addRow(tr("Порт"), port_);
    fields->addRow(tr("Сертификат"), certificate);
    fields->addRow(tr("База"), infobase_);

    auto* buttons = new QDialogButtonBox;
    auto* accepted = buttons->addButton(tr("Сохранить"), QDialogButtonBox::AcceptRole);
    accepted->setObjectName(QStringLiteral("save"));
    accepted->setDefault(true);
    buttons->addButton(tr("Отмена"), QDialogButtonBox::RejectRole);

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(fields);
    layout->addWidget(warning_);
    layout->addWidget(error_);
    layout->addWidget(buttons);

    connect(browse, &QPushButton::clicked, this, &ConnectionForm::browse);
    connect(buttons, &QDialogButtonBox::accepted, this, &ConnectionForm::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &ConnectionForm::reject);
    for (QLineEdit* part : {host_, port_, infobase_}) {
        connect(part, &QLineEdit::textChanged, this, &ConnectionForm::warnAboutDrafts);
    }
}

void ConnectionForm::accept() {
    try {
        client::SavedConnection changed = connection_;
        changed.name = name_->text().toStdString();
        changed.host = host_->text().toStdString();
        changed.port = client::parsePort(port_->text().trimmed().toStdString());
        changed.infobase = infobase_->text().toStdString();
        save_(changed, std::filesystem::path(certificate_->text().trimmed().toStdString()));
    } catch (const std::exception& error) {
        error_->setText(QString::fromUtf8(error.what()));
        error_->setVisible(true);
        adjustSize();
        return;
    }
    QDialog::accept();
}

void ConnectionForm::browse() {
    auto* files = new QFileDialog(this, tr("Сертификат сервера"), QString(),
                                  tr("Сертификаты (*.crt *.pem);;Все файлы (*)"));
    files->setAttribute(Qt::WA_DeleteOnClose);
    files->setFileMode(QFileDialog::ExistingFile);
    connect(files, &QFileDialog::fileSelected, certificate_, &QLineEdit::setText);
    files->open();
}

void ConnectionForm::warnAboutDrafts() {
    const bool moved = !connection_.id.isNil() &&
                       (host_->text().trimmed().toStdString() != connection_.host ||
                        port_->text().trimmed().toStdString() != std::to_string(connection_.port) ||
                        infobase_->text().trimmed().toStdString() != connection_.infobase);
    warning_->setText(tr("Несохранённые правки привязаны к адресу, порту и базе: после изменения "
                         "прежние не покажутся."));
    warning_->setVisible(moved);
    adjustSize();
}

} // namespace platform::ui
