// =====================================================================
// reflect.inc — (1) hierarquia (super + interfaces) das classes nativas do JDK, para getSuperclass/getInterfaces/
// isAssignableFrom/instanceof; (2) tipos genéricos da reflexão: Class.getGenericSuperclass/getGenericInterfaces/
// getTypeParameters e Field.getGenericType, lendo o atributo "Signature" do .class.
// Incluído DENTRO de struct Vm (minijvm.cpp). Não compile sozinho.
//
// Objetos de tipo (nk = N_DUMMY), classe em sun/reflect/generics/reflectiveObjects/:
//   ParameterizedTypeImpl : bv.a = classe crua, arr = argumentos, src = dono (Class/ParameterizedType) ou null
//   TypeVariableImpl      : s = nome, s2 = classe que declara
//   WildcardTypeImpl      : arr = limites superiores, f = limites inferiores
//   GenericArrayTypeImpl  : bv.a = tipo do componente
// =====================================================================

static bool nativeHier(const std::string& n, std::vector<std::string>& out) {
    static const std::unordered_map<std::string, std::vector<std::string>> H = {
        {"java/lang/Iterable", {"java/lang/Object"}},
        {"java/util/Collection", {"java/lang/Object", "java/lang/Iterable"}},
        {"java/util/List", {"java/lang/Object", "java/util/Collection"}},
        {"java/util/Set", {"java/lang/Object", "java/util/Collection"}},
        {"java/util/Queue", {"java/lang/Object", "java/util/Collection"}},
        {"java/util/Deque", {"java/lang/Object", "java/util/Queue"}},
        {"java/util/SortedSet", {"java/lang/Object", "java/util/Set"}},
        {"java/util/NavigableSet", {"java/lang/Object", "java/util/SortedSet"}},
        {"java/util/Map", {"java/lang/Object"}},
        {"java/util/SortedMap", {"java/lang/Object", "java/util/Map"}},
        {"java/util/NavigableMap", {"java/lang/Object", "java/util/SortedMap"}},
        {"java/util/concurrent/ConcurrentMap", {"java/lang/Object", "java/util/Map"}},
        {"java/util/AbstractCollection", {"java/lang/Object", "java/util/Collection"}},
        {"java/util/AbstractList", {"java/util/AbstractCollection", "java/util/List"}},
        {"java/util/AbstractSequentialList", {"java/util/AbstractList"}},
        {"java/util/AbstractSet", {"java/util/AbstractCollection", "java/util/Set"}},
        {"java/util/AbstractQueue", {"java/util/AbstractCollection", "java/util/Queue"}},
        {"java/util/AbstractMap", {"java/lang/Object", "java/util/Map"}},
        {"java/util/ArrayList", {"java/util/AbstractList", "java/util/List", "java/util/RandomAccess", "java/lang/Cloneable", "java/io/Serializable"}},
        {"java/util/LinkedList", {"java/util/AbstractSequentialList", "java/util/List", "java/util/Deque", "java/lang/Cloneable", "java/io/Serializable"}},
        {"java/util/Vector", {"java/util/AbstractList", "java/util/List", "java/util/RandomAccess", "java/lang/Cloneable", "java/io/Serializable"}},
        {"java/util/Stack", {"java/util/Vector"}},
        {"java/util/ArrayDeque", {"java/util/AbstractCollection", "java/util/Deque", "java/lang/Cloneable", "java/io/Serializable"}},
        {"java/util/PriorityQueue", {"java/util/AbstractQueue", "java/io/Serializable"}},
        {"java/util/concurrent/CopyOnWriteArrayList", {"java/lang/Object", "java/util/List", "java/util/RandomAccess", "java/lang/Cloneable", "java/io/Serializable"}},
        {"java/util/HashSet", {"java/util/AbstractSet", "java/util/Set", "java/lang/Cloneable", "java/io/Serializable"}},
        {"java/util/LinkedHashSet", {"java/util/HashSet", "java/util/Set", "java/lang/Cloneable", "java/io/Serializable"}},
        {"java/util/TreeSet", {"java/util/AbstractSet", "java/util/NavigableSet", "java/lang/Cloneable", "java/io/Serializable"}},
        {"java/util/EnumSet", {"java/util/AbstractSet", "java/lang/Cloneable", "java/io/Serializable"}},
        {"java/util/HashMap", {"java/util/AbstractMap", "java/util/Map", "java/lang/Cloneable", "java/io/Serializable"}},
        {"java/util/LinkedHashMap", {"java/util/HashMap", "java/util/Map"}},
        {"java/util/TreeMap", {"java/util/AbstractMap", "java/util/NavigableMap", "java/lang/Cloneable", "java/io/Serializable"}},
        {"java/util/IdentityHashMap", {"java/util/AbstractMap", "java/util/Map", "java/io/Serializable", "java/lang/Cloneable"}},
        {"java/util/WeakHashMap", {"java/util/AbstractMap", "java/util/Map"}},
        {"java/util/EnumMap", {"java/util/AbstractMap", "java/io/Serializable", "java/lang/Cloneable"}},
        {"java/util/Dictionary", {"java/lang/Object"}},
        {"java/util/Hashtable", {"java/util/Dictionary", "java/util/Map", "java/lang/Cloneable", "java/io/Serializable"}},
        {"java/util/Properties", {"java/util/Hashtable"}},
        {"java/util/concurrent/ConcurrentHashMap", {"java/util/AbstractMap", "java/util/concurrent/ConcurrentMap", "java/io/Serializable"}},
        {"java/lang/Number", {"java/lang/Object", "java/io/Serializable"}},
        {"java/lang/Integer", {"java/lang/Number", "java/lang/Comparable"}},
        {"java/lang/Long", {"java/lang/Number", "java/lang/Comparable"}},
        {"java/lang/Short", {"java/lang/Number", "java/lang/Comparable"}},
        {"java/lang/Byte", {"java/lang/Number", "java/lang/Comparable"}},
        {"java/lang/Float", {"java/lang/Number", "java/lang/Comparable"}},
        {"java/lang/Double", {"java/lang/Number", "java/lang/Comparable"}},
        {"java/math/BigInteger", {"java/lang/Number", "java/lang/Comparable"}},
        {"java/math/BigDecimal", {"java/lang/Number", "java/lang/Comparable"}},
        {"java/lang/Boolean", {"java/lang/Object", "java/io/Serializable", "java/lang/Comparable"}},
        {"java/lang/Character", {"java/lang/Object", "java/io/Serializable", "java/lang/Comparable"}},
        {"java/lang/String", {"java/lang/Object", "java/io/Serializable", "java/lang/Comparable", "java/lang/CharSequence"}},
        {"java/lang/StringBuilder", {"java/lang/Object", "java/io/Serializable", "java/lang/CharSequence", "java/lang/Appendable"}},
        {"java/lang/StringBuffer", {"java/lang/Object", "java/io/Serializable", "java/lang/CharSequence", "java/lang/Appendable"}},
        {"java/lang/Enum", {"java/lang/Object", "java/lang/Comparable", "java/io/Serializable"}},
        {"java/util/Date", {"java/lang/Object", "java/io/Serializable", "java/lang/Cloneable", "java/lang/Comparable"}},
        {"java/io/Closeable", {"java/lang/Object", "java/lang/AutoCloseable"}},
        {"java/security/SecureRandom", {"java/util/Random", "java/io/Serializable"}},
    };
    auto it = H.find(n); if (it == H.end()) return false; out = it->second; return true;
}

// Assinatura genérica (atributo Signature) das classes nativas, como no JDK 8: <E:Ljava/lang/Object;>Ljava/util/AbstractList<TE;>;Ljava/util/List<TE;>;...
static std::string nativeSig(const std::string& n) {
    static const std::unordered_map<std::string, std::string> O = {
        {"java/lang/Iterable", "<T:Ljava/lang/Object;>Ljava/lang/Object;"}, {"java/lang/Comparable", "<T:Ljava/lang/Object;>Ljava/lang/Object;"},
        {"java/util/Properties", "Ljava/util/Hashtable<Ljava/lang/Object;Ljava/lang/Object;>;"},
        {"java/lang/Enum", "<E:Ljava/lang/Enum<TE;>;>Ljava/lang/Object;Ljava/lang/Comparable<TE;>;Ljava/io/Serializable;"},
        {"java/lang/Integer", "Ljava/lang/Number;Ljava/lang/Comparable<Ljava/lang/Integer;>;"}, {"java/lang/Long", "Ljava/lang/Number;Ljava/lang/Comparable<Ljava/lang/Long;>;"},
        {"java/lang/Short", "Ljava/lang/Number;Ljava/lang/Comparable<Ljava/lang/Short;>;"}, {"java/lang/Byte", "Ljava/lang/Number;Ljava/lang/Comparable<Ljava/lang/Byte;>;"},
        {"java/lang/Float", "Ljava/lang/Number;Ljava/lang/Comparable<Ljava/lang/Float;>;"}, {"java/lang/Double", "Ljava/lang/Number;Ljava/lang/Comparable<Ljava/lang/Double;>;"},
        {"java/math/BigInteger", "Ljava/lang/Number;Ljava/lang/Comparable<Ljava/math/BigInteger;>;"}, {"java/math/BigDecimal", "Ljava/lang/Number;Ljava/lang/Comparable<Ljava/math/BigDecimal;>;"},
        {"java/lang/Boolean", "Ljava/lang/Object;Ljava/io/Serializable;Ljava/lang/Comparable<Ljava/lang/Boolean;>;"},
        {"java/lang/Character", "Ljava/lang/Object;Ljava/io/Serializable;Ljava/lang/Comparable<Ljava/lang/Character;>;"},
        {"java/lang/String", "Ljava/lang/Object;Ljava/io/Serializable;Ljava/lang/Comparable<Ljava/lang/String;>;Ljava/lang/CharSequence;"},
        {"java/util/Date", "Ljava/lang/Object;Ljava/io/Serializable;Ljava/lang/Cloneable;Ljava/lang/Comparable<Ljava/util/Date;>;"},
    };
    auto o = O.find(n); if (o != O.end()) return o->second;
    static const std::unordered_set<std::string> EK = {"java/util/Collection", "java/util/List", "java/util/Set", "java/util/Queue", "java/util/Deque", "java/util/SortedSet", "java/util/NavigableSet",
        "java/util/AbstractCollection", "java/util/AbstractList", "java/util/AbstractSequentialList", "java/util/AbstractSet", "java/util/AbstractQueue", "java/util/ArrayList", "java/util/LinkedList",
        "java/util/Vector", "java/util/Stack", "java/util/ArrayDeque", "java/util/PriorityQueue", "java/util/concurrent/CopyOnWriteArrayList", "java/util/HashSet", "java/util/LinkedHashSet", "java/util/TreeSet"};
    static const std::unordered_set<std::string> KV = {"java/util/Map", "java/util/SortedMap", "java/util/NavigableMap", "java/util/concurrent/ConcurrentMap", "java/util/AbstractMap", "java/util/HashMap",
        "java/util/LinkedHashMap", "java/util/TreeMap", "java/util/IdentityHashMap", "java/util/WeakHashMap", "java/util/Hashtable", "java/util/Dictionary", "java/util/concurrent/ConcurrentHashMap"};
    bool e = EK.count(n) > 0, kv = KV.count(n) > 0; std::vector<std::string> hs;
    if ((!e && !kv) || !nativeHier(n, hs)) return "";
    std::string args = e ? "<TE;>" : "<TK;TV;>", sig = e ? "<E:Ljava/lang/Object;>" : "<K:Ljava/lang/Object;V:Ljava/lang/Object;>";
    for (auto& h : hs) { sig += "L" + h; if (EK.count(h) || KV.count(h) || h == "java/lang/Iterable") sig += args; sig += ";"; }
    return sig;
}

static bool nativeIsIface(const std::string& n) {   // interfaces do JDK (as classes nativas não têm .class para dizer)
    static const std::unordered_set<std::string> I = {
        "java/lang/Iterable", "java/lang/Comparable", "java/lang/CharSequence", "java/lang/Appendable", "java/lang/AutoCloseable", "java/lang/Runnable", "java/lang/Cloneable",
        "java/lang/Readable", "java/lang/reflect/Type", "java/lang/reflect/ParameterizedType", "java/lang/reflect/TypeVariable", "java/lang/reflect/WildcardType",
        "java/lang/reflect/GenericArrayType", "java/lang/reflect/GenericDeclaration", "java/lang/reflect/AnnotatedElement", "java/lang/reflect/InvocationHandler", "java/lang/reflect/Member",
        "java/lang/annotation/Annotation", "java/lang/Thread$UncaughtExceptionHandler", "java/io/Serializable", "java/io/Closeable", "java/io/Flushable", "java/io/DataInput", "java/io/DataOutput",
        "java/io/Externalizable", "java/io/ObjectInput", "java/io/ObjectOutput", "java/io/FileFilter", "java/io/FilenameFilter",
        "java/util/Collection", "java/util/List", "java/util/Set", "java/util/Queue", "java/util/Deque", "java/util/SortedSet", "java/util/NavigableSet", "java/util/Map", "java/util/SortedMap",
        "java/util/NavigableMap", "java/util/Map$Entry", "java/util/Iterator", "java/util/ListIterator", "java/util/Enumeration", "java/util/Comparator", "java/util/RandomAccess",
        "java/util/EventListener", "java/util/concurrent/ConcurrentMap", "java/util/concurrent/Callable", "java/util/concurrent/Executor", "java/util/concurrent/ExecutorService",
        "java/util/concurrent/ScheduledExecutorService", "java/util/concurrent/Future", "java/util/concurrent/BlockingQueue", "java/util/concurrent/BlockingDeque", "java/util/concurrent/ThreadFactory",
        "java/util/concurrent/locks/Lock", "java/util/concurrent/locks/ReadWriteLock", "java/util/concurrent/locks/Condition", "java/nio/file/Path", "java/nio/charset/CharsetDecoder$none"};
    return I.count(n) > 0 || n.compare(0, 19, "java/util/function/") == 0;
}

// ---- tipos genéricos
static constexpr const char* GT_PT = "sun/reflect/generics/reflectiveObjects/ParameterizedTypeImpl";
static constexpr const char* GT_TV = "sun/reflect/generics/reflectiveObjects/TypeVariableImpl";
static constexpr const char* GT_WC = "sun/reflect/generics/reflectiveObjects/WildcardTypeImpl";
static constexpr const char* GT_GA = "sun/reflect/generics/reflectiveObjects/GenericArrayTypeImpl";
static bool gtIs(Obj* o, const char* cn) { return o && o->nk == N_DUMMY && o->cls && o->cls->name == cn; }
static bool gtAny(Obj* o) { return o && o->nk == N_DUMMY && o->cls && o->cls->name.rfind("sun/reflect/generics/reflectiveObjects/", 0) == 0; }
Obj* gtNew(const char* cn) { Obj* o = newObj(load(cn)); o->nk = N_DUMMY; return o; }
static char gtPrimChar(const std::string& n) {
    static const char* P[] = {"int", "long", "short", "byte", "char", "boolean", "float", "double", "void"}; static const char C[] = {'I', 'J', 'S', 'B', 'C', 'Z', 'F', 'D', 'V'};
    for (int i = 0; i < 9; i++) if (n == P[i]) return C[i];
    return 0;
}
Obj* gtEnclosing(const std::string& name) {   // classe que contém (classe membro); null para anônima/local/topo
    size_t p = name.rfind('$'); if (p == std::string::npos || p + 1 >= name.size() || isdigit((unsigned char)name[p + 1])) return nullptr;
    return classObj(name.substr(0, p));
}
Obj* gtMakePT(Obj* raw, const std::vector<Value>& args, Obj* owner) {
    Obj* o = gtNew(GT_PT); o->bv = VA(raw); o->arr = args; o->src = owner ? owner : gtEnclosing(raw->s); return o;
}
std::vector<std::string> gtParamNames(const std::string& sig) {   // nomes das variáveis de tipo da assinatura de classe: <T:...;U::...>
    std::vector<std::string> out; if (sig.empty() || sig[0] != '<') return out;
    size_t i = 1;
    while (i < sig.size() && sig[i] != '>') {
        size_t c = sig.find(':', i); if (c == std::string::npos) break;
        out.push_back(sig.substr(i, c - i)); i = c;
        while (i < sig.size() && sig[i] == ':') {
            i++; if (i < sig.size() && (sig[i] == 'L' || sig[i] == 'T' || sig[i] == '[')) {   // pula o limite
                int depth = 0; while (i < sig.size()) { char ch = sig[i++]; if (ch == '<') depth++; else if (ch == '>') depth--; else if (ch == ';' && depth == 0) break; }
            }
        }
    }
    return out;
}
Obj* gtTypeVar(const std::string& nm, Class* ctx) {
    std::string decl = ctx ? ctx->name : "";
    for (Class* k = ctx; k; ) {
        auto ps = gtParamNames(k->sig); if (std::find(ps.begin(), ps.end(), nm) != ps.end()) { decl = k->name; break; }
        size_t p = k->name.rfind('$'); if (p == std::string::npos) break; k = load(k->name.substr(0, p));
    }
    Obj* o = gtNew(GT_TV); o->s = nm; o->s2 = decl; return o;
}
Obj* gtWildcard(const std::string& s, size_t& i, Class* ctx) {   // em argumentos de tipo: * | + T | - T
    Obj* w = gtNew(GT_WC); char c = s[i];
    if (c == '*') { i++; w->arr.push_back(VA(classObj("java/lang/Object"))); }
    else if (c == '+') { i++; w->arr.push_back(VA(gtParse(s, i, ctx))); }
    else { i++; w->arr.push_back(VA(classObj("java/lang/Object"))); w->f.push_back(VA(gtParse(s, i, ctx))); }
    return w;
}
Obj* gtClassSig(const std::string& s, size_t& i, Class* ctx) {
    i++;   // 'L'
    std::string name; Obj* owner = nullptr; Obj* cur = nullptr; std::vector<Value> args;
    for (;;) {
        while (i < s.size() && s[i] != '<' && s[i] != ';' && s[i] != '.') name += s[i++];
        bool has = false; args.clear();
        if (i < s.size() && s[i] == '<') {
            i++; has = true;
            while (i < s.size() && s[i] != '>') { char c = s[i]; args.push_back(VA(c == '*' || c == '+' || c == '-' ? gtWildcard(s, i, ctx) : gtParse(s, i, ctx))); }
            i++;
        }
        Obj* raw = classObj(name);
        cur = (has || (owner && owner->nk == N_DUMMY)) ? gtMakePT(raw, args, owner) : raw;
        if (i < s.size() && s[i] == '.') { i++; owner = cur; name += "$"; continue; }
        i++;   // ';'
        break;
    }
    return cur;
}
Obj* gtParse(const std::string& s, size_t& i, Class* ctx) {
    char c = s[i];
    switch (c) {
        case 'L': return gtClassSig(s, i, ctx);
        case 'T': { size_t e = s.find(';', i); std::string nm = s.substr(i + 1, e - i - 1); i = e + 1; return gtTypeVar(nm, ctx); }
        case '[': {
            i++; Obj* comp = gtParse(s, i, ctx);
            if (comp->nk == N_CLASS) {
                std::string d = comp->mode == 1 ? std::string(1, gtPrimChar(comp->s)) : (comp->s[0] == '[' ? comp->s : "L" + comp->s + ";");
                return classObj("[" + d);
            }
            Obj* g = gtNew(GT_GA); g->bv = VA(comp); return g;
        }
        case 'B': case 'C': case 'D': case 'F': case 'I': case 'J': case 'S': case 'Z': case 'V': i++; return classObj(primName(c));
    }
    die("assinatura genérica inválida: " + s);
}
// "<T:...>Lsuper;Liface;..." -> superclasse e interfaces
void gtClassSigParse(Class* c, Obj*& sup, std::vector<Value>& ifs) {
    const std::string& s = c->sig; size_t i = 0;
    if (!s.empty() && s[0] == '<') {
        i = 1;
        while (i < s.size() && s[i] != '>') {
            i = s.find(':', i);
            while (i < s.size() && s[i] == ':') { i++; if (i < s.size() && (s[i] == 'L' || s[i] == 'T' || s[i] == '[')) gtParse(s, i, c); }
        }
        i++;
    }
    sup = gtParse(s, i, c);
    while (i < s.size()) ifs.push_back(VA(gtParse(s, i, c)));
}

std::string gtTypeName(Obj* t) {
    if (!t) return "null";
    if (t->nk == N_CLASS) {
        if (t->mode == 1) return t->s;
        if (!t->s.empty() && t->s[0] == '[') {
            size_t i = 0; int dims = 0; while (t->s[i] == '[') { dims++; i++; }
            std::string base = t->s[i] == 'L' ? t->s.substr(i + 1, t->s.size() - i - 2) : primName(t->s[i]);
            base = dotted(base); for (int d = 0; d < dims; d++) base += "[]"; return base;
        }
        return dotted(t->s);
    }
    if (gtIs(t, GT_PT)) {
        Obj* raw = t->bv.a; std::string r;
        if (t->src) {
            r = gtTypeName(t->src) + "$";
            if (gtIs(t->src, GT_PT)) { std::string on = dotted(t->src->bv.a->s) + "$"; std::string rn = dotted(raw->s); r += rn.compare(0, on.size(), on) == 0 ? rn.substr(on.size()) : rn; }
            else { size_t p = raw->s.rfind('$'); r += p == std::string::npos ? dotted(raw->s) : raw->s.substr(p + 1); }
        } else r = dotted(raw->s);
        if (!t->arr.empty()) { r += "<"; for (size_t k = 0; k < t->arr.size(); k++) r += (k ? ", " : "") + gtTypeName(t->arr[k].a); r += ">"; }
        return r;
    }
    if (gtIs(t, GT_TV)) return t->s;
    if (gtIs(t, GT_WC)) {
        const std::vector<Value>* b = &t->f; std::string r;
        if (!t->f.empty()) r = "? super ";
        else if (!t->arr.empty() && !(t->arr[0].a->nk == N_CLASS && t->arr[0].a->s == "java/lang/Object")) { b = &t->arr; r = "? extends "; }
        else return "?";
        for (size_t k = 0; k < b->size(); k++) r += (k ? " & " : "") + gtTypeName((*b)[k].a);
        return r;
    }
    if (gtIs(t, GT_GA)) return gtTypeName(t->bv.a) + "[]";
    return objToString(t);
}
bool gtEq(Obj* x, Obj* y) {
    if (x == y) return true; if (!x || !y) return false;
    if (x->nk == N_CLASS || y->nk == N_CLASS) return x->nk == y->nk && x->s == y->s && x->mode == y->mode;
    if (!gtAny(x) || !gtAny(y) || x->cls != y->cls) return false;
    if (gtIs(x, GT_TV)) return x->s == y->s && x->s2 == y->s2;
    if (gtIs(x, GT_GA)) return gtEq(x->bv.a, y->bv.a);
    if (gtIs(x, GT_PT)) {
        if (!gtEq(x->bv.a, y->bv.a) || !(x->src == y->src || gtEq(x->src, y->src)) || x->arr.size() != y->arr.size()) return false;
        for (size_t k = 0; k < x->arr.size(); k++) if (!gtEq(x->arr[k].a, y->arr[k].a)) return false;
        return true;
    }
    if (x->arr.size() != y->arr.size() || x->f.size() != y->f.size()) return false;
    for (size_t k = 0; k < x->arr.size(); k++) if (!gtEq(x->arr[k].a, y->arr[k].a)) return false;
    for (size_t k = 0; k < x->f.size(); k++) if (!gtEq(x->f[k].a, y->f[k].a)) return false;
    return true;
}
bool gtToStr(Obj* o, std::string& out) { if (!gtAny(o)) return false; out = gtTypeName(o); return true; }
bool gtHash(Obj* o, int32_t& h) {
    if (!gtAny(o)) return false;
    std::string s = gtTypeName(o); int32_t x = 0; for (unsigned char c : s) x = (int32_t)((uint32_t)x * 31u + c); h = x; return true;
}
bool gtInst(Obj* o, const std::string& n) {
    if (!gtAny(o)) return false;
    if (n == "java/lang/reflect/Type") return true;
    if (gtIs(o, GT_PT)) return n == "java/lang/reflect/ParameterizedType";
    if (gtIs(o, GT_TV)) return n == "java/lang/reflect/TypeVariable";
    if (gtIs(o, GT_WC)) return n == "java/lang/reflect/WildcardType";
    return n == "java/lang/reflect/GenericArrayType";
}
Obj* gtArr(const std::vector<Value>& v) { Obj* a = newArr('L', 0); a->arr = v; return a; }
bool gtMethod(Obj* o, const std::string& n, const std::string& d, std::vector<Value>& a, Value& ret) {
    (void)d; if (!gtAny(o)) return false;
    auto B = [&](bool v) { ret = VI(v ? 1 : 0); return true; };
    if (n == "toString" || n == "getTypeName") { ret = VA(newStr(gtTypeName(o))); return true; }
    if (n == "equals") return B(a[1].a && gtEq(o, a[1].a));
    if (n == "hashCode") { int32_t h; gtHash(o, h); ret = VI(h); return true; }
    if (gtIs(o, GT_PT)) {
        if (n == "getRawType") { ret = o->bv; return true; }
        if (n == "getActualTypeArguments") { ret = VA(gtArr(o->arr)); return true; }
        if (n == "getOwnerType") { ret = VA(o->src); return true; }
    } else if (gtIs(o, GT_TV)) {
        if (n == "getName") { ret = VA(newStr(o->s)); return true; }
        if (n == "getGenericDeclaration") { ret = VA(classObj(o->s2)); return true; }
        if (n == "getBounds") { ret = VA(gtArr({VA(classObj("java/lang/Object"))})); return true; }
    } else if (gtIs(o, GT_WC)) {
        if (n == "getUpperBounds") { ret = VA(gtArr(o->arr)); return true; }
        if (n == "getLowerBounds") { ret = VA(gtArr(o->f)); return true; }
    } else if (n == "getGenericComponentType") { ret = o->bv; return true; }
    return false;
}

// Class.getInterfaces / getGenericSuperclass / getGenericInterfaces / getTypeParameters / getTypeName
bool clsGeneric(Obj* co, Class* c, const std::string& n, Value& ret) {
    if (n == "getTypeName") { ret = VA(newStr(gtTypeName(co))); return true; }
    if (n == "getInterfaces") { Obj* arr = newArr('L', 0); if (c) for (Class* i : c->ifaces) arr->arr.push_back(VA(classObj(i->name))); ret = VA(arr); return true; }
    if (n == "getGenericSuperclass") {
        if (!c || (c->access & 0x200) || !c->super) { ret = VA(nullptr); return true; }
        if (c->sig.empty()) { ret = VA(classObj(c->super->name)); return true; }
        Obj* sup; std::vector<Value> ifs; gtClassSigParse(c, sup, ifs); ret = VA(sup); return true;
    }
    if (n == "getGenericInterfaces") {
        if (!c) { ret = VA(newArr('L', 0)); return true; }
        if (c->sig.empty()) return clsGeneric(co, c, "getInterfaces", ret);
        Obj* sup; std::vector<Value> ifs; gtClassSigParse(c, sup, ifs); ret = VA(gtArr(ifs)); return true;
    }
    if (n == "getTypeParameters") {
        std::vector<Value> v; if (c) for (auto& p : gtParamNames(c->sig)) { Obj* tv = gtNew(GT_TV); tv->s = p; tv->s2 = c->name; v.push_back(VA(tv)); }
        ret = VA(gtArr(v)); return true;
    }
    return false;
}
// Field.getGenericType: usa a assinatura do campo se houver
Obj* fieldGenericType(Obj* f) {
    Class* k = load(f->s);
    for (auto& fi : k->fields) if (fi.name == f->s2 && !fi.sig.empty()) { size_t i = 0; return gtParse(fi.sig, i, k); }
    size_t i = 0; return classObj(tname(f->trace, i));
}
