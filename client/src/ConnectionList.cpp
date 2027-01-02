#include <platform/client/CommandAddress.hpp>
#include <platform/client/ConnectionList.hpp>
#include <platform/passport/KeyValueText.hpp>

#include <algorithm>
#include <exception>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace platform::client {

namespace {

namespace fs = std::filesystem;

constexpr const char* kSettings = ".conf";
constexpr const char* kCertificate = ".crt";
constexpr const char* kSelected = "selected";

std::string readFile(const fs::path& file) {
    std::ifstream input(file, std::ios::binary);
    if (!input) {
        throw std::runtime_error("Не удалось прочитать " + file.string());
    }
    // Не istreambuf_iterator: GCC 13 видит в нём мнимый нулевой указатель.
    std::ostringstream text;
    text << input.rdbuf();
    return text.str();
}

// Через временный файл: после сбоя остаётся прежний или новый целиком.
void writeFile(const fs::path& file, const std::string& text) {
    fs::path unfinished = file;
    unfinished += ".new";
    std::ofstream output(unfinished, std::ios::binary | std::ios::trunc);
    output << text;
    output.close();
    if (!output) {
        throw std::runtime_error("Не удалось записать " + unfinished.string());
    }
    fs::rename(unfinished, file);
}

// Только блоки сертификатов: закрытому ключу из того же файла в настройках не место.
std::string certificatesIn(const fs::path& file) {
    const std::string text = readFile(file);
    const std::string begin = "-----BEGIN CERTIFICATE-----";
    const std::string end = "-----END CERTIFICATE-----";
    std::string found;
    for (std::size_t from = text.find(begin); from != std::string::npos;
         from = text.find(begin, from + 1)) {
        const std::size_t last = text.find(end, from);
        if (last == std::string::npos) {
            break;
        }
        found += text.substr(from, last + end.size() - from) + '\n';
    }
    if (found.empty()) {
        throw std::invalid_argument("В файле " + file.string() +
                                    " нет сертификата. Нужен server.crt, а не server.key");
    }
    return found;
}

// Значение поля для файла "ключ = значение": без пробелов по краям, в одну строку, не пустое.
std::string field(const std::string& value, const std::string& title, bool required = true) {
    if (value.find_first_of("\r\n") != std::string::npos) {
        throw std::invalid_argument(title + ": в значении не должно быть переводов строки");
    }
    const std::string result(passport::trim(value));
    if (required && result.empty()) {
        throw std::invalid_argument("Не заполнено поле «" + title + "»");
    }
    return result;
}

SavedConnection readConnection(const fs::path& file, const kernel::Uuid& id) {
    std::istringstream text(readFile(file));
    SavedConnection connection{.id = id};
    for (const passport::KeyValue& item : passport::parseKeyValues(text, file.string())) {
        if (item.key == "name") {
            connection.name = item.value;
        } else if (item.key == "address") {
            connection.host = item.value;
        } else if (item.key == "port") {
            connection.port = parsePort(item.value);
        } else if (item.key == "infobase") {
            connection.infobase = item.value;
        } else if (item.key == "login") {
            connection.login = item.value;
        }
    }
    if (connection.name.empty() || connection.host.empty() || connection.infobase.empty()) {
        throw std::runtime_error(file.string() + ": не заполнены name, address или infobase");
    }
    return connection;
}

} // namespace

ConnectionList::ConnectionList(fs::path folder) : folder_(std::move(folder)) {}

ConnectionList::Loaded ConnectionList::load() const {
    Loaded loaded;
    std::error_code missing;
    for (const fs::directory_entry& entry : fs::directory_iterator(folder_, missing)) {
        const std::optional<kernel::Uuid> id = kernel::Uuid::parse(entry.path().stem().string());
        if (!id || entry.path().extension() != kSettings) {
            continue;
        }
        try {
            SavedConnection connection = readConnection(entry.path(), *id);
            if (!fs::exists(fileOf(*id, kCertificate))) {
                throw std::runtime_error("Подключение «" + connection.name +
                                         "»: нет копии сертификата, удалите " +
                                         entry.path().string());
            }
            loaded.connections.push_back(std::move(connection));
        } catch (const std::exception& error) {
            loaded.problems.push_back(error.what());
        }
    }
    std::sort(loaded.connections.begin(), loaded.connections.end(),
              [](const SavedConnection& left, const SavedConnection& right) {
                  return left.name != right.name ? left.name < right.name : left.id < right.id;
              });
    return loaded;
}

kernel::Uuid ConnectionList::save(SavedConnection connection, const fs::path& certificate) {
    connection.name = field(connection.name, "Название");
    connection.host = field(connection.host, "Адрес");
    connection.infobase = field(connection.infobase, "База");
    connection.login = field(connection.login, "Логин", false);
    if (connection.port == 0) {
        throw std::invalid_argument("Порт - целое число от 1 до 65535");
    }
    if (connection.id.isNil()) {
        if (certificate.empty()) {
            throw std::invalid_argument("Выберите файл сертификата сервера");
        }
        connection.id = kernel::Uuid::generateV7();
    }
    // Сертификат проверяется до того, как что-то записано.
    const std::string copy = certificate.empty() ? std::string() : certificatesIn(certificate);
    fs::create_directories(folder_);
    if (!copy.empty()) {
        writeFile(fileOf(connection.id, kCertificate), copy);
    }
    writeFile(fileOf(connection.id, kSettings),
              "name = " + connection.name + "\naddress = " + connection.host +
                  "\nport = " + std::to_string(connection.port) +
                  "\ninfobase = " + connection.infobase + "\nlogin = " + connection.login + '\n');
    return connection.id;
}

void ConnectionList::remove(const kernel::Uuid& id) {
    // Сначала настройки: без них подключения нет.
    fs::remove(fileOf(id, kSettings));
    fs::remove(fileOf(id, kCertificate));
}

ServerAddress ConnectionList::address(const SavedConnection& connection) const {
    return {connection.host, connection.port, fileOf(connection.id, kCertificate).string()};
}

std::optional<kernel::Uuid> ConnectionList::selected() const {
    std::ifstream input(folder_ / kSelected);
    std::string text;
    input >> text;
    return kernel::Uuid::parse(text);
}

void ConnectionList::select(const kernel::Uuid& id) {
    fs::create_directories(folder_);
    writeFile(folder_ / kSelected, id.toString() + '\n');
}

fs::path ConnectionList::fileOf(const kernel::Uuid& id, const char* extension) const {
    return folder_ / (id.toString() + extension);
}

} // namespace platform::client
