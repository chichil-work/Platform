#include "ListView.hpp"

#include "FilterDialog.hpp"
#include "ListSource.hpp"
#include "Waiting.hpp"
#include <platform/kernel/SchemaBuilder.hpp>

#include <gtest/gtest.h>

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QDir>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QString>
#include <QTableView>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace platform::ui {
namespace {

using client::test::ListSource;
using kernel::Comparison;
using kernel::FieldType;
using kernel::ListCondition;

kernel::Schema schemaOfUnits() {
    kernel::SchemaBuilder builder;
    builder.addModule({"trade", {}});
    builder.addRecord(
        "trade", {.name = "trade_unit",
                  .fields = kernel::FieldSet({{.name = "title",
                                               .type = FieldType::string(50),
                                               .sortable = true,
                                               .title = "Наименование"},
                                              {.name = "note", .type = FieldType::text()},
                                              {.name = "count", .type = FieldType::integer()}}),
                  .listFields = {"title", "note"}});
    return std::move(builder).build();
}

// Вкладка списка без сервера: так её проверяет и Windows.
class ListViewTest : public ::testing::Test {
protected:
    ListViewTest() {
        QObject::connect(&view_, &ListView::opened,
                         [this](const kernel::Uuid& id) { opened_ = id; });
        view_.resize(700, 400);
        view_.show();
        view_.start();
    }

    template <typename Widget> Widget* child(const char* name) const {
        return view_.findChild<Widget*>(QString::fromLatin1(name));
    }

    // Отвечает, пока список спрашивает.
    void settle() {
        do {
            source_.answerAll();
            QCoreApplication::processEvents();
        } while (source_.isAsked());
    }
    void change() {
        view_.invalidate();
        settle();
    }

    int loaded() const { return rows_->model()->rowCount(); }
    std::string nameAt(int row) const {
        return rows_->model()->index(row, 0).data().toString().toStdString();
    }
    std::string current() const {
        return rows_->currentIndex().siblingAtColumn(0).data().toString().toStdString();
    }
    std::string status() const { return child<QLabel>("status")->text().toStdString(); }
    void sortBy(int column) { Q_EMIT rows_->horizontalHeader()->sectionClicked(column); }

    // Открывает отбор, ждёт только себя.
    FilterDialog* filter() {
        child<QPushButton>("filter")->click();
        FilterDialog* dialog = nullptr;
        for (FilterDialog* found : view_.findChildren<FilterDialog*>()) {
            // Закрытый удаляется позже.
            dialog = found->isVisible() ? found : dialog;
        }
        return dialog;
    }

    const kernel::Schema schema_ = schemaOfUnits();
    ListSource source_;
    ListView view_{schema_, "trade_unit", source_.fetch()};
    QTableView* const rows_ = child<QTableView>("rows");
    std::optional<kernel::Uuid> opened_;
};

// Выделение и место в списке из нескольких частей держатся за id (D-147).
TEST_F(ListViewTest, KeepsSelectionAndPlace) {
    settle();
    ASSERT_EQ(loaded(), 100);
    EXPECT_EQ(current(), "Строка 0");
    {
        SCOPED_TRACE("выделенная строка переехала в следующую часть");
        rows_->setCurrentIndex(rows_->model()->index(99, 0));
        settle();
        ASSERT_EQ(loaded(), 200);
        ASSERT_EQ(current(), "Строка 990");
        source_.add(-5);
        change();
        EXPECT_EQ(nameAt(0), "Строка -5");
        EXPECT_EQ(current(), "Строка 990");
    }
    {
        SCOPED_TRACE("выделенной строки не стало");
        while (loaded() < 351) {
            const int before = loaded();
            rows_->scrollToBottom();
            settle();
            ASSERT_GT(loaded(), before);
        }
        rows_->setCurrentIndex(rows_->model()->index(153, 0));
        rows_->scrollTo(rows_->model()->index(150, 0), QAbstractItemView::PositionAtTop);
        const std::string top = nameAt(rows_->rowAt(0));
        ASSERT_EQ(current(), "Строка 1520");
        source_.remove(1520);
        change();
        EXPECT_EQ(loaded(), 350);
        // Другую вместо неё не выбираем: Enter открыл бы не то.
        EXPECT_FALSE(rows_->currentIndex().isValid());
        EXPECT_EQ(nameAt(rows_->rowAt(0)), top);
    }
}

// Сортирует, ищет и отбирает сервер: список только спрашивает (D-158).
TEST_F(ListViewTest, AsksServerToSortSearchAndFilter) {
    settle();
    EXPECT_EQ(source_.asked().fields, (std::vector<std::string>{"title", "note"}));
    const auto sortedBy = [this](const std::string& field, bool descending) {
        return source_.isAsked() && source_.asked().sort.field == field &&
               source_.asked().sort.descending == descending;
    };
    EXPECT_TRUE(source_.asked().sort.field == kernel::kCreatedAt);
    sortBy(0);
    EXPECT_TRUE(sortedBy("title", false));
    sortBy(0);
    EXPECT_TRUE(sortedBy("title", true));
    settle();
    sortBy(1);
    EXPECT_FALSE(source_.isAsked()) << "по тексту сортировать нельзя";
    sortBy(2);
    EXPECT_TRUE(sortedBy(kernel::kCreatedAt, true));
    settle();

    auto* search = child<QLineEdit>("search");
    EXPECT_EQ(search->placeholderText().toStdString(), "Поиск: Наименование");
    search->setText(QStringLiteral(" Строка "));
    EXPECT_FALSE(source_.isAsked()) << "сначала пауза в наборе";
    ASSERT_TRUE(test::waitFor([this] { return source_.isAsked(); }));
    ASSERT_EQ(source_.asked().conditions.size(), 1U);
    EXPECT_EQ(source_.asked().conditions[0].field, "title");
    EXPECT_EQ(source_.asked().conditions[0].comparison, Comparison::Contains);
    EXPECT_EQ(source_.asked().conditions[0].value, kernel::Value(std::string("Строка")));
    settle();

    FilterDialog* dialog = filter();
    ASSERT_NE(dialog, nullptr);
    const auto choose = [&dialog](const char* name, const QVariant& data) {
        auto* box = dialog->findChild<QComboBox*>(QString::fromLatin1(name));
        box->setCurrentIndex(box->findData(data));
    };
    const auto press = [&dialog](QDialogButtonBox::StandardButton button) {
        dialog->findChild<QDialogButtonBox*>()->button(button)->click();
    };
    choose("field", QStringLiteral("count"));
    choose("comparison", static_cast<int>(Comparison::Greater));
    auto* value = dialog->findChild<QLineEdit*>(QStringLiteral("value"));
    value->setText(QStringLiteral("много"));
    press(QDialogButtonBox::Ok);
    EXPECT_TRUE(dialog->isVisible());
    EXPECT_EQ(dialog->findChild<QLabel*>(QStringLiteral("error"))->text().toStdString(),
              "count: не разобрать значение");
    value->setText(QStringLiteral("5"));
    const QString folder = QStringLiteral(PLATFORM_TEST_SCREENSHOTS);
    ASSERT_TRUE(QDir().mkpath(folder));
    EXPECT_TRUE(dialog->grab().save(folder + QStringLiteral("/list-filter.png")));
    press(QDialogButtonBox::Ok);
    EXPECT_FALSE(dialog->isVisible());
    // Отбор складывается с поиском.
    ASSERT_EQ(source_.asked().conditions.size(), 2U);
    EXPECT_EQ(source_.asked().conditions[0].field, "count");
    EXPECT_EQ(source_.asked().conditions[0].value, kernel::Value(std::int64_t{5}));
    EXPECT_EQ(child<QPushButton>("filter")->text().toStdString(), "Отбор (1)");
    settle();

    dialog = filter();
    ASSERT_NE(dialog, nullptr);
    EXPECT_EQ(dialog->findChild<QLineEdit*>(QStringLiteral("value"))->text().toStdString(), "5");
    dialog->findChild<QPushButton*>(QStringLiteral("clear"))->click();
    EXPECT_EQ(source_.asked().conditions.size(), 1U);
    settle();
    child<QCheckBox>("deleted")->click();
    EXPECT_TRUE(source_.isAsked() && source_.asked().withDeleted);
}

TEST_F(ListViewTest, ShowsStateAndOpensChosen) {
    ASSERT_TRUE(test::waitFor([this] { return source_.isAsked(); }));
    EXPECT_EQ(status(), "Загружается…");
    source_.refuse();
    EXPECT_EQ(status(), "Не прочиталось: отказ");
    // Вернулись на вкладку - ещё раз.
    view_.hide();
    view_.show();
    ASSERT_TRUE(test::waitFor([this] { return source_.isAsked(); }));
    settle();
    EXPECT_EQ(status(), "Загружено строк: 100, есть ещё");

    rows_->setCurrentIndex(rows_->model()->index(3, 0));
    child<QPushButton>("open")->click();
    ASSERT_TRUE(opened_.has_value());
    opened_.reset();
    Q_EMIT rows_->activated(rows_->model()->index(4, 0));
    EXPECT_TRUE(opened_.has_value());

    source_.clear();
    change();
    EXPECT_EQ(status(), "Записей нет");
    opened_.reset();
    child<QPushButton>("open")->click();
    EXPECT_FALSE(opened_.has_value());
}

} // namespace
} // namespace platform::ui
