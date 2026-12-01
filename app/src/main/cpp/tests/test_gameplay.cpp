// Teste de vida, queda, água e afogamento (roda no PC).
#include "../game/Player.hpp"
#include <cstdio>
using namespace game;

static int fails = 0;
#define CHECK(c, msg) do { if (!(c)) { std::printf("FALHOU: %s\n", msg); ++fails; } else std::printf("ok: %s\n", msg); } while (0)

static void run(World& w, Player& p, int ticks, bool jump = false) {
    for (int i = 0; i < ticks; ++i) p.tick(w, 0, 0, jump, false, false);
}

int main() {
    // acha uma seed com mar fundo e uma coluna com água (>= 6 blocos)
    uint32_t seed = 0; int wx = 0, wz = 0; bool found = false;
    World* W = nullptr;
    for (seed = 1; seed < 400 && !found; ++seed) {
        delete W;
        W = new World(seed);
        for (int cz = -4; cz <= 4 && !found; ++cz)
            for (int cx = -4; cx <= 4 && !found; ++cx) W->ensureChunk(cx, cz);
        for (int z = -48; z < 48 && !found; ++z)
            for (int x = -48; x < 48 && !found; ++x) {
                int h = W->surfaceHeight(x, z);
                if (h <= 17 && W->surfaceHeight(x + 1, z) <= 17 && W->surfaceHeight(x - 1, z) <= 17 &&
                    W->surfaceHeight(x, z + 1) <= 17 && W->surfaceHeight(x, z - 1) <= 17) { wx = x; wz = z; found = true; }
            }
    }
    --seed;
    World& w = *W;
    std::printf("seed %u, coluna de agua em (%d,%d), chao y=%d\n", seed, wx, wz, w.surfaceHeight(wx, wz));
    CHECK(found, "existe mar fundo");
    if (!found) return 1;
    CHECK(w.get(wx, SEA_LEVEL, wz) == WATER, "agua no nivel do mar");
    CHECK(!w.solidPhys(wx, SEA_LEVEL, wz), "agua nao e solida");

    // 1) queda de 10 blocos em terra firme: dano = ceil(~10-3)
    {
        int lx = 0, lz = 0; bool ok = false;
        for (int z = -40; z < 40 && !ok; ++z) for (int x = -40; x < 40 && !ok; ++x)
            if (w.surfaceHeight(x, z) >= 30 && w.get(x, w.surfaceHeight(x, z) + 1, z) == AIR) { lx = x; lz = z; ok = true; }
        CHECK(ok, "existe terra firme alta");
        Player p; p.x = lx + 0.5; p.z = lz + 0.5; p.y = w.surfaceHeight(lx, lz) + 1 + 10; p.snap();
        run(w, p, 80);
        std::printf("   vida apos queda de 10: %d/20\n", p.health);
        CHECK(p.onGround && p.health < 20 && p.health >= 12, "queda de 10 blocos tira ~7 de vida");
        // regeneracao
        int before = p.health;
        run(w, p, 90);
        CHECK(p.health == before + 1, "regenera meio coracao em 80 ticks");
    }
    // 2) queda de 40 blocos na agua: sem dano
    {
        Player p; p.x = wx + 0.5; p.z = wz + 0.5; p.y = 62; p.snap();
        run(w, p, 120);
        std::printf("   y=%.2f vida=%d inWater=%d\n", p.y, p.health, int(p.inWater));
        CHECK(p.health == 20, "cair na agua nao tira vida");
        CHECK(p.inWater, "jogador esta na agua");
        CHECK(p.y < SEA_LEVEL + 1, "afunda devagar (nao fica no ar)");
    }
    // 3) afogamento: no fundo, sem pular
    {
        Player p; p.x = wx + 0.5; p.z = wz + 0.5; p.y = w.surfaceHeight(wx, wz) + 1; p.snap();
        run(w, p, 200);                                    // 10 s
        CHECK(p.headInWater && p.air < 300 && p.health == 20, "ar diminui, sem dano antes de 15 s");
        run(w, p, 120 + 20);                               // passa os 15 s
        std::printf("   ar=%d vida=%d\n", p.air, p.health);
        CHECK(p.health < 20, "afoga depois de ~15 s");
        // nadar para cima
        for (int i = 0; i < 200 && p.headInWater; ++i) p.tick(w, 0, 0, true, false, false);
        CHECK(!p.headInWater, "pulando na agua, a cabeca sai da agua");
        run(w, p, 5, true);
        CHECK(p.air == 300, "ar volta a 300 fora de agua");
    }
    // 4) morte
    {
        Player p; p.hurt(5); CHECK(p.health == 15 && p.hurtTime == 10, "dano reduz vida e liga o flash");
        p.hurt(100); CHECK(p.dead && p.health == 0, "morre com vida 0");
        p.revive(); CHECK(!p.dead && p.health == 20, "reviver restaura");
    }
    // 5) raycast atravessa agua
    {
        Hit h = w.raycast(wx + 0.5f, SEA_LEVEL + 5.0f, wz + 0.5f, 0, -1, 0, 30.0f);
        CHECK(h.hit && h.y == w.surfaceHeight(wx, wz), "raio atravessa a agua e acerta o fundo");
    }
    // 6) malha
    {
        Chunk* c = w.getChunk(wx >> 4, wz >> 4);
        w.buildMesh(*c);
        CHECK(c->wvertCount > 0, "chunk com mar gera malha de agua");
    }
    std::printf(fails ? "\nFALHAS: %d\n" : "\nPASSARAM (0 falhas)\n", fails);
    delete W;
    return fails ? 1 : 0;
}
