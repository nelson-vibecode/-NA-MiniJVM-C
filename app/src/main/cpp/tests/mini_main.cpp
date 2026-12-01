// Teste no PC: g++ -std=c++17 -O2 -I. tests/mini_main.cpp minijvm/minijvm.cpp -lz -o minijvm_test
//              ./minijvm_test app.jar [MainClass] [pasta_libs]
#include "minijvm/minijvm.hpp"
int main(int argc, char** argv) {
    return argc < 2 ? 2 : minijvm_run_jar(argv[1], argc > 2 ? argv[2] : nullptr, argc > 3 ? argv[3] : nullptr);
}
