#pragma once

#include <platform/ui/Export.hpp>

#include <QString>
#include <QWidget>

namespace platform::ui {

// Элемент окна, который даёт модуль (D-149). Модуль наследует его и посылает сигнал платформе.
class PLATFORM_UI_EXPORT ModuleElement : public QWidget {
    Q_OBJECT

public:
    explicit ModuleElement(QWidget* parent = nullptr);
    ~ModuleElement() override;

Q_SIGNALS:
    // Сообщение пользователю, платформа показывает его в строке состояния.
    void messagePosted(const QString& text);
};

} // namespace platform::ui
