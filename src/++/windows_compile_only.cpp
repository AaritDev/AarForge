#include "core.hpp"

#include <iostream>

#ifndef AARFORGE_VERSION
#define AARFORGE_VERSION "1.0.0"
#endif

int main() {
    std::cout << "AarForge " << AARFORGE_VERSION
              << " Windows x86-64 compile check. The AarForge CLI is not supported on Windows.\n";
    return 0;
}
