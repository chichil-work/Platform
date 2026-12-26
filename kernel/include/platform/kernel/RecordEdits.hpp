#pragma once

#include <platform/kernel/ChangeSet.hpp>
#include <platform/kernel/Export.hpp>
#include <platform/kernel/Record.hpp>
#include <platform/kernel/RecordDescriptor.hpp>
#include <platform/kernel/RecordSnapshot.hpp>
#include <platform/kernel/Uuid.hpp>
#include <platform/kernel/Value.hpp>

#include <memory>
#include <string>
#include <vector>

// Перенос правок пользователя на новую версию записи (D-094).
namespace platform::kernel {

enum class RecordEditKind {
    // Пометка удаления.
    DeletionMark,
    // Поле записи или строки.
    Field,
    // Строка, которой в новой версии нет.
    RowAdded,
    RowRemoved,
    // Порядок строк табличной части.
    RowOrder
};

// Одна правка пользователя, которой нет в новой версии записи.
struct RecordEdit {
    RecordEditKind kind = RecordEditKind::Field;
    // То же самое по-своему изменили и в новой версии: решает пользователь.
    bool clash = false;
    // Табличная часть. Пусто у пометки удаления и у поля самой записи.
    std::string part = {};
    // Нулевой, если правка не о строке.
    Uuid rowId = {};
    // Только у Field.
    std::string field = {};
    // Исходное значение, значение пользователя и значение новой версии. Только у Field и
    // DeletionMark.
    Value base = {};
    Value mine = {};
    Value theirs = {};
    // Непустые поля строки: у RowAdded - как у пользователя, у RowRemoved - как в новой версии.
    std::vector<FieldValue> row = {};
    // Только у RowOrder: все строки пользователя по порядку.
    std::vector<Uuid> order = {};

    friend bool operator==(const RecordEdit&, const RecordEdit&) = default;
};

// Правки mine, сделанные относительно base, которых нет в theirs. Правка, которую обе стороны
// сделали одинаково, не входит. base и theirs - снимки одной записи; версия theirs может быть
// любой, даже меньше: базу могли восстановить из копии. KernelError, если снимки или правки не
// подходят друг к другу или к описанию.
PLATFORM_KERNEL_EXPORT std::vector<RecordEdit>
compareEdits(const std::shared_ptr<const RecordDescriptor>& descriptor, const RecordSnapshot& base,
             const ChangeSet& mine, const RecordSnapshot& theirs);

// Запись theirs, на которую наложены правки chosen - любая часть результата compareEdits с тем же
// theirs. Изменения готовой записи считаются относительно theirs. KernelError, если правку
// наложить нельзя.
PLATFORM_KERNEL_EXPORT Record applyEdits(const std::shared_ptr<const RecordDescriptor>& descriptor,
                                         const RecordSnapshot& theirs,
                                         const std::vector<RecordEdit>& chosen);

} // namespace platform::kernel
