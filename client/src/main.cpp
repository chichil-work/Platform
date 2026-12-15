#include <platform/core/Version.hpp>

#include <iostream>

int main() {
    std::cout << "Platform client " << platform::core::version() << '\n';
    return 0;
}
