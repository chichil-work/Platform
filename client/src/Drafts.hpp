#pragma once

#include <platform/client/UserFiles.hpp>
#include <platform/kernel/ChangeSet.hpp>
#include <platform/kernel/Record.hpp>
#include <platform/kernel/RecordSnapshot.hpp>
#include <platform/kernel/Schema.hpp>
#include <platform/kernel/Uuid.hpp>

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// Черновики на диске (D-092): несохранённые правки переживают выход из программы и её сбой.
namespace platform::client {

// Несохранённые правки одной записи.
struct Draft {
    // Снимок, относительно которого сделаны правки. nullopt - запись ещё ни разу не сохраняли.
    std::optional<kernel::RecordSnapshot> base = {};
    kernel::ChangeSet changes = {};
    // Правки ушли на сервер пакетом с этим id, а ответа ещё нет.
    std::optional<kernel::Uuid> commit = {};
};

// Черновик, приведённый к нынешнему описанию.
struct RestoredDraft {
    kernel::Record record;
    std::shared_ptr<const kernel::RecordSnapshot> base = {};
    std::optional<kernel::Uuid> commit = {};
    // Правки, которые применить нельзя: "trade_product ID: weight = 5".
    std::vector<std::string> lost = {};
};

// Прежние имена Record, полей и табличных частей заменяет нынешними (D-051). Если часть правок
// пропала, commit пуст: такой пакет не должен уйти сам, без пользователя. KernelError, если
// черновик не подходит к описанию целиком.
RestoredDraft restoreDraft(const kernel::Schema& schema, Draft draft);

// Черновики одной запущенной программы в зашифрованных файлах, AES-256-GCM. Имена файлов и
// каталогов ничего не говорят о записях. Пока программа работает, её каталог заблокирован.
//
// Методы бросают std::runtime_error, если диск отказал. Не потокобезопасен.
class DraftStore {
public:
    struct Stored {
        // Под этим id черновик лежит на диске.
        kernel::Uuid file;
        // nullopt - файл повреждён.
        std::optional<Draft> draft = {};
    };

    // Каталог в root для черновиков пользователя с ключом key (32 байта) в базе place - адрес
    // сервера и имя. Забирает черновики программ, которые уже не работают.
    DraftStore(const std::filesystem::path& root, std::string key, const std::string& place);
    DraftStore(const DraftStore&) = delete;
    DraftStore& operator=(const DraftStore&) = delete;
    // Черновики остаются. Без них удаляет и каталог.
    ~DraftStore();

    // Всё, что есть, в том порядке, в котором черновики начаты.
    std::vector<Stored> load() const;
    // Прежний черновик заменяется целиком: после сбоя посреди записи на месте один из двух.
    void write(const kernel::Uuid& file, const Draft& draft) const;
    // Файла может и не быть.
    void remove(const kernel::Uuid& file) const;
    // Убирает негодный черновик, чтобы следующий запуск его не нашёл. Возвращает новое место файла.
    std::filesystem::path reject(const kernel::Uuid& file) const;

private:
    std::filesystem::path pathOf(const kernel::Uuid& file) const;
    // Переносит черновики из каталога программы, если она уже не работает.
    void adopt(const std::filesystem::path& folder) const;

    const std::string key_;
    // Общий для всех программ этого пользователя в этой базе.
    const std::filesystem::path scope_;
    const std::filesystem::path folder_;
    std::optional<FileLock> lock_;
};

} // namespace platform::client
