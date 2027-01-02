#include "Desktop.hpp"

#include "ConnectionForm.hpp"
#include "QtExecutor.hpp"
#include <platform/client/RestartCode.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/Version.hpp>

#include <QMessageBox>
#include <QPushButton>
#include <QStringList>
#include <algorithm>
#include <cstddef>
#include <exception>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace platform::ui {

namespace {

// Названия Record этих записей через запятую.
QString titles(const kernel::Schema& schema, const std::vector<client::RecordKey>& records) {
    QStringList names;
    for (const client::RecordKey& key : records) {
        const std::shared_ptr<const kernel::RecordDescriptor> record = schema.find(key.record);
        names += QString::fromStdString(record == nullptr || record->title.empty() ? key.record
                                                                                   : record->title);
    }
    return names.join(QStringLiteral(", "));
}

} // namespace

Desktop::Desktop(const DesktopOptions& options, LoadedForms loaded, std::function<void(int)> finish)
    : options_(options), loaded_(std::move(loaded)), finish_(std::move(finish)),
      window_(kernel::version()), dialog_(&window_) {
    connect(&dialog_, &SessionDialog::signInRequested, this, &Desktop::signIn);
    connect(&dialog_, &SessionDialog::restartRequested, this,
            [this] { finish_(client::kRestartCode); });
    connect(&dialog_, &SessionDialog::exitRequested, this, [this] { finish_(0); });
    if (options_.connections.empty()) {
        dialog_.setLogin(QString::fromStdString(options_.login));
        createSession(options_.address, options_.infobase);
        return;
    }
    list_.emplace(options_.connections);
    connect(&dialog_, &SessionDialog::connectionChosen, this, &Desktop::choose);
    connect(&dialog_, &SessionDialog::addRequested, this,
            [this] { openForm(client::SavedConnection()); });
    connect(&dialog_, &SessionDialog::editRequested, this,
            [this] { openForm(saved_.at(static_cast<std::size_t>(current_))); });
    connect(&dialog_, &SessionDialog::removeRequested, this, &Desktop::confirmRemoval);
}

Desktop::~Desktop() {
    // Раньше session_, на которое она ссылается.
    delete area_;
}

void Desktop::start() {
    if (list_) {
        reload(list_->selected());
    } else {
        update();
    }
}

client::SessionState Desktop::state() const noexcept {
    return session_ ? session_->state() : client::SessionState::SignedOut;
}

void Desktop::signIn(const QString& login, const QString& password) {
    login_ = login.toStdString();
    // До первого входа на каждую попытку - новое рабочее место: подключение могли сменить.
    if (list_ && !(session_ && session_->wasSignedIn())) {
        const client::SavedConnection& chosen = saved_.at(static_cast<std::size_t>(current_));
        createSession(list_->address(chosen), chosen.infobase);
    }
    session_->signIn(login_, password.toStdString());
}

void Desktop::createSession(const client::ServerAddress& address, const std::string& infobase) {
    session_.reset();
    context_ = std::make_unique<QObject>();
    infobase_ = QString::fromStdString(infobase);
    session_ = std::make_unique<client::ClientSession>(
        address, infobase, client::schemaFrom(loaded_.modules), options_.drafts,
        qtExecutor(*context_, [this](const std::string& error) { window_.addWarning(error); }),
        [this] { update(); }, options_.timeouts);
    session_->watchRecords([this](const std::set<std::string>& records) {
        if (area_ != nullptr) {
            area_->recordsChanged(records);
        }
    });
    session_->watchForms([this] {
        if (area_ != nullptr) {
            area_->refresh();
            const std::string notice = session_->takeFormsNotice();
            if (!notice.empty()) {
                window_.showMessage(QString::fromStdString(notice));
            }
        }
    });
}

void Desktop::reload(std::optional<kernel::Uuid> chosen) {
    const client::ConnectionList::Loaded loaded = list_->load();
    saved_ = loaded.connections;
    QStringList names;
    int index = saved_.empty() ? -1 : 0;
    for (std::size_t i = 0; i < saved_.size(); ++i) {
        names += QString::fromStdString(saved_[i].name);
        if (chosen && saved_[i].id == *chosen) {
            index = static_cast<int>(i);
        }
    }
    dialog_.showConnections(names, index);
    choose(index);
    QStringList notes;
    for (const std::string& problem : loaded.problems) {
        notes += QString::fromStdString(problem);
    }
    if (saved_.empty()) {
        notes += tr("Добавьте подключение.");
    }
    notice_ = notes.join(QStringLiteral("\n"));
    update();
}

void Desktop::choose(int index) {
    current_ = index;
    // Причина прежней неудачи и пароль - от другого подключения.
    session_.reset();
    notice_.clear();
    dialog_.clearPassword();
    dialog_.setLogin(
        index < 0 ? QString()
                  : QString::fromStdString(saved_.at(static_cast<std::size_t>(index)).login));
    update();
}

void Desktop::openForm(client::SavedConnection connection) {
    auto* form = new ConnectionForm(
        &dialog_, std::move(connection),
        [this](const client::SavedConnection& changed, const std::filesystem::path& certificate) {
            const kernel::Uuid id = list_->save(changed, certificate);
            reload(id);
        });
    form->setAttribute(Qt::WA_DeleteOnClose);
    form->open();
}

void Desktop::confirmRemoval() {
    const client::SavedConnection& chosen = saved_.at(static_cast<std::size_t>(current_));
    auto* question = new QMessageBox(
        QMessageBox::Question, tr("Удалить подключение"),
        tr("Удалить подключение «%1»? Несохранённые правки останутся на этом компьютере.")
            .arg(QString::fromStdString(chosen.name)),
        QMessageBox::NoButton, &dialog_);
    question->setTextFormat(Qt::PlainText);
    QPushButton* remove = question->addButton(tr("Удалить"), QMessageBox::DestructiveRole);
    remove->setObjectName(QStringLiteral("confirm"));
    question->addButton(tr("Отмена"), QMessageBox::RejectRole);
    question->setAttribute(Qt::WA_DeleteOnClose);
    connect(remove, &QPushButton::clicked, this, [this, id = chosen.id] {
        try {
            list_->remove(id);
            reload(std::nullopt);
        } catch (const std::exception& error) {
            notice_ = QString::fromUtf8(error.what());
            update();
        }
    });
    question->open();
}

void Desktop::remember() {
    if (!list_) {
        return;
    }
    client::SavedConnection used = saved_.at(static_cast<std::size_t>(current_));
    used.login = login_;
    try {
        list_->save(used);
        list_->select(used.id);
    } catch (const std::exception& error) {
        window_.addWarning(
            tr("Подключение не запомнено. %1").arg(QString::fromUtf8(error.what())).toStdString());
    }
}

void Desktop::update() {
    using client::SessionState;
    if (!session_) {
        dialog_.showState(SessionState::SignedOut, false, notice_, false);
        return;
    }
    SessionState state = session_->state();
    const bool draftsKept = !options_.drafts.empty() && session_->draftsProblem().empty();
    if (!session_->draftsProblem().empty() && !draftsWarned_) {
        draftsWarned_ = true;
        window_.addWarning(tr("Несохранённое не записывается на диск и при выходе пропадёт. %1")
                               .arg(QString::fromStdString(session_->draftsProblem()))
                               .toStdString());
    }
    if (session_->wasSignedIn()) {
        window_.setWindowTitle(QStringLiteral("Platform — %1 — %2")
                                   .arg(infobase_, QString::fromStdString(session_->userName())));
        window_.showLink(state == SessionState::Online ? tr("Связь есть") : tr("Нет связи"));
        if (!filled_) {
            fill();
            remember();
        }
        window_.show();
        if (state == SessionState::Online && shownState_ != SessionState::Online) {
            area_->online();
        }
    }
    shownState_ = state;
    QString message = QString::fromStdString(session_->message());
    if (state == SessionState::RestartNeeded && session_->wasSignedIn()) {
        message = tr("Сервер обновили или изменили модули базы. %1").arg(message);
    }
    // Сервер другой версии из списка не закрывает список: можно выбрать другой (D-155).
    if (state == SessionState::RestartNeeded && !session_->wasSignedIn() && list_) {
        state = SessionState::SignedOut;
    }
    dialog_.showState(state, session_->wasSignedIn(), message, draftsKept);
}

void Desktop::fill() {
    filled_ = true;
    client::Workspace& workspace = session_->workspace();
    const std::vector<kernel::ModuleDescriptor>& modules = workspace.schema().modules();
    const auto inInfobase = [&modules](const std::string& name) {
        return std::any_of(
            modules.begin(), modules.end(),
            [&name](const kernel::ModuleDescriptor& module) { return module.name == name; });
    };
    for (const ModuleForm& module : loaded_.forms) {
        if (inInfobase(module.module)) {
            window_.addModuleElement(module.module, *module.forms);
        }
    }
    for (const ModuleProblem& problem : loaded_.problems) {
        if (inInfobase(problem.module)) {
            window_.addWarning(problem.text);
        }
    }
    const client::RecoveredDrafts& recovered = workspace.recovered();
    if (!recovered.edited.empty()) {
        window_.addNote(tr("Осталось с прошлого запуска несохранённым: %1")
                            .arg(titles(workspace.schema(), recovered.edited)));
    }
    if (!recovered.saved.empty()) {
        window_.addNote(tr("Сохранено в конце прошлого запуска: %1")
                            .arg(titles(workspace.schema(), recovered.saved)));
    }
    for (const std::string& problem : recovered.problems) {
        window_.addWarning(problem);
    }
    area_ = new WorkArea(*session_);
    connect(area_, &WorkArea::message, &window_, &MainWindow::showMessage);
    // Пока окно было не активно, права могли измениться (D-156).
    connect(&window_, &MainWindow::activated, area_, &WorkArea::refreshCatalog);
    window_.setWorkArea(area_);
    // Только что созданная уже всё прочитала.
    shownState_ = client::SessionState::Online;
}

} // namespace platform::ui
