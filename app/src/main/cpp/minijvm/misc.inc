// =====================================================================
// misc.inc — TimeUnit, java.util.logging (Logger/Level), java.security (KeyFactory,
// X509EncodedKeySpec, PublicKey). Incluído DENTRO de struct Vm (minijvm.cpp).
// Todos usam nk = N_DUMMY; o nome fica em o->s, o ordinal em o->pos e o byte[] "de baixo" em o->src.
// =====================================================================

static constexpr const char* TU_NAMES[7] = {"NANOSECONDS", "MICROSECONDS", "MILLISECONDS", "SECONDS", "MINUTES", "HOURS", "DAYS"};
static int64_t tuScale(int u) { static const int64_t S[7] = {1LL, 1000LL, 1000000LL, 1000000000LL, 60000000000LL, 3600000000000LL, 86400000000000LL}; return S[u]; }

Obj* tuObj(int u) {
    Class* c = load("java/util/concurrent/TimeUnit"); auto it = c->statics.find(TU_NAMES[u]);
    if (it != c->statics.end() && it->second.a) return it->second.a;
    Obj* o = newObj(c); o->nk = N_DUMMY; o->s = TU_NAMES[u]; o->pos = u; c->statics[TU_NAMES[u]] = VA(o); return o;
}
static int64_t tuConv(int64_t d, int from, int to) {
    int64_t sf = tuScale(from), st = tuScale(to);
    if (sf >= st) { int64_t r = sf / st; if (d > INT64_MAX / r) return INT64_MAX; if (d < INT64_MIN / r) return INT64_MIN; return d * r; }
    return d / (st / sf);
}

Obj* lgLevel(const std::string& nm) {
    Class* c = load("java/util/logging/Level"); auto it = c->statics.find(nm);
    if (it != c->statics.end() && it->second.a) return it->second.a;
    static const struct { const char* n; int v; } L[] = {{"OFF", INT_MAX}, {"SEVERE", 1000}, {"WARNING", 900}, {"INFO", 800}, {"CONFIG", 700}, {"FINE", 500}, {"FINER", 400}, {"FINEST", 300}, {"ALL", INT_MIN}};
    Obj* o = newObj(c); o->nk = N_DUMMY; o->s = nm; o->pos = 0;
    for (auto& e : L) if (nm == e.n) o->pos = e.v;
    c->statics[nm] = VA(o); return o;
}
std::map<std::string, Obj*> loggers;
Obj* lgObj(const std::string& nm) {
    auto it = loggers.find(nm); if (it != loggers.end()) return it->second;
    Obj* o = newObj(load("java/util/logging/Logger")); o->nk = N_DUMMY; o->s = nm; o->pos = 800; loggers[nm] = o; return o;
}
void lgPrint(const std::string& level, Obj* lg, const std::string& msg) { fprintf(stderr, "[%s] %s: %s\n", level.c_str(), lg ? lg->s.c_str() : "", msg.c_str()); }

std::map<std::string, Obj*> keyFactories;

// campos estáticos (getstatic). Devolve true se tratou.
bool miscGetStatic(const std::string& cls, const std::string& name, Value& out) {
    if (cls == "java/util/concurrent/TimeUnit") { for (int i = 0; i < 7; i++) if (name == TU_NAMES[i]) { out = VA(tuObj(i)); return true; } }
    if (cls == "java/util/logging/Level") { static const char* const L[] = {"OFF", "SEVERE", "WARNING", "INFO", "CONFIG", "FINE", "FINER", "FINEST", "ALL"}; for (auto n : L) if (name == n) { out = VA(lgLevel(name)); return true; } }
    return false;
}

// métodos estáticos e construtores. Devolve true se tratou.
int threadCounter = 0; std::map<std::string, int> threadStartSeen;
// java.lang.Thread (SEM threads reais): propriedades guardadas no objeto; start() NÃO executa run() (muitos threads do Minecraft
// são laços infinitos, ex. "Timer hack thread"); join() volta na hora; isAlive() é sempre false. Nome em o->s2, daemon em o->pos.
bool threadMethod(const std::string& n, const std::string& d, std::vector<Value>& a, Value& ret) {
    Obj* o = a.empty() ? nullptr : a[0].a;
    auto B = [&](bool v) { ret = VI(v ? 1 : 0); return true; };
    if (n == "<init>") {
        if (!o) return false;
        std::string nm; Obj* tgt = nullptr; size_t i = 1, ai = 1;   // lê o descritor: (ThreadGroup?, Runnable?, String?, long?)
        while (i < d.size() && d[i] != ')') {
            std::string ty;
            if (d[i] == 'L') { size_t e = d.find(';', i); ty = d.substr(i + 1, e - i - 1); i = e + 1; }
            else if (d[i] == '[') { while (d[i] == '[') i++; if (d[i] == 'L') i = d.find(';', i) + 1; else i++; ty = "["; }
            else { ty = std::string(1, d[i]); i++; }
            if (ai < a.size()) { if (ty == "java/lang/String") { if (a[ai].a) nm = a[ai].a->s; } else if (ty == "java/lang/Runnable") tgt = a[ai].a; }
            ai++;
        }
        o->s2 = nm.empty() ? "Thread-" + std::to_string(threadCounter++) : nm; o->target = tgt; o->tid = tidCtr++;
        o->pos = (cur && cur->obj) ? cur->obj->pos : 0;   // daemon herdado da thread criadora
        return true;
    }
    if (n == "interrupted") { JT* me = curJT(); bool f = me->interrupted; me->interrupted = false; return B(f); }
    if (n == "yield" || n == "onSpinWait") { yieldNow(); return true; }
    if (!o || a.empty() || a[0].t != TA) return false;
    if (n == "setDaemon") { o->pos = a[1].i ? 1 : 0; if (o->jt) o->jt->daemon = o->pos != 0; return true; }
    if (n == "isDaemon") { ret = VI(o->pos); return true; }
    if (n == "setName") { o->s2 = S(a[1]); if (o->jt) o->jt->name = o->s2; return true; }
    if (n == "getName") { ret = VA(newStr(o->s2.empty() ? std::string("Thread-0") : o->s2)); return true; }
    if (n == "setPriority" || n == "setContextClassLoader") return true;
    if (n == "setUncaughtExceptionHandler") { o->ev = a[1]; return true; }
    if (n == "getUncaughtExceptionHandler") { ret = o->ev; return true; }
    if (n == "getPriority") { ret = VI(5); return true; }
    if (n == "getId" || n == "threadId") { ret = VJ(o->tid ? o->tid : 1); return true; }
    if (n == "isAlive") return B(o->jt && o->jt->st != JT::DEAD);
    if (n == "isInterrupted") return B(o->jt && o->jt->interrupted);
    if (n == "interrupt") { if (o->jt) o->jt->interrupted = true; return true; }
    if (n == "join") { int64_t ms = a.size() > 1 ? a[1].j : 0; int64_t ns = a.size() > 2 ? a[2].i : 0; joinThread(o, ms > 1000000000000LL ? INT64_MAX / 8 : ms * 1000000LL + ns); return true; }
    if (n == "start") {
        if (o->jt) jthrow("java/lang/IllegalThreadStateException", "");
        if (o->s2.empty()) o->s2 = "Thread-" + std::to_string(threadCounter++);
        spawnThread(o, nullptr, o->s2, o->pos != 0); return true;
    }
    if (n == "getStackTrace") {
        Obj* arr = newArr('L', 0);
        if (!o->jt || o->jt == curJT()) {
            arr->arr.push_back(VA(makeSTE("java/lang/Thread", "getStackTrace")));
            for (size_t i = cs.size(); i-- > 0 && arr->arr.size() < 64;) arr->arr.push_back(VA(makeSTE(cs[i]->cls->name, cs[i]->name)));
        } else {
            for (size_t i = o->jt->cs.size(); i-- > 0 && arr->arr.size() < 64;) arr->arr.push_back(VA(makeSTE(o->jt->cs[i]->cls->name, o->jt->cs[i]->name)));
        }
        ret = VA(arr); return true;
    }
    if (n == "run") { if (o->target) jinvoke(o->target, "run", "()V", {}); return true; }
    return false;
}

bool miscStatic(const std::string& cls, const std::string& n, const std::string& d, std::vector<Value>& a, Value& ret) {
    if (cls == "java/lang/Thread" && n != "sleep" && n != "currentThread" && threadMethod(n, d, a, ret)) return true;
    if (cls == "java/lang/reflect/Array") {
        auto elemChar = [&](Obj* c) -> char {
            if (!c) jthrow("java/lang/NullPointerException", "");
            static const struct { const char* n; char t; } P[] = {{"int", 'I'}, {"long", 'J'}, {"short", 'S'}, {"byte", 'B'}, {"char", 'C'}, {"boolean", 'Z'}, {"float", 'F'}, {"double", 'D'}};
            for (auto& e : P) if (c->s == e.n) return e.t;
            if (c->s == "void") jthrow("java/lang/IllegalArgumentException", "");
            return 'L';
        };
        if (n == "newInstance" && d == "(Ljava/lang/Class;I)Ljava/lang/Object;") {
            if (a[1].i < 0) jthrow("java/lang/NegativeArraySizeException", std::to_string(a[1].i));
            ret = VA(newArr(elemChar(a[0].a), a[1].i)); return true;
        }
        if (n == "getLength") { if (!a[0].a) jthrow("java/lang/NullPointerException", ""); if (!a[0].a->isArr) jthrow("java/lang/IllegalArgumentException", "Argument is not an array"); ret = VI((int)a[0].a->arr.size()); return true; }
        if ((n == "get" || n == "set") && a[0].a && a[0].a->isArr) {
            Obj* arr = a[0].a; int i = a[1].i;
            if (i < 0 || i >= (int)arr->arr.size()) throw ThrowEx{makeEx("java/lang/ArrayIndexOutOfBoundsException", "", false)};
            char t = arr->s.empty() ? 'L' : arr->s[0]; if (t == '[') t = 'L';
            if (n == "get") { ret = t == 'L' ? arr->arr[i] : VA(box(t, arr->arr[i])); return true; }
            arr->arr[i] = (t == 'L' || !a[2].a) ? a[2] : a[2].a->bv; return true;
        }
    }
    if (cls == "javax/imageio/ImageIO" && (n == "setUseCache" || n == "setCacheDirectory" || n == "scanForPlugins")) return true;
    if (cls == "javax/imageio/ImageIO" && n == "getUseCache") { ret = VI(0); return true; }
    if (cls == "java/util/concurrent/TimeUnit") {
        if (n == "values") { Obj* arr = newArr('L', 0); for (int i = 0; i < 7; i++) arr->arr.push_back(VA(tuObj(i))); ret = VA(arr); return true; }
        if (n == "valueOf") { for (int i = 0; i < 7; i++) if (S(a[0]) == TU_NAMES[i]) { ret = VA(tuObj(i)); return true; }
            jthrow("java/lang/IllegalArgumentException", "No enum constant java.util.concurrent.TimeUnit." + S(a[0])); }
    }
    if (cls == "java/util/logging/Logger") {
        if (n == "getLogger") { ret = VA(lgObj(S(a[0]))); return true; }
        if (n == "getGlobal") { ret = VA(lgObj("global")); return true; }
        if (n == "getAnonymousLogger") { ret = VA(lgObj("")); return true; }
    }
    if (cls == "java/util/logging/Level" && n == "parse") {
        std::string s = S(a[0]);
        static const char* const L[] = {"OFF", "SEVERE", "WARNING", "INFO", "CONFIG", "FINE", "FINER", "FINEST", "ALL"};
        for (auto x : L) if (s == x) { ret = VA(lgLevel(x)); return true; }
        jthrow("java/lang/IllegalArgumentException", "Bad level \"" + S(a[0]) + "\"");
    }
    if (cls == "java/security/KeyFactory" && n == "getInstance") {
        std::string alg = S(a[0]), u; for (char c : alg) u += (char)toupper((unsigned char)c);
        if (u != "RSA" && u != "DSA" && u != "EC" && u != "DH" && u != "DIFFIEHELLMAN") jthrow("java/security/NoSuchAlgorithmException", alg + " KeyFactory not available");
        auto it = keyFactories.find(u); if (it == keyFactories.end()) { Obj* o = newObj(load("java/security/KeyFactory")); o->nk = N_DUMMY; o->s = alg; it = keyFactories.emplace(u, o).first; }
        ret = VA(it->second); return true;
    }
    // KeyPairGenerator: o servidor integrado gera um par RSA (MinecraftServer.<init> -> pt.b()) mesmo em um jogador.
    // Aqui as chaves são bytes aleatórios com o tamanho de um RSA real (X.509 = bits/8+34); ninguém as usa fora do login online.
    if (cls == "java/security/KeyPairGenerator" && n == "getInstance") {
        std::string alg = S(a[0]), u; for (char c : alg) u += (char)toupper((unsigned char)c);
        if (u != "RSA" && u != "DSA" && u != "EC" && u != "DH" && u != "DIFFIEHELLMAN") jthrow("java/security/NoSuchAlgorithmException", alg + " KeyPairGenerator not available");
        Obj* o = newObj(load("java/security/KeyPairGenerator")); o->nk = N_DUMMY; o->s = alg; o->pos = 1024; ret = VA(o); return true;
    }
    // java.awt.Color (só o necessário: o céu do 1.7.10 usa Color.getHSBColor(...).getRGB()); cor ARGB em o->pos
    if (cls == "java/awt/Color") {
        auto mk = [&](int argb) { Obj* c = newObj(load("java/awt/Color")); c->nk = N_DUMMY; c->pos = argb; return c; };
        auto hsb = [](float hue, float sat, float br) -> int {
            int r = 0, g = 0, b = 0;
            if (sat == 0) { r = g = b = (int)(br * 255.0f + 0.5f); }
            else {
                float h = (hue - (float)floor(hue)) * 6.0f, f = h - (float)floor(h);
                float p = br * (1.0f - sat), q = br * (1.0f - sat * f), t = br * (1.0f - (sat * (1.0f - f)));
                switch ((int)h) {
                    case 0: r = (int)(br * 255.0f + 0.5f); g = (int)(t * 255.0f + 0.5f); b = (int)(p * 255.0f + 0.5f); break;
                    case 1: r = (int)(q * 255.0f + 0.5f); g = (int)(br * 255.0f + 0.5f); b = (int)(p * 255.0f + 0.5f); break;
                    case 2: r = (int)(p * 255.0f + 0.5f); g = (int)(br * 255.0f + 0.5f); b = (int)(t * 255.0f + 0.5f); break;
                    case 3: r = (int)(p * 255.0f + 0.5f); g = (int)(q * 255.0f + 0.5f); b = (int)(br * 255.0f + 0.5f); break;
                    case 4: r = (int)(t * 255.0f + 0.5f); g = (int)(p * 255.0f + 0.5f); b = (int)(br * 255.0f + 0.5f); break;
                    case 5: r = (int)(br * 255.0f + 0.5f); g = (int)(p * 255.0f + 0.5f); b = (int)(q * 255.0f + 0.5f); break;
                }
            }
            return (int)(0xff000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b);
        };
        if (n == "HSBtoRGB") { ret = VI(hsb(a[0].f, a[1].f, a[2].f)); return true; }
        if (n == "getHSBColor") { ret = VA(mk(hsb(a[0].f, a[1].f, a[2].f))); return true; }
        if (n == "RGBtoHSB") {
            int r = a[0].i, g = a[1].i, b = a[2].i; Obj* arr = a[3].a ? a[3].a : newArr('F', 3);
            int cmax = std::max(r, std::max(g, b)), cmin = std::min(r, std::min(g, b));
            float br = ((float)cmax) / 255.0f, sat = cmax != 0 ? ((float)(cmax - cmin)) / ((float)cmax) : 0.0f, hue;
            if (sat == 0) hue = 0.0f;
            else {
                float rc = ((float)(cmax - r)) / ((float)(cmax - cmin)), gc = ((float)(cmax - g)) / ((float)(cmax - cmin)), bc = ((float)(cmax - b)) / ((float)(cmax - cmin));
                if (r == cmax) hue = bc - gc; else if (g == cmax) hue = 2.0f + rc - bc; else hue = 4.0f + gc - rc;
                hue = hue / 6.0f; if (hue < 0) hue = hue + 1.0f;
            }
            arr->arr[0] = VF(hue); arr->arr[1] = VF(sat); arr->arr[2] = VF(br); ret = VA(arr); return true;
        }
        if (n == "<init>") {
            Obj* o = a[0].a; o->nk = N_DUMMY;
            if (d == "(I)V") o->pos = (int)(0xff000000u | (uint32_t)a[1].i);
            else if (d == "(III)V") o->pos = (int)(0xff000000u | ((uint32_t)(a[1].i & 255) << 16) | ((uint32_t)(a[2].i & 255) << 8) | (uint32_t)(a[3].i & 255));
            else if (d == "(IIII)V") o->pos = (int)(((uint32_t)(a[4].i & 255) << 24) | ((uint32_t)(a[1].i & 255) << 16) | ((uint32_t)(a[2].i & 255) << 8) | (uint32_t)(a[3].i & 255));
            else if (d == "(IZ)V") o->pos = a[2].i ? a[1].i : (int)(0xff000000u | (uint32_t)a[1].i);
            else return false;
            return true;
        }
    }
    // java.io.RandomAccessFile (arquivos de região .mca do mundo): em cima de um descritor de arquivo; o->bv.j = fd+1 (0 = fechado)
    if (n == "<init>" && cls == "java/io/RandomAccessFile") {
        Obj* o = a[0].a; if (!a[1].a) jthrow("java/lang/NullPointerException", "");
        std::string path = a[1].a->s, mode = S(a[2]);
        if (mode != "r" && mode != "rw" && mode != "rws" && mode != "rwd") jthrow("java/lang/IllegalArgumentException", "Illegal mode \"" + mode + "\" must be one of \"r\", \"rw\", \"rws\", or \"rwd\"");
        struct stat st; if (stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) jthrow("java/io/FileNotFoundException", path + " (Is a directory)");
        int fd = open(path.c_str(), mode == "r" ? O_RDONLY : (O_RDWR | O_CREAT), 0644);
        if (fd < 0) jthrow("java/io/FileNotFoundException", path + (errno == EACCES ? " (Permission denied)" : " (No such file or directory)"));
        o->nk = N_DUMMY; o->bv = VJ((int64_t)fd + 1); o->s = path; o->ro = (mode == "r"); return true;
    }
    if (n == "<init>" && (cls == "java/security/spec/X509EncodedKeySpec" || cls == "java/security/spec/PKCS8EncodedKeySpec")) {
        Obj* o = a[0].a; o->nk = N_DUMMY; if (!a[1].a) jthrow("java/lang/NullPointerException", ""); o->src = newArr('B', 0); o->src->arr = a[1].a->arr; return true;
    }
    return false;
}

// métodos de objetos N_DUMMY dessas classes. Devolve true se tratou.
bool miscMethod(Obj* o, const std::string& n, const std::string& d, std::vector<Value>& a, Value& ret) {
    if (!o->cls) return false;
    const std::string& cn = o->cls->name;
    if (cn == "java/lang/Thread") return threadMethod(n, d, a, ret);
    if (cn == "java/util/concurrent/TimeUnit") {
        static const char* const M[7] = {"toNanos", "toMicros", "toMillis", "toSeconds", "toMinutes", "toHours", "toDays"};
        for (int i = 0; i < 7; i++) if (n == M[i]) { ret = VJ(tuConv(a[1].j, o->pos, i)); return true; }
        if (n == "convert" && a.size() == 3 && a[2].a) { ret = VJ(tuConv(a[1].j, a[2].a->pos, o->pos)); return true; }
        if (n == "sleep") { int64_t ns = tuConv(a[1].j, o->pos, 0); if (ns > 0) std::this_thread::sleep_for(std::chrono::nanoseconds(ns)); return true; }
        if (n == "name" || n == "toString") { ret = VA(newStr(o->s)); return true; }
        if (n == "ordinal") { ret = VI(o->pos); return true; }
        if (n == "hashCode") { ret = VI(o->pos + 1); return true; }
        if (n == "equals") { ret = VI(a[1].a == o); return true; }
        if (n == "compareTo") { ret = VI(o->pos - a[1].a->pos); return true; }
        return false;
    }
    if (cn == "java/util/logging/Level") {
        if (n == "getName" || n == "toString" || n == "name") { ret = VA(newStr(o->s)); return true; }
        if (n == "intValue") { ret = VI(o->pos); return true; }
        if (n == "equals") { ret = VI(a[1].a == o); return true; }
        if (n == "hashCode") { ret = VI(o->pos); return true; }
        return false;
    }
    if (cn == "java/util/logging/Logger") {
        auto strOf = [&](size_t i) -> std::string { return i < a.size() && a[i].a && a[i].a->isStr ? a[i].a->s : std::string(); };
        if (n == "getName") { ret = VA(newStr(o->s)); return true; }
        if (n == "isLoggable") { ret = VI(a[1].a && o->pos != INT_MAX && a[1].a->pos >= o->pos && a[1].a->pos != INT_MAX); return true; }
        if (n == "getLevel") { ret = VA(o->src); return true; }
        if (n == "setLevel") { o->src = a[1].a; o->pos = a[1].a ? a[1].a->pos : 800; return true; }
        if (n == "getParent" || n == "getFilter" || n == "getResourceBundle") { ret = VA(nullptr); return true; }
        if (n == "getUseParentHandlers") { ret = VI(1); return true; }
        if (n == "getHandlers") { ret = VA(newArr('L', 0)); return true; }
        if (n == "warning") { lgPrint("WARNING", o, strOf(1)); return true; }
        if (n == "severe") { lgPrint("SEVERE", o, strOf(1)); return true; }
        if (n == "log" && a.size() > 2 && a[1].a && a[1].a->cls && a[1].a->cls->name == "java/util/logging/Level") {
            int lv = a[1].a->pos; if (lv >= 900 && lv != INT_MAX) lgPrint(a[1].a->s, o, strOf(2)); return true;
        }
        if (n == "info" || n == "config" || n == "fine" || n == "finer" || n == "finest" || n == "log" || n == "logp" || n == "logrb" || n == "entering" || n == "exiting" ||
            n == "throwing" || n == "setUseParentHandlers" || n == "addHandler" || n == "removeHandler" || n == "setParent" || n == "setFilter") return true;
        return false;
    }
    if (cn == "java/security/spec/X509EncodedKeySpec" || cn == "java/security/spec/PKCS8EncodedKeySpec") {
        if (n == "getEncoded") { Obj* r = newArr('B', 0); r->arr = o->src->arr; ret = VA(r); return true; }
        if (n == "getFormat") { ret = VA(newStr(cn.find("X509") != std::string::npos ? "X.509" : "PKCS#8")); return true; }
        if (n == "getAlgorithm") { ret = VA(nullptr); return true; }
        return false;
    }
    if (cn == "java/security/KeyFactory") {
        if (n == "getAlgorithm") { ret = VA(newStr(o->s)); return true; }
        if (n == "generatePublic" || n == "generatePrivate") {
            Obj* spec = a[1].a; bool pub = n == "generatePublic";
            if (!spec) jthrow("java/security/spec/InvalidKeySpecException", "Inappropriate key specification");
            bool x509 = spec->cls && spec->cls->name == "java/security/spec/X509EncodedKeySpec", p8 = spec->cls && spec->cls->name == "java/security/spec/PKCS8EncodedKeySpec";
            if ((pub && !x509) || (!pub && !p8) || !spec->src) jthrow("java/security/spec/InvalidKeySpecException", "Only " + std::string(pub ? "X509EncodedKeySpec" : "PKCS8EncodedKeySpec") + " is supported");
            // não validamos a estrutura ASN.1; um blob vazio é inválido
            if (spec->src->arr.empty()) jthrow("java/security/spec/InvalidKeySpecException", "java.security.InvalidKeyException: invalid key format");
            Obj* k = newObj(load(pub ? "java/security/PublicKey" : "java/security/PrivateKey")); k->nk = N_DUMMY; k->s = o->s; k->src = spec->src; k->pos = pub ? 1 : 0;
            ret = VA(k); return true;
        }
        return false;
    }
    if (cn == "java/awt/Color") {
        uint32_t c = (uint32_t)o->pos;
        if (n == "getRGB") { ret = VI(o->pos); return true; }
        if (n == "getRed") { ret = VI((c >> 16) & 255); return true; }
        if (n == "getGreen") { ret = VI((c >> 8) & 255); return true; }
        if (n == "getBlue") { ret = VI(c & 255); return true; }
        if (n == "getAlpha") { ret = VI((c >> 24) & 255); return true; }
        if (n == "hashCode") { ret = VI(o->pos); return true; }
        if (n == "equals") { ret = VI(a[1].a && a[1].a->nk == N_DUMMY && a[1].a->cls == o->cls && a[1].a->pos == o->pos); return true; }
        return false;
    }
    if (cn == "java/io/RandomAccessFile") {
        int fd = (int)o->bv.j - 1;
        auto need = [&]() { if (fd < 0) jthrow("java/io/IOException", "Stream Closed"); };
        auto rd = [&](uint8_t* b, size_t len, bool full) -> size_t {   // lê até len bytes; full: EOFException se faltar
            need(); size_t got = 0; while (got < len) { ssize_t r = read(fd, b + got, len - got); if (r <= 0) break; got += (size_t)r; }
            if (full && got < len) jthrow("java/io/EOFException", ""); return got; };
        auto wr = [&](const uint8_t* b, size_t len) { need(); if (o->ro) jthrow("java/io/IOException", "Bad file descriptor");
            size_t put = 0; while (put < len) { ssize_t r = write(fd, b + put, len - put); if (r <= 0) jthrow("java/io/IOException", "write failed"); put += (size_t)r; } };
        auto be = [&](int64_t v, int nb) { uint8_t b[8]; for (int i = 0; i < nb; i++) b[i] = (uint8_t)(v >> (8 * (nb - 1 - i))); wr(b, (size_t)nb); };
        auto rbe = [&](int nb) -> uint64_t { uint8_t b[8]; rd(b, (size_t)nb, true); uint64_t v = 0; for (int i = 0; i < nb; i++) v = (v << 8) | b[i]; return v; };
        if (n == "close") { if (fd >= 0) { close(fd); o->bv = VJ(0); } return true; }
        if (n == "length") { need(); struct stat st; fstat(fd, &st); ret = VJ((int64_t)st.st_size); return true; }
        if (n == "setLength") { need(); if (ftruncate(fd, (off_t)a[1].j) != 0) jthrow("java/io/IOException", "ftruncate failed"); return true; }
        if (n == "getFilePointer") { need(); ret = VJ((int64_t)lseek(fd, 0, SEEK_CUR)); return true; }
        if (n == "seek") { need(); if (a[1].j < 0) jthrow("java/io/IOException", "Negative seek offset"); lseek(fd, (off_t)a[1].j, SEEK_SET); return true; }
        if (n == "skipBytes") { need(); off_t cur = lseek(fd, 0, SEEK_CUR); struct stat st; fstat(fd, &st); int64_t k = a[1].i; if (k <= 0) { ret = VI(0); return true; }
            if (cur + k > st.st_size) k = st.st_size - cur; if (k < 0) k = 0; lseek(fd, cur + (off_t)k, SEEK_SET); ret = VI((int)k); return true; }
        if (n == "read") {
            if (d == "()I") { uint8_t b; ret = VI(rd(&b, 1, false) == 1 ? (int)b : -1); return true; }
            Obj* arr = a[1].a; if (!arr) jthrow("java/lang/NullPointerException", "");
            int off = a.size() > 2 ? a[2].i : 0, len = a.size() > 3 ? a[3].i : (int)arr->arr.size();
            if (off < 0 || len < 0 || off + len > (int)arr->arr.size()) jthrow("java/lang/IndexOutOfBoundsException", "");
            if (len == 0) { ret = VI(0); return true; }
            std::vector<uint8_t> b((size_t)len); size_t got = rd(b.data(), (size_t)len, false);
            for (size_t i = 0; i < got; i++) arr->arr[(size_t)off + i] = VI((int8_t)b[i]);
            ret = VI(got == 0 ? -1 : (int)got); return true;
        }
        if (n == "readFully") {
            Obj* arr = a[1].a; if (!arr) jthrow("java/lang/NullPointerException", "");
            int off = a.size() > 2 ? a[2].i : 0, len = a.size() > 3 ? a[3].i : (int)arr->arr.size();
            if (off < 0 || len < 0 || off + len > (int)arr->arr.size()) jthrow("java/lang/IndexOutOfBoundsException", "");
            std::vector<uint8_t> b((size_t)len); rd(b.data(), (size_t)len, true);
            for (int i = 0; i < len; i++) arr->arr[(size_t)off + i] = VI((int8_t)b[i]);
            return true;
        }
        if (n == "readInt") { ret = VI((int32_t)rbe(4)); return true; }
        if (n == "readLong") { ret = VJ((int64_t)rbe(8)); return true; }
        if (n == "readShort") { ret = VI((int16_t)rbe(2)); return true; }
        if (n == "readUnsignedShort") { ret = VI((int)rbe(2)); return true; }
        if (n == "readChar") { ret = VI((int)rbe(2)); return true; }
        if (n == "readByte") { ret = VI((int8_t)rbe(1)); return true; }
        if (n == "readUnsignedByte") { ret = VI((int)rbe(1)); return true; }
        if (n == "readBoolean") { ret = VI(rbe(1) != 0); return true; }
        if (n == "readFloat") { uint32_t u = (uint32_t)rbe(4); float f; memcpy(&f, &u, 4); ret = VF(f); return true; }
        if (n == "readDouble") { uint64_t u = rbe(8); double f; memcpy(&f, &u, 8); ret = VD(f); return true; }
        if (n == "write") {
            if (d == "(I)V") { uint8_t b = (uint8_t)a[1].i; wr(&b, 1); return true; }
            Obj* arr = a[1].a; if (!arr) jthrow("java/lang/NullPointerException", "");
            int off = a.size() > 2 ? a[2].i : 0, len = a.size() > 3 ? a[3].i : (int)arr->arr.size();
            if (off < 0 || len < 0 || off + len > (int)arr->arr.size()) jthrow("java/lang/IndexOutOfBoundsException", "");
            std::vector<uint8_t> b((size_t)len); for (int i = 0; i < len; i++) b[(size_t)i] = (uint8_t)arr->arr[(size_t)off + i].i;
            wr(b.data(), b.size()); return true;
        }
        if (n == "writeInt") { be(a[1].i, 4); return true; }
        if (n == "writeLong") { be(a[1].j, 8); return true; }
        if (n == "writeShort" || n == "writeChar") { be(a[1].i, 2); return true; }
        if (n == "writeByte" || n == "writeBoolean") { be(a[1].i, 1); return true; }
        if (n == "writeFloat") { uint32_t u; memcpy(&u, &a[1].f, 4); be(u, 4); return true; }
        if (n == "writeDouble") { uint64_t u; memcpy(&u, &a[1].d, 8); be((int64_t)u, 8); return true; }
        if (n == "writeBytes") { std::string t = S(a[1]); wr((const uint8_t*)t.data(), t.size()); return true; }
        return false;
    }
    if (cn == "java/security/KeyPairGenerator") {
        if (n == "getAlgorithm") { ret = VA(newStr(o->s)); return true; }
        if (n == "initialize") { if (d.rfind("(I", 0) == 0) { if (a[1].i <= 0) jthrow("java/security/InvalidParameterException", "RSA keys must be at least 512 bits long"); o->pos = a[1].i; } return true; }
        if (n == "generateKeyPair" || n == "genKeyPair") {
            static uint32_t seed = 0x9E3779B9u ^ (uint32_t)time(nullptr);
            auto mkKey = [&](const char* cls2, size_t len, int pub) {
                Obj* k = newObj(load(cls2)); k->nk = N_DUMMY; k->s = o->s; k->pos = pub; k->src = newArr('B', 0);
                for (size_t i = 0; i < len; i++) { seed = seed * 1664525u + 1013904223u; k->src->arr.push_back(VI((int8_t)(seed >> 24))); }
                return k;
            };
            int bytes = o->pos / 8;
            Obj* kp = newObj(load("java/security/KeyPair")); kp->nk = N_DUMMY;
            kp->arr.push_back(VA(mkKey("java/security/PublicKey", (size_t)bytes + (bytes >= 256 ? 38 : 34), 1)));
            kp->arr.push_back(VA(mkKey("java/security/PrivateKey", (size_t)bytes * 5 + 4, 0)));
            ret = VA(kp); return true;
        }
        return false;
    }
    if (cn == "java/security/KeyPair") {
        if (n == "getPublic") { ret = o->arr[0]; return true; }
        if (n == "getPrivate") { ret = o->arr[1]; return true; }
        return false;
    }
    if (cn == "java/security/PublicKey" || cn == "java/security/PrivateKey") {
        if (n == "getAlgorithm") { ret = VA(newStr(o->s)); return true; }
        if (n == "getFormat") { ret = VA(newStr(o->pos ? "X.509" : "PKCS#8")); return true; }
        if (n == "getEncoded") { Obj* r = newArr('B', 0); r->arr = o->src->arr; ret = VA(r); return true; }
        return false;
    }
    return false;
}

// AtomicReferenceArray / AtomicIntegerArray / AtomicLongArray (N_ATOM com mode = 1; elementos em o->arr)
bool atomArrMethod(Obj* o, const std::string& n, const std::string& d, std::vector<Value>& a, Value& ret) {
    char k = o->bt; auto& A = o->arr;
    auto idx = [&](const Value& v) -> int { if (v.i < 0 || v.i >= (int)A.size()) jthrow("java/lang/IndexOutOfBoundsException", "Index " + std::to_string(v.i) + " out of bounds for length " + std::to_string(A.size())); return v.i; };
    auto num = [&](const Value& x) -> int64_t { return k == 'J' ? x.j : (int64_t)x.i; };
    auto mk = [&](int64_t x) { return k == 'J' ? VJ(x) : VI((int32_t)x); };
    if (n == "length") { ret = VI((int)A.size()); return true; }
    if (n == "get" || n == "getPlain" || n == "getAcquire" || n == "getOpaque") { ret = A[idx(a[1])]; return true; }
    if (n == "set" || n == "lazySet" || n == "setPlain" || n == "setRelease") { A[idx(a[1])] = a[2]; return true; }
    if (n == "getAndSet") { int i = idx(a[1]); ret = A[i]; A[i] = a[2]; return true; }
    if (n == "compareAndSet" || n == "weakCompareAndSet" || n == "weakCompareAndSetPlain" || n == "weakCompareAndSetVolatile") {
        int i = idx(a[1]); bool eq = k == 'L' ? A[i].a == a[2].a : (k == 'J' ? A[i].j == a[2].j : A[i].i == a[2].i);
        if (eq) A[i] = a[3]; ret = VI(eq ? 1 : 0); return true;
    }
    if (k == 'I' || k == 'J') {
        if (n == "incrementAndGet") { int i = idx(a[1]); A[i] = mk(num(A[i]) + 1); ret = A[i]; return true; }
        if (n == "decrementAndGet") { int i = idx(a[1]); A[i] = mk(num(A[i]) - 1); ret = A[i]; return true; }
        if (n == "getAndIncrement") { int i = idx(a[1]); ret = A[i]; A[i] = mk(num(A[i]) + 1); return true; }
        if (n == "getAndDecrement") { int i = idx(a[1]); ret = A[i]; A[i] = mk(num(A[i]) - 1); return true; }
        if (n == "addAndGet") { int i = idx(a[1]); A[i] = mk(num(A[i]) + num(a[2])); ret = A[i]; return true; }
        if (n == "getAndAdd") { int i = idx(a[1]); ret = A[i]; A[i] = mk(num(A[i]) + num(a[2])); return true; }
    }
    if (n == "toString") {
        std::string s = "[";
        for (size_t i = 0; i < A.size(); i++) { if (i) s += ", "; s += k == 'L' ? objToString(A[i].a) : conv(A[i], k); }
        ret = VA(newStr(s + "]")); return true;
    }
    return false;
}
