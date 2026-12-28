#include "BackupFile.hpp"

#include <platform/server/backup.pb.h>
#include <platform/storage/StorageError.hpp>

#include <sys/stat.h>

#include <array>
#include <cstddef>
#include <fstream>
#include <optional>
#include <string_view>
#include <system_error>
#include <utility>

namespace platform::server {

namespace {

namespace pb = ::platform::server::backup::v1;

constexpr std::string_view kMagic = "PLATFORM-BACKUP\n";
constexpr std::size_t kLengthBytes = 4;
// Больше одна часть файла не бывает: строки пишутся частями примерно по kBatchBytes.
constexpr std::uint32_t kMaxFrameBytes = 256U * 1024U * 1024U;
constexpr std::size_t kBatchBytes = std::size_t{4} * 1024 * 1024;

constexpr std::array<std::uint32_t, 256> makeCrcTable() noexcept {
    std::array<std::uint32_t, 256> table{};
    for (std::uint32_t i = 0; i < table.size(); ++i) {
        std::uint32_t value = i;
        for (int bit = 0; bit < 8; ++bit) {
            value = (value & 1U) != 0 ? 0xEDB88320U ^ (value >> 1U) : value >> 1U;
        }
        table[i] = value;
    }
    return table;
}

constexpr std::array<std::uint32_t, 256> kCrcTable = makeCrcTable();

// CRC-32 (IEEE 802.3): ловит обрыв и порчу файла, но не подделку.
class Crc32 {
public:
    void add(std::string_view bytes) noexcept {
        for (const char byte : bytes) {
            const auto low = static_cast<std::uint32_t>(static_cast<unsigned char>(byte));
            value_ = kCrcTable[(value_ ^ low) & 0xFFU] ^ (value_ >> 8U);
        }
    }
    std::uint32_t value() const noexcept { return value_ ^ 0xFFFFFFFFU; }

private:
    std::uint32_t value_ = 0xFFFFFFFFU;
};

std::string kindName(storage::ColumnKind kind) {
    switch (kind) {
    case storage::ColumnKind::Boolean:
        return "boolean";
    case storage::ColumnKind::Integer:
        return "integer";
    case storage::ColumnKind::Decimal:
        return "decimal";
    case storage::ColumnKind::String:
        return "string";
    case storage::ColumnKind::Text:
        return "text";
    case storage::ColumnKind::Date:
        return "date";
    case storage::ColumnKind::DateTime:
        return "datetime";
    case storage::ColumnKind::Uuid:
        return "uuid";
    case storage::ColumnKind::Other:
        break;
    }
    throw BackupError("Колонку типа, которого нет в платформе, в копию не записать");
}

std::optional<storage::ColumnKind> kindOf(const std::string& name) {
    constexpr std::array kKinds = {storage::ColumnKind::Boolean,  storage::ColumnKind::Integer,
                                   storage::ColumnKind::Decimal,  storage::ColumnKind::String,
                                   storage::ColumnKind::Text,     storage::ColumnKind::Date,
                                   storage::ColumnKind::DateTime, storage::ColumnKind::Uuid};
    for (const storage::ColumnKind kind : kKinds) {
        if (kindName(kind) == name) {
            return kind;
        }
    }
    return std::nullopt;
}

void toProto(const storage::TableDefinition& table, pb::TableStart& start) {
    start.set_name(table.name);
    for (const storage::ColumnDefinition& column : table.columns) {
        pb::Column& target = *start.add_columns();
        target.set_name(column.name);
        target.set_kind(kindName(column.type.kind));
        target.set_precision(column.type.precision);
        target.set_scale(column.type.scale);
        target.set_max_length(column.type.maxLength);
        target.set_not_null(column.notNull);
        target.set_primary_key(column.primaryKey);
        target.set_indexed(column.indexed);
        target.set_sorted(column.sorted);
        if (column.reference) {
            target.set_reference_table(column.reference->table);
            target.set_reference_cascade(column.reference->cascade);
        }
    }
}

void toProto(const BackupHeader& header, pb::Header& target) {
    target.set_format(header.format);
    target.set_platform_version(header.platformVersion);
    target.set_delivery(header.delivery);
    target.set_source_engine(header.sourceEngine);
    target.set_infobase(header.infobase);
    target.set_locale(header.locale);
    target.set_created_at(header.createdAt);
    for (const BackupModule& module : header.modules) {
        pb::Module& added = *target.add_modules();
        added.set_name(module.name);
        added.set_version(module.version);
    }
}

BackupHeader fromProto(const pb::Header& header) {
    BackupHeader result;
    result.format = header.format();
    result.platformVersion = header.platform_version();
    result.delivery = header.delivery();
    result.sourceEngine = header.source_engine();
    result.infobase = header.infobase();
    result.locale = header.locale();
    result.createdAt = header.created_at();
    for (const pb::Module& module : header.modules()) {
        result.modules.push_back({module.name(), module.version()});
    }
    return result;
}

void writeLength(std::uint32_t length, std::array<char, kLengthBytes>& bytes) noexcept {
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        bytes[i] = static_cast<char>((length >> (8U * i)) & 0xFFU);
    }
}

std::uint32_t readLength(const std::array<char, kLengthBytes>& bytes) noexcept {
    std::uint32_t length = 0;
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        length |= static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[i])) << (8U * i);
    }
    return length;
}

} // namespace

struct BackupWriter::State {
    std::filesystem::path path;
    std::filesystem::path part;
    std::ofstream file;
    Crc32 crc;
    BackupContents contents;
    bool tableOpen = false;
    bool finished = false;

    void write(const pb::Frame& frame, bool counted) {
        std::string payload;
        if (!frame.SerializeToString(&payload) || payload.size() > kMaxFrameBytes) {
            throw BackupError("Не удалось записать часть копии: она слишком велика");
        }
        std::array<char, kLengthBytes> length{};
        writeLength(static_cast<std::uint32_t>(payload.size()), length);
        if (counted) {
            crc.add({length.data(), length.size()});
            crc.add(payload);
        }
        file.write(length.data(), static_cast<std::streamsize>(length.size()));
        file.write(payload.data(), static_cast<std::streamsize>(payload.size()));
        if (!file) {
            throw BackupError("Не удалось записать " + part.string());
        }
    }

    void endTable() {
        pb::Frame frame;
        frame.mutable_table_end()->set_rows(contents.tables.back().rows);
        write(frame, true);
        contents.rows += contents.tables.back().rows;
        tableOpen = false;
    }

    void removePart() noexcept {
        if (file.is_open()) {
            file.close();
        }
        std::error_code ignored;
        std::filesystem::remove(part, ignored);
    }
};

BackupWriter::BackupWriter(const std::filesystem::path& path, const BackupHeader& header)
    : state_(std::make_unique<State>()) {
    State& state = *state_;
    state.path = path;
    state.part = path;
    state.part += ".part";
    if (std::filesystem::exists(path)) {
        throw BackupError("Файл " + path.string() +
                          " уже есть: прежняя копия не перезаписывается. Укажите другой файл");
    }
    try {
        // Права 600 с самого создания: иначе файл успели бы открыть другие.
        const mode_t previousMask = ::umask(S_IRWXG | S_IRWXO);
        state.file.open(state.part, std::ios::binary | std::ios::trunc);
        ::umask(previousMask);
        if (!state.file) {
            throw BackupError("Не удалось создать " + state.part.string());
        }
        std::filesystem::permissions(
            state.part, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write,
            std::filesystem::perm_options::replace);
        state.file.write(kMagic.data(), static_cast<std::streamsize>(kMagic.size()));
        state.crc.add(kMagic);
        pb::Frame frame;
        toProto(header, *frame.mutable_header());
        state.write(frame, true);
        state.contents.header = header;
    } catch (...) {
        state.removePart();
        throw;
    }
}

BackupWriter::~BackupWriter() {
    if (!state_->finished) {
        state_->removePart();
    }
}

void BackupWriter::beginTable(const storage::TableDefinition& table) {
    if (state_->tableOpen) {
        state_->endTable();
    }
    pb::Frame frame;
    toProto(table, *frame.mutable_table_start());
    state_->write(frame, true);
    state_->contents.tables.push_back({table, 0});
    state_->tableOpen = true;
}

void BackupWriter::writeRows(const std::vector<storage::ValueRow>& rows) {
    if (!state_->tableOpen) {
        throw BackupError("Строки в копию пишутся только после начала таблицы");
    }
    pb::Frame frame;
    std::size_t bytes = 0;
    for (const storage::ValueRow& row : rows) {
        pb::Row& added = *frame.mutable_rows()->add_rows();
        for (const kernel::Value& value : row) {
            pb::Cell& cell = *added.add_cells();
            const std::optional<std::string> text = storage::valueToText(value);
            cell.set_is_null(!text);
            if (text) {
                bytes += text->size();
                cell.set_text(*text);
            }
        }
        if (bytes >= kBatchBytes) {
            state_->write(frame, true);
            frame.Clear();
            bytes = 0;
        }
    }
    if (frame.has_rows()) {
        state_->write(frame, true);
    }
    state_->contents.tables.back().rows += rows.size();
}

BackupContents BackupWriter::finish() {
    State& state = *state_;
    if (state.tableOpen) {
        state.endTable();
    }
    pb::Frame frame;
    pb::Footer& footer = *frame.mutable_footer();
    footer.set_tables(state.contents.tables.size());
    footer.set_rows(state.contents.rows);
    footer.set_crc32(state.crc.value());
    state.write(frame, false);
    state.file.close();
    if (!state.file) {
        throw BackupError("Не удалось записать " + state.part.string());
    }
    std::filesystem::rename(state.part, state.path);
    state.finished = true;
    state.contents.bytes = std::filesystem::file_size(state.path);
    return state.contents;
}

namespace {

// Части файла по порядку; контрольная сумма - всех, кроме footer.
class FrameReader {
public:
    explicit FrameReader(const std::filesystem::path& path)
        : path_(path), file_(path, std::ios::binary) {
        if (!file_) {
            throw BackupError("Не удалось открыть " + path.string());
        }
        std::string magic(kMagic.size(), '\0');
        file_.read(magic.data(), static_cast<std::streamsize>(magic.size()));
        if (magic != kMagic) {
            throw BackupError("Файл " + path.string() + " - не резервная копия платформы");
        }
        crc_.add(magic);
    }

    // false - файл кончился ровно на границе частей.
    bool next(pb::Frame& frame) {
        std::array<char, kLengthBytes> length{};
        file_.read(length.data(), static_cast<std::streamsize>(length.size()));
        if (file_.gcount() == 0 && file_.eof()) {
            return false;
        }
        if (file_.gcount() != static_cast<std::streamsize>(length.size())) {
            throw broken("файл обрывается");
        }
        const std::uint32_t size = readLength(length);
        if (size > kMaxFrameBytes) {
            throw broken("часть копии слишком велика");
        }
        std::string payload(size, '\0');
        file_.read(payload.data(), static_cast<std::streamsize>(size));
        if (file_.gcount() != static_cast<std::streamsize>(size)) {
            throw broken("файл обрывается");
        }
        if (!frame.ParseFromString(payload)) {
            throw broken("часть копии не читается");
        }
        if (!frame.has_footer()) {
            crc_.add({length.data(), length.size()});
            crc_.add(payload);
        }
        return true;
    }

    std::uint32_t crc() const noexcept { return crc_.value(); }

    BackupError broken(const std::string& reason) const {
        return BackupError("Копия " + path_.string() + " повреждена или не дописана: " + reason);
    }

private:
    std::filesystem::path path_;
    std::ifstream file_;
    Crc32 crc_;
};

storage::TableDefinition fromProto(const pb::TableStart& start, const FrameReader& reader) {
    storage::TableDefinition table{start.name()};
    for (const pb::Column& column : start.columns()) {
        const std::optional<storage::ColumnKind> kind = kindOf(column.kind());
        if (!kind) {
            throw reader.broken("неизвестный тип колонки \"" + column.kind() + "\"");
        }
        storage::ColumnDefinition& added = table.columns.emplace_back();
        added.name = column.name();
        added.type = {.kind = *kind,
                      .precision = column.precision(),
                      .scale = column.scale(),
                      .maxLength = static_cast<std::size_t>(column.max_length())};
        added.notNull = column.not_null();
        added.primaryKey = column.primary_key();
        added.indexed = column.indexed();
        added.sorted = column.sorted();
        if (!column.reference_table().empty()) {
            added.reference =
                storage::ColumnReference{column.reference_table(), column.reference_cascade()};
        }
    }
    return table;
}

std::vector<storage::ValueRow> fromProto(const pb::RowBatch& batch,
                                         const storage::TableDefinition& table,
                                         const FrameReader& reader) {
    std::vector<storage::ValueRow> rows;
    rows.reserve(static_cast<std::size_t>(batch.rows_size()));
    for (const pb::Row& row : batch.rows()) {
        if (static_cast<std::size_t>(row.cells_size()) != table.columns.size()) {
            throw reader.broken("в строке таблицы " + table.name +
                                " не столько значений, сколько колонок");
        }
        storage::ValueRow& values = rows.emplace_back();
        for (std::size_t i = 0; i < table.columns.size(); ++i) {
            const pb::Cell& cell = row.cells(static_cast<int>(i));
            const std::optional<std::string> text =
                cell.is_null() ? std::nullopt : std::optional<std::string>(cell.text());
            try {
                values.push_back(storage::valueFromText(text, table.columns[i].type.kind));
            } catch (const storage::StorageError& error) {
                throw reader.broken(table.name + "." + table.columns[i].name + ": " + error.what());
            }
        }
    }
    return rows;
}

} // namespace

BackupContents readBackup(const std::filesystem::path& path, const BackupRowsHandler& onRows) {
    FrameReader reader(path);
    BackupContents contents;
    pb::Frame frame;
    if (!reader.next(frame) || !frame.has_header()) {
        throw reader.broken("нет паспорта копии");
    }
    contents.header = fromProto(frame.header());
    if (contents.header.format == 0) {
        throw reader.broken("нет версии формата");
    }
    if (contents.header.format > kBackupFormat) {
        throw BackupError("Копия " + path.string() + " сделана более новой сборкой платформы " +
                          contents.header.platformVersion + " (формат " +
                          std::to_string(contents.header.format) +
                          "), эта сборка читает формат до " + std::to_string(kBackupFormat));
    }
    std::optional<BackupTable> table;
    for (;;) {
        if (!reader.next(frame)) {
            throw reader.broken("нет конца копии");
        }
        switch (frame.part_case()) {
        case pb::Frame::kTableStart:
            if (table) {
                throw reader.broken("таблица " + table->definition.name + " не закончена");
            }
            table = BackupTable{fromProto(frame.table_start(), reader), 0};
            break;
        case pb::Frame::kRows: {
            if (!table) {
                throw reader.broken("строки вне таблицы");
            }
            const std::vector<storage::ValueRow> rows =
                fromProto(frame.rows(), table->definition, reader);
            table->rows += rows.size();
            if (onRows) {
                onRows(table->definition, rows);
            }
            break;
        }
        case pb::Frame::kTableEnd:
            if (!table || frame.table_end().rows() != table->rows) {
                throw reader.broken("число строк таблицы не совпадает с записанным");
            }
            contents.rows += table->rows;
            contents.tables.push_back(*std::move(table));
            table.reset();
            break;
        case pb::Frame::kFooter: {
            const pb::Footer& footer = frame.footer();
            if (table || footer.tables() != contents.tables.size() ||
                footer.rows() != contents.rows) {
                throw reader.broken("число таблиц или строк не совпадает с записанным");
            }
            if (footer.crc32() != reader.crc()) {
                throw reader.broken("не совпала контрольная сумма");
            }
            if (reader.next(frame)) {
                throw reader.broken("после конца копии есть лишние данные");
            }
            contents.bytes = std::filesystem::file_size(path);
            return contents;
        }
        case pb::Frame::kHeader:
        case pb::Frame::PART_NOT_SET:
            throw reader.broken("лишняя или пустая часть");
        }
    }
}

} // namespace platform::server
