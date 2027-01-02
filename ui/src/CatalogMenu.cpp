#include "CatalogMenu.hpp"

#include <QEvent>
#include <QLineEdit>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <cstddef>
#include <utility>

namespace platform::ui {

CatalogMenu::CatalogMenu(QWidget* parent)
    : QWidget(parent), find_(new QLineEdit), tree_(new QTreeWidget) {
    find_->setObjectName(QStringLiteral("find"));
    find_->setPlaceholderText(tr("Найти картотеку…"));
    find_->setClearButtonEnabled(true);
    find_->installEventFilter(this);
    tree_->setObjectName(QStringLiteral("catalog"));
    tree_->setHeaderHidden(true);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(find_);
    layout->addWidget(tree_);

    connect(find_, &QLineEdit::textChanged, this, &CatalogMenu::fill);
    connect(tree_, &QTreeWidget::itemExpanded, this, &CatalogMenu::expand);
    connect(tree_, &QTreeWidget::itemCollapsed, this, [this](QTreeWidgetItem* section) {
        if (!filling_ && find_->text().isEmpty()) {
            expanded_[section->text(0)] = false;
        }
    });
    // Щелчок и Enter: повторное открытие только выбирает вкладку.
    connect(tree_, &QTreeWidget::itemClicked, this, &CatalogMenu::activate);
    connect(tree_, &QTreeWidget::itemActivated, this, &CatalogMenu::activate);
}

bool CatalogMenu::eventFilter(QObject* watched, QEvent* event) {
    if (watched == find_ && event->type() == QEvent::FocusIn) {
        Q_EMIT searchFocused();
    }
    return QWidget::eventFilter(watched, event);
}

void CatalogMenu::setCatalog(std::vector<client::CatalogItem> catalog) {
    if (filled_ && catalog == catalog_) {
        return;
    }
    catalog_ = std::move(catalog);
    filled_ = true;
    fill();
}

void CatalogMenu::fill() {
    const std::string text = find_->text().trimmed().toStdString();
    const std::vector<client::CatalogItem> found = client::findInCatalog(catalog_, text);
    filling_ = true;
    tree_->clear();
    sections_.clear();
    // Каталог уже идёт по разделам подряд.
    for (const client::CatalogItem& item : found) {
        const QString title = QString::fromStdString(item.section);
        if (sections_.empty() || sections_.back().title != title) {
            sections_.push_back({title, {}, item.record.starts_with("platform_")});
        }
        sections_.back().items.push_back(item);
    }
    // Разделы раскрываются по порядку, пока строк меньше kShown: иначе тысячи картотек во многих
    // разделах оказались бы на экране все (D-156).
    int rows = 0;
    for (const Section& section : sections_) {
        auto* row = new QTreeWidgetItem(tree_, {section.title});
        row->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
        row->setFlags(Qt::ItemIsEnabled);
        const auto kept = expanded_.find(section.title);
        const bool fits = rows < kShown;
        bool open = fits;
        if (text.empty()) {
            open = kept != expanded_.end() ? kept->second
                                           : fits && (!section.service || sections_.size() == 1);
        }
        if (open) {
            expand(row);
            row->setExpanded(true);
            rows += row->childCount();
        }
    }
    if (found.empty() && filled_) {
        auto* row = new QTreeWidgetItem(
            tree_, {text.empty() ? tr("Доступных картотек нет") : tr("Ничего не найдено")});
        row->setFlags(Qt::NoItemFlags);
    }
    filling_ = false;
}

void CatalogMenu::expand(QTreeWidgetItem* section) {
    const int index = tree_->indexOfTopLevelItem(section);
    if (!filling_ && find_->text().isEmpty()) {
        expanded_[section->text(0)] = true;
    }
    if (index < 0 || section->childCount() > 0) {
        return;
    }
    const std::vector<client::CatalogItem>& items =
        sections_.at(static_cast<std::size_t>(index)).items;
    const int count = static_cast<int>(items.size());
    for (int i = 0; i < std::min(count, kShown); ++i) {
        const client::CatalogItem& item = items[static_cast<std::size_t>(i)];
        auto* row = new QTreeWidgetItem(section, {QString::fromStdString(item.title)});
        row->setData(0, Qt::UserRole, QString::fromStdString(item.record));
    }
    if (count > kShown) {
        auto* row =
            new QTreeWidgetItem(section, {tr("Ещё %1, уточните поиск").arg(count - kShown)});
        row->setFlags(Qt::NoItemFlags);
    }
}

void CatalogMenu::activate(const QTreeWidgetItem* item) {
    const QString record = item->data(0, Qt::UserRole).toString();
    if (!record.isEmpty()) {
        Q_EMIT chosen(record);
    }
}

} // namespace platform::ui
