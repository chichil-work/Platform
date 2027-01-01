#pragma once

#include <platform/ui/Export.hpp>
#include <platform/ui/ModuleElement.hpp>

#include <QWidget>

namespace platform::ui {

// Клиентская часть модуля (D-149). Объект один и живёт до конца процесса.
class PLATFORM_UI_EXPORT ModuleForms {
public:
    ModuleForms() = default;
    ModuleForms(const ModuleForms&) = delete;
    ModuleForms& operator=(const ModuleForms&) = delete;
    virtual ~ModuleForms();

    // Новый элемент окна. Владеет им parent.
    virtual ModuleElement* createElement(QWidget& parent) const = 0;
};

} // namespace platform::ui
