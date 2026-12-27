#pragma once

#include "InstalledModules.hpp"

namespace platform::server::test {

// Модуль sample, загруженный как настоящий: единица (sample_unit), товар со ссылкой на неё
// (sample_product) и заметка (sample_note).
inline const InstalledModules& sampleModules() {
    static const InstalledModules installed = loadInstalledModules(PLATFORM_TEST_MODULES);
    return installed;
}

} // namespace platform::server::test
