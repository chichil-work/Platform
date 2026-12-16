#include <platform/kernel/Version.hpp>

#include <iostream>

int main() {
    std::cout << "Platform server " << platform::kernel::version() << '\n';
    return 0;
}
