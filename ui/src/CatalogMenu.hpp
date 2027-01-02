#pragma once

#include <platform/client/Catalog.hpp>

#include <QString>
#include <QWidget>
#include <map>
#include <string>
#include <vector>

class QLineEdit;
class QTreeWidget;
class QTreeWidgetItem;

namespace platform::ui {

// Меню картотек по разделам с поиском (D-133). Картотек могут быть тысячи, поэтому строки раздела
// создаются, когда он раскрыт, и не больше kShown (D-156).
class CatalogMenu : public QWidget {
    Q_OBJECT

public:
    static constexpr int kShown = 100;

    explicit CatalogMenu(QWidget* parent = nullptr);

    // Тот же каталог ничего не меняет: раскрытое и выбранное остаются.
    void setCatalog(std::vector<client::CatalogItem> catalog);

Q_SIGNALS:
    void chosen(const QString& record);
    // Пользователь перешёл в поиск: пора перечитать каталог.
    void searchFocused();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    // Строки одного раздела из found_.
    struct Section {
        QString title;
        std::vector<client::CatalogItem> items;
        // Модуль platform: без поиска свёрнут, если есть другие.
        bool service = false;
    };

    void fill();
    void expand(QTreeWidgetItem* section);
    void activate(const QTreeWidgetItem* item);

    std::vector<client::CatalogItem> catalog_;
    std::vector<Section> sections_;
    // Что пользователь сам раскрыл или свернул, по названию раздела.
    std::map<QString, bool> expanded_;
    bool filled_ = false;
    bool filling_ = false;
    QLineEdit* find_ = nullptr;
    QTreeWidget* tree_ = nullptr;
};

} // namespace platform::ui
