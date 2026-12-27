#pragma once

#include <platform/protocol/Protocol.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <stdexcept>
#include <string>
#include <vector>

namespace platform::server {

constexpr const char* kDefaultSettingsPath = "/etc/platform/server.conf";

// Ошибка в файле настроек или в пути к нему.
class SettingsError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Где сервер принимает клиентов (D-063).
struct NetworkSettings {
    // IP-адрес сетевого интерфейса. 0.0.0.0 - все.
    std::string address = "0.0.0.0";
    std::uint16_t port = protocol::kDefaultPort;
    // Файлы PEM: цепочка сертификатов сервера и закрытый ключ без пароля. Оба пусты - сеть
    // выключена: без TLS сервер клиентов не принимает.
    std::string certificate;
    std::string key;

    bool enabled() const noexcept { return !certificate.empty(); }
};

// Настройки сервера из файла "ключ = значение" (D-062).
struct Settings {
    // Адрес PostgreSQL в формате libpq без dbname: "host=db.local user=platform". Пусто - сервер
    // на этой же машине от имени текущего пользователя. Пароля здесь нет, он в ~/.pgpass.
    std::string postgres;
    // Сколько подключений к PostgreSQL может открыть каждая открытая база для запросов клиентов.
    std::size_t poolSize = 4;
    NetworkSettings network = {};
    // Каталог модулей. Пусто - см. passport::defaultModulesFolder.
    std::string modulesDir;
    // Файл, в который пишет сервер, работающий в фоне. Пусто - см. logPath.
    std::string log;

    // Откуда взяты настройки.
    std::string path = kDefaultSettingsPath;
    // false - файла нет, значения по умолчанию.
    bool loaded = false;
};

// Какой файл читать.
struct SettingsFile {
    std::string path = kDefaultSettingsPath;
    // Задан явно: если его нет, это ошибка.
    bool required = false;
};

// Убирает из начала аргументов "--config ФАЙЛ" и возвращает этот файл; без них - файл по
// умолчанию. SettingsError, если после --config нет пути.
SettingsFile takeSettingsFile(std::vector<std::string>& arguments);

// Разбирает текст файла. Пустые строки и строки, которые начинаются с #, пропускаются.
// Строка без =, неизвестный или повторный ключ, неверное значение, certificate без key или наоборот
// и пароль в адресе PostgreSQL -
// SettingsError с путём и номером строки: "server.conf:3: ...".
Settings parseSettings(std::istream& text, const std::string& path);

// Каталог файлов настроек баз: infobases рядом с файлом настроек сервера (D-116). Путь полный.
std::filesystem::path infobasesFolder(const Settings& settings);

// Читает файл. Файла по умолчанию может не быть: тогда значения по умолчанию.
Settings loadSettings(const SettingsFile& file);

} // namespace platform::server
