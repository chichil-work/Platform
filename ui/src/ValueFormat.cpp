#include "ValueFormat.hpp"

#include <platform/kernel/ValueText.hpp>

#include <QDateTime>
#include <QTimeZone>
#include <chrono>
#include <string>
#include <variant>

namespace platform::ui {

QString shownValue(const kernel::Value& value) {
    if (const auto* flag = std::get_if<bool>(&value)) {
        return *flag ? QStringLiteral("Да") : QStringLiteral("Нет");
    }
    if (const auto* date = std::get_if<kernel::Date>(&value)) {
        return QDate::fromString(QString::fromStdString(date->toString()), Qt::ISODate)
            .toString(QStringLiteral("dd.MM.yyyy"));
    }
    if (const auto* moment = std::get_if<kernel::DateTime>(&value)) {
        const auto since = std::chrono::duration_cast<std::chrono::milliseconds>(
            moment->timePoint().time_since_epoch());
        return QDateTime::fromMSecsSinceEpoch(since.count())
            .toString(QStringLiteral("dd.MM.yyyy HH:mm"));
    }
    QString text = QString::fromStdString(kernel::valueText(value).value_or(""));
    if (std::holds_alternative<kernel::Decimal>(value)) {
        text.replace(u'.', u',');
    }
    return text;
}

std::optional<kernel::Value> parseLocalTime(const QString& text) {
    const QString written = text.trimmed();
    QDateTime moment = QDateTime::fromString(written, QStringLiteral("dd.MM.yyyy HH:mm"));
    if (!moment.isValid()) {
        moment = QDate::fromString(written, QStringLiteral("dd.MM.yyyy")).startOfDay();
    }
    if (!moment.isValid()) {
        return std::nullopt;
    }
    const std::string utc =
        moment.toUTC().toString(QStringLiteral("yyyy-MM-ddTHH:mm:ssZ")).toStdString();
    const std::optional<kernel::DateTime> parsed = kernel::DateTime::parse(utc);
    return parsed ? std::optional<kernel::Value>(*parsed) : std::nullopt;
}

} // namespace platform::ui
