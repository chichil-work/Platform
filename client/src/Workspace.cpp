#include "DelayedTask.hpp"
#include "Drafts.hpp"
#include <platform/client/Workspace.hpp>
#include <platform/kernel/ChangeSet.hpp>
#include <platform/kernel/Error.hpp>

#include <algorithm>
#include <cstddef>
#include <tuple>
#include <type_traits>
#include <utility>

namespace platform::client {

namespace {

// Паузы между попытками подключиться (D-093): каждая следующая вдвое длиннее.
constexpr std::chrono::milliseconds kFirstPause = std::chrono::seconds(1);
constexpr std::chrono::milliseconds kLongestPause = std::chrono::seconds(30);
// От правки до записи черновика (D-092).
constexpr std::chrono::milliseconds kDraftDelay = std::chrono::seconds(1);

constexpr const char* kOutdated =
    "Запись уже изменили, сначала решите, что делать с вашими правками";

// Ответа на запрос нет, и неизвестно, выполнен ли он: связь потеряна или сервер сам потерял базу
// (D-082), тогда он следом закрывает соединение.
bool isUnanswered(const std::exception_ptr& failure) {
    if (!failure) {
        return false;
    }
    try {
        std::rethrow_exception(failure);
    } catch (const ConnectionError&) {
        return true;
    } catch (const ServerError& error) {
        return error.code() == protocol::ErrorCode::InfobaseUnavailable;
    } catch (...) {
        return false;
    }
}

// Повторять попытку без пользователя бесполезно.
bool isFinal(protocol::ErrorCode code) {
    return code == protocol::ErrorCode::AuthFailed ||
           code == protocol::ErrorCode::VersionMismatch ||
           code == protocol::ErrorCode::SchemaMismatch;
}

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

bool hasEdits(const kernel::ChangeSet& changes) {
    return changes.deleted || !changes.fields.empty() || !changes.tableParts.empty();
}

// Что нужно, чтобы продолжить отложенное.
struct ResumeData {
    // nullopt - отложенного больше нет.
    std::optional<protocol::Draft> draft = {};
    // Запись на сервере. nullptr - запись новая или прочитать её не удалось.
    std::shared_ptr<const kernel::RecordSnapshot> fresh = {};
};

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
    // Что об открытой записи знает сервер (D-095).
    enum class Form {
        // Ничего: запись новая или про неё ещё не сообщили.
        Local,
        // Сообщили, ответа ещё нет.
        Sent,
        // Открыта на всех устройствах.
        Shared,
        // Закрыта на другом устройстве, а здесь осталась.
        Detached
    };

    RecordKey key;
    kernel::Record record;
    // Снимок, относительно которого сделаны правки. У новой записи его нет.
    Snapshot base = {};
    // Запрос об этой записи в пути.
    bool busy = false;
    std::optional<Merge> merge = {};
    // Правки сделаны не от той версии, которая сейчас на сервере.
    bool outdated = false;
    // Правки ушли с этим id, а ответа ещё нет.
    std::optional<kernel::Uuid> commit = {};
    // Файл черновика. nullopt - его нет.
    std::optional<kernel::Uuid> draft = {};
    // Правки изменились после записи черновика.
    bool draftChanged = false;
    Form form = Form::Local;
    // Отложенное, которое эти правки продолжают: удаляется, когда их сохранят.
    std::optional<kernel::Uuid> postponed = {};

    // Последняя версия с сервера, которую учли. nullptr у новой записи.
    const Snapshot& known() const noexcept { return merge ? merge->theirs : base; }
    bool isModified() const noexcept { return merge.has_value() || record.isModified(); }
    // Все правки пользователя и снимок, от которого они сделаны. Пока выбор не закончен, они в нём.
    protocol::Draft edits() const {
        protocol::Draft collected;
        collected.changes = merge ? merge->mine : record.collectChanges();
        if (const Snapshot& source = merge ? merge->base : base) {
            collected.base = *source;
        }
        return collected;
    }
};

RecordMissing::RecordMissing() : WorkspaceError("Записи нет в базе") {}

PostponeConflict::PostponeConflict(protocol::Postponed existing)
    : WorkspaceError("Эту запись уже отложили на другом устройстве"),
      existing_(std::move(existing)) {}

Workspace::Workspace(ServerAddress address, std::string infobase, SchemaOf schemaOf,
                     std::filesystem::path drafts, Executor executor, WorkspaceEvents events,
                     ConnectionTimeouts timeouts)
    : address_(std::move(address)), infobase_(std::move(infobase)), schemaOf_(std::move(schemaOf)),
      draftsFolder_(std::move(drafts)), executor_(std::move(executor)),
      events_(std::make_shared<const WorkspaceEvents>(std::move(events))), timeouts_(timeouts),
      pause_(kFirstPause) {}

Workspace::~Workspace() {
    // Последняя секунда правок.
    writeChangedDrafts();
    *alive_ = false;
}

Traffic Workspace::traffic() const noexcept {
    Traffic total = past_;
    if (connection_) {
        const Traffic current = connection_->traffic();
        total.sent += current.sent;
        total.received += current.received;
    }
    return total;
}

void Workspace::login(const std::string& login, const std::string& password, Callback<User> done) {
    if (link_ != Link::SignedOut) {
        throw WorkspaceError("Вход уже выполнен");
    }
    login_ = login;
    password_ = password;
    greeting_ = std::move(done);
    connect(std::chrono::milliseconds(0));
}

void Workspace::subscribe(const std::vector<std::string>& records, Callback<void> done) {
    for (const std::string& record : records) {
        schema_.get(record);
    }
    requireOnline();
    watched_ = {records.begin(), records.end()};
    request<void>([this](Callback<void> answered) { sendSubscription(std::move(answered)); },
                  std::move(done));
}

void Workspace::list(const kernel::ListQuery& query, Callback<kernel::ListPage> done) {
    request<kernel::ListPage>(
        [this, query](Callback<kernel::ListPage> answered) {
            connection_->list(query, std::move(answered));
        },
        std::move(done));
}

void Workspace::fetchCatalog(Callback<protocol::Catalog> done) {
    request<protocol::Catalog>(
        [this](Callback<protocol::Catalog> answered) {
            connection_->fetchCatalog(std::move(answered));
        },
        std::move(done));
}

void Workspace::fetchPresentations(const std::set<RecordKey>& records,
                                   Callback<Presentations> done) {
    const auto wanted = std::make_shared<std::vector<protocol::RecordRef>>();
    for (const RecordKey& key : records) {
        schema_.get(key.record);
        wanted->push_back({key.record, key.id});
    }
    if (wanted->empty()) {
        executor_([alive = alive_, done = std::move(done)] {
            if (*alive) {
                done(Result<Presentations>(Presentations{}));
            }
        });
        return;
    }
    request<Presentations>(
        [this, wanted](Callback<Presentations> answered) {
            loadPresentations(wanted, {}, std::move(answered));
        },
        std::move(done));
}

void Workspace::loadPresentations(std::shared_ptr<const std::vector<protocol::RecordRef>> records,
                                  std::pair<std::size_t, Presentations> loaded,
                                  Callback<Presentations> done) {
    const auto first = records->begin() + static_cast<std::ptrdiff_t>(loaded.first);
    const std::size_t count = std::min(records->size() - loaded.first, protocol::kMaxPresentations);
    const std::vector<protocol::RecordRef> part(first, first + static_cast<std::ptrdiff_t>(count));
    connection_->fetchPresentations(
        part, [this, records, loaded = std::move(loaded),
               done = std::move(done)](Result<std::vector<kernel::Value>> result) mutable {
            if (result.failure()) {
                done(Result<Presentations>(result.failure()));
                return;
            }
            for (kernel::Value& value : result.get()) {
                const protocol::RecordRef& item = records->at(loaded.first++);
                if (!kernel::isNull(value)) {
                    loaded.second.emplace(RecordKey{item.record, item.id}, std::move(value));
                }
            }
            if (loaded.first == records->size()) {
                done(Result<Presentations>(std::move(loaded.second)));
            } else {
                loadPresentations(records, std::move(loaded), std::move(done));
            }
        });
}

void Workspace::fetchHistory(const protocol::HistoryQuery& query,
                             Callback<protocol::History> done) {
    request<protocol::History>(
        [this, query](Callback<protocol::History> answered) {
            connection_->fetchHistory(query, std::move(answered));
        },
        std::move(done));
}

void Workspace::openList(const std::string& record) {
    schema_.get(record);
    if (std::find(lists_.begin(), lists_.end(), record) != lists_.end()) {
        return;
    }
    lists_.push_back(record);
    openedLists_.insert(record);
    closedLists_.erase(record);
    shareForms();
}

void Workspace::closeList(const std::string& record) {
    // Копия: record может быть ссылкой на строку из lists_.
    const std::string closed = record;
    if (std::erase(lists_, closed) == 0) {
        throw WorkspaceError("Список " + closed + " не открыт");
    }
    openedLists_.erase(closed);
    closedLists_.insert(closed);
    shareForms();
}

std::vector<std::string> Workspace::closeLists(const std::vector<std::string>& except) {
    std::vector<std::string> closed;
    std::vector<std::string> left;
    for (const std::string& record : lists_) {
        const bool kept = std::find(except.begin(), except.end(), record) != except.end();
        (kept ? left : closed).push_back(record);
    }
    if (closed.empty()) {
        return closed;
    }
    lists_ = std::move(left);
    for (const std::string& record : closed) {
        openedLists_.erase(record);
        closedLists_.insert(record);
    }
    shareForms();
    return closed;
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
    return entry(key).isModified();
}

bool Workspace::isOutdated(const RecordKey& key) const {
    return entry(key).outdated;
}

bool Workspace::isClosedElsewhere(const RecordKey& key) const {
    return entry(key).form == Entry::Form::Detached;
}

RecordKey Workspace::create(const std::string& record) {
    kernel::Record created = kernel::Record::create(schema_.get(record));
    RecordKey key{record, created.id()};
    entries_.push_back({key, std::move(created)});
    scheduleDraft(entries_.back());
    heard_.try_emplace(key, 0);
    follow(record);
    return key;
}

void Workspace::open(const RecordKey& key, Callback<void> done) {
    const auto descriptor = schema_.get(key.record);
    requireOnline();
    // Подписка раньше чтения: иначе изменение между ними осталось бы незамеченным.
    follow(key.record);
    heard_.try_emplace(key, 0);
    request<Snapshot>(
        [this, key](Callback<Snapshot> answered) { load(key, std::move(answered)); },
        [this, key, descriptor, done = std::move(done)](Result<Snapshot> loaded) {
            Result<void> answer = attempt<void>([&] {
                const Snapshot snapshot = loaded.get();
                Entry* current = findEntry(entries_, key);
                if (current == nullptr) {
                    entries_.push_back(
                        {key, kernel::Record::fromSnapshot(descriptor, *snapshot), snapshot});
                    current = &entries_.back();
                    // Пока шёл ответ, прежнюю запись могли закрыть на другом устройстве.
                    heard_.try_emplace(key, 0);
                } else {
                    takeFresh(*current, snapshot);
                }
                settle(*current);
                shareOpened(*current);
            });
            if (findEntry(entries_, key) == nullptr) {
                heard_.erase(key);
                // Записи нет или её больше нельзя читать: сервер уберёт её из открытых.
                shareForms();
            }
            done(std::move(answer));
        });
}

void Workspace::close(const RecordKey& key) {
    // Копия: key может быть ссылкой на саму запись.
    const RecordKey closed = key;
    if (std::erase(elsewhere_, closed) > 0) {
        closed_.insert(closed);
        shareForms();
    } else {
        idle(closed);
        leave(closed);
    }
}

std::vector<RecordKey> Workspace::closeRecords(const std::vector<std::string>& except) {
    const auto kept = [&except](const RecordKey& key) {
        return std::find(except.begin(), except.end(), key.record) != except.end();
    };
    std::vector<RecordKey> closed;
    for (const Entry& entry : entries_) {
        if (!kept(entry.key) && !entry.busy && !entry.isModified()) {
            closed.push_back(entry.key);
        }
    }
    for (const RecordKey& key : closed) {
        const Entry::Form form = entry(key).form;
        forget(key);
        if (form == Entry::Form::Sent || form == Entry::Form::Shared) {
            closed_.insert(key);
        }
    }
    for (const RecordKey& key : elsewhere_) {
        if (!kept(key)) {
            closed.push_back(key);
            closed_.insert(key);
        }
    }
    std::erase_if(elsewhere_, [&kept](const RecordKey& key) { return !kept(key); });
    if (!closed.empty()) {
        shareForms();
    }
    return closed;
}

void Workspace::shareOpened(Entry& entry) {
    std::erase(elsewhere_, entry.key);
    closed_.erase(entry.key);
    if (entry.form == Entry::Form::Local || entry.form == Entry::Form::Detached) {
        entry.form = Entry::Form::Local;
        shareForms();
    }
}

void Workspace::leave(const RecordKey& key) {
    const Entry::Form form = entry(key).form;
    forget(key);
    if (form == Entry::Form::Sent || form == Entry::Form::Shared) {
        closed_.insert(key);
        shareForms();
    }
}

void Workspace::forget(const RecordKey& key) {
    const Entry& forgotten = entry(key);
    if (drafts_ && forgotten.draft) {
        try {
            drafts_->remove(*forgotten.draft);
        } catch (const std::exception& error) {
            failDrafts(error.what());
        }
    }
    entries_.erase(entries_.begin() + (&forgotten - entries_.data()));
    heard_.erase(key);
}

void Workspace::edit(const RecordKey& key, const std::function<void(kernel::Record&)>& change) {
    Entry& edited = editable(key);
    kernel::Record copy = edited.record;
    change(copy);
    edited.record = std::move(copy);
    scheduleDraft(edited);
    // Правок могло не остаться: тогда запись снова обновляется сама.
    settle(edited);
}

void Workspace::save(const RecordKey& key, Callback<protocol::SavedRecord> done) {
    Entry& sent = editable(key);
    if (sent.outdated) {
        throw WorkspaceError(kOutdated);
    }
    // Раньше связи: ошибки в записи видны и без неё.
    checkRecord(sent.record);
    requireOnline();
    sent.commit = kernel::Uuid::generateV7();
    // Раньше отправки: если программа не доживёт до ответа, следующая повторит тот же пакет.
    writeDraft(sent);
    try {
        Request commit = prepareCommit(sent, std::move(done));
        commit.second();
        requests_.insert(std::move(commit));
    } catch (...) {
        sent.commit.reset();
        writeDraft(sent);
        throw;
    }
    // Ответ не может прийти раньше: он приходит задачей Executor.
    sent.busy = true;
}

void Workspace::checkRecord(const kernel::Record& record) const {
    if (!record.isModified() || record.changesOnlyDeletionMark()) {
        return;
    }
    std::vector<kernel::ValidationError> errors;
    try {
        errors = schema_.check(record);
    } catch (const kernel::ModuleError& error) {
        throw WorkspaceError(error.what());
    }
    if (!errors.empty()) {
        throw CommitInvalid(record.descriptor().name, record.id(), std::move(errors));
    }
}

Workspace::Request Workspace::prepareCommit(const Entry& sent,
                                            Callback<protocol::SavedRecord> done) {
    // Пакет и его id одни и те же при каждом повторе (D-046).
    return prepare<std::vector<protocol::SavedRecord>>(
        [this, commit = kernel::Commit{sent.commit.value(), {sent.record.collectChanges()}},
         postponed = sent.postponed ? std::vector<kernel::Uuid>{*sent.postponed}
                                    : std::vector<kernel::Uuid>{}](
            Callback<std::vector<protocol::SavedRecord>> answered) {
            connection_->commit(commit, std::move(answered), postponed);
        },
        [this, key = sent.key,
         done = std::move(done)](Result<std::vector<protocol::SavedRecord>> result) {
            // Закрыть запись, пока она busy, нельзя.
            Entry& saved = entry(key);
            saved.busy = false;
            saved.commit.reset();
            Result<protocol::SavedRecord> answer = attempt<protocol::SavedRecord>([&] {
                try {
                    protocol::SavedRecord record = result.get().at(0);
                    if (saved.postponed) {
                        // Сервер удалил его вместе с сохранением.
                        std::erase_if(postponed_, [&saved](const protocol::Postponed& item) {
                            return item.id == saved.postponed;
                        });
                        saved.postponed.reset();
                    }
                    if (record.snapshot) {
                        // На сервере запись дополнил модуль, или пакет сохранён раньше.
                        saved.record =
                            kernel::Record::fromSnapshot(schema_.get(key.record), *record.snapshot);
                    } else if (record.stamp) {
                        saved.record.acceptChanges(*record.stamp);
                    }
                    if (record.snapshot || record.stamp) {
                        saved.base = std::make_shared<const kernel::RecordSnapshot>(
                            saved.record.toSnapshot());
                        cache_[key] = saved.base;
                    }
                    return record;
                } catch (const CommitConflict& conflict) {
                    std::int64_t& heard = heard_[key];
                    heard = std::max(heard, conflict.actual());
                    throw;
                }
            });
            writeDraft(saved);
            settle(saved);
            if (!answer.failure()) {
                announce([key](const WorkspaceEvents& events) {
                    if (events.saved) {
                        events.saved(key);
                    }
                });
            }
            // Новую запись до первого сохранения другим устройствам не показать.
            if (!answer.failure() && saved.form == Entry::Form::Local) {
                shareForms();
            }
            done(std::move(answer));
        });
}

void Workspace::revert(const RecordKey& key, std::int64_t version, Callback<void> done) {
    Entry& asked = editable(key);
    if (asked.record.isNew()) {
        throw WorkspaceError("Запись ещё ни разу не сохраняли, прежних версий у неё нет");
    }
    if (asked.outdated) {
        throw WorkspaceError(kOutdated);
    }
    using Version = std::optional<kernel::RecordSnapshot>;
    request<Version>(
        [this, key, version](Callback<Version> answered) {
            connection_->fetchVersion(key.record, key.id, version, std::move(answered));
        },
        [this, key, version, done = std::move(done)](Result<Version> result) {
            Entry& current = entry(key);
            current.busy = false;
            Result<void> answer = attempt<void>([&] {
                const Version old = result.get();
                if (!old) {
                    throw WorkspaceError("Версии " + std::to_string(version) + " у записи нет");
                }
                kernel::Record reverted =
                    kernel::Record::fromSnapshot(schema_.get(key.record), *current.base);
                reverted.revertTo(*old);
                current.record = std::move(reverted);
                // Отложенные правки отброшены вместе с остальными, само отложенное остаётся.
                current.postponed.reset();
            });
            scheduleDraft(current);
            settle(current);
            done(std::move(answer));
        });
    asked.busy = true;
}

void Workspace::resolve(const RecordKey& key, ConflictAction action,
                        Callback<std::vector<Difference>> done) {
    Entry& asked = idle(key);
    if (asked.record.isNew()) {
        throw WorkspaceError("Запись ещё ни разу не сохраняли, на сервере её нет");
    }
    request<Snapshot>([this, key](Callback<Snapshot> answered) { load(key, std::move(answered)); },
                      [this, key, action, done = std::move(done)](Result<Snapshot> loaded) {
                          Entry& current = entry(key);
                          current.busy = false;
                          Result<std::vector<Difference>> answer = attempt<std::vector<Difference>>(
                              [&] { return takeVersion(current, loaded.get(), action); });
                          scheduleDraft(current);
                          settle(current);
                          done(std::move(answer));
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
    scheduleDraft(current);
}

void Workspace::postpone(const RecordKey& key, const std::optional<kernel::Uuid>& replaces,
                         Callback<void> done) {
    Entry& sent = idle(key);
    protocol::Draft edits = sent.edits();
    if (!hasEdits(edits.changes)) {
        throw WorkspaceError("Несохранённых изменений нет, откладывать нечего");
    }
    request<protocol::PostponeResult>(
        // Номер один и тот же при каждом повторе: сервер отложит правки один раз.
        [this, id = kernel::Uuid::generateV7(), edits = std::move(edits),
         replaced =
             replaces ? replaces : sent.postponed](Callback<protocol::PostponeResult> answered) {
            connection_->postpone(id, edits, replaced, std::move(answered));
        },
        [this, key, done = std::move(done)](Result<protocol::PostponeResult> result) {
            entry(key).busy = false;
            Result<void> answer = attempt<void>([&] {
                const protocol::PostponeResult given = result.get();
                takePostponed(given.postponed);
                if (!given.accepted) {
                    throw PostponeConflict(given.postponed);
                }
                leave(key);
            });
            if (Entry* kept = findEntry(entries_, key)) {
                settle(*kept);
            }
            done(std::move(answer));
        });
    sent.busy = true;
}

void Workspace::resume(const kernel::Uuid& id, Callback<ResumedRecord> done) {
    const protocol::Postponed& asked = findPostponed(id);
    const RecordKey key{asked.record, asked.recordId};
    requireUnedited(key);
    requireOnline();
    // Как в open: подписка раньше чтения.
    follow(key.record);
    heard_.try_emplace(key, 0);
    request<ResumeData>(
        [this, id, key](Callback<ResumeData> answered) {
            connection_->fetchPostponed(id, [this, key, answered = std::move(answered)](
                                                Result<std::optional<protocol::Draft>> fetched) {
                if (fetched.failure()) {
                    answered(Result<ResumeData>(fetched.failure()));
                    return;
                }
                ResumeData data{fetched.get()};
                if (!data.draft || !data.draft->base) {
                    answered(Result<ResumeData>(std::move(data)));
                    return;
                }
                load(key, [answered, data = std::move(data)](Result<Snapshot> loaded) mutable {
                    if (isUnanswered(loaded.failure())) {
                        answered(Result<ResumeData>(loaded.failure()));
                        return;
                    }
                    // Записи нет или её не прочитать: правки всё равно открываются, а причину
                    // пользователь увидит, когда вызовет save.
                    if (!loaded.failure()) {
                        data.fresh = loaded.get();
                    }
                    answered(Result<ResumeData>(std::move(data)));
                });
            });
        },
        [this, id, key, done = std::move(done)](Result<ResumeData> result) {
            Result<ResumedRecord> answer = attempt<ResumedRecord>([&] {
                ResumeData data = result.get();
                if (!data.draft) {
                    std::erase_if(postponed_,
                                  [&id](const protocol::Postponed& item) { return item.id == id; });
                    throw WorkspaceError("Этой отложенной записи больше нет");
                }
                // Пока шёл ответ, запись могли открыть и начать править.
                requireUnedited(key);
                RestoredDraft restored = restoreDraft(schema_, std::move(*data.draft));
                Entry* current = findEntry(entries_, key);
                if (current == nullptr) {
                    entries_.push_back({key, std::move(restored.record), std::move(restored.base)});
                    current = &entries_.back();
                    heard_.try_emplace(key, 0);
                } else {
                    current->record = std::move(restored.record);
                    current->base = std::move(restored.base);
                    current->outdated = false;
                }
                current->postponed = id;
                if (data.fresh) {
                    takeFresh(*current, data.fresh);
                }
                settle(*current);
                scheduleDraft(*current);
                shareOpened(*current);
                return ResumedRecord{key, std::move(restored.lost)};
            });
            if (findEntry(entries_, key) == nullptr) {
                heard_.erase(key);
            }
            done(std::move(answer));
        });
}

void Workspace::dropPostponed(const kernel::Uuid& id) {
    // Копия: id может быть ссылкой на саму запись списка.
    const kernel::Uuid dropped = findPostponed(id).id;
    std::erase_if(postponed_,
                  [&dropped](const protocol::Postponed& item) { return item.id == dropped; });
    dropped_.insert(dropped);
    shareForms();
}

const protocol::Postponed& Workspace::findPostponed(const kernel::Uuid& id) const {
    const auto found =
        std::find_if(postponed_.begin(), postponed_.end(),
                     [&id](const protocol::Postponed& item) { return item.id == id; });
    if (found == postponed_.end()) {
        throw WorkspaceError("Этой отложенной записи больше нет");
    }
    return *found;
}

void Workspace::takePostponed(const protocol::Postponed& item) {
    std::erase_if(postponed_, [&item](const protocol::Postponed& known) {
        return known.record == item.record && known.recordId == item.recordId;
    });
    // Порядок как у сервера.
    const auto later = std::find_if(
        postponed_.begin(), postponed_.end(), [&item](const protocol::Postponed& known) {
            return std::tie(item.time, item.id) < std::tie(known.time, known.id);
        });
    postponed_.insert(later, item);
}

void Workspace::requireUnedited(const RecordKey& key) const {
    const Entry* opened = findEntry(entries_, key);
    if (opened != nullptr && (opened->busy || opened->isModified())) {
        throw WorkspaceError("Эта запись открыта, и в ней есть несохранённые изменения");
    }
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

void Workspace::connect(std::chrono::milliseconds pause) {
    dropConnection();
    link_ = Link::Connecting;
    ConnectionTimeouts timeouts = timeouts_;
    timeouts.pause = pause;
    connection_ = std::make_unique<AsyncConnection>(
        address_, executor_,
        ConnectionEvents{
            [this](const std::vector<protocol::ChangedRecord>& changes) { hear(changes); },
            [this](const std::string& reason) { lose(reason); }, [this] { shareForms(); }},
        timeouts);
    connection_->openInfobase(infobase_, schemaOf_, [this](Result<OpenedInfobase> answer) {
        if (answer.failure()) {
            refuse(answer.failure());
            return;
        }
        OpenedInfobase opened = answer.get();
        if (fingerprint_.empty()) {
            schema_ = std::move(opened.schema);
            fingerprint_ = std::move(opened.fingerprint);
        } else if (fingerprint_ != opened.fingerprint) {
            // Открытые записи - по прежнему описанию.
            refuse(std::make_exception_ptr(
                ServerError(protocol::ErrorCode::SchemaMismatch,
                            "Модули базы изменились, запустите клиент заново")));
            return;
        }
        if (opening_ != opened.opening) {
            // Базу закрывали: прежние версии могут означать другие данные.
            opening_ = opened.opening;
            cache_.clear();
            for (auto& [key, version] : heard_) {
                version = 0;
            }
        }
        connection_->login(login_, password_, [this](Result<User> entered) {
            if (entered.failure()) {
                refuse(entered.failure());
            } else {
                restore(entered.get());
            }
        });
    });
}

void Workspace::dropConnection() {
    past_ = traffic();
    connection_.reset();
    // Ответа не будет, restore отправит всё заново.
    sharing_ = false;
    shareAgain_ = false;
}

void Workspace::restore(const User& user) {
    if (user_ && user_->id != user.id) {
        refuse(std::make_exception_ptr(
            ServerError(protocol::ErrorCode::AuthFailed,
                        "Здесь работает " + user_->name + ", войдите под тем же логином")));
        return;
    }
    const bool first = !user_;
    user_ = user;
    link_ = Link::Restoring;
    if (first) {
        recoverDrafts();
    }
    // Подписка и список открытого.
    restoring_ = 2;
    sendSubscription([this](Result<void> subscribed) {
        if (subscribed.failure()) {
            refuse(subscribed.failure());
        } else {
            finishRestoring();
        }
    });
    // Раньше сверки: иначе своё же сохранение выглядело бы чужим.
    for (const auto& [number, repeat] : requests_) {
        repeat();
    }
    sendForms([this] { finishRestoring(); });
    for (const Entry& opened : entries_) {
        // Новую запись, которую ещё не отправляли, сверять не с чем.
        if (opened.base || opened.busy) {
            ++restoring_;
            check(opened.key, [this] { finishRestoring(); });
        }
    }
}

void Workspace::finishRestoring() {
    if (--restoring_ > 0) {
        return;
    }
    link_ = Link::Online;
    pause_ = kFirstPause;
    if (greeting_) {
        std::exchange(greeting_, nullptr)(Result<User>(user_.value()));
    } else {
        announce([](const WorkspaceEvents& events) {
            if (events.restored) {
                events.restored();
            }
        });
    }
}

void Workspace::lose(const std::string& reason) {
    if (greeting_) {
        refuseLogin(std::make_exception_ptr(ConnectionError(reason)));
        return;
    }
    announce([reason](const WorkspaceEvents& events) {
        if (events.lost) {
            events.lost(reason);
        }
    });
    const std::chrono::milliseconds pause = pause_;
    pause_ = std::min(pause_ * 2, kLongestPause);
    connect(pause);
}

void Workspace::refuse(const std::exception_ptr& failure) {
    std::optional<ServerError> refusal;
    try {
        std::rethrow_exception(failure);
    } catch (const ServerError& error) {
        refusal.emplace(error);
    } catch (const ConnectionError&) {
        return;
    }
    if (greeting_) {
        refuseLogin(std::make_exception_ptr(*refusal));
    } else if (isFinal(refusal->code())) {
        dropConnection();
        link_ = Link::SignedOut;
        announce([error = *refusal](const WorkspaceEvents& events) {
            if (events.refused) {
                events.refused(error);
            }
        });
    } else {
        lose(refusal->what());
    }
}

void Workspace::refuseLogin(std::exception_ptr failure) {
    dropConnection();
    link_ = Link::SignedOut;
    std::exchange(greeting_, nullptr)(Result<User>(std::move(failure)));
}

void Workspace::requireOnline() const {
    if (!isOnline()) {
        throw WorkspaceError("Нет связи с сервером");
    }
}

template <typename T>
Workspace::Request Workspace::prepare(std::function<void(Callback<T>)> send, Callback<T> done) {
    const std::uint64_t number = ++lastRequest_;
    return {number, [this, number, send = std::move(send), done = std::move(done)] {
                send([this, number, done](Result<T> result) {
                    // Без ответа запрос остаётся в requests_: его повторит restore.
                    if (!isUnanswered(result.failure())) {
                        requests_.erase(number);
                        done(std::move(result));
                    }
                });
            }};
}

template <typename T>
void Workspace::request(std::function<void(Callback<T>)> send, Callback<T> done) {
    requireOnline();
    Request prepared = prepare<T>(std::move(send), std::move(done));
    prepared.second();
    requests_.insert(std::move(prepared));
}

void Workspace::sendSubscription(Callback<void> done) {
    std::set<std::string> records = watched_;
    records.insert(followed_.begin(), followed_.end());
    connection_->subscribe({records.begin(), records.end()}, std::move(done));
}

void Workspace::follow(const std::string& record) {
    const bool added = followed_.insert(record).second;
    // До входа подписку отправит restore.
    if (added && (link_ == Link::Restoring || link_ == Link::Online)) {
        sendSubscription([](const Result<void>&) {});
    }
}

void Workspace::hear(const std::vector<protocol::ChangedRecord>& changes) {
    std::vector<protocol::ChangedRecord> watched;
    for (const protocol::ChangedRecord& change : changes) {
        if (watched_.contains(change.record)) {
            watched.push_back(change);
        }
        const RecordKey key{change.record, change.id};
        const auto heard = heard_.find(key);
        if (heard == heard_.end()) {
            continue;
        }
        heard->second = std::max(heard->second, change.version);
        if (Entry* current = findEntry(entries_, key)) {
            settle(*current);
        }
    }
    if (!watched.empty()) {
        announce([watched = std::move(watched)](const WorkspaceEvents& events) {
            if (events.changed) {
                events.changed(watched);
            }
        });
    }
}

void Workspace::settle(Entry& entry) {
    const Snapshot& known = entry.known();
    const auto heard = heard_.find(entry.key);
    if (entry.busy || !known || heard == heard_.end() || heard->second <= known->version) {
        return;
    }
    if (entry.isModified()) {
        announceUpdate(entry.key, markOutdated(entry));
    } else if (link_ == Link::Restoring || link_ == Link::Online) {
        check(entry.key, [] {});
    }
}

void Workspace::check(const RecordKey& key, std::function<void()> checked) {
    load(key, [this, key, checked = std::move(checked)](Result<Snapshot> loaded) {
        if (isUnanswered(loaded.failure())) {
            // После подключения сверка начнётся заново.
            return;
        }
        // Пока шёл ответ, запись могли закрыть.
        if (Entry* current = findEntry(entries_, key)) {
            std::optional<RecordUpdate> update;
            try {
                update = takeFresh(*current, loaded.get());
            } catch (const RecordMissing&) {
                if (current->base) {
                    update = RecordUpdate::Missing;
                }
            } catch (const std::exception&) {
                // Прочитать не удалось: причину пользователь увидит, когда вызовет resolve.
                if (current->base) {
                    update = markOutdated(*current);
                }
            }
            announceUpdate(key, update);
        }
        checked();
    });
}

std::optional<RecordUpdate> Workspace::takeFresh(Entry& entry, const Snapshot& fresh) {
    std::int64_t& heard = heard_[entry.key];
    heard = std::max(heard, fresh->version);
    const Snapshot& known = entry.known();
    if (entry.busy || !known) {
        return std::nullopt;
    }
    // Не версии: у базы, которую закрывали, под той же версией могут быть другие данные.
    if (*known == *fresh) {
        entry.outdated = false;
        return std::nullopt;
    }
    if (entry.isModified()) {
        return markOutdated(entry);
    }
    entry.record = kernel::Record::fromSnapshot(schema_.get(entry.key.record), *fresh);
    entry.base = fresh;
    entry.outdated = false;
    return RecordUpdate::Refreshed;
}

std::optional<RecordUpdate> Workspace::markOutdated(Entry& entry) {
    if (std::exchange(entry.outdated, true)) {
        return std::nullopt;
    }
    return RecordUpdate::Outdated;
}

void Workspace::announce(std::function<void(const WorkspaceEvents&)> event) {
    executor_([alive = alive_, events = events_, event = std::move(event)] {
        if (*alive) {
            event(*events);
        }
    });
}

void Workspace::announceUpdate(const RecordKey& key, std::optional<RecordUpdate> update) {
    if (!update) {
        return;
    }
    announce([this, key, update = *update](const WorkspaceEvents& events) {
        // Пока событие ждало очереди, запись могли закрыть.
        if (events.updated && findEntry(entries_, key) != nullptr) {
            events.updated(key, update);
        }
    });
}

void Workspace::shareForms() {
    if (link_ != Link::Restoring && link_ != Link::Online) {
        return;
    }
    if (sharing_) {
        shareAgain_ = true;
    } else {
        sendForms([] {});
    }
}

void Workspace::sendForms(std::function<void()> answered) {
    const auto formOf = [](const RecordKey& key) {
        return protocol::Form{protocol::FormKind::Record, key.record, key.id};
    };
    protocol::FormChanges changes;
    for (const RecordKey& key : closed_) {
        changes.closed.push_back(formOf(key));
    }
    for (const std::string& record : closedLists_) {
        changes.closed.push_back({protocol::FormKind::List, record});
    }
    for (const std::string& record : lists_) {
        if (openedLists_.contains(record)) {
            changes.opened.push_back({protocol::FormKind::List, record});
        }
    }
    changes.dropped.assign(dropped_.begin(), dropped_.end());
    for (Entry& opened : entries_) {
        const bool unknown = opened.form == Entry::Form::Local || opened.form == Entry::Form::Sent;
        if (unknown && !opened.record.isNew() && changes.opened.size() < protocol::kMaxOpenForms) {
            opened.form = Entry::Form::Sent;
            changes.opened.push_back(formOf(opened.key));
        }
    }
    sharing_ = true;
    connection_->changeForms(
        changes, [this, closed = closed_, closedLists = closedLists_, dropped = dropped_,
                  answered = std::move(answered)](Result<protocol::WorkspaceState> result) {
            if (isUnanswered(result.failure())) {
                return;
            }
            sharing_ = false;
            // Отказ работе не мешает: несообщённое уйдёт со следующим запросом.
            if (!result.failure()) {
                for (const RecordKey& key : closed) {
                    closed_.erase(key);
                }
                for (const std::string& record : closedLists) {
                    closedLists_.erase(record);
                }
                for (const kernel::Uuid& id : dropped) {
                    dropped_.erase(id);
                }
                takeWorkspace(result.get());
            }
            if (std::exchange(shareAgain_, false)) {
                shareForms();
            }
            answered();
        });
}

void Workspace::takeWorkspace(protocol::WorkspaceState state) {
    // Удалили здесь, пока шёл ответ.
    std::erase_if(state.postponed,
                  [this](const protocol::Postponed& item) { return dropped_.contains(item.id); });
    if (postponed_ != state.postponed) {
        postponed_ = std::move(state.postponed);
        // До ответа на login список прочитает сам вызывающий.
        if (!greeting_) {
            announce([](const WorkspaceEvents& events) {
                if (events.postponedChanged) {
                    events.postponedChanged();
                }
            });
        }
    }
    takeLists(state.forms);
    takeForms(state.forms);
    // Открытое, пока шёл ответ, сервер ещё не видел: посчитает следующий.
    if (!shareAgain_) {
        countUnshared(state.forms.size());
    }
}

void Workspace::countUnshared(std::size_t accepted) {
    std::size_t count = 0;
    if (accepted >= protocol::kMaxOpenForms) {
        count = openedLists_.size();
        for (const Entry& opened : entries_) {
            // Новая запись остаётся только здесь не из-за предела.
            if (opened.form == Entry::Form::Local && !opened.record.isNew()) {
                ++count;
            }
        }
    }
    if (count > unshared_) {
        announce([count](const WorkspaceEvents& events) {
            if (events.formsLimited) {
                events.formsLimited(count);
            }
        });
    }
    unshared_ = count;
}

void Workspace::takeLists(const std::vector<protocol::Form>& forms) {
    std::vector<std::string> lists;
    for (const protocol::Form& form : forms) {
        // Закрыли здесь, пока шёл ответ.
        if (form.kind == protocol::FormKind::List && !closedLists_.contains(form.record)) {
            lists.push_back(form.record);
            openedLists_.erase(form.record);
        }
    }
    // Открыли здесь, пока шёл ответ, или сервер не принял: открытых уже слишком много или Record
    // нельзя читать.
    for (const std::string& record : lists_) {
        if (openedLists_.contains(record)) {
            lists.push_back(record);
        }
    }
    if (lists_ == lists) {
        return;
    }
    lists_ = std::move(lists);
    // До ответа на login список прочитает сам вызывающий.
    if (!greeting_) {
        announce([](const WorkspaceEvents& events) {
            if (events.listsChanged) {
                events.listsChanged();
            }
        });
    }
}

void Workspace::takeForms(const std::vector<protocol::Form>& forms) {
    // Вызывающий ещё ждёт ответа на login: список он прочитает сам, а записи из черновиков должен
    // найти открытыми.
    const bool entering = greeting_ != nullptr;
    std::set<RecordKey> listed;
    std::vector<RecordKey> others;
    for (const protocol::Form& form : forms) {
        // Списки записей - в takeLists.
        if (form.kind != protocol::FormKind::Record || !form.id) {
            continue;
        }
        RecordKey key{form.record, *form.id};
        // Закрыли здесь, пока шёл ответ.
        if (closed_.contains(key)) {
            continue;
        }
        listed.insert(key);
        if (findEntry(entries_, key) == nullptr) {
            others.push_back(std::move(key));
        }
    }

    const std::vector<RecordKey> before = std::exchange(elsewhere_, std::move(others));
    if (!entering) {
        for (const RecordKey& key : elsewhere_) {
            if (std::find(before.begin(), before.end(), key) == before.end()) {
                announceForm(key, FormUpdate::Opened);
            }
        }
        for (const RecordKey& key : before) {
            if (!listed.contains(key)) {
                announceForm(key, FormUpdate::Closed);
            }
        }
    }

    std::vector<RecordKey> closed;
    for (Entry& opened : entries_) {
        if (listed.contains(opened.key)) {
            opened.form = Entry::Form::Shared;
        } else if (opened.form == Entry::Form::Sent) {
            // Сервер не принял: открытых уже слишком много или записи нет.
            opened.form = Entry::Form::Local;
        } else if (opened.form == Entry::Form::Shared) {
            if (entering || opened.busy || opened.isModified()) {
                opened.form = Entry::Form::Detached;
                announceForm(opened.key, FormUpdate::Kept);
            } else {
                closed.push_back(opened.key);
            }
        }
    }
    for (const RecordKey& key : closed) {
        forget(key);
        announceForm(key, FormUpdate::Closed);
    }
}

void Workspace::announceForm(const RecordKey& key, FormUpdate update) {
    announce([this, key, update](const WorkspaceEvents& events) {
        // Пока событие ждало очереди, запись могли снова открыть или закрыть.
        FormUpdate current = FormUpdate::Closed;
        if (const Entry* opened = findEntry(entries_, key)) {
            if (opened->form != Entry::Form::Detached) {
                return;
            }
            current = FormUpdate::Kept;
        } else if (std::find(elsewhere_.begin(), elsewhere_.end(), key) != elsewhere_.end()) {
            current = FormUpdate::Opened;
        }
        if (events.formUpdated && current == update) {
            events.formUpdated(key, update);
        }
    });
}

void Workspace::recoverDrafts() {
    if (draftsFolder_.empty()) {
        return;
    }
    try {
        // Адрес - часть места: у копии базы на другом сервере ключ тот же.
        drafts_ = std::make_unique<DraftStore>(draftsFolder_, user_.value().draftKey,
                                               address_.host + ':' + std::to_string(address_.port) +
                                                   '/' + infobase_);
        draftsTimer_ =
            std::make_unique<DelayedTask>(executor_, kDraftDelay, [this, alive = alive_] {
                if (*alive) {
                    writeChangedDrafts();
                }
            });
        for (const DraftStore::Stored& stored : drafts_->load()) {
            recoverDraft(stored.file, stored.draft);
        }
        // Править можно было и до входа.
        draftsTimer_->start();
    } catch (const std::exception& error) {
        failDrafts(error.what());
    }
}

void Workspace::recoverDraft(const kernel::Uuid& file,
                             const std::optional<protocol::Draft>& draft) {
    if (!draft) {
        recovered_.problems.push_back("Черновик повреждён: " + drafts_->reject(file).string());
        return;
    }
    std::optional<RestoredDraft> restored;
    try {
        restored.emplace(restoreDraft(schema_, *draft));
    } catch (const kernel::KernelError& error) {
        recovered_.problems.push_back(std::string("Черновик не подходит к этой версии: ") +
                                      error.what() + ". Он остался в файле " +
                                      drafts_->reject(file).string());
        return;
    }
    const RecordKey key{restored->record.descriptor().name, restored->record.id()};
    if (findEntry(entries_, key) != nullptr) {
        // Правки двух программ. Файл остаётся на месте до следующего запуска.
        recovered_.problems.push_back("Есть ещё один черновик той же записи, он откроется при "
                                      "следующем запуске: " +
                                      key.record + ' ' + key.id.toString());
        return;
    }
    for (const std::string& lost : restored->lost) {
        recovered_.problems.push_back("Правка не подходит к этой версии: " + lost);
    }
    heard_.try_emplace(key, 0);
    // Подписку отправит restore.
    followed_.insert(key.record);
    entries_.push_back({key, std::move(restored->record), std::move(restored->base)});
    Entry& opened = entries_.back();
    opened.draft = file;
    opened.postponed = draft->postponed;
    if (opened.base) {
        // До выхода запись была открыта везде. Нет её в списке сервера - значит, с тех пор закрыли.
        opened.form = Entry::Form::Shared;
    }
    if (!restored->commit) {
        scheduleDraft(opened);
        if (opened.isModified()) {
            recovered_.edited.push_back(key);
        }
        return;
    }
    // Правки уже отправляли: сначала выяснить, сохранены ли они (D-093).
    opened.commit = restored->commit;
    opened.busy = true;
    requests_.insert(prepareCommit(opened, [this, key](Result<protocol::SavedRecord> saved) {
        (saved.failure() ? recovered_.edited : recovered_.saved).push_back(key);
    }));
}

void Workspace::scheduleDraft(Entry& entry) {
    entry.draftChanged = true;
    if (draftsTimer_) {
        draftsTimer_->start();
    }
}

void Workspace::writeDraft(Entry& entry) {
    if (!drafts_) {
        return;
    }
    protocol::Draft draft = entry.edits();
    draft.commit = entry.commit;
    draft.postponed = entry.postponed;
    try {
        if (hasEdits(draft.changes)) {
            const kernel::Uuid file = entry.draft.value_or(kernel::Uuid::generateV7());
            drafts_->write(file, draft);
            entry.draft = file;
        } else if (entry.draft) {
            drafts_->remove(*entry.draft);
            entry.draft.reset();
        }
        entry.draftChanged = false;
        draftsFailed_ = false;
    } catch (const std::exception& error) {
        // Черновик будет записан после следующей правки.
        failDrafts(error.what());
    }
}

void Workspace::writeChangedDrafts() {
    for (Entry& entry : entries_) {
        if (entry.draftChanged) {
            writeDraft(entry);
        }
    }
}

void Workspace::failDrafts(const std::string& reason) {
    if (std::exchange(draftsFailed_, true)) {
        return;
    }
    announce([reason](const WorkspaceEvents& events) {
        if (events.draftsFailed) {
            events.draftsFailed(reason);
        }
    });
}

void Workspace::load(const RecordKey& key, Callback<Snapshot> done) {
    const auto cached = cache_.find(key);
    const Snapshot known = cached == cache_.end() ? nullptr : cached->second;
    connection_->fetch({{key.record, key.id, known ? known->version : 0}},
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
    entry.outdated = false;
    if (action == ConflictAction::Reload) {
        entry.record = kernel::Record::fromSnapshot(descriptor, *theirs);
        entry.base = theirs;
        entry.merge.reset();
        // Правки отброшены: отложенное остаётся в списке, пока его не сохранят или не удалят.
        entry.postponed.reset();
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
