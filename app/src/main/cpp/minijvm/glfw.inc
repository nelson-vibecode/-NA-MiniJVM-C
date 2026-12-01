
// =====================================================================
// glfw.inc — natives do LWJGL 2 "GLFW" (MojoLauncher/lwjgl2-glfw): GLFWDisplay, GLFWContextImplementation,
// GLFWPeerInfo, GLContext e o despachante genérico das funções GL (nglXxx).
// Incluído DENTRO de struct Vm (minijvm.cpp). A janela/contexto/entrada vêm do NalHost (minijvm.hpp).
//
// Protocolo (lido do bytecode de GLFWDisplay): o nativo e o Java compartilham ByteBuffers diretos.
//   nPollEvents() devolve  nEventosMouse | (nEventosTeclado << 32)  e preenche:
//   mouseEventBuffer  : 22 bytes por evento = botão(int8, -1 = movimento/rolagem) estado(int8)
//                       x|dx(int32) y|dy(int32) rolagem(int32) nanos(int64)   [solto: x,y absolutos, y de baixo p/ cima;
//                       com o cursor preso (grab): dx,dy]
//   keyboardEventBuffer: 18 bytes por evento = tecla LWJGL(int32) estado(int8) caractere(int32) nanos(int64) repete(int8)
//   mouseBuffer (3 ints): x,y,rolagem (solto) ou dx,dy,rolagem acumulados desde o último poll (preso)
//   mouseKeyBuffer (8 bytes): botões apertados      keyDownBuffer (256 bytes, vem do Java em sInit): teclas apertadas
// =====================================================================

std::shared_ptr<std::vector<uint8_t>> gfKeyDown; size_t gfKeyDownOff = 0;
std::shared_ptr<std::vector<uint8_t>> gfMouseEvt, gfKeyEvt, gfMouseKey, gfMouseBuf;
Obj *gfMouseEvtObj = nullptr, *gfKeyEvtObj = nullptr, *gfMouseKeyObj = nullptr, *gfMouseBufObj = nullptr;
int gfWinW = 854, gfWinH = 480, gfSwapInterval = 1; bool gfGrab = false, gfWindowMade = false, gfCurrent = false;
int gfMx = 0, gfMy = 0, gfAccDx = 0, gfAccDy = 0, gfAccWheel = 0; bool gfMouseKnown = false;
static constexpr int GF_MAX_EVT = 512;
static constexpr int GF_EVT_CAP = 50;      // capacidade dos buffers de eventos do lado Java (Mouse.readBuffer / Keyboard.readBuffer)
static constexpr int64_t GF_HANDLE = 0x0101010101010101LL;     // igual lido em qualquer ordem de bytes

static int glfwToLwjgl(int k) {
    static const int F[] = {59, 60, 61, 62, 63, 64, 65, 66, 67, 68, 87, 88, 100, 101, 102, 103, 104, 105, 113, 0, 0, 0, 0, 0, 0};   // F1..F25
    if (k >= 65 && k <= 90) { static const int L[26] = {30, 48, 46, 32, 18, 33, 34, 35, 23, 36, 37, 38, 50, 49, 24, 25, 16, 19, 31, 20, 22, 47, 17, 45, 21, 44}; return L[k - 65]; }
    if (k >= 48 && k <= 57) return k == 48 ? 11 : k - 47;                      // 1..9 = 2..10, 0 = 11
    if (k >= 290 && k <= 314) return F[k - 290];
    if (k >= 320 && k <= 329) { static const int N[10] = {82, 79, 80, 81, 75, 76, 77, 71, 72, 73}; return N[k - 320]; }
    switch (k) {
        case 32: return 57;  case 39: return 40;  case 44: return 51;  case 45: return 12;  case 46: return 52;  case 47: return 53;
        case 59: return 39;  case 61: return 13;  case 91: return 26;  case 92: return 43;  case 93: return 27;  case 96: return 41;
        case 256: return 1;  case 257: return 28; case 258: return 15; case 259: return 14; case 260: return 210; case 261: return 211;
        case 262: return 205; case 263: return 203; case 264: return 208; case 265: return 200; case 266: return 201; case 267: return 209;
        case 268: return 199; case 269: return 207; case 280: return 58; case 281: return 70; case 282: return 69; case 283: return 183; case 284: return 197;
        case 330: return 83; case 331: return 181; case 332: return 55; case 333: return 74; case 334: return 78; case 335: return 156; case 336: return 141;
        case 340: return 42; case 341: return 29; case 342: return 56; case 343: return 219; case 344: return 54; case 345: return 157; case 346: return 184; case 347: return 220; case 348: return 221;
    }
    return 0;
}

NalHost* gfHost() { extern NalHost* gNalHostPtr; extern NalHost* nalHeadless(); if (!gNalHostPtr) gNalHostPtr = nalHeadless(); return gNalHostPtr; }

// ByteBuffer direto (ordem nativa = little endian) em cima de memória compartilhada com o C++
Obj* gfWrapBuf(std::shared_ptr<std::vector<uint8_t>> mem, Obj*& cache, bool startEmpty = false) {
    if (cache) return cache;
    // os buffers de eventos começam VAZIOS (limite 0): o Java só define o limite depois de nPollEvents
    Obj* o = rawBuf('B'); o->cap = (int)mem->size(); o->lim = startEmpty ? 0 : o->cap; o->mode = 0; o->mem = mem; o->big = false; return cache = o;
}
void gfCallStatic(const char* cls, const char* nd, std::vector<Value> args) {
    Class* c = load(cls); Method* m = findMethod(c, nd); if (m) call(m, args);
}
Obj* gfDisplayMode(int w, int h, int bpp, int hz) {
    Class* c = load("org/lwjgl/opengl/DisplayMode"); ensureInit(c); Obj* o = newObj(c);
    Method* m = findMethod(c, "<init>(IIII)V"); std::vector<Value> args{VA(o), VI(w), VI(h), VI(bpp), VI(hz)};
    if (m) call(m, args); return o;
}
void gfWriteLE32(uint8_t* p, int32_t v) { memcpy(p, &v, 4); }
void gfWriteLE64(uint8_t* p, int64_t v) { memcpy(p, &v, 8); }

void gfEnsureBuffers() {
    if (gfMouseEvt) return;
    gfMouseEvt = std::make_shared<std::vector<uint8_t>>((size_t)22 * GF_MAX_EVT);
    gfKeyEvt = std::make_shared<std::vector<uint8_t>>((size_t)18 * GF_MAX_EVT);
    gfMouseKey = std::make_shared<std::vector<uint8_t>>(8);
    gfMouseBuf = std::make_shared<std::vector<uint8_t>>(12);
}
int gfLwjglY(int y) { return gfWinH - 1 - y; }

int64_t gfPollEvents() {
    gfEnsureBuffers();
    NalInputEvent ev[GF_MAX_EVT]; int n = gfHost()->pollEvents(ev, GF_MAX_EVT);
    int mc = 0, kc = 0;
    uint8_t* mb = gfMouseEvt->data(); uint8_t* kb = gfKeyEvt->data(); uint8_t* mk = gfMouseKey->data();
    // O Mouse/Keyboard do LWJGL 2 guardam no máximo 50 eventos por poll (buffer Java de 22*50 / 18*50 bytes): mais que isso
    // estoura com BufferOverflowException em GLFWDisplay.readMouse. Por isso: movimentos seguidos são juntados (soma dos
    // deltas / última posição / soma da rolagem) e, se ainda assim encher, botões têm prioridade sobre movimento.
    auto putMouse = [&](int button, int state, int a, int b, int wheel, int64_t t) {
        auto wr = [&](uint8_t* p) { p[0] = (uint8_t)(int8_t)button; p[1] = (uint8_t)state; gfWriteLE32(p + 2, a); gfWriteLE32(p + 6, b); gfWriteLE32(p + 10, wheel); gfWriteLE64(p + 14, t); };
        bool isMove = button == -1;
        if (isMove && mc > 0) {
            uint8_t* q = mb + (size_t)(mc - 1) * 22;
            if ((int8_t)q[0] == -1) {   // junta com o movimento anterior
                int32_t oa, ob, ow; memcpy(&oa, q + 2, 4); memcpy(&ob, q + 6, 4); memcpy(&ow, q + 10, 4);
                if (gfGrab) { a += oa; b += ob; }
                wheel += ow; wr(q); return;
            }
        }
        if (mc >= GF_EVT_CAP) {
            if (isMove) return;
            uint8_t* q = mb + (size_t)(mc - 1) * 22; if ((int8_t)q[0] != -1) return;   // cheio de botões: descarta
            mc--;                                                                       // abre espaço trocando o último movimento
        }
        wr(mb + (size_t)mc * 22); mc++;
    };
    auto putKey = [&](int key, int state, int ch, int64_t t, int rep) {
        if (kc >= GF_EVT_CAP) return; uint8_t* p = kb + (size_t)kc * 18; gfWriteLE32(p, key); p[4] = (uint8_t)state;
        gfWriteLE32(p + 5, ch); gfWriteLE64(p + 9, t); p[17] = (uint8_t)rep; kc++;
    };
    for (int i = 0; i < n; i++) {
        NalInputEvent& e = ev[i];
        switch (e.type) {
            case 1: { int lw = glfwToLwjgl(e.a); if (!lw) break; int down = e.b != 0;
                      if (gfKeyDown && lw < 256) (*gfKeyDown)[gfKeyDownOff + lw] = (uint8_t)down;
                      putKey(lw, down, 0, e.nanos, e.b == 2 ? 1 : 0); break; }
            case 2: putKey(0, 1, e.a, e.nanos, 0); break;
            case 3: { if (e.a < 0 || e.a > 7) break; int down = e.b != 0; mk[e.a] = (uint8_t)down;
                      if (gfGrab) putMouse(e.a, down, 0, 0, 0, e.nanos); else putMouse(e.a, down, gfMx, gfLwjglY(gfMy), 0, e.nanos); break; }
            case 4: { int nx = e.a, ny = e.b; int dx = gfMouseKnown ? nx - gfMx : 0, dy = gfMouseKnown ? ny - gfMy : 0;
                      gfMx = nx; gfMy = ny; gfMouseKnown = true; gfAccDx += dx; gfAccDy += -dy;
                      if (gfGrab) putMouse(-1, 0, dx, -dy, 0, e.nanos); else putMouse(-1, 0, gfMx, gfLwjglY(gfMy), 0, e.nanos); break; }
            case 5: { int w = e.a * 120; gfAccWheel += w;
                      if (gfGrab) putMouse(-1, 0, 0, 0, w, e.nanos); else putMouse(-1, 0, gfMx, gfLwjglY(gfMy), w, e.nanos); break; }
            case 6: gfWinW = e.a; gfWinH = e.b; gfCallStatic("org/lwjgl/opengl/GLFWDisplay", "cUpdateWindowSize(II)V", {VI(e.a), VI(e.b)}); break;
            case 7: gfCallStatic("org/lwjgl/opengl/GLFWDisplay", "cUpdateWindowFocus(Z)V", {VI(e.a != 0)}); break;
            case 8: gfCallStatic("org/lwjgl/opengl/GLFWDisplay", "cUpdateWindowCloseRequested(Z)V", {VI(1)}); break;
        }
    }
    // mouseBuffer: x,y,rolagem (solto)  ou  dx,dy,rolagem desde o último poll (preso)
    int32_t* ib = (int32_t*)gfMouseBuf->data();
    if (gfGrab) { ib[0] = gfAccDx; ib[1] = gfAccDy; } else { ib[0] = gfMx; ib[1] = gfLwjglY(gfMy); }
    ib[2] = gfAccWheel; gfAccDx = gfAccDy = gfAccWheel = 0;
    return (int64_t)(mc & 0xFFFFFFF) | ((int64_t)(kc & 0xFFFFFFF) << 32);
}

// ---- despachante genérico das funções GL do LWJGL: nglXxx(args..., long function_pointer)
// Chama o ponteiro com a convenção do processador (arm64/x86-64): inteiros nos registradores de inteiros, float/double nos de ponto
// flutuante, os excedentes na pilha. Um float vai nos 32 bits baixos de um double.
typedef uint64_t (*GlFnI)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, double, double, double, double, double, double, double, double);
typedef double (*GlFnD)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, double, double, double, double, double, double, double, double);
typedef float (*GlFnF)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, double, double, double, double, double, double, double, double);

bool glGeneric(Method* m, std::vector<Value>& a, Value& ret) {
    const std::string& c = m->cls->name;
    if (m->glk == 0 || m->args.empty() || m->args.back() != 'J') return false;
    if (m->glk < 0 && (c.rfind("org/lwjgl/opengl/", 0) != 0 || m->name.rfind("ngl", 0) != 0)) return false;
    if (m->raw.empty()) m->raw = rawArgs(m->desc);
    const std::vector<char>& raw = m->raw;
    uint64_t iv[12] = {0}; double fv[8] = {0}; size_t ni = 0, nf = 0;
    size_t cnt = raw.size() - 1;                               // o último argumento é o ponteiro da função
    for (size_t i = 0; i < cnt; i++) {
        char k = raw[i]; const Value& v = a[i];
        if (k == 'F') { uint64_t bits = 0; memcpy(&bits, &v.f, 4); double d; memcpy(&d, &bits, 8); if (nf >= 8) return false; fv[nf++] = d; }
        else if (k == 'D') { if (nf >= 8) return false; fv[nf++] = v.d; }
        else if (k == 'J') { if (ni >= 12) return false; iv[ni++] = (uint64_t)v.j; }
        else if (k == 'L' || k == '[') { if (!v.a) { if (ni >= 12) return false; iv[ni++] = 0; } else return false; }   // objetos (buffers) não aparecem nas funções comuns
        else { if (ni >= 12) return false; iv[ni++] = (uint64_t)(int64_t)v.i; }
    }
    void* fp = (void*)(uintptr_t)a[cnt].j;
    char rk = m->desc[m->desc.find(')') + 1];
    if (!fp) { ret = defFor(rk == 'L' || rk == '[' ? 'L' : rk); if (rk == 'L' && m->desc.find("Ljava/lang/String;", m->desc.find(')')) != std::string::npos) ret = VA(nullptr); missing("GL sem ponteiro: " + c + "." + m->name, 'V'); return true; }
    if (rk == 'F') { float r = ((GlFnF)fp)(iv[0], iv[1], iv[2], iv[3], iv[4], iv[5], iv[6], iv[7], iv[8], iv[9], iv[10], iv[11], fv[0], fv[1], fv[2], fv[3], fv[4], fv[5], fv[6], fv[7]); ret = VF(r); }
    else if (rk == 'D') { double r = ((GlFnD)fp)(iv[0], iv[1], iv[2], iv[3], iv[4], iv[5], iv[6], iv[7], iv[8], iv[9], iv[10], iv[11], fv[0], fv[1], fv[2], fv[3], fv[4], fv[5], fv[6], fv[7]); ret = VD(r); }
    else {
        uint64_t r = ((GlFnI)fp)(iv[0], iv[1], iv[2], iv[3], iv[4], iv[5], iv[6], iv[7], iv[8], iv[9], iv[10], iv[11], fv[0], fv[1], fv[2], fv[3], fv[4], fv[5], fv[6], fv[7]);
        switch (rk) {
            case 'V': break;
            case 'J': ret = VJ((int64_t)r); break;
            case 'Z': ret = VI((r & 0xFF) != 0); break;
            case 'B': ret = VI((int8_t)r); break;
            case 'S': ret = VI((int16_t)r); break;
            case 'C': ret = VI((uint16_t)r); break;
            case 'I': ret = VI((int32_t)r); break;
            case 'L': if (m->desc.find("Ljava/lang/String;", m->desc.find(')')) != std::string::npos) ret = VA(r ? newStr((const char*)r) : nullptr); else ret = VA(nullptr); break;
            default: break;
        }
    }
    return true;
}

// ---- natives do GLFW / contexto / GLContext
bool glfwNative(Method* m, std::vector<Value>& a, Value& ret) {
    const std::string& c = m->cls->name; const std::string& n = m->name;
    if (c == "org/lwjgl/opengl/GLFWDisplay") {
        gfEnsureBuffers();
        if (n == "sInit") { Obj* b = a[0].a; if (b && b->nk == N_BUF && b->mode == 0) { gfKeyDown = b->mem; gfKeyDownOff = (size_t)b->boff; } return true; }
        if (n == "nInit") { int w, h; gfHost()->screenSize(&w, &h); ret = VA(gfDisplayMode(w, h, 32, 60)); return true; }
        if (n == "nGetVideoModes") {
            int w, h; gfHost()->screenSize(&w, &h); Obj* arr = newArr('L', 0);
            static const int M[][2] = {{854, 480}, {1280, 720}, {1920, 1080}};
            for (auto& mm : M) if (mm[0] <= w && mm[1] <= h && !(mm[0] == w && mm[1] == h)) arr->arr.push_back(VA(gfDisplayMode(mm[0], mm[1], 32, 60)));
            arr->arr.push_back(VA(gfDisplayMode(w, h, 32, 60))); ret = VA(arr); return true;
        }
        if (n == "nGoFullscreen") { gfWinW = a[0].i; gfWinH = a[1].i; gfHost()->createWindow(gfWinW, gfWinH); gfWindowMade = true; return true; }
        if (n == "nReshape") { gfWinW = a[2].i; gfWinH = a[3].i; gfHost()->createWindow(gfWinW, gfWinH); gfWindowMade = true;
                               gfCallStatic("org/lwjgl/opengl/GLFWDisplay", "cUpdateWindowSize(II)V", {VI(gfWinW), VI(gfWinH)}); return true; }
        if (n == "nAttachWindow") { if (!gfWindowMade) { gfHost()->createWindow(gfWinW, gfWinH); gfWindowMade = true; } return true; }
        if (n == "nDetachWindow") { gfHost()->destroyWindow(); gfWindowMade = false; return true; }
        if (n == "nSetTitle") { if (a[0].a) gfHost()->setTitle(a[0].a->s.c_str()); return true; }
        if (n == "nPollEvents") { ret = VJ(gfPollEvents()); return true; }
        if (n == "nEnableGrab") { gfGrab = a[0].i != 0; gfMouseKnown = false; gfHost()->grabCursor(gfGrab); return true; }
        if (n == "nGetMouseBuffer") { ret = VA(gfWrapBuf(gfMouseBuf, gfMouseBufObj)); return true; }
        if (n == "nGetMouseKeyBuffer") { ret = VA(gfWrapBuf(gfMouseKey, gfMouseKeyObj)); return true; }
        if (n == "nGetKeyEventBuffer") { ret = VA(gfWrapBuf(gfKeyEvt, gfKeyEvtObj, true)); return true; }
        if (n == "nGetMouseEventBuffer") { ret = VA(gfWrapBuf(gfMouseEvt, gfMouseEvtObj, true)); return true; }
    }
    if (c == "org/lwjgl/opengl/GLFWPeerInfo" && n == "createHandle") {
        Obj* b = newBuf('B', 8, true); for (int i = 0; i < 8; i++) (*b->mem)[i] = 0x01; ret = VA(b); return true;
    }
    if (c == "org/lwjgl/opengl/GLFWContextImplementation") {
        if (n == "nCreateContext") { Obj* b = newBuf('B', 8, true); for (int i = 0; i < 8; i++) (*b->mem)[i] = 0x01; ret = VA(b); return true; }
        if (n == "nSwapBuffers") { gfHost()->swapBuffers(); return true; }
        if (n == "nMakeCurrent") { gfCurrent = a[0].j != 0; gfHost()->makeCurrent(gfCurrent); return true; }
        if (n == "nIsCurrent") { ret = VI(gfCurrent && a[0].j != 0); return true; }
        if (n == "nSetSwapInterval") { gfSwapInterval = a[0].i; gfHost()->swapInterval(a[0].i); return true; }
        if (n == "nDestroy") { gfCurrent = false; gfHost()->makeCurrent(false); return true; }
    }
    if (c == "org/lwjgl/opengl/GLContext") {
        if (n == "nLoadOpenGLLibrary") { gfHost()->loadGL(); return true; }
        if (n == "nUnloadOpenGLLibrary" || n == "resetNativeStubs") return true;
        if (n == "ngetFunctionAddress") { ret = VJ((int64_t)(uintptr_t)gfHost()->glProc((const char*)(uintptr_t)a[0].j)); return true; }
    }
    return glGeneric(m, a, ret);
}

// ---- métodos Java do LWJGL substituídos por C++ (usam partes do JDK pesadas demais, ex.: CharsetEncoder)
// métodos Java do LWJGL com atalho em C++ (call() os desvia de callFast)
bool lwjglHooked(Method* m) {
    const std::string& c = m->cls->name; const std::string& n = m->name;
    return (c == "org/lwjgl/MemoryUtil" && n == "encode") || (c == "org/lwjgl/BufferChecks" && n == "checkFunctionAddress") || (c == "org/lwjgl/opengl/GLContext" && n == "getCapabilitiesImpl");
}
bool lwjglHook(Method* m, std::vector<Value>& a, Value& ret) {
    const std::string& c = m->cls->name; const std::string& n = m->name;
    // atalhos que só valem no caso comum; fora dele devolvem false e o código Java original roda (mesmo comportamento, inclusive as exceções)
    if (c == "org/lwjgl/BufferChecks" && n == "checkFunctionAddress") return a[0].j != 0;
    if (c == "org/lwjgl/opengl/GLContext" && n == "getCapabilitiesImpl") {
        Value* fp = findStatic(m->cls, "fast_path_cache"); if (!fp || !fp->a || !dummyThread) return false;
        Obj* e = fp->a; auto so = e->cls->slot.find("owner"), sc = e->cls->slot.find("capabilities");
        if (so == e->cls->slot.end() || sc == e->cls->slot.end()) return false;
        if (e->f[so->second].a != dummyThread || !e->f[sc->second].a) return false;
        ret = e->f[sc->second]; return true;
    }
    if (c == "org/lwjgl/MemoryUtil" && n == "encode" && m->args.size() == 2 && m->args[0] == 'A' && m->args[1] == 'A') {
        // encode(CharSequence|CharBuffer, Charset) -> ByteBuffer direto, já com limite = bytes codificados
        Obj* in = a[0].a; if (!in) jthrow("java/lang/NullPointerException", "");
        std::string text;
        if (in->isStr || in->isSB) text = in->s;
        else if (in->nk == N_BUF && in->bt == 'C') { Value r; std::vector<Value> aa{a[0]}; natObj(in, "toString", "()Ljava/lang/String;", aa, r); text = r.a ? r.a->s : ""; }
        else text = objToString(in);
        std::string cs = charsetArg(a[1]);
        Obj* bytes = encodeString(text, cs);
        Obj* out = newBuf('B', (int)bytes->arr.size(), true);
        for (size_t i = 0; i < bytes->arr.size(); i++) (*out->mem)[i] = (uint8_t)bytes->arr[i].i;
        out->mem->push_back(0);   // terminador NUL logo após o limite: o nativo (gl4es/dlsym) lê o nome como string C; sem isso lia o lixo vizinho (glBitmapg, glEnableglEnd...)
        ret = VA(out); return true;
    }
    return false;
}
