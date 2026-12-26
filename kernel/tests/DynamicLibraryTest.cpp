#include "sample/SampleModule.hpp"
#include <platform/kernel/ChangeSet.hpp>
#include <platform/kernel/DynamicLibrary.hpp>
#include <platform/kernel/Error.hpp>
#include <platform/kernel/PlatformModule.hpp>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace platform::kernel;
using platform::sample::SampleModule;

namespace {

const SampleModule& loadSample() {
    const DynamicLibrary library(PLATFORM_SAMPLE_MODULE);
    const Module* module = library.function<const Module*()>("platform_shared_module_sample")();
    return dynamic_cast<const SampleModule&>(*module);
}

std::string errorOf(const std::filesystem::path& file) {
    try {
        const DynamicLibrary library(file);
        library.function<void()>("no_such_function");
    } catch (const KernelError& error) {
        return error.what();
    }
    return "ошибки нет";
}

} // namespace

// Память, записи, исключения и kernel у программы и загруженного модуля общие (D-118).
TEST(DynamicLibrary, ModuleSharesKernelWithProgram) {
    const SampleModule& module = loadSample();
    {
        SCOPED_TRACE("записи: описание, создание, изменение и удаление - по разные стороны");
        const PlatformModule platformModule{};
        const Schema schema = buildSchema({&platformModule, &module});
        std::vector<Record> notes;
        notes.push_back(module.create(schema));
        notes.push_back(Record::create(schema.get("sample_note")));
        module.rename(notes[1], "Заголовок длиннее, чем помещается внутри std::string");
        EXPECT_EQ(notes[1].get(FieldKey<std::string>{"title"}),
                  "Заголовок длиннее, чем помещается внутри std::string");
        notes[0].set("title", std::string("Заголовок, который изменила программа"));
        const std::vector<ValidationError> errors = module.check(notes[0]);
        ASSERT_EQ(errors.size(), 1U);
        EXPECT_EQ(errors[0].message,
                  "Заголовок не нравится модулю: Заголовок, который изменила программа");
    }
    {
        SCOPED_TRACE("исключения: платформы - со своими данными, модуля - по базовому классу");
        try {
            module.failConflict();
        } catch (const VersionConflict& conflict) {
            EXPECT_EQ(conflict.expected(), 3);
            EXPECT_EQ(conflict.actual(), 5);
        }
        EXPECT_THROW(module.failConflict(), KernelError);
        EXPECT_THROW(module.failOwnError(), std::runtime_error);
    }
    {
        SCOPED_TRACE("kernel один: будь их два, порядок id нарушался бы");
        for (int i = 0; i < 100; ++i) {
            const Uuid first = Uuid::generateV7();
            const Uuid second = module.newId();
            EXPECT_LT(first, second);
            EXPECT_LT(second, Uuid::generateV7());
        }
    }
}

// Причина видна в тексте ошибки.
TEST(DynamicLibrary, ReportsWhyLibraryIsNotUsable) {
    const std::filesystem::path sample = PLATFORM_SAMPLE_MODULE;
    EXPECT_NE(errorOf(sample).find("нет функции no_such_function"), std::string::npos)
        << errorOf(sample);

    const std::filesystem::path missing = sample.parent_path() / "no_such_module.bin";
    EXPECT_NE(errorOf(missing).find("no_such_module.bin"), std::string::npos) << errorOf(missing);

    // Не библиотека, а текст.
    const std::filesystem::path broken = sample.parent_path() / "broken_module.bin";
    std::ofstream(broken) << "это не библиотека";
    EXPECT_NE(errorOf(broken).find("broken_module.bin"), std::string::npos) << errorOf(broken);
    std::filesystem::remove(broken);
}
