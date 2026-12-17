#include <platform/kernel/Error.hpp>
#include <platform/kernel/Record.hpp>

#include <unordered_set>

namespace platform::kernel {

namespace {

constexpr const char* kRequiredMessage = "обязательное поле не заполнено";

std::shared_ptr<const FieldSet>
fieldSetOf(const std::shared_ptr<const RecordDescriptor>& descriptor) {
    if (!descriptor) {
        throw KernelError("Record: не задано описание");
    }
    // Указатель на поля внутри описания, который держит живым всё описание.
    return {descriptor, &descriptor->fields};
}

} // namespace

Record::Record(std::shared_ptr<const RecordDescriptor> descriptor, const Uuid& id)
    : descriptor_(std::move(descriptor)), id_(id), values_(fieldSetOf(descriptor_)) {
    if (id.isNil()) {
        throw KernelError("Record \"" + descriptor_->name + "\": нулевой id");
    }
    tableParts_.reserve(descriptor_->tableParts.size());
    for (const TablePartDescriptor& part : descriptor_->tableParts) {
        tableParts_.push_back(
            TablePart(std::shared_ptr<const TablePartDescriptor>(descriptor_, &part)));
    }
}

Record Record::create(std::shared_ptr<const RecordDescriptor> descriptor) {
    return Record(std::move(descriptor), Uuid::generateV7());
}

Record Record::create(std::shared_ptr<const RecordDescriptor> descriptor, const Uuid& id) {
    return Record(std::move(descriptor), id);
}

Record Record::fromSnapshot(std::shared_ptr<const RecordDescriptor> descriptor,
                            const RecordSnapshot& snapshot) {
    Record record(std::move(descriptor), snapshot.id);
    const std::string& name = record.descriptor_->name;
    if (snapshot.record != name) {
        throw KernelError("Record \"" + name + "\": снимок другого Record: \"" + snapshot.record +
                          "\"");
    }
    if (snapshot.version < 1) {
        throw KernelError("Record \"" + name + "\": неверная версия " +
                          std::to_string(snapshot.version));
    }
    if (!snapshot.audit || snapshot.audit->createdBy.isNil() || snapshot.audit->updatedBy.isNil()) {
        throw KernelError("Record \"" + name + "\": не указан автор записи");
    }

    record.version_ = snapshot.version;
    record.audit_ = snapshot.audit;
    record.originalDeleted_ = snapshot.deleted;
    record.deleted_ = snapshot.deleted;
    record.values_ = FieldValues(fieldSetOf(record.descriptor_), snapshot.fields);

    std::vector<bool> loaded(record.tableParts_.size(), false);
    for (const TablePartSnapshot& part : snapshot.tableParts) {
        const std::size_t index = record.requireTablePart(part.part);
        if (loaded[index]) {
            throw KernelError("Табличная часть \"" + part.part + "\" повторяется");
        }
        loaded[index] = true;
        record.tableParts_[index].load(part.rows);
    }
    return record;
}

const RecordDescriptor& Record::descriptor() const noexcept {
    return *descriptor_;
}

const Uuid& Record::id() const noexcept {
    return id_;
}

std::int64_t Record::version() const noexcept {
    return version_;
}

bool Record::isNew() const noexcept {
    return version_ == 0;
}

const std::optional<AuditInfo>& Record::audit() const noexcept {
    return audit_;
}

bool Record::isDeleted() const noexcept {
    return deleted_;
}

void Record::setDeleted(bool deleted) {
    deleted_ = deleted;
}

const Value& Record::get(std::string_view name) const {
    return values_.get(name);
}

void Record::set(std::string_view name, Value value) {
    values_.set(name, std::move(value));
}

TablePart& Record::tablePart(std::string_view name) {
    return tableParts_[requireTablePart(name)];
}

const TablePart& Record::tablePart(std::string_view name) const {
    return tableParts_[requireTablePart(name)];
}

bool Record::isModified() const noexcept {
    return isNew() || hasOwnChanges();
}

bool Record::changesOnlyDeletionMark() const noexcept {
    return !isNew() && deleted_ != originalDeleted_ && !changesFieldsOrRows();
}

bool Record::hasOwnChanges() const noexcept {
    return deleted_ != originalDeleted_ || changesFieldsOrRows();
}

bool Record::changesFieldsOrRows() const noexcept {
    if (values_.isModified()) {
        return true;
    }
    for (const TablePart& part : tableParts_) {
        if (part.isModified()) {
            return true;
        }
    }
    return false;
}

std::vector<ValidationError> Record::validate() const {
    std::vector<ValidationError> errors;
    for (const std::string& field : values_.missingFields()) {
        errors.push_back({field, kRequiredMessage});
    }
    for (const TablePart& part : tableParts_) {
        for (std::size_t i = 0; i < part.rows().size(); ++i) {
            const std::string prefix = part.name() + "[" + std::to_string(i + 1) + "].";
            for (const std::string& field : part.rows()[i].values_.missingFields()) {
                errors.push_back({prefix + field, kRequiredMessage});
            }
        }
    }
    return errors;
}

RecordSnapshot Record::toSnapshot() const {
    RecordSnapshot snapshot;
    snapshot.record = descriptor_->name;
    snapshot.id = id_;
    snapshot.version = version_;
    snapshot.deleted = deleted_;
    snapshot.audit = audit_;
    snapshot.fields = values_.filledFields();
    for (const TablePart& part : tableParts_) {
        if (part.size() == 0) {
            continue;
        }
        TablePartSnapshot partSnapshot{part.name()};
        partSnapshot.rows.reserve(part.size());
        for (const Row& row : part.rows()) {
            partSnapshot.rows.push_back({row.id(), row.values_.filledFields()});
        }
        snapshot.tableParts.push_back(std::move(partSnapshot));
    }
    return snapshot;
}

ChangeSet Record::collectChanges() const {
    ChangeSet changes;
    changes.record = descriptor_->name;
    changes.id = id_;
    changes.baseVersion = version_;
    if (deleted_ != originalDeleted_) {
        changes.deleted = deleted_;
    }
    changes.fields = values_.changedFields();
    for (const TablePart& part : tableParts_) {
        if (std::optional<TablePartChange> change = part.collectChanges()) {
            changes.tableParts.push_back(std::move(*change));
        }
    }
    return changes;
}

void Record::applyChanges(const ChangeSet& changes) {
    const std::string title = "Record \"" + descriptor_->name + "\": ";
    if (changes.record != descriptor_->name) {
        throw KernelError(title + "изменения другого Record: \"" + changes.record + "\"");
    }
    if (changes.id != id_) {
        throw KernelError(title + "изменения другой записи: " + changes.id.toString());
    }
    if (changes.baseVersion != version_) {
        throw VersionConflict(changes.baseVersion, version_);
    }
    if (hasOwnChanges()) {
        throw KernelError(title + "в записи есть свои несохранённые изменения");
    }

    // Применяем к копии, чтобы ошибка не оставила запись изменённой наполовину.
    Record updated = *this;
    if (changes.deleted) {
        updated.deleted_ = *changes.deleted;
    }
    updated.values_.assign(changes.fields);
    std::vector<bool> applied(updated.tableParts_.size(), false);
    for (const TablePartChange& change : changes.tableParts) {
        const std::size_t index = requireTablePart(change.part);
        if (applied[index]) {
            throw KernelError("Табличная часть \"" + change.part + "\" повторяется");
        }
        applied[index] = true;
        updated.tableParts_[index].applyChanges(change);
    }
    *this = std::move(updated);
}

void Record::revertTo(const RecordSnapshot& old) {
    if (old.record != descriptor_->name || old.id != id_) {
        throw KernelError("Record \"" + descriptor_->name + "\": снимок другой записи");
    }
    // Проверяет снимок так же, как при загрузке.
    const Record target = fromSnapshot(descriptor_, old);

    Record updated = *this;
    updated.deleted_ = target.deleted_;
    for (const FieldDescriptor& field : descriptor_->fields.all()) {
        updated.values_.set(field.name, target.values_.get(field.name));
    }
    for (std::size_t i = 0; i < updated.tableParts_.size(); ++i) {
        TablePart& part = updated.tableParts_[i];
        const std::vector<Row>& wanted = target.tableParts_[i].rows();
        std::unordered_set<Uuid> keep;
        for (const Row& row : wanted) {
            keep.insert(row.id());
        }
        std::vector<Uuid> extra;
        for (const Row& row : part.rows()) {
            if (keep.count(row.id()) == 0) {
                extra.push_back(row.id());
            }
        }
        for (const Uuid& id : extra) {
            part.removeRow(id);
        }
        const FieldSet& fields = descriptor_->tableParts[i].fields;
        for (std::size_t index = 0; index < wanted.size(); ++index) {
            const Row& source = wanted[index];
            Row* row = part.findRow(source.id());
            if (row == nullptr) {
                row = &part.addRow(source.id());
            }
            for (const FieldDescriptor& field : fields.all()) {
                row->set(field.name, source.get(field.name));
            }
            part.moveRow(source.id(), index);
        }
    }
    *this = std::move(updated);
}

void Record::acceptChanges(const SaveStamp& stamp) {
    const std::string title = "Record \"" + descriptor_->name + "\": ";
    if (stamp.version <= version_) {
        throw KernelError(title + "новая версия " + std::to_string(stamp.version) +
                          " не больше текущей " + std::to_string(version_));
    }
    if (stamp.user.isNil()) {
        throw KernelError(title + "не указан пользователь, сохранивший запись");
    }
    values_.acceptChanges();
    for (TablePart& part : tableParts_) {
        part.acceptChanges();
    }
    originalDeleted_ = deleted_;
    version_ = stamp.version;
    if (!audit_) {
        audit_ = AuditInfo{stamp.user, stamp.time, stamp.user, stamp.time};
    } else {
        audit_->updatedBy = stamp.user;
        audit_->updatedAt = stamp.time;
    }
}

std::size_t Record::requireTablePart(std::string_view name) const {
    for (std::size_t i = 0; i < tableParts_.size(); ++i) {
        if (tableParts_[i].name() == name) {
            return i;
        }
    }
    throw KernelError("Record \"" + descriptor_->name + "\": нет табличной части \"" +
                      std::string(name) + "\"");
}

} // namespace platform::kernel
