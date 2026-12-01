// Renderizador OpenGL ES 3.0 + ponte JNI do clone de Minecraft (singleplayer offline).
#include <jni.h>
#include <GLES3/gl3.h>
#include <android/log.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "game/Player.hpp"
#include "game/World.hpp"

#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "MCGame", __VA_ARGS__)

using namespace game;

namespace {

constexpr int MAX_R = 10;          // distância máxima de visão (chunks)
constexpr int DEFAULT_R = 6;

// Opções (mudam em tempo real pelo menu Options)
std::atomic<int> gRenderR{DEFAULT_R};
std::atomic<float> gFov{70.0f};
std::atomic<float> gSens{1.0f};

// Estado publicado para a interface (lido pela thread da UI)
struct Status {
    std::atomic<int> hp{20}, air{300}, hurt{0}, underwater{0}, dead{0};
} gStat;
std::atomic<bool> gRespawn{false};
constexpr int MAX_GEN_PER_FRAME = 3;
constexpr int MAX_MESH_PER_FRAME = 4;

const char* kVS = R"(#version 300 es
layout(location=0) in vec3 aPos;
layout(location=1) in vec2 aUv;
layout(location=2) in float aShade;
uniform mat4 uMvp;
uniform vec3 uCam;
out vec2 vUv; out float vShade; out float vDist;
void main() {
    vUv = aUv; vShade = aShade; vDist = length(aPos - uCam);
    gl_Position = uMvp * vec4(aPos, 1.0);
})";

const char* kFS = R"(#version 300 es
precision mediump float;
in vec2 vUv; in float vShade; in float vDist;
uniform sampler2D uTex;
uniform vec3 uFog;
uniform vec2 uFogRange;
uniform float uAlpha;
out vec4 o;
void main() {
    vec4 c = texture(uTex, vUv);
    if (c.a < 0.5) discard;
    float f = clamp((vDist - uFogRange.x) / (uFogRange.y - uFogRange.x), 0.0, 1.0);
    o = vec4(mix(c.rgb * vShade, uFog, f), uAlpha);
})";

struct Input {
    float mx = 0, my = 0;          // movimento: x direita, y frente
    float lookX = 0, lookY = 0;    // deltas de câmara acumulados (pixels)
    bool jump = false;
    bool sneak = false, sprint = false;
    int breaks = 0, places = 0;
};
std::mutex gMu;
Input gIn;

struct State {
    World world;
    Player player;
    GLuint prog = 0, tex = 0;
    GLint uMvp = -1, uCam = -1, uTex = -1, uFog = -1, uFogR = -1, uAlpha = -1;
    int w = 1, h = 1;
    // Inventário: 0..8 = hotbar, 9..35 = principal. 0 = vazio. (modo criativo: sem contagem)
    uint8_t inv[36] = {GRASS, DIRT, STONE, SAND, LOG, LEAVES, PLANKS, COBBLE, AIR};
    int slot = 0;
    // Mão
    GLuint handVbo = 0, armVbo = 0;
    int handCount = 0, armCount = 0, handBuiltFor = -1;
    float swing = -1.0f;                 // -1 = parada; 0..1 = progresso do golpe
    float bobPhase = 0.0f, bobAmt = 0.0f;
    bool spawned = false;
    std::vector<std::pair<int, int>> offsets;  // (dx,dz) ordenados por distância
    std::chrono::steady_clock::time_point last;

    explicit State(uint32_t seed) : world(seed) {
        for (int dz = -(MAX_R + 1); dz <= MAX_R + 1; ++dz)
            for (int dx = -(MAX_R + 1); dx <= MAX_R + 1; ++dx) offsets.push_back({dx, dz});
        std::sort(offsets.begin(), offsets.end(), [](auto& a, auto& b) {
            return a.first * a.first + a.second * a.second <
                   b.first * b.first + b.second * b.second;
        });
        last = std::chrono::steady_clock::now();
    }
};
std::unique_ptr<State> S;

GLuint compile(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char buf[512];
        glGetShaderInfoLog(s, sizeof buf, nullptr, buf);
        LOGE("shader: %s", buf);
    }
    return s;
}

// Matrizes column-major
void mul(const float* a, const float* b, float* out) {
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) {
            float s = 0;
            for (int k = 0; k < 4; ++k) s += a[k * 4 + r] * b[c * 4 + k];
            out[c * 4 + r] = s;
        }
}

void buildMvp(const Player& p, float aspect, float fovDeg, float* mvp) {
    float fx, fy, fz;
    p.dir(fx, fy, fz);
    float ex = float(p.rx), ey = float(p.ry + p.eye()), ez = float(p.rz);
    // direita = f x up(0,1,0) normalizado
    float rx = -fz, rz = fx;
    float rl = std::sqrt(rx * rx + rz * rz);
    rx /= rl; rz /= rl;
    // up = r x f
    float ux = 0 * fz - rz * fy, uy = rz * fx - rx * fz, uz = rx * fy - 0 * fx;
    float view[16] = {
        rx, ux, -fx, 0,
        0,  uy, -fy, 0,
        rz, uz, -fz, 0,
        -(rx * ex + rz * ez), -(ux * ex + uy * ey + uz * ez), fx * ex + fy * ey + fz * ez, 1};
    const float fov = fovDeg * 3.14159265f / 180.0f, n = 0.1f, f = 300.0f;
    float t = 1.0f / std::tan(fov / 2);
    float proj[16] = {t / aspect, 0, 0, 0,  0, t, 0, 0,
                      0, 0, (f + n) / (n - f), -1,  0, 0, 2 * f * n / (n - f), 0};
    mul(proj, view, mvp);
}

bool neighborsReady(World& w, const Chunk& c) {
    return w.getChunk(c.cx + 1, c.cz) && w.getChunk(c.cx - 1, c.cz) &&
           w.getChunk(c.cx, c.cz + 1) && w.getChunk(c.cx, c.cz - 1);
}

void upload(Chunk& c) {
    if (!c.vbo) glGenBuffers(1, &c.vbo);
    glBindBuffer(GL_ARRAY_BUFFER, c.vbo);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(c.verts.size() * sizeof(Vertex)),
                 c.verts.data(), GL_STATIC_DRAW);
    c.verts.clear();
    c.verts.shrink_to_fit();
    if (!c.wverts.empty()) {
        if (!c.wvbo) glGenBuffers(1, &c.wvbo);
        glBindBuffer(GL_ARRAY_BUFFER, c.wvbo);
        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(c.wverts.size() * sizeof(Vertex)),
                     c.wverts.data(), GL_STATIC_DRAW);
    }
    c.wverts.clear();
    c.wverts.shrink_to_fit();
}

bool intersectsPlayer(const Player& p, int bx, int by, int bz) {
    return p.x + Player::HW > bx && p.x - Player::HW < bx + 1 &&
           p.y + Player::H > by && p.y < by + 1 &&
           p.z + Player::HW > bz && p.z - Player::HW < bz + 1;
}

} // namespace


// ---- Matrizes (column-major) e mão em primeira pessoa ---------------------------
struct M4 { float m[16]; };
M4 mulM(const M4& a, const M4& b) { M4 r; mul(a.m, b.m, r.m); return r; }
M4 identM() { M4 r{}; r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1; return r; }
M4 transM(float x, float y, float z) { M4 r = identM(); r.m[12] = x; r.m[13] = y; r.m[14] = z; return r; }
M4 scaleM(float x, float y, float z) { M4 r = identM(); r.m[0] = x; r.m[5] = y; r.m[10] = z; return r; }
M4 rotXM(float deg) {
    float a = deg * 3.14159265f / 180.0f, c = std::cos(a), n = std::sin(a);
    M4 r = identM(); r.m[5] = c; r.m[6] = n; r.m[9] = -n; r.m[10] = c; return r;
}
M4 rotYM(float deg) {
    float a = deg * 3.14159265f / 180.0f, c = std::cos(a), n = std::sin(a);
    M4 r = identM(); r.m[0] = c; r.m[8] = n; r.m[2] = -n; r.m[10] = c; return r;
}
M4 perspectiveM(float aspect) {
    const float fov = 70.0f * 3.14159265f / 180.0f, n = 0.05f, f = 300.0f;
    float t = 1.0f / std::tan(fov / 2);
    M4 r{};
    r.m[0] = t / aspect; r.m[5] = t;
    r.m[10] = (f + n) / (n - f); r.m[11] = -1; r.m[14] = 2 * f * n / (n - f);
    return r;
}

void uploadVerts(GLuint& vbo, const std::vector<Vertex>& v) {
    if (!vbo) glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(v.size() * sizeof(Vertex)), v.data(), GL_STATIC_DRAW);
}

void bindVerts(GLuint vbo) {
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)(3 * sizeof(float)));
    glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)(5 * sizeof(float)));
}

// Tile 15 do atlas = cor de pele do braço (preenchido em nativeInit).
constexpr int ARM_TILE = 15;

void drawHand(State& s) {
    const int held = s.inv[s.slot];

    // (re)constrói as malhas se preciso
    if (!s.armVbo) {
        std::vector<Vertex> v;
        appendCube(v, ARM_TILE, ARM_TILE, ARM_TILE);
        uploadVerts(s.armVbo, v);
        s.armCount = int(v.size());
    }
    if (s.handBuiltFor != held) {
        s.handCount = 0;
        if (held > 0) {
            int top, bottom, side;
            blockTiles(uint8_t(held), top, bottom, side);
            std::vector<Vertex> v;
            appendCube(v, top, bottom, side);
            uploadVerts(s.handVbo, v);
            s.handCount = int(v.size());
        }
        s.handBuiltFor = held;
    }

    // animação do golpe e balanço de andar
    const bool sw = s.swing >= 0;
    const float t = sw ? s.swing : 0.0f;
    const float PI = 3.14159265f;
    const float f2 = sw ? std::sin(t * t * PI) : 0.0f;
    const float f3 = sw ? std::sin(std::sqrt(t) * PI) : 0.0f;
    const float f4 = sw ? std::sin(std::sqrt(t) * 2 * PI) : 0.0f;
    const float bx = std::sin(s.bobPhase) * 0.02f * s.bobAmt;
    const float by = -std::fabs(std::cos(s.bobPhase)) * 0.03f * s.bobAmt;

    M4 model;
    GLuint vbo;
    int count;
    if (held > 0) {
        model = mulM(transM(0.62f - 0.4f * f3 + bx, -0.38f + 0.2f * f4 + by, -1.0f - 0.2f * f2),
                mulM(rotYM(35.0f),
                mulM(rotXM(-f3 * 30.0f),
                mulM(scaleM(0.4f, 0.4f, 0.4f), transM(-0.5f, -0.5f, -0.5f)))));
        vbo = s.handVbo; count = s.handCount;
    } else {
        // Braço (genérico, cor de pele): caixa 0,2 x 0,2 x 0,8 saindo do canto inferior direito
        model = mulM(transM(0.55f + bx - 0.15f * f3, -0.78f + by + 0.1f * f4, -0.4f - 0.1f * f2),
                mulM(rotYM(12.0f),
                mulM(rotXM(18.0f + f3 * 50.0f),
                mulM(transM(-0.1f, -0.1f, -0.8f), scaleM(0.2f, 0.2f, 0.8f)))));
        vbo = s.armVbo; count = s.armCount;
    }
    if (count == 0) return;

    M4 mvp = mulM(perspectiveM(float(s.w) / float(s.h)), model);
    glClear(GL_DEPTH_BUFFER_BIT);                 // a mão desenha por cima do mundo
    glUniformMatrix4fv(s.uMvp, 1, GL_FALSE, mvp.m);
    glUniform3f(s.uCam, 0, 0, 0);
    glUniform2f(s.uFogR, 1000.0f, 2000.0f);      // sem névoa na mão
    glUniform1f(s.uAlpha, 1.0f);
    bindVerts(vbo);
    glDrawArrays(GL_TRIANGLES, 0, count);
}

extern "C" {

JNIEXPORT void JNICALL Java_com_mynative_na_NativeLib_nativeInit(
        JNIEnv* env, jobject, jintArray atlas, jint size) {
    if (!S) {
        S = std::make_unique<State>(uint32_t(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    } else {
        // Contexto GL recriado: os VBOs antigos são inválidos, remalha tudo
        for (auto& kv : S->world.chunks()) {
            kv.second->vbo = 0;
            kv.second->wvbo = 0;
            kv.second->vertCount = 0;
            kv.second->wvertCount = 0;
            kv.second->meshDirty = true;
        }
    }

    GLuint vs = compile(GL_VERTEX_SHADER, kVS), fs = compile(GL_FRAGMENT_SHADER, kFS);
    S->prog = glCreateProgram();
    glAttachShader(S->prog, vs);
    glAttachShader(S->prog, fs);
    glLinkProgram(S->prog);
    S->uMvp = glGetUniformLocation(S->prog, "uMvp");
    S->uCam = glGetUniformLocation(S->prog, "uCam");
    S->uTex = glGetUniformLocation(S->prog, "uTex");
    S->uFog = glGetUniformLocation(S->prog, "uFog");
    S->uFogR = glGetUniformLocation(S->prog, "uFogRange");
    S->uAlpha = glGetUniformLocation(S->prog, "uAlpha");

    // Atlas ARGB (Android) -> RGBA
    std::vector<jint> px(size_t(size) * size_t(size));
    env->GetIntArrayRegion(atlas, 0, jsize(px.size()), px.data());
    std::vector<uint8_t> rgba(px.size() * 4);
    for (size_t i = 0; i < px.size(); ++i) {
        uint32_t c = uint32_t(px[i]);
        rgba[i * 4 + 0] = (c >> 16) & 0xFF;
        rgba[i * 4 + 1] = (c >> 8) & 0xFF;
        rgba[i * 4 + 2] = c & 0xFF;
        rgba[i * 4 + 3] = (c >> 24) & 0xFF;
    }
    // Tile 15 (canto inferior direito do atlas 4x4): pele do braço, gerada aqui
    if (size == 64) {
        for (int y = 48; y < 64; ++y)
            for (int x = 48; x < 64; ++x) {
                int n = int(((x * 73856093) ^ (y * 19349663)) >> 8 & 7) - 3;
                size_t i = (size_t(y) * 64 + size_t(x)) * 4;
                rgba[i + 0] = uint8_t(0xD9 + n); rgba[i + 1] = uint8_t(0xA6 + n);
                rgba[i + 2] = uint8_t(0x7E + n); rgba[i + 3] = 255;
            }
    }
    S->handVbo = S->armVbo = 0;   // VBOs do contexto anterior ficaram inválidos
    S->handBuiltFor = -1;
    glGenTextures(1, &S->tex);
    glBindTexture(GL_TEXTURE_2D, S->tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    S->last = std::chrono::steady_clock::now();
}

JNIEXPORT void JNICALL Java_com_mynative_na_NativeLib_nativeResize(JNIEnv*, jobject, jint w, jint h) {
    if (!S) return;
    S->w = std::max(1, int(w));
    S->h = std::max(1, int(h));
}

JNIEXPORT void JNICALL Java_com_mynative_na_NativeLib_nativeSetMove(JNIEnv*, jobject, jfloat x, jfloat y) {
    std::lock_guard<std::mutex> l(gMu);
    gIn.mx = x; gIn.my = y;
}
JNIEXPORT void JNICALL Java_com_mynative_na_NativeLib_nativeLook(JNIEnv*, jobject, jfloat dx, jfloat dy) {
    std::lock_guard<std::mutex> l(gMu);
    gIn.lookX += dx; gIn.lookY += dy;
}
JNIEXPORT void JNICALL Java_com_mynative_na_NativeLib_nativeJump(JNIEnv*, jobject, jboolean down) {
    std::lock_guard<std::mutex> l(gMu);
    gIn.jump = down;
}
JNIEXPORT void JNICALL Java_com_mynative_na_NativeLib_nativeSneak(JNIEnv*, jobject, jboolean on) {
    std::lock_guard<std::mutex> l(gMu);
    gIn.sneak = on;
}
JNIEXPORT void JNICALL Java_com_mynative_na_NativeLib_nativeSprint(JNIEnv*, jobject, jboolean on) {
    std::lock_guard<std::mutex> l(gMu);
    gIn.sprint = on;
}
JNIEXPORT void JNICALL Java_com_mynative_na_NativeLib_nativeSetBlock(JNIEnv*, jobject, jint id) {
    if (S && id >= 0 && id < BLOCK_COUNT) S->inv[S->slot] = uint8_t(id);
}
JNIEXPORT void JNICALL Java_com_mynative_na_NativeLib_nativeBreak(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> l(gMu);
    gIn.breaks++;
}
JNIEXPORT void JNICALL Java_com_mynative_na_NativeLib_nativePlace(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> l(gMu);
    gIn.places++;
}
JNIEXPORT jint JNICALL Java_com_mynative_na_NativeLib_nativeCycleBlock(JNIEnv*, jobject) {
    if (!S) return GRASS;
    uint8_t& b = S->inv[S->slot];
    b = uint8_t(b % (BLOCK_COUNT - 1) + 1);
    return b;
}
JNIEXPORT jint JNICALL Java_com_mynative_na_NativeLib_nativeSelected(JNIEnv*, jobject) {
    return S ? jint(S->inv[S->slot]) : jint(AIR);
}

// --- Inventário / hotbar ----------------------------------------------------------
JNIEXPORT void JNICALL Java_com_mynative_na_NativeLib_nativeSelectSlot(JNIEnv*, jobject, jint i) {
    if (S && i >= 0 && i < 9) S->slot = int(i);
}
JNIEXPORT jint JNICALL Java_com_mynative_na_NativeLib_nativeGetSlot(JNIEnv*, jobject) {
    return S ? S->slot : 0;
}
JNIEXPORT jint JNICALL Java_com_mynative_na_NativeLib_nativeGetItem(JNIEnv*, jobject, jint i) {
    return (S && i >= 0 && i < 36) ? S->inv[i] : 0;
}
JNIEXPORT void JNICALL Java_com_mynative_na_NativeLib_nativeSetItem(JNIEnv*, jobject, jint i, jint id) {
    if (S && i >= 0 && i < 36 && id >= 0 && id < BLOCK_COUNT) S->inv[i] = uint8_t(id);
}

// --- Persistência -----------------------------------------------------------
// Cria um mundo novo com seed explícita (Novo mundo no menu).
JNIEXPORT jboolean JNICALL Java_com_mynative_na_NativeLib_nativeNewWorld(
        JNIEnv*, jobject, jint seed) {
    S = std::make_unique<State>(uint32_t(seed));
    return JNI_TRUE;
}

// Grava o mundo atual. Só os chunks já carregados vão para o arquivo.
JNIEXPORT jboolean JNICALL Java_com_mynative_na_NativeLib_nativeSaveWorld(
        JNIEnv* env, jobject, jstring path) {
    if (!S) return JNI_FALSE;
    const char* p = env->GetStringUTFChars(path, nullptr);
    if (!p) return JNI_FALSE;
    const bool ok = S->world.save(std::string(p));
    env->ReleaseStringUTFChars(path, p);
    return ok ? JNI_TRUE : JNI_FALSE;
}

// Carrega um mundo salvo: substitui o estado e restaura a posição do jogador.
JNIEXPORT jboolean JNICALL Java_com_mynative_na_NativeLib_nativeLoadWorld(
        JNIEnv* env, jobject, jstring path) {
    const char* p = env->GetStringUTFChars(path, nullptr);
    if (!p) return JNI_FALSE;

    std::string file(p);
    env->ReleaseStringUTFChars(path, p);

    // Lê o cabeçalho primeiro para saber a seed e criar o World certo.
    World loaded(0);
    if (!loaded.load(file)) return JNI_FALSE;

    S = std::make_unique<State>(loaded.seed());
    S->world = std::move(loaded);
    S->spawned = false;  // sem arquivo do jogador, nasce no ponto inicial
    return JNI_TRUE;
}

// Posição do jogador, para gravar junto do save no lado Kotlin.
JNIEXPORT jfloatArray JNICALL Java_com_mynative_na_NativeLib_nativePlayerPos(
        JNIEnv* env, jobject) {
    jfloat out[6] = {0, 0, 0, 0, 0, 20};
    if (S) {
        out[0] = S->player.x;
        out[1] = S->player.y;
        out[2] = S->player.z;
        out[3] = S->player.yaw;
        out[4] = S->player.pitch;
        out[5] = float(S->player.health);
    }
    jfloatArray arr = env->NewFloatArray(6);
    env->SetFloatArrayRegion(arr, 0, 6, out);
    return arr;
}

JNIEXPORT void JNICALL Java_com_mynative_na_NativeLib_nativeSetPlayerPos(
        JNIEnv*, jobject, jfloat x, jfloat y, jfloat z, jfloat yaw, jfloat pitch) {
    if (!S) return;
    S->player.x = x;
    S->player.y = y;
    S->player.z = z;
    S->player.yaw = yaw;
    S->player.pitch = pitch;
    S->player.vx = S->player.vy = S->player.vz = 0;
    S->player.snap();
    S->spawned = true;    // posição restaurada: não reposicionar
}

JNIEXPORT void JNICALL Java_com_mynative_na_NativeLib_nativeSetHealth(JNIEnv*, jobject, jint hp) {
    if (!S) return;
    S->player.health = std::clamp(int(hp), 1, 20);
    S->player.dead = false;
}

// Opções: distância de visão (chunks), campo de visão (graus) e multiplicador de sensibilidade.
JNIEXPORT void JNICALL Java_com_mynative_na_NativeLib_nativeSetSettings(
        JNIEnv*, jobject, jint renderDist, jfloat fov, jfloat sens) {
    gRenderR = std::clamp(int(renderDist), 2, MAX_R);
    gFov = std::clamp(float(fov), 30.0f, 110.0f);
    gSens = std::clamp(float(sens), 0.1f, 3.0f);
}

// [vida, ar, flash de dano, debaixo de água, morto]
JNIEXPORT jintArray JNICALL Java_com_mynative_na_NativeLib_nativeGetStatus(JNIEnv* env, jobject) {
    jint out[5] = {gStat.hp, gStat.air, gStat.hurt, gStat.underwater, gStat.dead};
    jintArray arr = env->NewIntArray(5);
    env->SetIntArrayRegion(arr, 0, 5, out);
    return arr;
}

JNIEXPORT void JNICALL Java_com_mynative_na_NativeLib_nativeRespawn(JNIEnv*, jobject) {
    gRespawn = true;    // aplicado na próxima moldura, pela thread do GL
}

JNIEXPORT void JNICALL Java_com_mynative_na_NativeLib_nativeFrame(JNIEnv*, jobject) {
    if (!S) return;
    State& s = *S;
    World& w = s.world;
    Player& p = s.player;

    auto now = std::chrono::steady_clock::now();
    float dt = std::chrono::duration<float>(now - s.last).count();
    s.last = now;
    dt = std::min(dt, 0.05f);

    const int R = gRenderR.load();
    const float fovDeg = gFov.load();
    const float sens = gSens.load();

    // Renascer: vida cheia e volta ao ponto inicial
    if (gRespawn.exchange(false)) {
        p.revive();
        s.spawned = false;
    }

    Input in;
    {
        std::lock_guard<std::mutex> l(gMu);
        in = gIn;
        gIn.lookX = gIn.lookY = 0;
        gIn.breaks = gIn.places = 0;
    }
    if (p.dead) {   // morto: sem controlos
        in.mx = in.my = 0;
        in.jump = in.sneak = in.sprint = false;
        in.lookX = in.lookY = 0;
        in.breaks = in.places = 0;
    }

    // Spawn: garante os chunks à volta da origem e nasce acima do nível do mar
    if (!s.spawned) {
        for (int cz = -2; cz <= 2; ++cz)
            for (int cx = -2; cx <= 2; ++cx) w.ensureChunk(cx, cz);
        p.x = 8.5f; p.z = 8.5f;
        p.y = float(std::max(w.surfaceHeight(8, 8), SEA_LEVEL) + 2);
        p.vx = p.vy = p.vz = 0;
        // Se nasceu dentro de uma árvore (folhas/tronco), sobe até haver espaço livre
        for (int k = 0; k < CH && p.collides(w, p.x, p.y, p.z); ++k) p.y += 1.0f;
        p.snap();
        s.spawned = true;
    }

    p.yaw -= in.lookX * 0.004f * sens;
    p.pitch = std::clamp(p.pitch - in.lookY * 0.004f * sens, -1.55f, 1.55f);

    int pcx = int(std::floor(p.x)) >> 4, pcz = int(std::floor(p.z)) >> 4;

    // Streaming de chunks (os mais próximos primeiro)
    int gen = 0;
    for (auto& o : s.offsets) {
        if (gen >= MAX_GEN_PER_FRAME) break;
        if (std::abs(o.first) > R + 1 || std::abs(o.second) > R + 1) continue;
        if (!w.getChunk(pcx + o.first, pcz + o.second)) {
            w.ensureChunk(pcx + o.first, pcz + o.second);
            ++gen;
        }
    }

    p.update(w, dt, in.mx, in.my, in.jump, in.sneak, in.sprint);

    // Publica o estado para a interface (corações, bolhas, flash de dano)
    gStat.hp = p.health;
    gStat.air = p.air;
    gStat.hurt = p.hurtTime;
    gStat.underwater = p.headInWater ? 1 : 0;
    gStat.dead = p.dead ? 1 : 0;

    // Animação da mão: golpe ao partir/colocar e balanço ao andar
    if ((in.breaks > 0 || in.places > 0) && s.swing < 0) s.swing = 0.0f;
    if (s.swing >= 0) { s.swing += dt / 0.3f; if (s.swing >= 1.0f) s.swing = -1.0f; }
    {
        float spd = float(std::sqrt(p.vx * p.vx + p.vz * p.vz));
        float target = p.onGround ? std::min(1.0f, spd / 0.2f) : 0.0f;
        s.bobAmt += (target - s.bobAmt) * std::min(1.0f, dt * 10.0f);
        s.bobPhase += spd * 20.0f * dt * 2.2f;
    }

    // Partir / colocar blocos
    float fx, fy, fz;
    p.dir(fx, fy, fz);
    if (in.breaks > 0) {
        Hit h = w.raycast(float(p.x), float(p.y + p.eye()), float(p.z), fx, fy, fz, 6.0f);
        if (h.hit) w.set(h.x, h.y, h.z, AIR);
    }
    if (in.places > 0) {
        Hit h = w.raycast(float(p.x), float(p.y + p.eye()), float(p.z), fx, fy, fz, 6.0f);
        const uint8_t held = s.inv[s.slot];
        const uint8_t target = h.hit ? w.get(h.px, h.py, h.pz) : uint8_t(AIR);
        if (held != AIR && h.hit && h.py >= 0 && h.py < CH && (target == AIR || target == WATER) &&
            (held == WATER || !intersectsPlayer(p, h.px, h.py, h.pz)))
            w.set(h.px, h.py, h.pz, held);
    }

    // Malhas
    int meshed = 0;
    for (auto& o : s.offsets) {
        if (meshed >= MAX_MESH_PER_FRAME) break;
        if (std::abs(o.first) > R || std::abs(o.second) > R) continue;
        Chunk* c = w.getChunk(pcx + o.first, pcz + o.second);
        if (c && c->meshDirty && neighborsReady(w, *c)) {
            w.buildMesh(*c);
            upload(*c);
            ++meshed;
        }
    }

    // Desenho
    glViewport(0, 0, s.w, s.h);
    float sky[3] = {0.53f, 0.81f, 0.92f};
    float fogNear = R * 16 * 0.6f, fogFar = R * 16 * 0.95f;
    if (p.headInWater) {            // debaixo de água: tudo azul e com pouca visão
        sky[0] = 0.05f; sky[1] = 0.17f; sky[2] = 0.42f;
        fogNear = 1.0f; fogFar = 22.0f;
    }
    glClearColor(sky[0], sky[1], sky[2], 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);

    float mvp[16];
    buildMvp(p, float(s.w) / float(s.h), fovDeg, mvp);
    glUseProgram(s.prog);
    glUniformMatrix4fv(s.uMvp, 1, GL_FALSE, mvp);
    glUniform3f(s.uCam, float(p.rx), float(p.ry + p.eye()), float(p.rz));
    glUniform3f(s.uFog, sky[0], sky[1], sky[2]);
    glUniform2f(s.uFogR, fogNear, fogFar);
    glUniform1f(s.uAlpha, 1.0f);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, s.tex);
    glUniform1i(s.uTex, 0);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glEnableVertexAttribArray(2);

    auto visible = [&](const std::pair<int, int>& o) -> Chunk* {
        if (std::abs(o.first) > R || std::abs(o.second) > R) return nullptr;
        Chunk* c = w.getChunk(pcx + o.first, pcz + o.second);
        if (!c) return nullptr;
        // descarta chunks atrás da câmara
        float cx = c->cx * 16 + 8 - p.x, cz = c->cz * 16 + 8 - p.z;
        if (cx * fx + cz * fz < -20.0f) return nullptr;
        return c;
    };

    // 1) blocos opacos
    for (auto& o : s.offsets) {
        Chunk* c = visible(o);
        if (!c || c->vertCount == 0 || !c->vbo) continue;
        bindVerts(c->vbo);
        glDrawArrays(GL_TRIANGLES, 0, c->vertCount);
    }

    // 2) água translúcida (depois dos opacos, sem escrever profundidade)
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    glUniform1f(s.uAlpha, 0.68f);
    for (auto& o : s.offsets) {
        Chunk* c = visible(o);
        if (!c || c->wvertCount == 0 || !c->wvbo) continue;
        bindVerts(c->wvbo);
        glDrawArrays(GL_TRIANGLES, 0, c->wvertCount);
    }
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glUniform1f(s.uAlpha, 1.0f);

    drawHand(s);
}

} // extern "C"
