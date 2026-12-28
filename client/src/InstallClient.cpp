#include "InstallClient.hpp"

#include "OwnFiles.hpp"
#include <platform/client/UserFiles.hpp>
#include <platform/passport/FileHash.hpp>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <system_error>
#include <thread>
#include <vector>

namespace platform::client {

namespace fs = std::filesystem;

namespace {

constexpr const char* kUnfinished = ".part";
constexpr const char* kReplaced = ".old";

// Сервер проверен сертификатом, но писать за пределы каталога версии не должен и он.
bool staysInside(const fs::path& path) {
    return !path.empty() && !path.has_root_path() &&
           std::none_of(path.begin(), path.end(),
                        [](const fs::path& part) { return part == ".." || part == "."; });
}

void requireSafeNames(const ServerInfo& server) {
    const fs::path version = pathOf(server.clientVersion);
    if (!staysInside(version) || version.has_parent_path() ||
        !std::all_of(server.files.begin(), server.files.end(),
                     [](const DeliveryFile& file) { return staysInside(pathOf(file.path)); })) {
        throw std::runtime_error("Сервер прислал неверный список файлов клиента");
    }
}

bool isSame(const fs::path& path, const DeliveryFile& file) {
    std::error_code error;
    return fs::file_size(path, error) == file.size && !error &&
           passport::fileSha256(path) == passport::toHex(file.sha256);
}

FileLock waitForOthers(const fs::path& file, const Report& report) {
    if (std::optional<FileLock> lock = FileLock::tryTake(file)) {
        return std::move(*lock);
    }
    report("Клиента уже ставит другой загрузчик, ждём его");
    return FileLock::wait(file);
}

// Кладёт в folder то, что уже есть в других каталогах, и возвращает то, чего нет нигде.
std::vector<DeliveryFile> copyKnown(const fs::path& versions, const fs::path& folder,
                                    const std::vector<DeliveryFile>& files) {
    std::vector<fs::path> others;
    for (const fs::directory_entry& entry : fs::directory_iterator(versions)) {
        if (entry.is_directory() && entry.path() != folder) {
            others.push_back(entry.path());
        }
    }
    std::vector<DeliveryFile> missing;
    for (const DeliveryFile& file : files) {
        const fs::path path = pathOf(file.path);
        const fs::path target = folder / path;
        if (isSame(target, file)) {
            continue;
        }
        const auto known = std::find_if(others.begin(), others.end(), [&](const fs::path& other) {
            return isSame(other / path, file);
        });
        if (known == others.end()) {
            missing.push_back(file);
            continue;
        }
        fs::create_directories(target.parent_path());
        fs::copy_file(*known / path, target, fs::copy_options::overwrite_existing);
    }
    return missing;
}

// Дописывает файл до конца. Что получилось, проверяет вызывающий.
void downloadRest(const fs::path& target, const DeliveryFile& file, const ReadPart& readPart) {
    std::error_code absent;
    std::uint64_t size = fs::file_size(target, absent);
    if (absent || size >= file.size) {
        size = 0;
    }
    std::ofstream output(target, std::ios::binary | (size == 0 ? std::ios::trunc : std::ios::app));
    while (size < file.size) {
        const std::string part = readPart(file, size);
        if (part.empty() || part.size() > file.size - size) {
            throw std::runtime_error("Сервер отдал файл " + file.path + " не той длины");
        }
        size += part.size();
        // После обрыва пригодится всё, что уже пришло.
        output << part << std::flush;
        if (!output) {
            break;
        }
    }
    output.close();
    if (!output) {
        throw std::runtime_error("Не удалось записать " + target.string() +
                                 ". Проверьте, есть ли место на диске");
    }
}

void download(const fs::path& target, const DeliveryFile& file, const ReadPart& readPart) {
    fs::create_directories(target.parent_path());
    // Второй раз - если испорчено то, что осталось от прошлого запуска.
    for (int attempt = 0; attempt < 2; ++attempt) {
        downloadRest(target, file, readPart);
        if (isSame(target, file)) {
            return;
        }
        fs::remove(target);
    }
    throw std::runtime_error("Файл " + file.path + " скачан с ошибками. Повторите позже");
}

// Под Windows антивирус ненадолго открывает только что записанные файлы, и каталог с ними не
// переименовать.
void renameFolder(const fs::path& from, const fs::path& to) {
    std::error_code error;
    for (int attempt = 0; attempt < 20; ++attempt) {
        fs::rename(from, to, error);
        if (!error) {
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    throw std::runtime_error("Не удалось переименовать " + from.string() + ": " + error.message() +
                             ". Закройте программы, которые его используют, и повторите");
}

// Недокачанные и заменённые каталоги. Кому-то нужны они быть не могут: блокировка у нас.
void removeLeftovers(const fs::path& versions) {
    std::error_code ignored;
    std::vector<fs::path> leftovers;
    for (const fs::directory_entry& entry : fs::directory_iterator(versions, ignored)) {
        if (entry.path().extension() == kUnfinished || entry.path().extension() == kReplaced) {
            leftovers.push_back(entry.path());
        }
    }
    for (const fs::path& path : leftovers) {
        fs::remove_all(path, ignored);
    }
}

} // namespace

fs::path installClient(const fs::path& versions, const ServerInfo& server, const ReadPart& readPart,
                       const Report& report) {
    requireSafeNames(server);
    const fs::path folder = versions / pathOf(server.clientVersion);
    if (!differentFile(folder, server.files)) {
        return folder;
    }
    fs::create_directories(versions);
    const FileLock lock = waitForOthers(versions / "lock", report);
    // Пока ждали, эту версию мог поставить другой загрузчик.
    if (!differentFile(folder, server.files)) {
        return folder;
    }

    fs::path unfinished = folder;
    unfinished += kUnfinished;
    fs::create_directories(unfinished);
    // Сначала всё, для чего сервер не нужен: до входа он ждёт недолго.
    const std::vector<DeliveryFile> missing = copyKnown(versions, unfinished, server.files);
    if (!missing.empty()) {
        std::uint64_t bytes = 0;
        for (const DeliveryFile& file : missing) {
            bytes += file.size;
        }
        report("Скачивается клиент " + server.clientVersion + ", файлов: " +
               std::to_string(missing.size()) + ", КБ: " + std::to_string((bytes + 1023) / 1024));
        for (const DeliveryFile& file : missing) {
            download(unfinished / pathOf(file.path), file, readPart);
        }
    }
    if (const std::optional<std::string> file = differentFile(unfinished, server.files)) {
        throw std::runtime_error("Файл " + *file + " испорчен на диске. Повторите запуск");
    }
    for (const DeliveryFile& file : server.files) {
        const fs::path path = pathOf(file.path);
        if (*path.begin() == "bin") {
            fs::permissions(unfinished / path,
                            fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec,
                            fs::perm_options::add);
        }
    }
    if (fs::exists(folder)) {
        fs::path replaced = folder;
        replaced += kReplaced;
        fs::remove_all(replaced);
        renameFolder(folder, replaced);
    }
    renameFolder(unfinished, folder);
    removeLeftovers(versions);
    report("Клиент " + server.clientVersion + " установлен");
    return folder;
}

} // namespace platform::client
