#include <platform/example/records/Note.hpp>

namespace platform::example {

kernel::RecordDescriptor Note::describe() {
    using kernel::FieldType;
    const std::string title(kTitle.name);
    return {
        .name = std::string(kRecordName),
        .fields = kernel::FieldSet({
            {.name = title,
             .type = FieldType::string(100),
             .required = true,
             .sortable = true,
             .title = "Заголовок"},
            {.name = std::string(kText.name), .type = FieldType::text(), .title = "Текст"},
        }),
        // Что видно в списке и чем заметка называется в ссылках на неё.
        .listFields = {title},
        .presentation = title,
        // Под этим названием картотеку видит пользователь.
        .title = "Заметки",
    };
}

} // namespace platform::example
