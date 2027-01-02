#include "CatalogMenu.hpp"

#include <gtest/gtest.h>

#include <QLineEdit>
#include <QString>
#include <QTreeWidget>
#include <string>
#include <vector>

namespace platform::ui {
namespace {

std::vector<client::CatalogItem> catalog() {
    std::vector<client::CatalogItem> items;
    for (int i = 0; i < 3000; ++i) {
        const std::string number = std::to_string(i);
        items.push_back({"Торговля", "Картотека " + number, "trade_" + number});
    }
    items.push_back({"Платформа", "Пользователи", "platform_user"});
    return items;
}

// Тысячи картотек не перечисляются все сразу (D-133, D-156).
TEST(CatalogMenu, CreatesRowsByPartsAndFinds) {
    CatalogMenu menu;
    menu.setCatalog(catalog());
    const auto* tree = menu.findChild<QTreeWidget*>(QStringLiteral("catalog"));
    auto* find = menu.findChild<QLineEdit*>(QStringLiteral("find"));
    ASSERT_EQ(tree->topLevelItemCount(), 2);
    // 100 картотек и строка «Ещё 2900».
    EXPECT_EQ(tree->topLevelItem(0)->childCount(), CatalogMenu::kShown + 1);
    EXPECT_EQ(tree->topLevelItem(0)->child(CatalogMenu::kShown)->text(0).toStdString(),
              "Ещё 2900, уточните поиск");
    // Служебный раздел свёрнут, и строк в нём ещё нет.
    EXPECT_FALSE(tree->topLevelItem(1)->isExpanded());
    EXPECT_EQ(tree->topLevelItem(1)->childCount(), 0);
    tree->topLevelItem(1)->setExpanded(true);
    EXPECT_EQ(tree->topLevelItem(1)->childCount(), 1);

    // Тот же каталог раскрытое не сбрасывает.
    menu.setCatalog(catalog());
    EXPECT_TRUE(tree->topLevelItem(1)->isExpanded());

    find->setText(QStringLiteral("картотека 2999"));
    ASSERT_EQ(tree->topLevelItemCount(), 1);
    ASSERT_EQ(tree->topLevelItem(0)->childCount(), 1);
    EXPECT_EQ(tree->topLevelItem(0)->child(0)->data(0, Qt::UserRole).toString().toStdString(),
              "trade_2999");
    find->setText(QStringLiteral("такой нет"));
    ASSERT_EQ(tree->topLevelItemCount(), 1);
    EXPECT_EQ(tree->topLevelItem(0)->text(0).toStdString(), "Ничего не найдено");
}

// Много разделов тоже не раскрываются все сразу.
TEST(CatalogMenu, KeepsRowsFewOverManySections) {
    std::vector<client::CatalogItem> items;
    for (int section = 0; section < 30; ++section) {
        for (int i = 0; i < 100; ++i) {
            const std::string number = std::to_string(section) + "_" + std::to_string(i);
            items.push_back(
                {"Раздел " + std::to_string(section), "Картотека " + number, "trade_" + number});
        }
    }
    CatalogMenu menu;
    menu.setCatalog(items);
    const auto* tree = menu.findChild<QTreeWidget*>(QStringLiteral("catalog"));
    const auto rows = [tree] {
        int count = 0;
        for (int i = 0; i < tree->topLevelItemCount(); ++i) {
            count += tree->topLevelItem(i)->childCount();
        }
        return count;
    };
    EXPECT_EQ(tree->topLevelItemCount(), 30);
    EXPECT_EQ(rows(), CatalogMenu::kShown);
    menu.findChild<QLineEdit*>(QStringLiteral("find"))->setText(QStringLiteral("картотека"));
    EXPECT_EQ(tree->topLevelItemCount(), 30);
    EXPECT_EQ(rows(), CatalogMenu::kShown);
}

} // namespace
} // namespace platform::ui
