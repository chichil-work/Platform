#pragma once

#include <platform/kernel/Schema.hpp>
#include <platform/protocol/Protocol.hpp>

#include <string>
#include <vector>

// Каталог картотек (D-133): что пользователь может открыть. Картотек могут быть тысячи, поэтому
// показывать его нужно частями.
namespace platform::client {

struct CatalogItem {
    // Название модуля и Record, а если их нет - имена.
    std::string section;
    std::string title;
    std::string record;
    // Можно ли менять и помечать на удаление (D-146). Решает всё равно сервер.
    bool change = false;
    bool markDeleted = false;

    friend bool operator==(const CatalogItem&, const CatalogItem&) = default;
};

// Картотеки по разделам в порядке модулей, служебный модуль platform - последним. Внутри раздела -
// по алфавиту. readable - ответ сервера.
std::vector<CatalogItem> buildCatalog(const kernel::Schema& schema,
                                      const protocol::Catalog& readable);

// Картотеки, у которых text есть в названии, имени или названии раздела. Регистр латиницы и русских
// букв не важен. Пустой text - все.
std::vector<CatalogItem> findInCatalog(const std::vector<CatalogItem>& catalog,
                                       const std::string& text);

} // namespace platform::client
