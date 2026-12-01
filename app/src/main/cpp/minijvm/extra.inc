// =====================================================================
// extra.inc — anotações de classe (RuntimeVisibleAnnotations), java.util.Formatter.
// Incluído DENTRO de struct Vm (minijvm.cpp). Não compile sozinho.
// =====================================================================

// ---- anotações: só guarda o NOME dos tipos anotados na classe (isAnnotationPresent); valores são pulados.
static void annSkipValue(Reader& r) {
    uint8_t tag = r.u1();
    switch (tag) {
        case 'e': r.u2(); r.u2(); break;
        case '@': { r.u2(); uint16_t np = r.u2(); for (uint16_t i = 0; i < np; i++) { r.u2(); annSkipValue(r); } break; }
        case '[': { uint16_t n = r.u2(); for (uint16_t i = 0; i < n; i++) annSkipValue(r); break; }
        default: r.u2(); break;   // B C D F I J S Z s c
    }
}
void annParse(Class* c, Reader& r, size_t end) {
    uint16_t n = r.u2();
    for (uint16_t i = 0; i < n && r.p < end; i++) {
        uint16_t ti = r.u2(); std::string t = c->cp[ti].s;   // "Lio/netty/channel/ChannelHandler$Sharable;"
        if (t.size() > 2 && t[0] == 'L') c->annos.push_back(t.substr(1, t.size() - 2));
        uint16_t np = r.u2(); for (uint16_t k = 0; k < np; k++) { r.u2(); annSkipValue(r); }
    }
}

// ---- java.util.Formatter: acumula em um Appendable (StringBuilder/StringBuffer/PrintStream/Writer) ou num StringBuilder interno
Obj* fmtTarget(Obj* f) { return f->src; }
void fmtAppend(Obj* f, const std::string& s) {
    Obj* t = f->src;
    if (t && t->nk == N_OUT) { outStr(t, s); return; }
    if (t && t->isSB) { t->s += s; return; }
    f->s += s;
}
bool fmtInit(const std::string& cls, const std::string& d, std::vector<Value>& a, Obj* o) {
    if (cls != "java/util/Formatter") return false;
    o->nk = N_DUMMY; o->src = nullptr;
    if (a.size() > 1 && a[1].a && !(a[1].a->nk == N_DUMMY && a[1].a->cls && a[1].a->cls->name == "java/util/Locale")) {
        Obj* t = a[1].a; if (t->isSB || t->nk == N_OUT) o->src = t;
    }
    (void)d; return true;
}
bool fmtMethod(Obj* o, const std::string& n, const std::string& d, std::vector<Value>& a, Value& ret) {
    if (!o->cls || o->cls->name != "java/util/Formatter") return false;
    if (n == "format") {
        bool loc = d.compare(0, 20, "(Ljava/util/Locale;L") == 0;
        std::string fmt = S(a[loc ? 2 : 1]); Obj* args = a.back().a;
        fmtAppend(o, jformat(fmt, args)); ret = a[0]; return true;
    }
    if (n == "toString") { Obj* t = o->src; ret = VA(newStr(t && t->isSB ? t->s : o->s)); return true; }
    if (n == "out") { ret = VA(o->src); return true; }
    if (n == "close" || n == "flush") return true;
    return false;
}

// ---- Servidor integrado: pré-carga da área de spawn.
// O MinecraftServer.g()V (initialWorldChunkLoad) gera 25x25 = 625 chunks (de -192 a +192, passo 16) antes de entrar no mundo —
// no interpretador isso leva minutos. Troca as constantes do laço por SPAWN_PRELOAD_BLOCKS (padrão 32 => 5x5 = 25 chunks);
// o resto do mapa é gerado sob demanda quando o jogador anda. Mexe só no bytecode em memória (o jar não é alterado).
// Troca: sipush -192 -> -R, sipush 192 -> +R, sipush 625 -> (2R/16+1)^2 (o denominador da porcentagem "Preparing spawn area").
static constexpr int SPAWN_PRELOAD_BLOCKS = 32;
void patchSpawnPreload(Class* c) {
    auto it = c->methods.find("g()V"); if (it == c->methods.end()) return;
    auto& code = it->second->code; int R = SPAWN_PRELOAD_BLOCKS; int chunks = (2 * R / 16 + 1) * (2 * R / 16 + 1);
    auto put = [&](size_t i, int v) { code[i + 1] = (uint8_t)((v >> 8) & 0xFF); code[i + 2] = (uint8_t)(v & 0xFF); };
    int n192 = 0, nm192 = 0, n625 = 0;
    for (size_t i = 0; i + 2 < code.size(); i++) {
        if (code[i] != 0x11) continue;   // sipush
        int v = (int16_t)((code[i + 1] << 8) | code[i + 2]);
        if (v == -192) { put(i, -R); nm192++; i += 2; } else if (v == 192) { put(i, R); n192++; i += 2; } else if (v == 625) { put(i, chunks); n625++; i += 2; }
    }
    fprintf(stderr, "[servidor] pré-carga do spawn reduzida: %dx%d chunks (era 25x25) [%d/%d/%d constantes trocadas]\n", 2 * R / 16 + 1, 2 * R / 16 + 1, nm192, n192, n625);
}

// ---- Comparator nativos do JDK: Collections.reverseOrder(), Comparator.naturalOrder()/reverseOrder(), String.CASE_INSENSITIVE_ORDER.
// Objetos N_DUMMY; src = comparador interno (reverseOrder(cmp)). Entram no cmpWith (TreeSet/TreeMap/sort) e respondem a compare()/reversed().
static constexpr const char* CMP_REV = "java/util/Collections$ReverseComparator";
static constexpr const char* CMP_NAT = "java/util/Comparators$NaturalOrderComparator";
static constexpr const char* CMP_CI = "java/lang/String$CaseInsensitiveComparator";
Obj* newNativeCmp(const char* cls, Obj* inner = nullptr) { Obj* o = newObj(load(cls)); o->nk = N_DUMMY; o->src = inner; return o; }
Obj* ciComparator() { static Obj* c = nullptr; if (!c) c = newNativeCmp(CMP_CI); return c; }
bool isNativeCmp(Obj* o) { return o && o->nk == N_DUMMY && o->cls && (o->cls->name == CMP_REV || o->cls->name == CMP_NAT || o->cls->name == CMP_CI); }
bool nativeCmp(Obj* c, const Value& x, const Value& y, int& r) {
    if (!isNativeCmp(c)) return false;
    const std::string& n = c->cls->name;
    if (n == CMP_NAT) { r = cmpNat(x, y); return true; }
    if (n == CMP_REV) { r = c->src ? cmpWith(c->src, y, x) : cmpNat(y, x); return true; }
    if (!x.a || !y.a) jthrow("java/lang/NullPointerException", "");
    std::vector<uint16_t> p = u16(x.a->s), q = u16(y.a->s); size_t m = std::min(p.size(), q.size());
    auto up = [](uint16_t ch) -> uint16_t { return ch < 128 ? (uint16_t)toupper(ch) : ch; };
    auto lo = [](uint16_t ch) -> uint16_t { return ch < 128 ? (uint16_t)tolower(ch) : ch; };
    for (size_t i = 0; i < m; i++) {
        uint16_t a1 = p[i], b1 = q[i]; if (a1 == b1) continue;
        a1 = up(a1); b1 = up(b1); if (a1 == b1) continue;
        a1 = lo(a1); b1 = lo(b1); if (a1 != b1) { r = (int)a1 - (int)b1; return true; }
    }
    r = (int)p.size() - (int)q.size(); return true;
}
bool cmpStatic(const std::string& cls, const std::string& n, const std::string& d, std::vector<Value>& a, Value& ret) {
    (void)d;
    if (cls == "java/util/Collections" && n == "reverseOrder") { ret = VA(newNativeCmp(CMP_REV, a.empty() ? nullptr : a[0].a)); return true; }
    if (cls == "java/util/Comparator" && n == "naturalOrder") { ret = VA(newNativeCmp(CMP_NAT)); return true; }
    if (cls == "java/util/Comparator" && n == "reverseOrder") { ret = VA(newNativeCmp(CMP_REV)); return true; }
    return false;
}
bool cmpMethod(Obj* o, const std::string& n, std::vector<Value>& a, Value& ret) {
    if (!isNativeCmp(o)) return false;
    if (n == "compare") { ret = VI(cmpWith(o, a[1], a[2])); return true; }
    if (n == "reversed") { ret = VA(newNativeCmp(CMP_REV, o)); return true; }
    return false;
}
bool fmtToStr(Obj* o, std::string& out) {
    if (!o || o->nk != N_DUMMY || !o->cls || o->cls->name != "java/util/Formatter") return false;
    out = o->src && o->src->isSB ? o->src->s : o->s; return true;
}

// ---- Servidor integrado: busca do ponto de spawn (WorldServer.createSpawnPosition = mt.b(Lahj;)V no 1.7.10).
// O laço "while (!canCoordinateBeSpawn(x,z)) { anda ±64; if (++n == 1000) break; }" gera um chunk novo a cada tentativa
// (no interpretador ~1 s cada). Limita a 8 tentativas (sipush 1000 -> 8): o jogo já começa num bioma de spawn.
void patchSpawnSearch(Class* c) {
    auto it = c->methods.find("b(Lahj;)V"); if (it == c->methods.end()) return;
    auto& code = it->second->code; int n = 0; size_t at = 0;
    for (size_t i = 0; i + 2 < code.size(); i++) if (code[i] == 0x11 && code[i + 1] == 0x03 && code[i + 2] == 0xE8) { n++; at = i; }
    if (n != 1) { fprintf(stderr, "[servidor] busca de spawn: constante 1000 não encontrada (%d), mantida\n", n); return; }
    code[at + 1] = 0x00; code[at + 2] = 0x08;
    fprintf(stderr, "[servidor] busca do ponto de spawn limitada a 8 tentativas (era 1000)\n");
}
