#pragma once

#include <platform/kernel/Uuid.hpp>

#include <filesystem>
#include <string>
#include <system_error>

namespace platform::client::test {

// Пустой временный каталог. Деструктор удаляет его вместе с содержимым.
class TestFolder {
public:
    TestFolder() { std::filesystem::create_directories(path_); }
    TestFolder(const TestFolder&) = delete;
    TestFolder& operator=(const TestFolder&) = delete;
    ~TestFolder() {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }

    const std::filesystem::path& path() const noexcept { return path_; }

private:
    const std::filesystem::path path_ = std::filesystem::temp_directory_path() /
                                        ("platform_test_" + kernel::Uuid::generateV7().toString());
};

} // namespace platform::client::test
