#include "WorkArea.hpp"

#include <platform/kernel/Schema.hpp>
#include <platform/kernel/ValueText.hpp>

#include <QEvent>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QResizeEvent>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <cstddef>
#include <exception>
#include <memory>
#include <utility>

namespace platform::ui {

namespace {

// Уже этого меню не помещается рядом с вкладками.
constexpr int kNarrow = 640;
// Столько копятся уведомления: при загрузке многих записей список не перечитывается на каждое.
constexpr int kChangesPause = 300;

bool contains(const std::vector<client::RecordKey>& keys, const client::RecordKey& key) {
    return std::find(keys.begin(), keys.end(), key) != keys.end();
}

} // namespace

WorkArea::WorkArea(client::ClientSession& session, QWidget* parent)
    : QWidget(parent), session_(session), menu_(new CatalogMenu),
      toggle_(new QPushButton(tr("Меню"))), tabs_(new QTabWidget) {
    changes_ = new QTimer(this);
    changes_->setSingleShot(true);
    changes_->setInterval(kChangesPause);
    connect(changes_, &QTimer::timeout, this, &WorkArea::refreshLists);
    toggle_->setObjectName(QStringLiteral("menu"));
    toggle_->setCheckable(true);
    toggle_->hide();
    tabs_->setObjectName(QStringLiteral("tabs"));
    tabs_->setTabsClosable(true);
    tabs_->setDocumentMode(true);
    tabs_->setUsesScrollButtons(true);
    tabs_->setElideMode(Qt::ElideRight);

    auto* splitter = new QSplitter;
    splitter->addWidget(menu_);
    splitter->addWidget(tabs_);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({220, 700});
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(toggle_, 0, Qt::AlignTop);
    layout->addWidget(splitter, 1);

    connect(toggle_, &QPushButton::toggled, menu_, &QWidget::setVisible);
    connect(menu_, &CatalogMenu::chosen, this, &WorkArea::openList);
    connect(menu_, &CatalogMenu::searchFocused, this, &WorkArea::refreshCatalog);
    connect(tabs_, &QTabWidget::currentChanged, this, &WorkArea::select);
    connect(tabs_, &QTabWidget::tabCloseRequested, this, &WorkArea::close);
    auto* shortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_W), this);
    shortcut->setContext(Qt::WindowShortcut);
    connect(shortcut, &QShortcut::activated, this, [this] { close(tabs_->currentIndex()); });

    refreshCatalog();
    refresh();
}

void WorkArea::online() {
    failures_.clear();
    asked_.clear();
    refreshCatalog();
    refresh();
    // Пока связи не было, изменения не приходили.
    subscribed_.clear();
    subscribe();
    for (int i = 0; i < tabs_->count(); ++i) {
        if (ListView* list = listAt(i)) {
            list->invalidate();
        }
    }
    select(tabs_->currentIndex());
}

void WorkArea::recordsChanged(const std::set<std::string>& records) {
    if (records.empty()) {
        // Своё сохранение видно сразу.
        for (int i = 0; i < tabs_->count(); ++i) {
            if (ListView* list = listAt(i)) {
                list->invalidate();
            }
        }
        return;
    }
    changed_.insert(records.begin(), records.end());
    if (!changes_->isActive()) {
        changes_->start();
    }
}

void WorkArea::refreshLists() {
    const std::set<std::string> changed = std::exchange(changed_, {});
    for (int i = 0; i < tabs_->count(); ++i) {
        ListView* list = listAt(i);
        if (list == nullptr) {
            continue;
        }
        const std::set<std::string> watched = list->watched();
        const bool touched =
            std::any_of(watched.begin(), watched.end(),
                        [&changed](const std::string& name) { return changed.contains(name); });
        if (touched) {
            list->invalidate();
        }
    }
}

void WorkArea::subscribe() {
    if (!isOnline()) {
        return;
    }
    std::set<std::string> records;
    for (int i = 0; i < tabs_->count(); ++i) {
        if (const ListView* list = listAt(i); list != nullptr && list->isStarted()) {
            records.merge(list->watched());
        }
    }
    if (records == subscribed_) {
        return;
    }
    subscribed_ = records;
    const QPointer<WorkArea> self(this);
    try {
        session_.workspace().subscribe({records.begin(), records.end()},
                                       [self](client::Result<void> answer) {
                                           WorkArea* const area = self.data();
                                           if (area == nullptr) {
                                               return;
                                           }
                                           try {
                                               answer.get();
                                           } catch (const std::exception&) {
                                               // Подпишемся заново при следующем случае.
                                               area->subscribed_.clear();
                                           }
                                       });
    } catch (const std::exception&) {
        subscribed_.clear();
    }
}

ListView* WorkArea::listAt(int index) const {
    return qobject_cast<ListView*>(tabs_->widget(index));
}

QWidget* WorkArea::createPage(const client::Tab& tab) {
    if (tab.kind == protocol::FormKind::List) {
        auto* list = new ListView(
            session_.workspace().schema(), tab.record,
            [this](const kernel::ListQuery& query, client::Callback<kernel::ListPage> done) {
                session_.workspace().list(query, std::move(done));
            });
        connect(list, &ListView::opened, this,
                [this, record = tab.record](const kernel::Uuid& id) { openRecord({record, id}); });
        return list;
    }
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    auto* label = new QLabel;
    label->setObjectName(QStringLiteral("page"));
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    layout->addWidget(label);
    return page;
}

void WorkArea::show(const client::Tab& tab) {
    const auto found = std::find(shown_.begin(), shown_.end(), tab);
    if (found != shown_.end()) {
        tabs_->setCurrentIndex(static_cast<int>(found - shown_.begin()));
    }
}

void WorkArea::openRecord(const client::RecordKey& key) {
    const client::Tab tab{protocol::FormKind::Record, key.record, key.id};
    // Уже есть вкладка - только выбрать.
    if (std::find(shown_.begin(), shown_.end(), tab) != shown_.end()) {
        show(tab);
        return;
    }
    const QPointer<WorkArea> self(this);
    try {
        session_.workspace().open(key, [self, tab](client::Result<void> answer) {
            WorkArea* const area = self.data();
            if (area == nullptr) {
                return;
            }
            try {
                answer.get();
            } catch (const std::exception& error) {
                Q_EMIT area->message(QString::fromUtf8(error.what()));
                return;
            }
            area->refresh();
            area->show(tab);
        });
    } catch (const std::exception& error) {
        Q_EMIT message(QString::fromUtf8(error.what()));
    }
}

void WorkArea::resizeEvent(QResizeEvent* event) {
    const bool narrow = event->size().width() < kNarrow;
    if (narrow == toggle_->isHidden()) {
        toggle_->setVisible(narrow);
        toggle_->setChecked(false);
        menu_->setVisible(!narrow);
    }
    QWidget::resizeEvent(event);
}

bool WorkArea::isOnline() const {
    return session_.state() == client::SessionState::Online;
}

bool WorkArea::isLoaded(const client::Tab& tab) const {
    return contains(session_.workspace().opened(), tab.key());
}

void WorkArea::refresh() {
    const client::Workspace& workspace = session_.workspace();
    const std::vector<client::Tab> tabs =
        client::arrangeTabs(shown_, workspace.lists(), workspace.opened(), workspace.elsewhere());
    const int before = tabs_->currentIndex();
    const bool had = before >= 0;
    const client::Tab current = had ? shown_.at(static_cast<std::size_t>(before)) : client::Tab();
    {
        // Сама вставка и удаление вкладок ничего не выбирают и не загружают.
        const QSignalBlocker blocker(tabs_);
        for (std::size_t i = shown_.size(); i-- > 0;) {
            if (std::find(tabs.begin(), tabs.end(), shown_[i]) == tabs.end()) {
                QWidget* page = tabs_->widget(static_cast<int>(i));
                tabs_->removeTab(static_cast<int>(i));
                delete page;
                shown_.erase(shown_.begin() + static_cast<std::ptrdiff_t>(i));
            }
        }
        // Оставшиеся уже на местах, новые - в конце.
        for (std::size_t i = shown_.size(); i < tabs.size(); ++i) {
            tabs_->addTab(createPage(tabs[i]), QString());
        }
        shown_ = tabs;
        const auto kept = std::find(shown_.begin(), shown_.end(), current);
        if (had && kept != shown_.end()) {
            tabs_->setCurrentIndex(static_cast<int>(kept - shown_.begin()));
        }
    }
    askNames();
    describe();
    // Закрытые вкладки больше не слушаем.
    subscribe();
    // Выбранной стала другая вкладка, потому что прежней нет: она на виду.
    const int now = tabs_->currentIndex();
    if (now >= 0 && (!had || shown_.at(static_cast<std::size_t>(now)) != current)) {
        select(now);
    }
}

void WorkArea::openList(const QString& record) {
    const client::Tab tab{protocol::FormKind::List, record.toStdString()};
    try {
        session_.workspace().openList(tab.record);
    } catch (const std::exception& error) {
        Q_EMIT message(QString::fromUtf8(error.what()));
        return;
    }
    refresh();
    const auto found = std::find(shown_.begin(), shown_.end(), tab);
    if (found != shown_.end()) {
        tabs_->setCurrentIndex(static_cast<int>(found - shown_.begin()));
    }
}

void WorkArea::select(int index) {
    if (index < 0 || static_cast<std::size_t>(index) >= shown_.size()) {
        return;
    }
    const client::Tab tab = shown_[static_cast<std::size_t>(index)];
    if (tab.kind == protocol::FormKind::Record) {
        // Выбрали ещё раз - пробуем ещё раз.
        failures_.erase(tab.key());
        load(tab);
        return;
    }
    ListView* list = listAt(index);
    if (!list->isStarted()) {
        // Сначала подписка, потом чтение: изменение между ними не пропадёт.
        list->start();
        subscribe();
    }
}

void WorkArea::load(const client::Tab& tab) {
    const client::RecordKey key = tab.key();
    if (isLoaded(tab) || loading_.contains(key) || !isOnline()) {
        describe();
        return;
    }
    loading_.insert(key);
    const QPointer<WorkArea> self(this);
    try {
        session_.workspace().open(key, [self, key](client::Result<void> answer) {
            // Указатель берётся один раз: через QPointer GCC 15 видит мнимое разыменование нуля.
            WorkArea* const area = self.data();
            if (area == nullptr) {
                return;
            }
            area->loading_.erase(key);
            try {
                answer.get();
            } catch (const std::exception& error) {
                area->failures_[key] = QString::fromUtf8(error.what());
                // Могли отнять право читать.
                area->refreshCatalog();
            }
            area->refresh();
        });
    } catch (const std::exception& error) {
        loading_.erase(key);
        failures_[key] = QString::fromUtf8(error.what());
    }
    describe();
}

void WorkArea::close(int index) {
    if (index < 0 || static_cast<std::size_t>(index) >= shown_.size()) {
        return;
    }
    const client::Tab tab = shown_[static_cast<std::size_t>(index)];
    client::Workspace& workspace = session_.workspace();
    try {
        if (tab.kind == protocol::FormKind::List) {
            workspace.closeList(tab.record);
        } else if (isLoaded(tab) && workspace.isModified(tab.key())) {
            // Вопрос при закрытии - 7.8, а молча правки не пропадают.
            Q_EMIT message(tr("В записи есть несохранённые правки, вкладка не закрывается"));
            return;
        } else {
            workspace.close(tab.key());
        }
    } catch (const std::exception& error) {
        Q_EMIT message(QString::fromUtf8(error.what()));
        return;
    }
    refresh();
}

void WorkArea::refreshCatalog() {
    if (askingCatalog_ || !isOnline()) {
        return;
    }
    askingCatalog_ = true;
    const QPointer<WorkArea> self(this);
    try {
        session_.workspace().fetchCatalog([self](client::Result<protocol::Catalog> answer) {
            // Указатель берётся один раз: через QPointer GCC 15 видит мнимое разыменование нуля.
            WorkArea* const area = self.data();
            if (area == nullptr) {
                return;
            }
            area->askingCatalog_ = false;
            try {
                area->menu_->setCatalog(
                    client::buildCatalog(area->session_.workspace().schema(), answer.get()));
            } catch (const std::exception& error) {
                Q_EMIT area->message(QString::fromUtf8(error.what()));
            }
        });
    } catch (const std::exception& error) {
        askingCatalog_ = false;
        Q_EMIT message(QString::fromUtf8(error.what()));
    }
}

void WorkArea::askNames() {
    if (!isOnline()) {
        return;
    }
    std::set<client::RecordKey> wanted;
    for (const client::Tab& tab : shown_) {
        if (tab.kind == protocol::FormKind::Record && asked_.insert(tab.key()).second) {
            wanted.insert(tab.key());
        }
    }
    if (wanted.empty()) {
        return;
    }
    const QPointer<WorkArea> self(this);
    try {
        session_.workspace().fetchPresentations(
            wanted, [self, wanted](client::Result<client::Presentations> answer) {
                // Указатель берётся один раз: через QPointer GCC 15 видит мнимое разыменование
                // нуля.
                WorkArea* const area = self.data();
                if (area == nullptr) {
                    return;
                }
                try {
                    for (const auto& [key, value] : answer.get()) {
                        if (const auto text = kernel::valueText(value)) {
                            area->names_[key] = QString::fromStdString(*text);
                        }
                    }
                } catch (const std::exception&) {
                    // Спросим снова после следующего изменения.
                    for (const client::RecordKey& key : wanted) {
                        area->asked_.erase(key);
                    }
                }
                area->describe();
            });
    } catch (const std::exception&) {
        for (const client::RecordKey& key : wanted) {
            asked_.erase(key);
        }
    }
}

void WorkArea::describe() {
    for (std::size_t i = 0; i < shown_.size(); ++i) {
        const int index = static_cast<int>(i);
        const client::Tab& tab = shown_[i];
        QString name = title(tab);
        // & в названии - не горячая клавиша.
        name.replace(u'&', QStringLiteral("&&"));
        tabs_->setTabText(index, name);
        if (listAt(index) == nullptr) {
            tabs_->widget(index)->findChild<QLabel*>(QStringLiteral("page"))->setText(page(tab));
        }
    }
}

QString WorkArea::recordTitle(const std::string& record) const {
    const auto descriptor = session_.workspace().schema().find(record);
    return QString::fromStdString(descriptor == nullptr ? record
                                                        : kernel::displayTitle(*descriptor));
}

QString WorkArea::title(const client::Tab& tab) const {
    if (tab.kind == protocol::FormKind::List) {
        return recordTitle(tab.record);
    }
    const client::Workspace& workspace = session_.workspace();
    const client::RecordKey key = tab.key();
    QString name;
    bool modified = false;
    bool closedElsewhere = false;
    if (isLoaded(tab)) {
        // У загруженной - то, что в ней сейчас, в том числе несохранённое.
        const kernel::Record& record = workspace.record(key);
        const std::string& field = record.descriptor().presentation;
        if (!field.empty()) {
            name = QString::fromStdString(kernel::valueText(record.get(field)).value_or(""));
        }
        modified = workspace.isModified(key);
        closedElsewhere = workspace.isClosedElsewhere(key);
    } else if (const auto found = names_.find(key); found != names_.end()) {
        name = found->second;
    }
    if (name.isEmpty()) {
        name = tr("%1: без названия").arg(recordTitle(tab.record));
    }
    if (modified) {
        name += QStringLiteral(" •");
    }
    if (closedElsewhere) {
        name += tr(" (закрыта на другом устройстве)");
    }
    return name;
}

QString WorkArea::page(const client::Tab& tab) const {
    const client::RecordKey key = tab.key();
    if (const auto failed = failures_.find(key); failed != failures_.end()) {
        return tr("Не открыто: %1").arg(failed->second);
    }
    if (!isLoaded(tab)) {
        if (loading_.contains(key)) {
            return tr("Загружается…");
        }
        return isOnline() ? tr("Запись загрузится, когда вкладку выберут")
                          : tr("Запись загрузится, когда будет связь");
    }
    const client::Workspace& workspace = session_.workspace();
    QString text = recordTitle(tab.record);
    if (workspace.isModified(key)) {
        text += u'\n' + tr("Есть несохранённые правки");
    }
    if (workspace.isOutdated(key)) {
        text += u'\n' + tr("Запись изменили на сервере");
    }
    if (workspace.isClosedElsewhere(key)) {
        text += u'\n' + tr("Закрыта на другом устройстве, здесь остаётся из-за правок");
    }
    return text + u'\n' + tr("Карточка записи появится в следующей версии");
}

} // namespace platform::ui
