#pragma once

#include <platform/ui/ModuleElement.hpp>

#include <QWidget>

namespace platform::sample {

// Элемент окна тестового модуля: поле и кнопка, которая отдаёт текст платформе.
class SampleElement : public ui::ModuleElement {
    Q_OBJECT

public:
    explicit SampleElement(QWidget* parent);
};

} // namespace platform::sample
