#pragma once

#include <platform/client/Catalog.hpp>

#include <cstddef>
#include <iosfwd>
#include <string>
#include <vector>

namespace platform::client {

// Каталог картотек на экране консоли: частями и с номерами. Целиком он не печатается никогда.
class CatalogPages {
public:
    CatalogPages() = default;
    explicit CatalogPages(std::vector<CatalogItem> items);

    // Следующая часть. Перед первой - разделы с числом картотек, если в одну часть всё не
    // помещается. UsageError, если показано уже всё.
    void printNext(std::ostream& output);
    // Record по номеру из уже показанного. UsageError, если такого номера на экране не было.
    const std::string& record(const std::string& number) const;

private:
    void printSections(std::ostream& output) const;

    std::vector<CatalogItem> items_;
    std::size_t shown_ = 0;
};

} // namespace platform::client
