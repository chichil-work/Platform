#pragma once

#include <QMainWindow>
#include <string_view>

namespace platform::ui {

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(std::string_view version);
};

} // namespace platform::ui
