#include "ProgramFile.hpp"

namespace platform::passport {

std::filesystem::path programFile() {
    return std::filesystem::read_symlink("/proc/self/exe");
}

} // namespace platform::passport
