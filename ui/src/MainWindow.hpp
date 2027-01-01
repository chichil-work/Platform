#pragma once

#include <platform/ui/ModuleForms.hpp>

#include <QMainWindow>
#include <string>
#include <string_view>

class QVBoxLayout;

namespace platform::ui {

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(std::string_view version);

    // Элемент модуля под тем, что уже есть в окне. Не создался - вместо него предупреждение.
    void addModuleElement(const std::string& module, const ModuleForms& forms);
    void addWarning(const std::string& text);

private:
    QVBoxLayout* content_ = nullptr;
};

} // namespace platform::ui
