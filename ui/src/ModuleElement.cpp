#include <platform/ui/ModuleElement.hpp>
#include <platform/ui/ModuleForms.hpp>

namespace platform::ui {

ModuleElement::ModuleElement(QWidget* parent) : QWidget(parent) {}

ModuleElement::~ModuleElement() = default;

ModuleForms::~ModuleForms() = default;

} // namespace platform::ui
