#include <platform/client/Workspace.hpp>
#include <platform/kernel/ChangeSet.hpp>

#include <exception>
#include <optional>
#include <type_traits>
#include <utility>

namespace platform::client {

namespace {

// nullptr, если запись не открыта.
template <typename Entries>
auto findEntry(Entries& entries, const RecordKey& key) -> decltype(entries.data()) {
    for (auto& entry : entries) {
        if (entry.key == key) {
            return &entry;
        }
    }
    return nullptr;
}

// Результат action или исключение, которое он бросил.
template <typename T, typename Action> Result<T> attempt(const Action& action) {
    try {
        if constexpr (std::is_void_v<T>) {
            action();
            return Result<void>();
        } else {
            return Result<T>(action());
        }
    } catch (...) {
        return Result<T>(std::current_exception());
    }
}

} // namespace

// Незаконченный выбор.
struct Workspace::Merge {
    // Исходный снимок и все правки пользователя: по ним выбор начинается заново.
    Snapshot base = {};
    kernel::ChangeSet mine = {};
    Snapshot theirs = {};
    std::vector<Difference> differences = {};
};

struct Workspace::Entry {
    RecordKey key;
    kernel::Record record;
    // Снимок, относительно которого сделаны правки. У новой записи его нет.
    Snapshot base = {};
    // Запрос об этой записи в пути.
    bool busy = false;
    std::optional<Merge> merge = {};
};

RecordMissing::RecordMissing() : WorkspaceError("Записи нет в базе") {}

Workspace::Workspace(ServerAddress address, std::string infobase, kernel::Schema schema,
                     Executor executor, ConnectionEvents events, ConnectionTimeouts timeouts)
    : infobase_(std::move(infobase)), schema_(std::move(schema)),
      connection_(std::move(address), std::move(executor), std::move(events), timeouts) {}

Workspace::~Workspace() = default;

void Workspace::login(const std::string& login, const std::string& password, Callback<User> done) {
    connection_.openInfobase(infobase_, schema_,
                             [this, login, password, done = std::move(done)](Result<void> opened) {
                                 std::exception_ptr failure;
                                 try {
                                     opened.get();
                                 } catch (...) {
                                     failure = std::current_exception();
                                 }
                                 if (failure) {
                                     done(Result<User>(std::move(failure)));
                                 } else {
                                     connection_.login(login, password, done);
                                 }
                             });
}

void Workspace::subscribe(const std::vector<std::string>& records, Callback<void> done) {
    connection_.subscribe(records, std::move(done));
}

std::vector<RecordKey> Workspace::opened() const {
    std::vector<RecordKey> keys;
    keys.reserve(entries_.size());
    for (const Entry& entry : entries_) {
        keys.push_back(entry.key);
    }
    return keys;
}

const kernel::Record& Workspace::record(const RecordKey& key) const {
    return entry(key).record;
}

bool Workspace::isModified(const RecordKey& key) const {
    const Entry& found = entry(key);
    return found.merge.has_value() || found.record.isModified();
}

RecordKey Workspace::create(const std::string& record) {
    kernel::Record created = kernel::Record::create(schema_.get(record));
    RecordKey key{record, created.id()};
    entries_.push_back({key, std::move(created)});
    return key;
}

void Workspace::open(const RecordKey& key, Callback<void> done) {
    load(key, [this, key, descriptor = schema_.get(key.record),
               done = std::move(done)](Result<Snapshot> loaded) {
        done(attempt<void>([&] {
            const Snapshot snapshot = loaded.get();
            Entry* current = findEntry(entries_, key);
            if (current == nullptr) {
                entries_.push_back(
                    {key, kernel::Record::fromSnapshot(descriptor, *snapshot), snapshot});
            } else if (!current->busy && !current->merge && !current->record.isModified()) {
                current->record = kernel::Record::fromSnapshot(descriptor, *snapshot);
                current->base = snapshot;
            }
        }));
    });
}

void Workspace::close(const RecordKey& key) {
    const Entry* closed = &idle(key);
    entries_.erase(entries_.begin() + (closed - entries_.data()));
}

void Workspace::edit(const RecordKey& key, const std::function<void(kernel::Record&)>& change) {
    Entry& edited = editable(key);
    kernel::Record changed = edited.record;
    change(changed);
    edited.record = std::move(changed);
}

void Workspace::save(const RecordKey& key, Callback<protocol::SavedRecord> done) {
    Entry& sent = editable(key);
    connection_.commit(
        {kernel::Uuid::generateV7(), {sent.record.collectChanges()}},
        [this, key, done = std::move(done)](Result<std::vector<protocol::SavedRecord>> result) {
            // Закрыть запись, пока она busy, нельзя.
            Entry& saved = entry(key);
            saved.busy = false;
            done(attempt<protocol::SavedRecord>([&] {
                protocol::SavedRecord answer = result.get().at(0);
                if (answer.stamp) {
                    saved.record.acceptChanges(*answer.stamp);
                    saved.base =
                        std::make_shared<const kernel::RecordSnapshot>(saved.record.toSnapshot());
                    cache_[key] = saved.base;
                }
                return answer;
            }));
        });
    // Ответ не может прийти раньше: он приходит задачей Executor.
    sent.busy = true;
}

void Workspace::resolve(const RecordKey& key, ConflictAction action,
                        Callback<std::vector<Difference>> done) {
    Entry& asked = idle(key);
    if (asked.record.isNew()) {
        throw WorkspaceError("Запись ещё ни разу не сохраняли, на сервере её нет");
    }
    load(key, [this, key, action, done = std::move(done)](Result<Snapshot> loaded) {
        Entry& current = entry(key);
        current.busy = false;
        done(attempt<std::vector<Difference>>(
            [&] { return takeVersion(current, loaded.get(), action); }));
    });
    asked.busy = true;
}

const std::vector<Difference>& Workspace::differences(const RecordKey& key) const {
    static const std::vector<Difference> none;
    const Entry& found = entry(key);
    return found.merge ? found.merge->differences : none;
}

void Workspace::choose(const RecordKey& key, std::size_t index, Choice choice) {
    Entry& current = idle(key);
    if (!current.merge) {
        throw WorkspaceError("Выбирать нечего");
    }
    Merge merge = *current.merge;
    merge.differences.at(index).choice = choice;
    applyMerge(current, std::move(merge));
}

const Workspace::Entry& Workspace::entry(const RecordKey& key) const {
    const Entry* found = findEntry(entries_, key);
    if (found == nullptr) {
        throw WorkspaceError("Запись не открыта");
    }
    return *found;
}

Workspace::Entry& Workspace::entry(const RecordKey& key) {
    Entry* found = findEntry(entries_, key);
    if (found == nullptr) {
        throw WorkspaceError("Запись не открыта");
    }
    return *found;
}

Workspace::Entry& Workspace::idle(const RecordKey& key) {
    Entry& found = entry(key);
    if (found.busy) {
        throw WorkspaceError("Запись ждёт ответа сервера");
    }
    return found;
}

Workspace::Entry& Workspace::editable(const RecordKey& key) {
    Entry& found = idle(key);
    if (found.merge) {
        throw WorkspaceError("Сначала выберите, какие изменения оставить");
    }
    return found;
}

void Workspace::load(const RecordKey& key, Callback<Snapshot> done) {
    const auto cached = cache_.find(key);
    const Snapshot known = cached == cache_.end() ? nullptr : cached->second;
    connection_.fetch({{key.record, key.id, known ? known->version : 0}},
                      [this, key, known,
                       done = std::move(done)](Result<std::vector<protocol::FetchResult>> result) {
                          done(attempt<Snapshot>([&] {
                              protocol::FetchResult fetched = result.get().at(0);
                              if (fetched.status == protocol::FetchStatus::Missing) {
                                  cache_.erase(key);
                                  throw RecordMissing();
                              }
                              Snapshot fresh = known;
                              if (fetched.snapshot) {
                                  fresh = std::make_shared<const kernel::RecordSnapshot>(
                                      std::move(*fetched.snapshot));
                              }
                              if (!fresh) {
                                  throw WorkspaceError("Сервер не прислал запись");
                              }
                              cache_[key] = fresh;
                              return fresh;
                          }));
                      });
}

std::vector<Difference> Workspace::takeVersion(Entry& entry, const Snapshot& theirs,
                                               ConflictAction action) const {
    const auto descriptor = schema_.get(entry.key.record);
    if (action == ConflictAction::Reload) {
        entry.record = kernel::Record::fromSnapshot(descriptor, *theirs);
        entry.base = theirs;
        entry.merge.reset();
        return {};
    }
    Merge merge;
    if (entry.merge) {
        merge = *entry.merge;
        merge.differences.clear();
    } else {
        merge.base = entry.base;
        merge.mine = entry.record.collectChanges();
    }
    merge.theirs = theirs;
    for (kernel::RecordEdit& edit :
         kernel::compareEdits(descriptor, *merge.base, merge.mine, *theirs)) {
        const bool carried = action == ConflictAction::Carry && !edit.clash;
        merge.differences.push_back({std::move(edit), carried ? Choice::Mine : Choice::Undecided});
    }
    std::vector<Difference> differences = merge.differences;
    applyMerge(entry, std::move(merge));
    return differences;
}

void Workspace::applyMerge(Entry& entry, Merge merge) const {
    std::vector<kernel::RecordEdit> chosen;
    bool decided = true;
    for (const Difference& difference : merge.differences) {
        if (difference.choice == Choice::Mine) {
            chosen.push_back(difference.edit);
        }
        decided = decided && difference.choice != Choice::Undecided;
    }
    entry.record = kernel::applyEdits(schema_.get(entry.key.record), *merge.theirs, chosen);
    if (decided) {
        entry.base = merge.theirs;
        entry.merge.reset();
    } else {
        entry.merge = std::move(merge);
    }
}

} // namespace platform::client
