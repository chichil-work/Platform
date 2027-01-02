#include "ListView.hpp"

#include "FilterDialog.hpp"
#include "ValueFormat.hpp"

#include <QCheckBox>
#include <QColor>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QPersistentModelIndex>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollBar>
#include <QShortcut>
#include <QTableView>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <cstddef>
#include <map>
#include <utility>

namespace platform::ui {

namespace {

// Пауза после набора перед поиском: «содержит» читает всю таблицу (D-147).
constexpr int kSearchPause = 400;
// Без перечня полей списка берутся первые поля описания.
constexpr std::size_t kDefaultColumns = 4;

bool isText(const kernel::FieldDescriptor* field) {
    return field != nullptr && (field->type.kind() == kernel::FieldKind::String ||
                                field->type.kind() == kernel::FieldKind::Text);
}

} // namespace

ListModel::ListModel(std::vector<std::string> fields, QStringList titles, QObject* parent)
    : QAbstractTableModel(parent), fields_(std::move(fields)), titles_(std::move(titles)) {
    fields_.emplace_back(kernel::kCreatedAt);
}

void ListModel::setRows(const std::vector<kernel::ListRow>& rows) {
    const int before = rowCount();
    const int after = static_cast<int>(rows.size());
    // Сначала число строк в конце, потом их содержимое и места.
    if (after > before) {
        beginInsertRows({}, before, after - 1);
        rows_.insert(rows_.end(), rows.begin() + before, rows.end());
        endInsertRows();
    }
    Q_EMIT layoutAboutToBeChanged();
    const QModelIndexList held = persistentIndexList();
    std::vector<kernel::Uuid> ids;
    ids.reserve(static_cast<std::size_t>(held.size()));
    for (const QModelIndex& index : held) {
        ids.push_back(rows_.at(static_cast<std::size_t>(index.row())).id);
    }
    // Строки сверх нового числа остаются до удаления ниже.
    std::copy(rows.begin(), rows.end(), rows_.begin());
    std::map<kernel::Uuid, int> places;
    for (int i = 0; i < after; ++i) {
        places.emplace(rows_[static_cast<std::size_t>(i)].id, i);
    }
    for (int i = 0; i < held.size(); ++i) {
        const auto found = places.find(ids[static_cast<std::size_t>(i)]);
        changePersistentIndex(held[i], found == places.end()
                                           ? QModelIndex()
                                           : index(found->second, held[i].column()));
    }
    Q_EMIT layoutChanged();
    if (after < before) {
        beginRemoveRows({}, after, before - 1);
        rows_.resize(static_cast<std::size_t>(after));
        endRemoveRows();
    }
}

int ListModel::rowOf(const kernel::Uuid& id) const {
    const auto found = std::find_if(rows_.begin(), rows_.end(),
                                    [&id](const kernel::ListRow& row) { return row.id == id; });
    return found == rows_.end() ? -1 : static_cast<int>(found - rows_.begin());
}

const kernel::ListRow& ListModel::row(int index) const {
    return rows_.at(static_cast<std::size_t>(index));
}

const std::string& ListModel::field(int column) const {
    return fields_.at(static_cast<std::size_t>(column));
}

int ListModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(rows_.size());
}

int ListModel::columnCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(fields_.size());
}

QVariant ListModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid()) {
        return {};
    }
    const kernel::ListRow& row = rows_[static_cast<std::size_t>(index.row())];
    if (role == Qt::ForegroundRole && row.deleted) {
        return QColor(Qt::gray);
    }
    if (role != Qt::DisplayRole) {
        return {};
    }
    const auto column = static_cast<std::size_t>(index.column());
    if (column >= row.cells.size()) {
        return shownValue(row.createdAt);
    }
    const kernel::ListCell& cell = row.cells[column];
    // В строке таблицы перевод строки не виден.
    return shownValue(kernel::isNull(cell.presentation) ? cell.value : cell.presentation)
        .simplified();
}

QVariant ListModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return {};
    }
    return titles_.value(section);
}

ListView::ListView(const kernel::Schema& schema, const std::string& record,
                   client::PagedList::Fetch fetch, QWidget* parent)
    : QWidget(parent), record_(schema.get(record)), schema_(schema), fields_(record_->listFields),
      search_(new QLineEdit), pause_(new QTimer(this)), filterButton_(new QPushButton(tr("Отбор"))),
      deleted_(new QCheckBox(tr("Помеченные на удаление"))), table_(new QTableView),
      status_(new QLabel) {
    for (const kernel::FieldDescriptor& field : record_->fields.all()) {
        if (!record_->listFields.empty() || fields_.size() >= kDefaultColumns) {
            break;
        }
        fields_.push_back(field.name);
    }
    QStringList titles;
    for (const std::string& name : fields_) {
        titles += QString::fromStdString(kernel::displayTitle(*record_->fields.find(name)));
    }
    titles += tr("Создано");
    model_ = new ListModel(fields_, titles, this);

    const std::string searched = searchField();
    search_->setObjectName(QStringLiteral("search"));
    search_->setClearButtonEnabled(true);
    search_->setVisible(!searched.empty());
    if (!searched.empty()) {
        search_->setPlaceholderText(tr("Поиск: %1")
                                        .arg(QString::fromStdString(kernel::displayTitle(
                                            *record_->fields.find(searched)))));
    }
    pause_->setSingleShot(true);
    pause_->setInterval(kSearchPause);
    auto* open = new QPushButton(tr("Открыть"));
    open->setObjectName(QStringLiteral("open"));
    filterButton_->setObjectName(QStringLiteral("filter"));
    deleted_->setObjectName(QStringLiteral("deleted"));
    table_->setObjectName(QStringLiteral("rows"));
    table_->setModel(model_);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setTabKeyNavigation(false);
    table_->setWordWrap(false);
    // Высота строк одна: подгонка по содержимому обошла бы все строки.
    table_->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    table_->verticalHeader()->hide();
    table_->horizontalHeader()->setStretchLastSection(true);
    table_->horizontalHeader()->setDefaultSectionSize(180);
    table_->horizontalHeader()->setSectionsClickable(true);
    table_->horizontalHeader()->setSortIndicatorShown(true);
    table_->horizontalHeader()->setSortIndicator(static_cast<int>(fields_.size()),
                                                 Qt::DescendingOrder);
    status_->setObjectName(QStringLiteral("status"));
    status_->setTextFormat(Qt::PlainText);

    auto* tools = new QHBoxLayout;
    tools->addWidget(open);
    tools->addWidget(search_, 1);
    tools->addWidget(filterButton_);
    tools->addWidget(deleted_);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(tools);
    layout->addWidget(table_, 1);
    layout->addWidget(status_);

    kernel::ListQuery query{.record = record_->name, .fields = fields_};
    list_ = std::make_unique<client::PagedList>(std::move(query), std::move(fetch),
                                                [this] { update(); });

    connect(table_, &QTableView::activated, this, &ListView::openRow);
    connect(table_->selectionModel(), &QItemSelectionModel::currentRowChanged, this,
            [this](const QModelIndex& current) {
                if (!updating_ && current.isValid()) {
                    selected_ = model_->row(current.row()).id;
                }
            });
    connect(open, &QPushButton::clicked, this, [this] { openRow(table_->currentIndex()); });
    // Отложенно: таблица прокручивается и посреди смены выбора или строк, а report их меняет.
    connect(table_->verticalScrollBar(), &QScrollBar::valueChanged, this, &ListView::report,
            Qt::QueuedConnection);
    // Щелчок по заголовку сам переставляет значок, поэтому порядок берётся из запроса.
    connect(table_->horizontalHeader(), &QHeaderView::sectionClicked, this, &ListView::sort);
    connect(search_, &QLineEdit::textChanged, pause_, qOverload<>(&QTimer::start));
    connect(pause_, &QTimer::timeout, this, &ListView::query);
    connect(deleted_, &QCheckBox::toggled, this, &ListView::query);
    connect(filterButton_, &QPushButton::clicked, this, [this] {
        auto* dialog = new FilterDialog(*record_, filter_, this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        connect(dialog, &FilterDialog::chosen, this,
                [this](const std::vector<kernel::ListCondition>& conditions) {
                    filter_ = conditions;
                    filterButton_->setText(filter_.empty() ? tr("Отбор")
                                                           : tr("Отбор (%1)").arg(filter_.size()));
                    this->query();
                });
        dialog->open();
    });
    auto* find = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_F), this);
    // Скрытые вкладки на сочетание не отзываются, а фокус может быть где угодно в окне.
    find->setContext(Qt::WindowShortcut);
    connect(find, &QShortcut::activated, this, [this] {
        search_->setFocus();
        search_->selectAll();
    });
    update();
}

void ListView::start() {
    started_ = true;
    table_->setFocus();
    // После того как вкладка получит размер.
    QMetaObject::invokeMethod(this, &ListView::report, Qt::QueuedConnection);
}

void ListView::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    // Вернулись на вкладку после отказа - ещё раз.
    if (!list_->problem().empty()) {
        list_->invalidate();
    }
    QMetaObject::invokeMethod(this, &ListView::report, Qt::QueuedConnection);
}

void ListView::hideEvent(QHideEvent* event) {
    list_->hide();
    QWidget::hideEvent(event);
}

std::set<std::string> ListView::watched() const {
    std::set<std::string> records{record_->name};
    for (const std::string& name : fields_) {
        const kernel::FieldDescriptor& field = *record_->fields.find(name);
        if (field.type.kind() == kernel::FieldKind::Reference) {
            records.insert(field.type.targetRecord());
        }
    }
    return records;
}

void ListView::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    report();
}

std::string ListView::searchField() const {
    if (isText(record_->fields.find(record_->presentation))) {
        return record_->presentation;
    }
    for (const std::string& name : fields_) {
        if (isText(record_->fields.find(name))) {
            return name;
        }
    }
    return {};
}

void ListView::update() {
    // Верхняя видимая строка остаётся на месте. Самый верх - остаётся верхом: там и появляется
    // новое.
    const int top = table_->rowAt(0);
    const bool atStart = table_->verticalScrollBar()->value() == 0;
    const bool hold = top > 0 && !atStart;
    const kernel::Uuid held = hold ? model_->row(top).id : kernel::Uuid{};
    updating_ = true;
    model_->setRows(list_->rows());
    const int selected = selected_ ? model_->rowOf(*selected_) : -1;
    if (selected >= 0) {
        if (table_->currentIndex().row() != selected) {
            table_->setCurrentIndex(model_->index(selected, 0));
        }
    } else if (selected_) {
        // Другую запись вместо неё не выбираем: Enter открыл бы не то.
        table_->selectionModel()->clear();
    } else if (model_->rowCount() > 0) {
        table_->setCurrentIndex(model_->index(0, 0));
        selected_ = model_->row(0).id;
    }
    updating_ = false;
    // После выбора: он прокручивает таблицу к выбранной строке.
    if (atStart) {
        table_->scrollToTop();
    } else if (hold) {
        const int now = model_->rowOf(held);
        if (now >= 0) {
            table_->scrollTo(model_->index(now, 0), QAbstractItemView::PositionAtTop);
        }
    }
    QString text;
    if (!list_->problem().empty()) {
        text = tr("Не прочиталось: %1").arg(QString::fromStdString(list_->problem()));
    } else if (!list_->isLoaded()) {
        text = tr("Загружается…");
    } else if (model_->rowCount() == 0) {
        text = tr("Записей нет");
    } else {
        text = tr("Загружено строк: %1").arg(model_->rowCount());
        if (list_->hasMore()) {
            text += tr(", есть ещё");
        }
    }
    status_->setText(text);
    // После того как таблица разложит строки.
    QMetaObject::invokeMethod(this, &ListView::report, Qt::QueuedConnection);
}

void ListView::report() {
    if (!started_ || !isVisible()) {
        return;
    }
    const int rows = model_->rowCount();
    const int first = std::max(table_->rowAt(0), 0);
    int last = table_->rowAt(table_->viewport()->height() - 1);
    if (last < 0) {
        last = std::max(rows - 1, 0);
    }
    list_->show(static_cast<std::size_t>(first), static_cast<std::size_t>(last));
}

void ListView::query() {
    kernel::ListQuery query = list_->query();
    query.conditions = filter_;
    query.withDeleted = deleted_->isChecked();
    const std::string text = search_->text().trimmed().toStdString();
    if (!text.empty()) {
        query.conditions.push_back({searchField(), kernel::Comparison::Contains, text});
    }
    selected_.reset();
    list_->setQuery(std::move(query));
}

void ListView::sort(int column) {
    const std::string& name = model_->field(column);
    const kernel::FieldDescriptor* field = record_->fields.find(name);
    kernel::ListQuery query = list_->query();
    QHeaderView* header = table_->horizontalHeader();
    const bool sortable = name == kernel::kCreatedAt || (field != nullptr && field->sortable);
    if (sortable) {
        // Новые сверху, остальное - сначала по возрастанию.
        const bool descending =
            query.sort.field == name ? !query.sort.descending : name == kernel::kCreatedAt;
        query.sort = {name, descending};
    }
    for (int i = 0; i < model_->columnCount(); ++i) {
        if (model_->field(i) == query.sort.field) {
            header->setSortIndicator(i, query.sort.descending ? Qt::DescendingOrder
                                                              : Qt::AscendingOrder);
        }
    }
    if (sortable) {
        table_->scrollToTop();
        selected_.reset();
        list_->setQuery(std::move(query));
    }
}

void ListView::openRow(const QModelIndex& index) {
    if (index.isValid()) {
        Q_EMIT opened(model_->row(index.row()).id);
    }
}

} // namespace platform::ui
