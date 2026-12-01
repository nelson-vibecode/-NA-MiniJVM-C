// Teste no PC: ./mc_cli <host> <porta> <nome> [segundos]
#include "../net/Client.hpp"
#include <cstdio>
#include <cstdlib>

int main(int argc, char** argv) {
    if (argc < 4) { std::fprintf(stderr, "uso: %s host porta nome [segundos]\n", argv[0]); return 2; }
    mc::Client c([](const std::string& s) { std::puts(s.c_str()); });
    bool ok = c.run(argv[1], uint16_t(std::atoi(argv[2])), argv[3], argc > 4 ? std::atoi(argv[4]) : 10);
    return ok ? 0 : 1;
}
