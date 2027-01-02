#pragma once

#include <platform/client/ConnectionTypes.hpp>
#include <platform/kernel/Uuid.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

// Сохранённые подключения пользователя (D-155), без Qt: ими пользуются окна и загрузчик.
namespace platform::client {

// Пароля здесь нет.
struct SavedConnection {
    // Нулевой - ещё не сохранено.
    kernel::Uuid id = {};
    std::string name = {};
    std::string host = {};
    std::uint16_t port = protocol::kDefaultPort;
    std::string infobase = {};
    // С каким логином входили в последний раз.
    std::string login = {};
};

// На подключение - файл <id>.conf и копия сертификата <id>.crt: две программы не затирают друг
// другу список, а негодный файл не прячет остальные. Все изменяющие методы бросают
// std::runtime_error или std::invalid_argument с текстом для пользователя.
class ConnectionList {
public:
    // Каталога может ещё не быть: он появится при первой записи.
    explicit ConnectionList(std::filesystem::path folder);

    struct Loaded {
        // По названию.
        std::vector<SavedConnection> connections;
        // Какие файлы не прочитаны и почему.
        std::vector<std::string> problems;
    };
    Loaded load() const;

    // Возвращает id: новому подключению даёт его сам. certificate - файл PEM, из него берутся
    // только сертификаты. Пусто - остаётся прежняя копия, новому подключению так нельзя.
    kernel::Uuid save(SavedConnection connection, const std::filesystem::path& certificate = {});
    // Черновики остаются.
    void remove(const kernel::Uuid& id);

    // Куда подключаться: сертификат - копия из каталога.
    ServerAddress address(const SavedConnection& connection) const;

    // Последнее выбранное. nullopt - не выбиралось.
    std::optional<kernel::Uuid> selected() const;
    void select(const kernel::Uuid& id);

private:
    std::filesystem::path fileOf(const kernel::Uuid& id, const char* extension) const;

    std::filesystem::path folder_;
};

} // namespace platform::client
