#include "SampleForms.hpp"

#include <platform/ui/ModuleEntry.hpp>

#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QString>
#include <QVBoxLayout>
#include <stdexcept>

namespace platform::sample {

SampleElement::SampleElement(QWidget* parent) : ui::ModuleElement(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(new QLabel(tr("Элемент из модуля sample")));
    auto* edit = new QLineEdit;
    edit->setPlaceholderText(tr("Наименование"));
    layout->addWidget(edit);
    auto* button = new QPushButton(tr("Сообщить платформе"));
    layout->addWidget(button);
    connect(button, &QPushButton::clicked, this,
            [this, edit] { Q_EMIT messagePosted(tr("Модуль получил: %1").arg(edit->text())); });
}

namespace {

class Forms final : public ui::ModuleForms {
public:
    ui::ModuleElement* createElement(QWidget& parent) const override {
        // Для проверки, что исключение модуля доходит до платформы.
        if (parent.property("sampleFail").toBool()) {
            throw std::runtime_error("Ошибка формы модуля");
        }
        return new SampleElement(&parent);
    }
};

} // namespace

} // namespace platform::sample

PLATFORM_CLIENT_MODULE(sample, platform::sample::Forms)
