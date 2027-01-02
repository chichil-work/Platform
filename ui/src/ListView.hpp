#pragma once

#include <platform/client/PagedList.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/Uuid.hpp>

#include <QAbstractTableModel>
#include <QString>
#include <QStringList>
#include <QWidget>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableView;
class QTimer;

namespace platform::ui {

// Строки списка для таблицы. Не сбрасывается: выделение и текущая строка держатся за id (D-147).
class ListModel : public QAbstractTableModel {
    Q_OBJECT

public:
    ListModel(std::vector<std::string> fields, QStringList titles, QObject* parent);

    void setRows(const std::vector<kernel::ListRow>& rows);
    // -1 - такой строки нет.
    int rowOf(const kernel::Uuid& id) const;
    const kernel::ListRow& row(int index) const;
    // Поле колонки, последняя - kCreatedAt.
    const std::string& field(int column) const;

    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;

private:
    std::vector<std::string> fields_;
    QStringList titles_;
    std::vector<kernel::ListRow> rows_;
};

// Список записей одного Record во вкладке: колонки, сортировка, поиск и отбор (7.5).
class ListView : public QWidget {
    Q_OBJECT

public:
    ListView(const kernel::Schema& schema, const std::string& record,
             client::PagedList::Fetch fetch, QWidget* parent = nullptr);

    // Вкладку выбрали: с этого момента список читается, пока он на виду.
    void start();
    // Говорит списку, какие строки видны.
    void report();
    bool isStarted() const noexcept { return started_; }
    // Records, от сохранения которых строки меняются: свой и те, на которые ссылаются колонки.
    std::set<std::string> watched() const;
    // Записи могли измениться.
    void invalidate() { list_->invalidate(); }

Q_SIGNALS:
    // Пользователь открывает запись.
    void opened(const platform::kernel::Uuid& id);

protected:
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    // Поле, по которому идёт поиск (D-158), пусто - искать не в чем.
    std::string searchField() const;
    void update();
    void query();
    void sort(int column);
    void openRow(const QModelIndex& index);

    std::shared_ptr<const kernel::RecordDescriptor> record_;
    const kernel::Schema& schema_;
    std::vector<std::string> fields_;
    std::vector<kernel::ListCondition> filter_;
    bool started_ = false;
    // Выбранная запись. Её строки может не быть среди загруженных: на стыке частей или после
    // удаления. Тогда не выделено ничего, а когда вернётся - выделяется снова (D-147).
    std::optional<kernel::Uuid> selected_;
    // Пока меняются строки, выбор меняет не пользователь.
    bool updating_ = false;
    QLineEdit* search_ = nullptr;
    QTimer* pause_ = nullptr;
    QPushButton* filterButton_ = nullptr;
    QCheckBox* deleted_ = nullptr;
    QTableView* table_ = nullptr;
    QLabel* status_ = nullptr;
    ListModel* model_ = nullptr;
    std::unique_ptr<client::PagedList> list_;
};

} // namespace platform::ui
