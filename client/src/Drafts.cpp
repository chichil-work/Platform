#include "Drafts.hpp"

#include <platform/kernel/Error.hpp>
#include <platform/kernel/ValueText.hpp>
#include <platform/protocol/RecordCodec.hpp>
#include <platform/protocol/RecordMessages.hpp>
#include <platform/protocol/UuidBytes.hpp>
#include <platform/protocol/records.pb.h>

#include <openssl/evp.h>
#include <openssl/rand.h>

#include <algorithm>
#include <cstddef>
#include <exception>
#include <fstream>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <utility>

namespace platform::client {

namespace fs = std::filesystem;
namespace v1 = protocol::v1;

namespace {

// Файл: kFormat, случайное число, метка подлинности, зашифрованное сообщение v1::Draft.
constexpr std::string_view kFormat = "PLDRAFT1";
constexpr std::size_t kNonceBytes = 12;
constexpr std::size_t kTagBytes = 16;
constexpr const char* kExtension = ".draft";
constexpr const char* kLockFile = "lock";

using Cipher = std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>;

const unsigned char* bytesOf(std::string_view text) {
    return reinterpret_cast<const unsigned char*>(text.data());
}

unsigned char* bytesOf(std::string& text) {
    return reinterpret_cast<unsigned char*>(text.data());
}

void require(bool done) {
    if (!done) {
        throw std::runtime_error("OpenSSL не смог зашифровать черновик");
    }
}

std::string encrypt(const std::string& key, const std::string& text) {
    std::string nonce(kNonceBytes, '\0');
    std::string tag(kTagBytes, '\0');
    std::string sealed(text.size(), '\0');
    const Cipher cipher(EVP_CIPHER_CTX_new(), &EVP_CIPHER_CTX_free);
    int size = 0;
    require(cipher != nullptr);
    require(RAND_bytes(bytesOf(nonce), static_cast<int>(nonce.size())) == 1);
    require(EVP_EncryptInit_ex(cipher.get(), EVP_aes_256_gcm(), nullptr,
                               bytesOf(std::string_view(key)),
                               bytesOf(std::string_view(nonce))) == 1);
    // Вид файла тоже под меткой.
    require(EVP_EncryptUpdate(cipher.get(), nullptr, &size, bytesOf(kFormat),
                              static_cast<int>(kFormat.size())) == 1);
    require(EVP_EncryptUpdate(cipher.get(), bytesOf(sealed), &size, bytesOf(std::string_view(text)),
                              static_cast<int>(text.size())) == 1);
    // У GCM остатка нет: здесь только считается метка.
    std::string rest(EVP_MAX_BLOCK_LENGTH, '\0');
    require(EVP_EncryptFinal_ex(cipher.get(), bytesOf(rest), &size) == 1);
    require(EVP_CIPHER_CTX_ctrl(cipher.get(), EVP_CTRL_GCM_GET_TAG, static_cast<int>(tag.size()),
                                tag.data()) == 1);
    return std::string(kFormat) + nonce + tag + sealed;
}

// nullopt, если файл не дописан, изменён или зашифрован другим ключом.
std::optional<std::string> decrypt(const std::string& key, const std::string& file) {
    const std::size_t header = kFormat.size() + kNonceBytes + kTagBytes;
    if (file.size() <= header || !file.starts_with(kFormat)) {
        return std::nullopt;
    }
    const std::string nonce = file.substr(kFormat.size(), kNonceBytes);
    std::string tag = file.substr(kFormat.size() + kNonceBytes, kTagBytes);
    const std::string sealed = file.substr(header);
    std::string text(sealed.size(), '\0');
    std::string rest(EVP_MAX_BLOCK_LENGTH, '\0');
    const Cipher cipher(EVP_CIPHER_CTX_new(), &EVP_CIPHER_CTX_free);
    int size = 0;
    const bool genuine =
        cipher != nullptr &&
        EVP_DecryptInit_ex(cipher.get(), EVP_aes_256_gcm(), nullptr, bytesOf(std::string_view(key)),
                           bytesOf(std::string_view(nonce))) == 1 &&
        EVP_DecryptUpdate(cipher.get(), nullptr, &size, bytesOf(kFormat),
                          static_cast<int>(kFormat.size())) == 1 &&
        EVP_DecryptUpdate(cipher.get(), bytesOf(text), &size, bytesOf(std::string_view(sealed)),
                          static_cast<int>(sealed.size())) == 1 &&
        EVP_CIPHER_CTX_ctrl(cipher.get(), EVP_CTRL_GCM_SET_TAG, static_cast<int>(tag.size()),
                            tag.data()) == 1 &&
        EVP_DecryptFinal_ex(cipher.get(), bytesOf(rest), &size) == 1;
    return genuine ? std::optional(std::move(text)) : std::nullopt;
}

std::string serialize(const Draft& draft) {
    v1::Draft message;
    if (draft.base) {
        protocol::toMessage(*draft.base, *message.mutable_base());
    }
    protocol::toMessage(draft.changes, *message.mutable_changes());
    if (draft.commit) {
        message.set_commit_id(protocol::uuidToBytes(*draft.commit));
    }
    return message.SerializeAsString();
}

std::optional<Draft> parse(const std::string& text) {
    v1::Draft message;
    if (!message.ParseFromString(text)) {
        return std::nullopt;
    }
    try {
        Draft draft;
        if (message.has_base()) {
            draft.base = protocol::fromMessage(message.base());
        }
        draft.changes = protocol::fromMessage(message.changes());
        if (!message.commit_id().empty()) {
            draft.commit = protocol::uuidFromBytes(message.commit_id());
        }
        return draft;
    } catch (const protocol::ProtocolError&) {
        return std::nullopt;
    }
}

// Имя каталога: по нему не узнать ни базу, ни пользователя, а без ключа его не вычислить. Адрес в
// нём нужен, чтобы черновики не попали в копию базы: ключ у неё тот же.
std::string scopeName(const std::string& key, const std::string& place) {
    const std::string source = key + place;
    std::string hash(EVP_MAX_MD_SIZE, '\0');
    unsigned int size = 0;
    require(EVP_Digest(source.data(), source.size(), bytesOf(hash), &size, EVP_sha256(), nullptr) ==
            1);
    constexpr std::string_view kDigits = "0123456789abcdef";
    std::string name;
    for (const char symbol : hash.substr(0, size)) {
        const auto byte = static_cast<unsigned char>(symbol);
        name += kDigits[byte / 16U];
        name += kDigits[byte % 16U];
    }
    return name;
}

// Файлы черновиков каталога, по возрастанию id.
std::vector<kernel::Uuid> draftsIn(const fs::path& folder) {
    std::vector<kernel::Uuid> files;
    for (const fs::directory_entry& entry : fs::directory_iterator(folder)) {
        const std::optional<kernel::Uuid> id = kernel::Uuid::parse(entry.path().stem().string());
        if (id && entry.path().extension() == kExtension) {
            files.push_back(*id);
        }
    }
    std::sort(files.begin(), files.end());
    return files;
}

// Описание с таким именем или то, у которого это имя прежнее. nullptr, если нет ни того, ни
// другого.
template <typename Item>
const Item* findRenamed(const std::vector<Item>& items, const std::string& name) {
    const auto same = std::find_if(items.begin(), items.end(),
                                   [&name](const Item& item) { return item.name == name; });
    if (same != items.end()) {
        return &*same;
    }
    const auto renamed = std::find_if(items.begin(), items.end(), [&name](const Item& item) {
        return std::find(item.previousNames.begin(), item.previousNames.end(), name) !=
               item.previousNames.end();
    });
    return renamed == items.end() ? nullptr : &*renamed;
}

std::shared_ptr<const kernel::RecordDescriptor> findRecord(const kernel::Schema& schema,
                                                           const std::string& name) {
    if (auto same = schema.find(name)) {
        return same;
    }
    for (const auto& record : schema.records()) {
        if (std::find(record->previousNames.begin(), record->previousNames.end(), name) !=
            record->previousNames.end()) {
            return record;
        }
    }
    throw kernel::KernelError("Record " + name + " больше нет");
}

// Поля под нынешними именами. Те, которых больше нет или которым значение не подходит, убирает и
// добавляет в lost.
void adaptFields(const kernel::FieldSet& fields, std::vector<kernel::FieldValue>& values,
                 const std::string& place, std::vector<std::string>& lost) {
    std::vector<kernel::FieldValue> kept;
    for (kernel::FieldValue& value : values) {
        const kernel::FieldDescriptor* field = findRenamed(fields.all(), value.field);
        if (field != nullptr && !field->type.check(value.value)) {
            kept.push_back({field->name, std::move(value.value)});
        } else {
            lost.push_back(place + value.field + " = " +
                           kernel::valueText(value.value).value_or("пусто"));
        }
    }
    values = std::move(kept);
}

// Части снимка или правок. fields пропавшей части - пустые: пропадают все её значения.
template <typename Part>
void adaptParts(const kernel::RecordDescriptor& descriptor, std::vector<Part>& parts,
                const std::string& place, std::vector<std::string>& lost) {
    static const kernel::FieldSet none{};
    std::vector<Part> kept;
    for (Part& part : parts) {
        const kernel::TablePartDescriptor* found = findRenamed(descriptor.tableParts, part.part);
        for (auto& row : part.rows) {
            adaptFields(found == nullptr ? none : found->fields, row.fields,
                        place + part.part + ".", lost);
        }
        if (found != nullptr) {
            part.part = found->name;
            kept.push_back(std::move(part));
        }
    }
    parts = std::move(kept);
}

} // namespace

RestoredDraft restoreDraft(const kernel::Schema& schema, Draft draft) {
    kernel::ChangeSet& changes = draft.changes;
    const auto descriptor = findRecord(schema, changes.record);
    const std::string place = descriptor->name + ' ' + changes.id.toString() + ": ";
    std::vector<std::string> lost;
    changes.record = descriptor->name;
    adaptFields(descriptor->fields, changes.fields, place, lost);
    adaptParts(*descriptor, changes.tableParts, place, lost);

    if (!draft.base) {
        RestoredDraft restored{kernel::Record::create(descriptor, changes.id)};
        restored.record.applyChanges(changes);
        restored.lost = std::move(lost);
        restored.commit = restored.lost.empty() ? draft.commit : std::nullopt;
        return restored;
    }
    kernel::RecordSnapshot& base = *draft.base;
    // Пропавшее из снимка пользователь не вводил, сообщать о нём незачем.
    std::vector<std::string> ignored;
    base.record = descriptor->name;
    adaptFields(descriptor->fields, base.fields, place, ignored);
    adaptParts(*descriptor, base.tableParts, place, ignored);
    RestoredDraft restored{kernel::Record::fromSnapshot(descriptor, base)};
    // Поля - в нынешнем порядке описания: снимок с сервера сравнивается с этим целиком.
    restored.base = std::make_shared<const kernel::RecordSnapshot>(restored.record.toSnapshot());
    restored.record.applyChanges(changes);
    restored.lost = std::move(lost);
    restored.commit = restored.lost.empty() ? draft.commit : std::nullopt;
    return restored;
}

DraftStore::DraftStore(const fs::path& root, std::string key, const std::string& place)
    : key_(std::move(key)), scope_(root / scopeName(key_, place)),
      folder_(scope_ / kernel::Uuid::generateV7().toString()) {
    fs::create_directories(scope_);
    fs::permissions(root, fs::perms::owner_all);
    // Пока каталоги создают, разбирают и удаляют, другие программы ждут.
    const FileLock guard = FileLock::wait(scope_ / kLockFile);
    fs::create_directory(folder_);
    lock_.emplace(FileLock::wait(folder_ / kLockFile));
    std::vector<fs::path> others;
    for (const fs::directory_entry& entry : fs::directory_iterator(scope_)) {
        if (entry.is_directory() && entry.path() != folder_ &&
            kernel::Uuid::parse(entry.path().filename().string())) {
            others.push_back(entry.path());
        }
    }
    for (const fs::path& other : others) {
        adopt(other);
    }
}

DraftStore::~DraftStore() {
    try {
        const FileLock guard = FileLock::wait(scope_ / kLockFile);
        lock_.reset();
        if (draftsIn(folder_).empty()) {
            fs::remove_all(folder_);
        }
    } catch (const std::exception&) {
        // Каталог разберёт следующая программа.
    }
}

std::vector<DraftStore::Stored> DraftStore::load() const {
    std::vector<Stored> stored;
    for (const kernel::Uuid& file : draftsIn(folder_)) {
        const fs::path path = pathOf(file);
        std::string bytes(static_cast<std::size_t>(fs::file_size(path)), '\0');
        std::ifstream input(path, std::ios::binary);
        input.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!input) {
            throw std::runtime_error("Не удалось прочитать " + path.string());
        }
        const std::optional<std::string> text = decrypt(key_, bytes);
        stored.push_back({file, text ? parse(*text) : std::nullopt});
    }
    return stored;
}

void DraftStore::write(const kernel::Uuid& file, const Draft& draft) const {
    const std::string bytes = encrypt(key_, serialize(draft));
    const fs::path target = pathOf(file);
    fs::path unfinished = target;
    unfinished += ".new";
    std::ofstream output(unfinished, std::ios::binary | std::ios::trunc);
    output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    output.close();
    if (!output) {
        throw std::runtime_error("Не удалось записать " + unfinished.string());
    }
    fs::rename(unfinished, target);
}

void DraftStore::remove(const kernel::Uuid& file) const {
    fs::remove(pathOf(file));
}

fs::path DraftStore::reject(const kernel::Uuid& file) const {
    const fs::path rejected = scope_ / "rejected";
    fs::create_directories(rejected);
    fs::path target = rejected / pathOf(file).filename();
    fs::rename(pathOf(file), target);
    return target;
}

fs::path DraftStore::pathOf(const kernel::Uuid& file) const {
    return folder_ / (file.toString() + kExtension);
}

void DraftStore::adopt(const fs::path& folder) const {
    std::optional<FileLock> taken = FileLock::tryTake(folder / kLockFile);
    if (!taken) {
        return;
    }
    for (const kernel::Uuid& file : draftsIn(folder)) {
        fs::rename(folder / (file.toString() + kExtension), pathOf(file));
    }
    taken.reset();
    fs::remove_all(folder);
}

} // namespace platform::client
