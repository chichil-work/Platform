#pragma once

#include <platform/storage/TableDefinition.hpp>
#include <platform/storage/TableRows.hpp>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

// Файл резервной копии информационной базы (D-075). Устройство - server/proto/.../backup.proto.
namespace platform::server {

// Версия формата файла. Растёт, когда старая сборка уже не сможет прочитать новый файл.
inline constexpr std::uint32_t kBackupFormat = 1;

// Файл - не копия платформы, повреждён, не дописан или его не записать.
class BackupError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct BackupModule {
    std::string name;
    std::int64_t version = 0;

    friend bool operator==(const BackupModule&, const BackupModule&) = default;
};

// Паспорт копии.
struct BackupHeader {
    std::uint32_t format = kBackupFormat;
    std::string platformVersion;
    // Версия поставки. Пусто - сборка разработчика.
    std::string delivery = {};
    // "postgresql".
    std::string sourceEngine;
    std::string infobase;
    // Пусто - язык сортировки не задан.
    std::string locale;
    // Время начала копии, DateTime платформы.
    std::string createdAt;
    std::vector<BackupModule> modules;
};

struct BackupTable {
    storage::TableDefinition definition;
    std::uint64_t rows = 0;
};

struct BackupContents {
    BackupHeader header;
    std::vector<BackupTable> tables;
    std::uint64_t rows = 0;
    // Размер файла.
    std::uintmax_t bytes = 0;
};

// Пишет копию в ФАЙЛ.part и только в finish() переименовывает в ФАЙЛ: недописанный файл не
// выглядит копией. Без finish() ФАЙЛ.part удаляется. Файл доступен только владельцу: в нём все
// данные базы.
class BackupWriter {
public:
    // BackupError, если ФАЙЛ уже есть: прежняя копия не перезаписывается.
    BackupWriter(const std::filesystem::path& path, const BackupHeader& header);
    BackupWriter(const BackupWriter&) = delete;
    BackupWriter& operator=(const BackupWriter&) = delete;
    ~BackupWriter();

    // Следующая таблица. Предыдущая на этом заканчивается.
    void beginTable(const storage::TableDefinition& table);
    // Строки текущей таблицы, значения по порядку её колонок.
    void writeRows(const std::vector<storage::ValueRow>& rows);
    // Дописывает конец, закрывает файл и переименовывает его.
    BackupContents finish();

private:
    struct State;
    std::unique_ptr<State> state_;
};

using BackupRowsHandler = std::function<void(const storage::TableDefinition& table,
                                             const std::vector<storage::ValueRow>& rows)>;

// Читает копию целиком и проверяет: начало, версию формата, порядок частей, число строк,
// контрольную сумму, конец. Любая ошибка - BackupError. onRows получает строки по частям ещё до
// того, как проверен конец файла: чтобы ничего не делать с повреждённой копией, её читают дважды.
BackupContents readBackup(const std::filesystem::path& path, const BackupRowsHandler& onRows = {});

} // namespace platform::server
