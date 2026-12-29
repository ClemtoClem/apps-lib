#include <iostream>

int main(int argc, char** argv) {
    std::cout << "Hello from mute!\n";
    for (int i = 1; i < argc; ++i) std::cout << "  argument : " << argv[i] << '\n';
    return 0;
}
