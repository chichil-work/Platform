#include <platform/client/Catalog.hpp>
#include <platform/kernel/PlatformModule.hpp>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <map>
#include <utility>

namespace platform::client {

namespace {

// Строчные вместо заглавных: латиница и русские буквы в UTF-8, остальное без изменений.
std::string lowered(std::string text) {
    constexpr unsigned char kFirst = 0xD0;
    constexpr unsigned char kSecond = 0xD1;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const auto symbol = static_cast<unsigned char>(text[i]);
        if (symbol >= 'A' && symbol <= 'Z') {
            text[i] = static_cast<char>(symbol - 'A' + 'a');
        } else if (symbol == kFirst && i + 1 < text.size()) {
            const auto next = static_cast<unsigned char>(text[i + 1]);
            if (next >= 0x90 && next <= 0x9F) { // А-П
                text[i + 1] = static_cast<char>(next + 0x20);
            } else if (next >= 0xA0 && next <= 0xAF) { // Р-Я
                text[i] = static_cast<char>(kSecond);
                text[i + 1] = static_cast<char>(next - 0x20);
            } else if (next == 0x81) { // Ё
                text[i] = static_cast<char>(kSecond);
                text[i + 1] = static_cast<char>(0x91);
            }
            ++i;
        }
    }
    return text;
}

} // namespace

std::vector<CatalogItem> buildCatalog(const kernel::Schema& schema,
                                      const protocol::Catalog& readable) {
    std::map<std::string, protocol::CatalogRecord> allowed;
    for (const protocol::CatalogRecord& record : readable.records) {
        allowed.emplace(record.record, record);
    }
    std::map<std::string, std::vector<CatalogItem>> sections;
    for (const kernel::ModuleDescriptor& module : schema.modules()) {
        sections[module.name];
    }
    for (const auto& record : schema.records()) {
        const auto found = allowed.find(record->name);
        if (readable.all || found != allowed.end()) {
            const bool change = readable.all || found->second.change;
            const bool markDeleted = readable.all || found->second.markDeleted;
            sections[record->module].push_back(
                {{}, kernel::displayTitle(*record), record->name, change, markDeleted});
        }
    }
    std::vector<CatalogItem> catalog;
    const auto append = [&](const kernel::ModuleDescriptor& module) {
        std::vector<CatalogItem>& items = sections[module.name];
        std::sort(items.begin(), items.end(),
                  [](const CatalogItem& left, const CatalogItem& right) {
                      return std::pair(lowered(left.title), left.record) <
                             std::pair(lowered(right.title), right.record);
                  });
        for (CatalogItem& item : items) {
            item.section = kernel::displayTitle(module);
            catalog.push_back(std::move(item));
        }
    };
    const kernel::ModuleDescriptor* service = nullptr;
    for (const kernel::ModuleDescriptor& module : schema.modules()) {
        if (module.name == kernel::kPlatformModuleName) {
            service = &module;
        } else {
            append(module);
        }
    }
    if (service != nullptr) {
        append(*service);
    }
    return catalog;
}

std::vector<CatalogItem> findInCatalog(const std::vector<CatalogItem>& catalog,
                                       const std::string& text) {
    const std::string wanted = lowered(text);
    std::vector<CatalogItem> found;
    std::copy_if(catalog.begin(), catalog.end(), std::back_inserter(found),
                 [&wanted](const CatalogItem& item) {
                     return lowered(item.title).find(wanted) != std::string::npos ||
                            item.record.find(wanted) != std::string::npos ||
                            lowered(item.section).find(wanted) != std::string::npos;
                 });
    return found;
}

} // namespace platform::client
