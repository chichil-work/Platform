#include <platform/core/Version.hpp>

#include <iostream>

int main() {
    std::cout << "Platform server " << platform::core::version() << '\n';
    return 0;
}
