#include <platform/client/Tabs.hpp>

#include <algorithm>
#include <set>

namespace platform::client {

std::vector<Tab> arrangeTabs(const std::vector<Tab>& shown, const std::vector<std::string>& lists,
                             const std::vector<RecordKey>& opened,
                             const std::vector<RecordKey>& elsewhere) {
    std::vector<Tab> open;
    for (const std::string& record : lists) {
        open.push_back({protocol::FormKind::List, record});
    }
    for (const std::vector<RecordKey>* records : {&opened, &elsewhere}) {
        for (const RecordKey& key : *records) {
            open.push_back({protocol::FormKind::Record, key.record, key.id});
        }
    }
    std::set<Tab> left(open.begin(), open.end());
    std::vector<Tab> tabs;
    // erase убирает и повторы: запись, пока загружается, может быть в обоих наборах.
    std::copy_if(shown.begin(), shown.end(), std::back_inserter(tabs),
                 [&left](const Tab& tab) { return left.erase(tab) > 0; });
    std::copy_if(open.begin(), open.end(), std::back_inserter(tabs),
                 [&left](const Tab& tab) { return left.erase(tab) > 0; });
    return tabs;
}

} // namespace platform::client
