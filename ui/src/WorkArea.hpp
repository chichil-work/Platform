#pragma once

#include "CatalogMenu.hpp"
#include "ListView.hpp"
#include <platform/client/ClientSession.hpp>
#include <platform/client/Tabs.hpp>

#include <QString>
#include <QWidget>
#include <map>
#include <set>
#include <string>
#include <vector>

class QPushButton;
class QTabWidget;
class QTimer;

namespace platform::ui {

// Меню картотек и вкладки того, что открыто у пользователя (D-090, D-150). Страница записи -
// заглушка до 7.6.
class WorkArea : public QWidget {
    Q_OBJECT

public:
    // session переживает этот объект, вход уже выполнен.
    explicit WorkArea(client::ClientSession& session, QWidget* parent = nullptr);

    // Открытое изменилось: вкладки приводятся в соответствие. Выбранная остаётся выбранной.
    void refresh();
    // Связь снова есть: права и названия перечитываются.
    void online();
    // Записи этих Record изменились, пустой набор - могли измениться любые.
    void recordsChanged(const std::set<std::string>& records);
    // Права и с ними меню перечитываются (D-156).
    void refreshCatalog();

Q_SIGNALS:
    void message(const QString& text);

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    bool isOnline() const;
    bool isLoaded(const client::Tab& tab) const;
    void openList(const QString& record);
    void select(int index);
    // Запись выбранной вкладки ещё не загружена - загружается.
    void load(const client::Tab& tab);
    void close(int index);
    // Названия записей, которых ещё не спрашивали, одним запросом.
    void askNames();
    // Названия вкладок и текст страниц.
    void describe();
    QString recordTitle(const std::string& record) const;
    QString title(const client::Tab& tab) const;
    QString page(const client::Tab& tab) const;
    // Список вкладки, nullptr - это запись.
    ListView* listAt(int index) const;
    QWidget* createPage(const client::Tab& tab);
    void openRecord(const client::RecordKey& key);
    // Выбирает вкладку, если она есть.
    void show(const client::Tab& tab);
    // Один набор подписок на все загруженные списки (D-145).
    void subscribe();
    // Перечитывает списки, которых касаются накопленные изменения.
    void refreshLists();

    client::ClientSession& session_;
    std::vector<client::Tab> shown_;
    std::map<client::RecordKey, QString> names_;
    std::set<client::RecordKey> asked_;
    std::set<client::RecordKey> loading_;
    std::map<client::RecordKey, QString> failures_;
    bool askingCatalog_ = false;
    std::set<std::string> subscribed_;
    // Изменившееся, пока копятся уведомления.
    std::set<std::string> changed_;
    QTimer* changes_ = nullptr;
    CatalogMenu* menu_ = nullptr;
    QPushButton* toggle_ = nullptr;
    QTabWidget* tabs_ = nullptr;
};

} // namespace platform::ui
