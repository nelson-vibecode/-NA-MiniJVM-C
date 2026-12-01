// Teste de roundtrip do save/load do World (roda no PC, sem Android).
#include "game/World.hpp"

#include <cstdio>

using namespace game;

static int failures = 0;
#define CHECK(c, m) do { if(!(c)){ std::printf("FAIL: %s\n", m); ++failures; } else std::printf("ok  : %s\n", m); } while(0)

int main() {
    std::printf("== World save/load ==\n");

    World w(12345);
    // Gera alguns chunks ao redor da origem
    for (int cz = -1; cz <= 1; ++cz)
        for (int cx = -1; cx <= 1; ++cx) w.ensureChunk(cx, cz);

    const int h = w.surfaceHeight(8, 8);
    w.set(8, h, 8, AIR);
    w.set(9, h + 1, 8, PLANKS);
    const size_t chunkCount = w.chunks().size();

    const std::string path = "/tmp/na_world_test.save";
    CHECK(w.save(path), "save() escreve o arquivo");

    World r(0);  // seed errada de proposito
    CHECK(r.load(path), "load() le o arquivo");
    CHECK(r.seed() == 12345u, "seed restaurada do cabecalho");
    CHECK(r.chunks().size() == chunkCount, "todos os chunks restaurados");

    CHECK(r.get(8, h, 8) == AIR, "bloco removido continua removido");
    CHECK(r.get(9, h + 1, 8) == PLANKS, "bloco colocado continua colocado");

    // Blocos nao editados devem voltar iguais
    CHECK(r.get(0, 0, 0) == w.get(0, 0, 0), "bloco nao editado preservado");

    CHECK(!r.load("/tmp/arquivo_inexistente_xyz.save"), "load de inexistente falha");

    std::printf("\n%s (%d falhas)\n", failures == 0 ? "PASSARAM" : "FALHAS", failures);
    return failures == 0 ? 0 : 1;
}
