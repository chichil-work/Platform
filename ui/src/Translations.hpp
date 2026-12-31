#pragma once

#include <QApplication>

namespace platform::ui {

// Русские подписи стандартных кнопок Qt, русские даты и числа. false - файла qtbase_ru нет: окна
// работают, но стандартные кнопки подписаны по-английски.
bool useRussian(QApplication& application);

} // namespace platform::ui
