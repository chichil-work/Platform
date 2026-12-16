#include <platform/kernel/Error.hpp>
#include <platform/kernel/Record.hpp>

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

    record.version_ = snapshot.version;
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
    if (isNew() || deleted_ != originalDeleted_ || values_.isModified()) {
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
