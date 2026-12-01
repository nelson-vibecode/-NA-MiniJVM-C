#include "World.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

namespace game {
namespace {

uint32_t hash2(int x, int z, uint32_t s) {
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(z) * 668265263u + s * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

float vnoise(float x, float z, uint32_t s) {
    int xi = int(std::floor(x)), zi = int(std::floor(z));
    float fx = x - xi, fz = z - zi;
    float tx = fx * fx * (3 - 2 * fx), tz = fz * fz * (3 - 2 * fz);
    auto h = [&](int a, int b) { return hash2(a, b, s) / 4294967295.0f; };
    float a = h(xi, zi), b = h(xi + 1, zi), c = h(xi, zi + 1), d = h(xi + 1, zi + 1);
    return (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * tz;
}

float fbm(float x, float z, uint32_t s) {
    float sum = 0, amp = 1, norm = 0, f = 1;
    for (int i = 0; i < 4; ++i) {
        sum += amp * vnoise(x * f, z * f, s + uint32_t(i) * 101u);
        norm += amp; amp *= 0.5f; f *= 2.0f;
    }
    return sum / norm;
}

uint64_t key(int cx, int cz) {
    return (uint64_t(uint32_t(cx)) << 32) | uint32_t(cz);
}

// Índice no atlas 4x4 por bloco: {topo, base, lado}
const uint8_t kTiles[BLOCK_COUNT][3] = {
    {0, 0, 0}, {0, 2, 1}, {2, 2, 2}, {3, 3, 3}, {4, 4, 4},
    {6, 6, 5}, {7, 7, 7}, {8, 8, 8}, {9, 9, 9}, {10, 10, 10}};

const int kDir[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
const float kShade[6] = {0.8f, 0.8f, 1.0f, 0.5f, 0.65f, 0.65f};

// 4 cantos por face (x,y,z,u,v), sentido anti-horário visto de fora
const float kQuad[6][4][5] = {
    {{1, 0, 1, 0, 1}, {1, 0, 0, 1, 1}, {1, 1, 0, 1, 0}, {1, 1, 1, 0, 0}},  // +X
    {{0, 0, 0, 0, 1}, {0, 0, 1, 1, 1}, {0, 1, 1, 1, 0}, {0, 1, 0, 0, 0}},  // -X
    {{0, 1, 1, 0, 1}, {1, 1, 1, 1, 1}, {1, 1, 0, 1, 0}, {0, 1, 0, 0, 0}},  // +Y
    {{0, 0, 0, 0, 1}, {1, 0, 0, 1, 1}, {1, 0, 1, 1, 0}, {0, 0, 1, 0, 0}},  // -Y
    {{0, 0, 1, 0, 1}, {1, 0, 1, 1, 1}, {1, 1, 1, 1, 0}, {0, 1, 1, 0, 0}},  // +Z
    {{1, 0, 0, 0, 1}, {0, 0, 0, 1, 1}, {0, 1, 0, 1, 0}, {1, 1, 0, 0, 0}},  // -Z
};

} // namespace

Chunk* World::getChunk(int cx, int cz) {
    auto it = chunks_.find(key(cx, cz));
    return it == chunks_.end() ? nullptr : it->second.get();
}

Chunk* World::ensureChunk(int cx, int cz) {
    if (Chunk* c = getChunk(cx, cz)) return c;
    auto c = std::make_unique<Chunk>();
    c->cx = cx; c->cz = cz;
    std::memset(c->blocks, 0, sizeof c->blocks);
    generate(*c);
    Chunk* raw = c.get();
    chunks_[key(cx, cz)] = std::move(c);
    return raw;
}

int World::surfaceHeight(int wx, int wz) const {
    float n = fbm(wx / 48.0f, wz / 48.0f, seed_);
    int h = 18 + int((n - 0.2f) * 70.0f);
    return std::clamp(h, 6, 50);
}

void World::generate(Chunk& c) {
    for (int lz = 0; lz < CS; ++lz) {
        for (int lx = 0; lx < CS; ++lx) {
            int wx = c.cx * CS + lx, wz = c.cz * CS + lz;
            int h = surfaceHeight(wx, wz);
            bool beach = h <= 24;
            for (int y = 0; y <= h; ++y) {
                uint8_t b;
                if (y < h - 3) b = STONE;
                else if (y < h) b = beach ? SAND : DIRT;
                else b = beach ? SAND : GRASS;
                c.at(lx, y, lz) = b;
            }
            // Mar e lagos: enche com água até ao nível do mar
            for (int y = h + 1; y <= SEA_LEVEL; ++y) c.at(lx, y, lz) = WATER;
            // Árvores: só no miolo do chunk, para não atravessar fronteiras
            if (!beach && lx >= 2 && lx <= 13 && lz >= 2 && lz <= 13 &&
                hash2(wx, wz, seed_ + 7) % 70 == 0) {
                int th = 4 + int(hash2(wx, wz, seed_ + 9) % 2);
                for (int t = 1; t <= th; ++t) c.at(lx, h + t, lz) = LOG;
                for (int dy = th - 2; dy <= th + 1; ++dy) {
                    int r = dy <= th - 1 ? 2 : 1;
                    for (int dz = -r; dz <= r; ++dz)
                        for (int dx = -r; dx <= r; ++dx) {
                            if (r == 2 && std::abs(dx) == 2 && std::abs(dz) == 2) continue;
                            uint8_t& b = c.at(lx + dx, h + dy, lz + dz);
                            if (b == AIR) b = LEAVES;
                        }
                }
            }
        }
    }
}

uint8_t World::get(int x, int y, int z) {
    if (y < 0) return STONE;
    if (y >= CH) return AIR;
    Chunk* c = getChunk(x >> 4, z >> 4);
    return c ? c->at(x & 15, y, z & 15) : uint8_t(AIR);
}

void World::set(int x, int y, int z, uint8_t b) {
    if (y < 0 || y >= CH) return;
    Chunk* c = getChunk(x >> 4, z >> 4);
    if (!c) return;
    int lx = x & 15, lz = z & 15;
    c->at(lx, y, lz) = b;
    c->meshDirty = true;
    auto dirty = [&](int cx, int cz) { if (Chunk* n = getChunk(cx, cz)) n->meshDirty = true; };
    if (lx == 0) dirty(c->cx - 1, c->cz);
    if (lx == 15) dirty(c->cx + 1, c->cz);
    if (lz == 0) dirty(c->cx, c->cz - 1);
    if (lz == 15) dirty(c->cx, c->cz + 1);
}

bool World::solidPhys(int x, int y, int z) {
    if (y < 0) return true;
    if (y >= CH) return false;
    Chunk* c = getChunk(x >> 4, z >> 4);
    if (!c) return true;
    uint8_t b = c->at(x & 15, y, z & 15);
    return b != AIR && b != WATER;   // água não é sólida
}

void World::buildMesh(Chunk& c) {
    c.verts.clear();
    c.wverts.clear();
    for (int y = 0; y < CH; ++y)
        for (int lz = 0; lz < CS; ++lz)
            for (int lx = 0; lx < CS; ++lx) {
                uint8_t b = c.at(lx, y, lz);
                if (b == AIR) continue;
                int wx = c.cx * CS + lx, wz = c.cz * CS + lz;

                if (b == WATER) {
                    // Água: só mostra as faces que dão para o ar; a superfície fica 1/9 abaixo do topo
                    const float top = get(wx, y + 1, wz) == WATER ? 1.0f : 0.89f;
                    const int tile = kTiles[WATER][0];
                    const float tu = (tile % 4) / 4.0f, tv = (tile / 4) / 4.0f;
                    const float e = 0.002f;
                    for (int f = 0; f < 6; ++f) {
                        if (get(wx + kDir[f][0], y + kDir[f][1], wz + kDir[f][2]) != AIR) continue;
                        Vertex q[4];
                        for (int i = 0; i < 4; ++i) {
                            const float* p = kQuad[f][i];
                            q[i] = {wx + p[0], y + p[1] * top, wz + p[2],
                                    tu + (p[3] ? 0.25f - e : e), tv + (p[4] ? 0.25f - e : e),
                                    kShade[f]};
                        }
                        c.wverts.insert(c.wverts.end(), {q[0], q[1], q[2], q[0], q[2], q[3]});
                    }
                    continue;
                }

                for (int f = 0; f < 6; ++f) {
                    uint8_t n = get(wx + kDir[f][0], y + kDir[f][1], wz + kDir[f][2]);
                    if (!(n == AIR || n == WATER || (n == LEAVES && b != LEAVES))) continue;
                    int kind = f == 2 ? 0 : (f == 3 ? 1 : 2);
                    int tile = kTiles[b][kind];
                    float tu = (tile % 4) / 4.0f, tv = (tile / 4) / 4.0f;
                    const float e = 0.002f;
                    Vertex q[4];
                    for (int i = 0; i < 4; ++i) {
                        const float* p = kQuad[f][i];
                        q[i] = {wx + p[0], y + p[1], wz + p[2],
                                tu + (p[3] ? 0.25f - e : e), tv + (p[4] ? 0.25f - e : e),
                                kShade[f]};
                    }
                    c.verts.insert(c.verts.end(), {q[0], q[1], q[2], q[0], q[2], q[3]});
                }
            }
    c.vertCount = int(c.verts.size());
    c.wvertCount = int(c.wverts.size());
    c.meshDirty = false;
}

Hit World::raycast(float ox, float oy, float oz, float dx, float dy, float dz, float maxDist) {
    Hit r;
    int x = int(std::floor(ox)), y = int(std::floor(oy)), z = int(std::floor(oz));
    const float INF = 1e30f;
    int sx = dx > 0 ? 1 : -1, sy = dy > 0 ? 1 : -1, sz = dz > 0 ? 1 : -1;
    float tdx = dx != 0 ? std::fabs(1 / dx) : INF;
    float tdy = dy != 0 ? std::fabs(1 / dy) : INF;
    float tdz = dz != 0 ? std::fabs(1 / dz) : INF;
    float tx = dx > 0 ? (x + 1 - ox) / dx : dx < 0 ? (ox - x) / -dx : INF;
    float ty = dy > 0 ? (y + 1 - oy) / dy : dy < 0 ? (oy - y) / -dy : INF;
    float tz = dz > 0 ? (z + 1 - oz) / dz : dz < 0 ? (oz - z) / -dz : INF;
    for (;;) {
        int px = x, py = y, pz = z;
        float t;
        if (tx <= ty && tx <= tz) { t = tx; x += sx; tx += tdx; }
        else if (ty <= tz)        { t = ty; y += sy; ty += tdy; }
        else                      { t = tz; z += sz; tz += tdz; }
        if (t > maxDist) break;
        uint8_t hb = get(x, y, z);
        if (hb != AIR && hb != WATER && y >= 0) {   // o raio atravessa a água
            r = {true, x, y, z, px, py, pz};
            break;
        }
    }
    return r;
}

// ---------------------------------------------------------------------------
// Save / Load
// Formato v1 (little-endian):
//   magic  : "MCW1" (4 bytes)
//   version: u32 = 1
//   seed   : u32
//   count  : u32
//   count x { cx: i32, cz: i32, blocks: CS*CH*CS bytes }
// ---------------------------------------------------------------------------
namespace {

constexpr char kMagic[4] = {'M', 'C', 'W', '1'};
constexpr uint32_t kVersion = 1;

template <typename T>
void writePod(std::ofstream& f, const T& v) { f.write(reinterpret_cast<const char*>(&v), sizeof(T)); }

template <typename T>
bool readPod(std::ifstream& f, T& v) {
    f.read(reinterpret_cast<char*>(&v), sizeof(T));
    return static_cast<bool>(f);
}

} // namespace

bool World::save(const std::string& path) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) return false;

    f.write(kMagic, 4);
    writePod<uint32_t>(f, kVersion);
    writePod<uint32_t>(f, seed_);

    const uint32_t count = uint32_t(chunks_.size());
    writePod<uint32_t>(f, count);

    for (auto& kv : chunks_) {
        const Chunk& c = *kv.second;
        int32_t cx = c.cx, cz = c.cz;
        writePod<int32_t>(f, cx);
        writePod<int32_t>(f, cz);
        f.write(reinterpret_cast<const char*>(c.blocks), sizeof(c.blocks));
    }

    f.flush();
    return bool(f);
}

bool World::load(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;

    char magic[4];
    f.read(magic, 4);
    if (!f || std::memcmp(magic, kMagic, 4) != 0) return false;

    uint32_t version = 0;
    if (!readPod<uint32_t>(f, version) || version != kVersion) return false;

    uint32_t seed = 0;
    if (!readPod<uint32_t>(f, seed)) return false;

    uint32_t count = 0;
    if (!readPod<uint32_t>(f, count) || count > 20000) return false;

    chunks_.clear();
    for (uint32_t i = 0; i < count; ++i) {
        int32_t cx = 0, cz = 0;
        if (!readPod<int32_t>(f, cx)) return false;
        if (!readPod<int32_t>(f, cz)) return false;

        auto c = std::make_unique<Chunk>();
        c->cx = cx;
        c->cz = cz;
        f.read(reinterpret_cast<char*>(c->blocks), sizeof(c->blocks));
        if (!f) return false;
        c->meshDirty = true;
        chunks_[key(cx, cz)] = std::move(c);
    }

    seed_ = seed;
    return true;
}

void blockTiles(uint8_t b, int& top, int& bottom, int& side) {
    if (b >= BLOCK_COUNT) b = AIR;
    top = kTiles[b][0]; bottom = kTiles[b][1]; side = kTiles[b][2];
}

void appendCube(std::vector<Vertex>& out, int tileTop, int tileBottom, int tileSide) {
    for (int f = 0; f < 6; ++f) {
        int tile = f == 2 ? tileTop : (f == 3 ? tileBottom : tileSide);
        float tu = (tile % 4) / 4.0f, tv = (tile / 4) / 4.0f;
        const float e = 0.002f;
        Vertex q[4];
        for (int i = 0; i < 4; ++i) {
            const float* p = kQuad[f][i];
            q[i] = {p[0], p[1], p[2],
                    tu + (p[3] ? 0.25f - e : e), tv + (p[4] ? 0.25f - e : e), kShade[f]};
        }
        out.insert(out.end(), {q[0], q[1], q[2], q[0], q[2], q[3]});
    }
}

} // namespace game
