#pragma once
// Mundo em blocos: chunks 16x64x16, geração procedural e malha com face culling.
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace game {

constexpr int CS = 16;   // largura do chunk
constexpr int CH = 64;   // altura do mundo
constexpr int SEA_LEVEL = 24;   // a água enche os buracos do terreno até este y

enum Block : uint8_t {
    AIR = 0, GRASS, DIRT, STONE, SAND, LOG, LEAVES, PLANKS, COBBLE, WATER, BLOCK_COUNT
};

struct Vertex { float x, y, z, u, v, shade; };

struct Chunk {
    int cx = 0, cz = 0;
    uint8_t blocks[CS * CH * CS];
    bool meshDirty = true;
    std::vector<Vertex> verts;   // malha pendente de upload para a GPU
    unsigned vbo = 0;            // preenchido pelo renderizador
    int vertCount = 0;
    std::vector<Vertex> wverts;  // malha da água (desenhada à parte, com transparência)
    unsigned wvbo = 0;
    int wvertCount = 0;

    uint8_t& at(int x, int y, int z) { return blocks[(y * CS + z) * CS + x]; }
};

struct Hit { bool hit = false; int x = 0, y = 0, z = 0; int px = 0, py = 0, pz = 0; };

class World {
public:
    explicit World(uint32_t seed) : seed_(seed) {}

    uint32_t seed() const { return seed_; }

    Chunk* getChunk(int cx, int cz);
    Chunk* ensureChunk(int cx, int cz);   // gera se ainda não existir
    std::unordered_map<uint64_t, std::unique_ptr<Chunk>>& chunks() { return chunks_; }

    uint8_t get(int x, int y, int z);              // AIR se não carregado
    void set(int x, int y, int z, uint8_t b);      // marca chunks para remalhar
    bool solidPhys(int x, int y, int z);           // para colisões (não carregado = sólido)
    int surfaceHeight(int wx, int wz) const;

    void buildMesh(Chunk& c);
    Hit raycast(float ox, float oy, float oz, float dx, float dy, float dz, float maxDist);

    // --- Persistência ------------------------------------------------------
    // Grava apenas os chunks já carregados, com o bloco completo. Simples e
    // robusto: não depende de o gerador ser determinístico no futuro.
    bool save(const std::string& path);
    // Carrega chunks do arquivo. A seed vem do cabeçalho; chamar antes de
    // qualquer ensureChunk, senão o mundo é gerado e sobrescrito.
    bool load(const std::string& path);

private:
    void generate(Chunk& c);
    uint32_t seed_;
    std::unordered_map<uint64_t, std::unique_ptr<Chunk>> chunks_;
};

// Cubo unitário (0..1) com tiles do atlas; usado pela mão e pelo bloco segurado.
void blockTiles(uint8_t b, int& top, int& bottom, int& side);
void appendCube(std::vector<Vertex>& out, int tileTop, int tileBottom, int tileSide);

} // namespace game
