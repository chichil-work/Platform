#include "FilterDialog.hpp"

#include "ValueFormat.hpp"
#include <platform/client/ListFilter.hpp>

#include <QComboBox>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>
#include <optional>

namespace platform::ui {

namespace {

QString comparisonName(kernel::Comparison comparison) {
    switch (comparison) {
    case kernel::Comparison::Equal:
        return FilterDialog::tr("равно");
    case kernel::Comparison::NotEqual:
        return FilterDialog::tr("не равно");
    case kernel::Comparison::Greater:
        return FilterDialog::tr("больше");
    case kernel::Comparison::Less:
        return FilterDialog::tr("меньше");
    case kernel::Comparison::Empty:
        return FilterDialog::tr("пусто");
    case kernel::Comparison::NotEmpty:
        return FilterDialog::tr("не пусто");
    case kernel::Comparison::Contains:
        break;
    }
    return FilterDialog::tr("содержит");
}

bool needsValue(kernel::Comparison comparison) {
    return comparison != kernel::Comparison::Empty && comparison != kernel::Comparison::NotEmpty;
}

} // namespace

FilterDialog::FilterDialog(const kernel::RecordDescriptor& record,
                           const std::vector<kernel::ListCondition>& conditions, QWidget* parent)
    : QDialog(parent), record_(record), grid_(new QGridLayout), error_(new QLabel) {
    setWindowTitle(tr("Отбор"));
    setWindowModality(Qt::WindowModal);
    error_->setObjectName(QStringLiteral("error"));
    error_->setTextFormat(Qt::PlainText);
    error_->setWordWrap(true);
    auto* add = new QPushButton(tr("Добавить условие"));
    add->setObjectName(QStringLiteral("add"));
    add->setAutoDefault(false);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("Применить"));
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("Отмена"));
    auto* clear = buttons->addButton(tr("Сбросить"), QDialogButtonBox::ResetRole);
    clear->setObjectName(QStringLiteral("clear"));

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(grid_);
    layout->addWidget(add, 0, Qt::AlignLeft);
    layout->addWidget(error_);
    layout->addWidget(buttons);

    connect(add, &QPushButton::clicked, this, [this] { addLine(nullptr); });
    connect(buttons, &QDialogButtonBox::accepted, this, &FilterDialog::apply);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(clear, &QPushButton::clicked, this, [this] {
        Q_EMIT chosen({});
        accept();
    });
    for (const kernel::ListCondition& condition : conditions) {
        addLine(&condition);
    }
    if (conditions.empty()) {
        addLine(nullptr);
    }
}

void FilterDialog::addLine(const kernel::ListCondition* condition) {
    if (lines_.size() >= kernel::kMaxListConditions - 1) {
        return;
    }
    const Line line{new QComboBox, new QComboBox, new QLineEdit};
    line.field->setObjectName(QStringLiteral("field"));
    line.comparison->setObjectName(QStringLiteral("comparison"));
    line.comparison->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    line.value->setObjectName(QStringLiteral("value"));
    // Пустое поле - строки нет.
    line.field->addItem(QString(), QString());
    for (const kernel::FieldDescriptor& field : record_.fields.all()) {
        line.field->addItem(QString::fromStdString(kernel::displayTitle(field)),
                            QString::fromStdString(field.name));
    }
    line.field->addItem(tr("Создано"), QString::fromLatin1(kernel::kCreatedAt));
    const int row = static_cast<int>(lines_.size());
    grid_->addWidget(line.field, row, 0);
    grid_->addWidget(line.comparison, row, 1);
    grid_->addWidget(line.value, row, 2);
    lines_.push_back(line);
    connect(line.field, &QComboBox::currentIndexChanged, this,
            [this, line] { offerComparisons(line); });
    connect(line.comparison, &QComboBox::currentIndexChanged, this, [line] {
        const QVariant chosenData = line.comparison->currentData();
        line.value->setEnabled(chosenData.isValid() &&
                               needsValue(static_cast<kernel::Comparison>(chosenData.toInt())));
    });
    line.value->setEnabled(false);
    if (condition != nullptr) {
        line.field->setCurrentIndex(line.field->findData(QString::fromStdString(condition->field)));
        line.comparison->setCurrentIndex(
            line.comparison->findData(static_cast<int>(condition->comparison)));
        line.value->setText(shownValue(condition->value));
    }
}

kernel::FieldType FilterDialog::typeOf(const QString& field) const {
    const kernel::FieldDescriptor* found = record_.fields.find(field.toStdString());
    return found != nullptr ? found->type : kernel::FieldType::dateTime();
}

void FilterDialog::offerComparisons(const Line& line) const {
    line.comparison->clear();
    const QString field = line.field->currentData().toString();
    if (field.isEmpty()) {
        return;
    }
    const kernel::FieldKind kind = typeOf(field).kind();
    for (const kernel::Comparison comparison : client::comparisonsFor(kind)) {
        line.comparison->addItem(comparisonName(comparison), static_cast<int>(comparison));
    }
    line.value->setPlaceholderText(kind == kernel::FieldKind::Date ? tr("дд.мм.гггг")
                                   : kind == kernel::FieldKind::DateTime ? tr("дд.мм.гггг чч:мм")
                                   : kind == kernel::FieldKind::Boolean ? tr("да или нет")
                                                                        : QString());
}

void FilterDialog::apply() {
    std::vector<kernel::ListCondition> conditions;
    for (const Line& line : lines_) {
        const QString field = line.field->currentData().toString();
        if (field.isEmpty()) {
            continue;
        }
        kernel::ListCondition condition{
            field.toStdString(),
            static_cast<kernel::Comparison>(line.comparison->currentData().toInt())};
        if (needsValue(condition.comparison)) {
            const kernel::FieldType type = typeOf(field);
            const std::optional<kernel::Value> value =
                type.kind() == kernel::FieldKind::DateTime
                    ? parseLocalTime(line.value->text())
                    : client::parseFilterValue(type, line.value->text().toStdString());
            if (!value) {
                error_->setText(tr("%1: не разобрать значение").arg(line.field->currentText()));
                line.value->setFocus();
                return;
            }
            condition.value = *value;
        }
        conditions.push_back(std::move(condition));
    }
    Q_EMIT chosen(conditions);
    accept();
}

} // namespace platform::ui
