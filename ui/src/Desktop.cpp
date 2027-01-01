#include "Desktop.hpp"

#include "QtExecutor.hpp"
#include <platform/client/RestartCode.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/Version.hpp>

#include <QStringList>
#include <algorithm>
#include <memory>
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
    : infobase_(QString::fromStdString(options.infobase)), hasDrafts_(!options.drafts.empty()),
      loaded_(std::move(loaded)), finish_(std::move(finish)), window_(kernel::version()),
      dialog_(&window_) {
    session_ = std::make_unique<client::ClientSession>(
        options.address, options.infobase, client::schemaFrom(loaded_.modules), options.drafts,
        qtExecutor(*this, [this](const std::string& error) { window_.addWarning(error); }),
        [this] { update(); }, options.timeouts);
    dialog_.setLogin(QString::fromStdString(options.login));
    connect(&dialog_, &SessionDialog::signInRequested, this,
            [this](const QString& login, const QString& password) {
                session_->signIn(login.toStdString(), password.toStdString());
            });
    connect(&dialog_, &SessionDialog::restartRequested, this,
            [this] { finish_(client::kRestartCode); });
    connect(&dialog_, &SessionDialog::exitRequested, this, [this] { finish_(0); });
}

Desktop::~Desktop() = default;

void Desktop::start() {
    update();
}

void Desktop::update() {
    using client::SessionState;
    const SessionState state = session_->state();
    const bool draftsKept = hasDrafts_ && session_->draftsProblem().empty();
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
        }
        window_.show();
    }
    QString message = QString::fromStdString(session_->message());
    if (state == SessionState::RestartNeeded && session_->wasSignedIn()) {
        message = tr("Сервер обновили или изменили модули базы. %1").arg(message);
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
}

} // namespace platform::ui
