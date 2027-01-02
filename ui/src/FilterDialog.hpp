#pragma once

#include <platform/kernel/RecordDescriptor.hpp>
#include <platform/kernel/RecordList.hpp>

#include <QDialog>
#include <vector>

class QComboBox;
class QGridLayout;
class QLabel;
class QLineEdit;

namespace platform::ui {

// Отбор списка: условия, которые должны выполняться все (D-097).
class FilterDialog : public QDialog {
    Q_OBJECT

public:
    FilterDialog(const kernel::RecordDescriptor& record,
                 const std::vector<kernel::ListCondition>& conditions, QWidget* parent);

Q_SIGNALS:
    void chosen(const std::vector<platform::kernel::ListCondition>& conditions);

private:
    struct Line {
        QComboBox* field = nullptr;
        QComboBox* comparison = nullptr;
        QLineEdit* value = nullptr;
    };

    void addLine(const kernel::ListCondition* condition);
    void offerComparisons(const Line& line) const;
    kernel::FieldType typeOf(const QString& field) const;
    void apply();

    const kernel::RecordDescriptor& record_;
    std::vector<Line> lines_;
    QGridLayout* grid_ = nullptr;
    QLabel* error_ = nullptr;
};

} // namespace platform::ui
