#pragma once

#include "InstalledModules.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace platform::server {

// Файл, который сервер отдаёт клиентам.
struct DeliveredFile {
    // От каталога клиента, через "/": "bin/platform_client".
    std::string path;
    std::uint64_t size = 0;
    // Шестнадцатеричными цифрами.
    std::string sha256;
};

// Клиент для одной ОС вместе с модулями.
struct DeliveredClient {
    // "linux-x86_64".
    std::string target;
    // SHA-256 списка files, шестнадцатеричными цифрами.
    std::string hash = {};
    // "1.4.2-3fa9c12e": версия платформы и начало hash.
    std::string version = {};
    // По порядку путей.
    std::vector<DeliveredFile> files = {};
};

// Поставка (D-120, D-139): каталог с этим сервером, клиентами под все ОС и модулями.
struct Delivery {
    std::filesystem::path folder;
    // Версия платформы и начало хеша списка всех файлов, вместе с серверными. Пусто - это не
    // поставка, а сборка разработчика, или в поставке есть ошибки.
    std::string version = {};
    std::vector<DeliveredClient> clients = {};
    // Файлы клиентов по SHA-256, 32 байта: по нему их скачивают.
    std::map<std::string, std::filesystem::path> files = {};
    // Поставка неполная или испорчена, работать с ней нельзя.
    std::vector<std::string> problems = {};
    // Модули, которых не получат клиенты: базы с ними на той ОС не откроются.
    std::vector<std::string> warnings = {};

    // nullptr - клиента под эту ОС нет.
    const DeliveredClient* find(const std::string& target) const;
};

// Проверяет поставку и составляет списки файлов. Файлы платформы сверяются с SHA256SUMS в корне,
// модули - с их паспортами. folder - каталог, где лежит bin с сервером.
Delivery readDelivery(const std::filesystem::path& folder, const InstalledModules& installed);

} // namespace platform::server
