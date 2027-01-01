#pragma once

#include <platform/ui/ModuleForms.hpp>

#include <QMainWindow>
#include <string>
#include <string_view>

class QLabel;
class QVBoxLayout;

namespace platform::ui {

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(std::string_view version);

    // Элемент модуля под тем, что уже есть в окне. Не создался - вместо него предупреждение.
    void addModuleElement(const std::string& module, const ModuleForms& forms);
    void addWarning(const std::string& text);
    void addNote(const QString& text);
    // Постоянная надпись в строке состояния, сообщения модулей её не закрывают.
    void showLink(const QString& text);

private:
    QVBoxLayout* content_ = nullptr;
    QLabel* link_ = nullptr;
};

} // namespace platform::ui
