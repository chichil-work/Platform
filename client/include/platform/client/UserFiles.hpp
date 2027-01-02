#pragma once

#include <filesystem>
#include <memory>
#include <optional>

// Всё, что в клиентской библиотеке зависит от ОС (D-099): место файлов пользователя и блокировка
// каталога. Реализация - в UserFilesLinux.cpp и UserFilesWindows.cpp.
namespace platform::client {

// Каталог черновиков пользователя ОС (D-092). Его может ещё не быть. Пусто - домашний каталог
// неизвестен.
std::filesystem::path userDraftsFolder();
// Каталог сохранённых подключений (D-155). О нём - то же самое.
std::filesystem::path userConnectionsFolder();
// Каталог, где загрузчик держит версии клиента (D-121). О нём - то же самое.
std::filesystem::path userVersionsFolder();

// Блокировка файла между программами и внутри одной. Снимается деструктором, а если программа
// завершилась или убита - самой ОС.
class FileLock {
public:
    // Создаёт файл, если его нет. Обе бросают std::runtime_error, если файл не открывается.
    // Ждёт, пока блокировку отпустят другие.
    static FileLock wait(const std::filesystem::path& file);
    // nullopt - её держит кто-то другой.
    static std::optional<FileLock> tryTake(const std::filesystem::path& file);

    FileLock(FileLock&& other) noexcept;
    FileLock(const FileLock&) = delete;
    FileLock& operator=(const FileLock&) = delete;
    FileLock& operator=(FileLock&&) = delete;
    ~FileLock();

private:
    // Открытый файл. Его закрытие снимает блокировку.
    struct File;

    explicit FileLock(std::unique_ptr<File> file) noexcept;

    std::unique_ptr<File> file_;
};

} // namespace platform::client
