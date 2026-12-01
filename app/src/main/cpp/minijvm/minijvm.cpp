// Mini-JVM em C++ (esqueleto): interpretador de bytecode + JDK mínimo traduzido para C++.
// Suporta: int/long/float/double, objetos, herança, interfaces, arrays, static init,
// strings (como bytes) e StringBuilder. NÃO suporta ainda: exceções (try/catch), threads,
// invokedynamic (lambdas / concat do Java 9+), reflexão, GC (a memória só cresce).
#include "minijvm.hpp"
#include <zlib.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <climits>
#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <memory>
#include <algorithm>
#include <map>
#include <dirent.h>
#include <cerrno>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <chrono>
#include <ctime>
#include <strings.h>
#ifdef __ANDROID__
#include <sys/system_properties.h>
#endif
#include <thread>
#include <mutex>
#include <condition_variable>
#include <pthread.h>
#include <regex>
#include <functional>
#include <random>

namespace {

struct VmError { std::string msg; };
void captureTrace();                                  // guarda o caminho de chamadas atual (definida após a Vm)
[[noreturn]] void die(const std::string& m) { captureTrace(); throw VmError{m}; }

enum Tag : uint8_t { TI = 0, TJ, TF, TD, TA };
struct Obj;
struct ThrowEx { Obj* ex; };           // exceção Java em voo
struct Value {
    Tag t = TI;
    union { int32_t i; int64_t j; float f; double d; Obj* a; };
    Value() : j(0) {}
};
Value VI(int32_t x) { Value v; v.t = TI; v.i = x; return v; }
Value VJ(int64_t x) { Value v; v.t = TJ; v.j = x; return v; }
Value VF(float x)   { Value v; v.t = TF; v.f = x; return v; }
Value VD(double x)  { Value v; v.t = TD; v.d = x; return v; }
Value VA(Obj* x)    { Value v; v.t = TA; v.a = x; return v; }
bool cat2(const Value& v) { return v.t == TJ || v.t == TD; }

char kindOf(char c) {
    switch (c) { case 'J': return 'J'; case 'F': return 'F'; case 'D': return 'D';
                 case 'L': case '[': return 'A'; default: return 'I'; }
}
Value defFor(char c) {
    switch (kindOf(c)) { case 'J': return VJ(0); case 'F': return VF(0); case 'D': return VD(0);
                         case 'A': return VA(nullptr); default: return VI(0); }
}
void parseDesc(const std::string& d, std::vector<char>& args, char& ret) {
    size_t i = 1;
    while (d[i] != ')') {
        char c = d[i];
        args.push_back(kindOf(c));
        if (c == '[') { while (d[i] == '[') i++; if (d[i] == 'L') i = d.find(';', i) + 1; else i++; }
        else if (c == 'L') i = d.find(';', i) + 1;
        else i++;
    }
    ret = d[i + 1] == 'V' ? 'V' : kindOf(d[i + 1]);
}

// ---------------------------------------------------------------- ZIP / JAR
struct ZEntry { uint32_t off = 0, csize = 0, usize = 0; uint16_t method = 0; };
struct Zip {
    std::vector<uint8_t> data;
    std::unordered_map<std::string, ZEntry> ents;
    uint16_t le16(size_t o) const { return data[o] | (data[o + 1] << 8); }
    uint32_t le32(size_t o) const { return le16(o) | ((uint32_t)le16(o + 2) << 16); }
    bool open(const char* path) {
        FILE* f = fopen(path, "rb"); if (!f) return false;
        fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
        data.resize(n); size_t r = fread(data.data(), 1, n, f); fclose(f);
        if ((long)r != n || n < 22) return false;
        long e = n - 22;
        while (e >= 0 && le32(e) != 0x06054b50) e--;
        if (e < 0) return false;
        uint16_t count = le16(e + 10); size_t p = le32(e + 16);
        for (uint16_t k = 0; k < count && p + 46 <= data.size(); k++) {
            if (le32(p) != 0x02014b50) break;
            ZEntry z; z.method = le16(p + 10); z.csize = le32(p + 20); z.usize = le32(p + 24);
            uint16_t nl = le16(p + 28), xl = le16(p + 30), cl = le16(p + 32); z.off = le32(p + 42);
            ents[std::string((const char*)&data[p + 46], nl)] = z;
            p += 46 + nl + xl + cl;
        }
        return true;
    }
    bool read(const std::string& name, std::vector<uint8_t>& out) {
        auto it = ents.find(name); if (it == ents.end()) return false;
        const ZEntry& z = it->second;
        if (le32(z.off) != 0x04034b50) return false;
        size_t p = z.off + 30 + le16(z.off + 26) + le16(z.off + 28);
        if (p + z.csize > data.size()) return false;
        if (z.method == 0) { out.assign(data.begin() + p, data.begin() + p + z.csize); return true; }
        if (z.method != 8) return false;
        out.resize(z.usize);
        z_stream s; memset(&s, 0, sizeof s);
        if (inflateInit2(&s, -15) != Z_OK) return false;
        s.next_in = &data[p]; s.avail_in = z.csize; s.next_out = out.data(); s.avail_out = z.usize;
        int r = inflate(&s, Z_FINISH); inflateEnd(&s);
        return r == Z_STREAM_END;
    }
};

// ---------------------------------------------------------------- Modelo
struct Class;
struct Handler { uint16_t start = 0, end = 0, target = 0; std::string type; };
struct Method {
    std::vector<Handler> handlers;
    Class* cls = nullptr; std::string name, desc; uint16_t access = 0, maxStack = 0, maxLocals = 0;
    std::vector<uint8_t> code; std::vector<char> args; char ret = 'V';
    bool isStatic() const { return access & 0x0008; }
    int8_t lw = -1;   // 1 = classe org/lwjgl/* (cache de call())
    uint64_t ops = 0, calls = 0;   // contadores do perfilador (desde o último batimento)
    int8_t glk = -1;  // 1 = nativo nglXxx(..., long) de org/lwjgl/opengl/* (despacho GL rápido)
    std::vector<char> raw;   // descritor sem o 'raw' (cache para glGeneric)
};
struct CpEntry { uint8_t tag = 0; uint16_t a = 0, b = 0; int32_t i = 0; int64_t j = 0; float f = 0; double d = 0; std::string s; };
struct Method;
struct Ref { std::string cls, name, desc, key; std::vector<char> args; char ret = 'V'; Class* c = nullptr; Value* sp = nullptr; int fslot = -1;
    Method* m = nullptr; Class* vcls = nullptr; Method* vm = nullptr; bool cvSet = false; Value cv{};
    uint16_t fn = 0; bool mt = false; uint32_t nc = 0; };   // fn: 0 = não classificado, 1 = sem atalho, >1 = código do atalho nativo; mt = busca do Method já feita (JDK: sem Method); nc = chamadas nativas   // caches de resolução (desempenho)
struct Class {
    std::string name, superName; Class* super = nullptr; std::vector<Class*> ifaces;
    std::vector<CpEntry> cp;
    std::unordered_map<std::string, std::unique_ptr<Method>> methods;   // chave: nome+descritor
    std::unordered_map<std::string, Value> statics;
    std::unordered_map<std::string, int> slot; std::vector<Value> defaults;
    std::unordered_map<std::string, int> ownSlot;   // campos declarados só nesta classe (campos de mesmo nome em super/sub não se confundem)
    std::unordered_map<uint16_t, Ref> refs; std::vector<Ref*> refv; std::vector<Class*> ccache; std::unordered_map<const void*, Method*> vcache;
    struct FInfo { std::string name, desc; uint16_t acc; std::string sig; }; std::vector<FInfo> fields;   // campos declarados (reflexão)
    int init = 0; bool native = false; uint16_t access = 0; std::string sig; std::vector<std::string> annos;   // annos: tipos das anotações da classe (RuntimeVisibleAnnotations)   // sig: atributo Signature da classe (genéricos)
};
struct Method;
struct MapData {                                   // HashMap / HashSet (ordem de inserção)
    std::vector<Value> keys, vals; std::vector<char> live;
    std::unordered_map<int32_t, std::vector<int>> idx; int count = 0;
    bool tree = false; Obj* cmp = nullptr;          // TreeSet/TreeMap: keys/vals sempre ordenados (tree.inc); cmp = Comparator ou null (ordem natural)
};
enum NK : uint8_t { N_NONE = 0, N_LIST, N_MAP, N_SET, N_ITER, N_BOX, N_CLASS, N_ENTRY, N_RANDOM, N_DUMMY, N_FILE, N_METHOD, N_CTOR, N_BUF, N_IN, N_OUT, N_ATOM, N_PAT, N_MAT, N_FLD, N_CONC };
struct Obj {
    Class* cls = nullptr; std::vector<Value> f;
    bool isStr = false, isSB = false, isArr = false; std::string s;   // s: texto / mensagem / nome de enum / tipo do array
    std::vector<Value> arr; int fd = 1;
    uint8_t nk = N_NONE; char bt = 0; Value bv, ev; Obj* src = nullptr; int pos = 0; int mode = 0;
    std::shared_ptr<MapData> md; Obj* cause = nullptr; bool hasMsg = false; std::string trace;
    Method* meth = nullptr; std::string s2; std::vector<Method*> frames; Method* birthM = nullptr; int birthPc = -1;   // birth*: onde o array foi criado (diagnóstico)
    std::shared_ptr<std::vector<uint8_t>> mem; int lim = 0, cap = 0, mrk = -1, boff = 0; bool big = true, ro = false;   // java.nio     // reflexão: Method/Constructor
    struct JT* mown = nullptr; int mcnt = 0;          // monitor (synchronized / ReentrantLock): dono e contagem
    struct JT* jt = nullptr; Obj* target = nullptr; int tid = 0;   // objetos java.lang.Thread: thread associada, Runnable, id
    std::shared_ptr<std::unordered_map<void*, Value>> tl;          // ThreadLocal: valor por thread
};
struct JT {   // uma thread Java em execução (ver threads.inc)
    enum St { NEW, READY, SLEEP, MONWAIT, WAIT, PARK, JOIN, QUEUE, FUT, DEAD } st = NEW;
    Obj* obj = nullptr; std::string name; bool daemon = false, osStarted = false;
    std::condition_variable cv;
    Value *aBase = nullptr, *aTop = nullptr, *aEnd = nullptr; std::vector<Method*> cs; int depth = 0, noPre = 0;   // contexto salvo
    int64_t wakeAt = 0; Obj* on = nullptr; uint64_t waitSeq = 0;
    bool notified = false, interrupted = false, permit = false;
    std::function<void()> body;
};
struct ExcDef { const char* name; const char* super; };
const ExcDef EXC[] = {
    {"java/lang/Throwable", "java/lang/Object"}, {"java/lang/Exception", "java/lang/Throwable"}, {"java/lang/Error", "java/lang/Throwable"},
    {"java/lang/RuntimeException", "java/lang/Exception"}, {"java/lang/IllegalArgumentException", "java/lang/RuntimeException"},
    {"java/lang/IllegalStateException", "java/lang/RuntimeException"}, {"java/util/regex/PatternSyntaxException", "java/lang/IllegalArgumentException"}, {"java/lang/NumberFormatException", "java/lang/IllegalArgumentException"},
    {"java/lang/NullPointerException", "java/lang/RuntimeException"}, {"java/lang/ClassCastException", "java/lang/RuntimeException"},
    {"java/lang/ArithmeticException", "java/lang/RuntimeException"}, {"java/lang/IndexOutOfBoundsException", "java/lang/RuntimeException"},
    {"java/lang/ArrayIndexOutOfBoundsException", "java/lang/IndexOutOfBoundsException"}, {"java/lang/StringIndexOutOfBoundsException", "java/lang/IndexOutOfBoundsException"},
    {"java/lang/NegativeArraySizeException", "java/lang/RuntimeException"}, {"java/lang/UnsupportedOperationException", "java/lang/RuntimeException"},
    {"java/lang/SecurityException", "java/lang/RuntimeException"}, {"java/lang/ArrayStoreException", "java/lang/RuntimeException"},
    {"javax/imageio/IIOException", "java/io/IOException"}, {"java/awt/image/RasterFormatException", "java/lang/RuntimeException"},
    {"java/nio/BufferUnderflowException", "java/lang/RuntimeException"}, {"java/nio/BufferOverflowException", "java/lang/RuntimeException"},
    {"java/nio/ReadOnlyBufferException", "java/lang/UnsupportedOperationException"}, {"java/nio/InvalidMarkException", "java/lang/IllegalStateException"},
    {"java/util/ConcurrentModificationException", "java/lang/RuntimeException"}, {"java/util/NoSuchElementException", "java/lang/RuntimeException"},
    {"java/util/MissingFormatArgumentException", "java/lang/IllegalArgumentException"},
    {"java/security/GeneralSecurityException", "java/lang/Exception"}, {"java/security/NoSuchAlgorithmException", "java/security/GeneralSecurityException"},
    {"java/security/spec/InvalidKeySpecException", "java/security/GeneralSecurityException"}, {"java/security/InvalidKeyException", "java/security/GeneralSecurityException"}, {"java/security/InvalidParameterException", "java/lang/IllegalArgumentException"},
    {"java/nio/charset/UnsupportedCharsetException", "java/lang/IllegalArgumentException"}, {"java/nio/charset/IllegalCharsetNameException", "java/lang/IllegalArgumentException"},
    {"java/lang/InterruptedException", "java/lang/Exception"}, {"java/util/concurrent/ExecutionException", "java/lang/Exception"}, {"java/util/concurrent/TimeoutException", "java/lang/Exception"}, {"java/util/concurrent/CancellationException", "java/lang/IllegalStateException"}, {"java/util/concurrent/RejectedExecutionException", "java/lang/RuntimeException"}, {"java/lang/IllegalMonitorStateException", "java/lang/RuntimeException"}, {"java/lang/IllegalThreadStateException", "java/lang/IllegalArgumentException"}, {"java/util/concurrent/BrokenBarrierException", "java/lang/Exception"}, {"java/lang/CloneNotSupportedException", "java/lang/Exception"},
    {"java/lang/ReflectiveOperationException", "java/lang/Exception"}, {"java/lang/ClassNotFoundException", "java/lang/ReflectiveOperationException"},
    {"java/lang/NoSuchMethodException", "java/lang/ReflectiveOperationException"}, {"java/lang/IllegalAccessException", "java/lang/ReflectiveOperationException"},
    {"java/lang/InstantiationException", "java/lang/ReflectiveOperationException"}, {"java/lang/reflect/InvocationTargetException", "java/lang/ReflectiveOperationException"}, {"java/lang/NoSuchFieldException", "java/lang/ReflectiveOperationException"},
    {"java/io/IOException", "java/lang/Exception"}, {"java/io/EOFException", "java/io/IOException"}, {"java/text/ParseException", "java/lang/Exception"}, {"java/io/UTFDataFormatException", "java/io/IOException"}, {"java/util/zip/ZipException", "java/io/IOException"}, {"java/util/zip/DataFormatException", "java/lang/Exception"}, {"java/io/FileNotFoundException", "java/io/IOException"}, {"java/io/UnsupportedEncodingException", "java/io/IOException"},
    {"java/lang/LinkageError", "java/lang/Error"}, {"java/lang/NoClassDefFoundError", "java/lang/LinkageError"}, {"java/lang/UnsatisfiedLinkError", "java/lang/LinkageError"},
    {"java/lang/VirtualMachineError", "java/lang/Error"}, {"java/lang/StackOverflowError", "java/lang/VirtualMachineError"},
    {"java/lang/OutOfMemoryError", "java/lang/VirtualMachineError"}, {"java/lang/AssertionError", "java/lang/Error"},
    {"java/io/InterruptedIOException", "java/io/IOException"}, {"java/net/SocketException", "java/io/IOException"}, {"java/net/ConnectException", "java/net/SocketException"},
    {"java/net/BindException", "java/net/SocketException"}, {"java/net/NoRouteToHostException", "java/net/SocketException"}, {"java/net/PortUnreachableException", "java/net/SocketException"},
    {"java/net/SocketTimeoutException", "java/io/InterruptedIOException"}, {"java/net/UnknownHostException", "java/io/IOException"}, {"java/net/MalformedURLException", "java/io/IOException"},
    {"java/nio/channels/ClosedChannelException", "java/io/IOException"}, {"java/nio/channels/AsynchronousCloseException", "java/nio/channels/ClosedChannelException"},
    {"java/nio/channels/ClosedByInterruptException", "java/nio/channels/AsynchronousCloseException"}, {"java/nio/channels/NotYetConnectedException", "java/lang/IllegalStateException"},
    {"java/nio/channels/NotYetBoundException", "java/lang/IllegalStateException"}, {"java/nio/channels/AlreadyConnectedException", "java/lang/IllegalStateException"},
    {"java/nio/channels/ConnectionPendingException", "java/lang/IllegalStateException"}, {"java/nio/channels/UnresolvedAddressException", "java/lang/IllegalArgumentException"},
    {"java/nio/channels/IllegalBlockingModeException", "java/lang/IllegalStateException"}, {"java/nio/channels/CancelledKeyException", "java/lang/IllegalStateException"},
};
const char* excSuper(const std::string& n) { for (auto& e : EXC) if (n == e.name) return e.super; return nullptr; }
const char* excFull(const std::string& simple) {
    for (auto& e : EXC) { std::string f = e.name; size_t p = f.rfind('/'); if (f.compare(p + 1, std::string::npos, simple) == 0) return e.name; }
    return nullptr;
}

struct Reader {
    const uint8_t* d; size_t n, p = 0;
    uint8_t u1() { if (p + 1 > n) die("classe truncada"); return d[p++]; }
    uint16_t u2() { uint16_t a = u1(); return (a << 8) | u1(); }
    uint32_t u4() { uint32_t a = u2(); return (a << 16) | u2(); }
};

std::string fmtD(double d, bool isFloat = false) {
    if (std::isnan(d)) return "NaN";
    if (std::isinf(d)) return d > 0 ? "Infinity" : "-Infinity";
    char buf[64];
    if (d == std::floor(d) && std::fabs(d) < 1e7) { snprintf(buf, sizeof buf, "%.1f", d); return buf; }
    for (int pr = 1; pr <= 17; pr++) {
        snprintf(buf, sizeof buf, "%.*g", pr, d);
        if (isFloat ? ((float)strtod(buf, nullptr) == (float)d) : (strtod(buf, nullptr) == d)) break;
    }
    std::string s = buf;
    size_t e = s.find('e');
    if (e != std::string::npos) {
        std::string m = s.substr(0, e), x = s.substr(e + 1);
        if (m.find('.') == std::string::npos) m += ".0";
        bool neg = !x.empty() && x[0] == '-'; size_t k = (x[0] == '-' || x[0] == '+') ? 1 : 0;
        while (k + 1 < x.size() && x[k] == '0') k++;
        return m + "E" + (neg ? "-" : "") + x.substr(k);
    }
    if (s.find('.') == std::string::npos) s += ".0";
    return s;
}
int32_t d2i(double d) { if (std::isnan(d)) return 0; if (d >= 2147483647.0) return INT_MAX; if (d <= -2147483648.0) return INT_MIN; return (int32_t)d; }
int64_t d2l(double d) { if (std::isnan(d)) return 0; if (d >= 9.2233720368547758e18) return INT64_MAX; if (d <= -9.2233720368547758e18) return INT64_MIN; return (int64_t)d; }
void utf8Append(std::string& s, uint32_t c) {
    if (c < 0x80) s += (char)c;
    else if (c < 0x800) { s += (char)(0xC0 | (c >> 6)); s += (char)(0x80 | (c & 63)); }
    else { s += (char)(0xE0 | (c >> 12)); s += (char)(0x80 | ((c >> 6) & 63)); s += (char)(0x80 | (c & 63)); }
}

// Strings Java = UTF-16. Guardamos UTF-8 (modificado: pares substitutos como 2x3 bytes);
// índices/length/charAt devem contar unidades de 16 bits. ASCII puro tem caminho rápido.
static bool isAscii(const std::string& s) { for (unsigned char c : s) if (c >= 0x80) return false; return true; }
static std::vector<uint16_t> u16(const std::string& s) {
    std::vector<uint16_t> r; r.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        unsigned char c = s[i]; uint32_t cp; int n;
        if (c < 0x80) { cp = c; n = 1; }
        else if ((c & 0xE0) == 0xC0 && i + 1 < s.size()) { cp = ((c & 0x1F) << 6) | (s[i + 1] & 63); n = 2; }
        else if ((c & 0xF0) == 0xE0 && i + 2 < s.size()) { cp = ((c & 0x0F) << 12) | ((s[i + 1] & 63) << 6) | (s[i + 2] & 63); n = 3; }
        else if ((c & 0xF8) == 0xF0 && i + 3 < s.size()) { cp = ((c & 0x07) << 18) | ((s[i + 1] & 63) << 12) | ((s[i + 2] & 63) << 6) | (s[i + 3] & 63); n = 4; }
        else { cp = c; n = 1; }
        if (cp >= 0x10000) { cp -= 0x10000; r.push_back((uint16_t)(0xD800 + (cp >> 10))); r.push_back((uint16_t)(0xDC00 + (cp & 0x3FF))); }
        else r.push_back((uint16_t)cp);
        i += n;
    }
    return r;
}
static std::string fromU16(const uint16_t* p, size_t n) { std::string s; for (size_t i = 0; i < n; i++) utf8Append(s, p[i]); return s; }
static std::string fromU16(const std::vector<uint16_t>& v) { return fromU16(v.data(), v.size()); }
static int u16len(const std::string& s) { return isAscii(s) ? (int)s.size() : (int)u16(s).size(); }
static int u16find(const std::vector<uint16_t>& h, const std::vector<uint16_t>& n, size_t from) {
    if (n.size() > h.size()) return -1;
    for (size_t i = from; i + n.size() <= h.size(); i++) if (std::equal(n.begin(), n.end(), h.begin() + i)) return (int)i;
    return -1;
}
static int u16rfind(const std::vector<uint16_t>& h, const std::vector<uint16_t>& n, long from) {
    if (n.size() > h.size()) return -1;
    long st = std::min<long>(from, (long)(h.size() - n.size()));
    for (long i = st; i >= 0; i--) if (std::equal(n.begin(), n.end(), h.begin() + i)) return (int)i;
    return -1;
}
static int32_t strHash(const std::string& s) { int32_t h = 0; if (isAscii(s)) { for (unsigned char ch : s) h = (int32_t)((uint32_t)h * 31u + ch); } else for (uint16_t ch : u16(s)) h = (int32_t)((uint32_t)h * 31u + ch); return h; }

// ---------------------------------------------------------------- VM
struct Vm {
    std::vector<Method*> cs;                      // pilha de chamadas (para diagnóstico)
    std::string lastTrace;
    std::map<std::string, int> missingSeen; int missingCalls = 0;   // modo tolerante: o que faltou implementar
    std::string currentTrace() {
        std::string t; size_t n = cs.size(), from = n > 14 ? n - 14 : 0;
        for (size_t i = n; i-- > from;) t += "    em " + cs[i]->cls->name + "." + cs[i]->name + cs[i]->desc + "\n";
        if (from > 0) t += "    ... (+" + std::to_string(from) + " quadros)\n";
        return t;
    }
    void captureFrames(Obj* o) {
        o->frames.clear(); size_t n = cs.size(), k = n;
        while (k > 0 && cs[k - 1]->name == "<init>" && subOf(cs[k - 1]->cls, "java/lang/Throwable")) k--;
        for (size_t i = k; i-- > 0 && o->frames.size() < 64;) o->frames.push_back(cs[i]);
    }
    Obj* makeSTE(const std::string& cn, const std::string& mn) {
        Obj* e = newObj(load("java/lang/StackTraceElement")); e->nk = N_DUMMY; e->s = dotted(cn); e->s2 = mn; return e;
    }
    // Método/campo do JDK que ainda não existe: anota, devolve 0/null e segue (até um limite).
    [[noreturn]] void soe() {   // StackOverflowError com amostra da pilha (para achar recursão infinita)
        fprintf(stderr, "[pilha] StackOverflowError na thread %s: %zu quadros; topo:\n%s", curThreadName().c_str(), cs.size(), currentTrace().c_str());
        die("StackOverflowError");
    }
    Value missing(const std::string& what, char retKind) {
        int seen = missingSeen[what]++;
        if (seen == 0) fprintf(stderr, "[faltando] %s  [thread %s]\n%s", what.c_str(), curThreadName().c_str(), currentTrace().c_str());
        if (seen >= 1000) die("método não implementado chamado em laço (1000x): " + what);
        if (++missingCalls > 4000) die("muitas chamadas a métodos não implementados (" + std::to_string(missingCalls) + ")");
        return defFor(retKind);
    }
    uint64_t ticks = 0; int beats = 0;
    std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now(), lastBeat = std::chrono::steady_clock::now();
    uint64_t glCalls = 0, lastTicks = 0, lastGl = 0;
    void heartbeat() {   // a cada ~5 s de execução mostra onde o interpretador está + perfil (ops/s, chamadas/s, métodos mais quentes)
        auto nw = std::chrono::steady_clock::now();
        if (nw - lastBeat < std::chrono::seconds(5)) return;
        double dt = std::chrono::duration<double>(nw - lastBeat).count();
        lastBeat = nw; if (++beats > 40) return;
        double sec = std::chrono::duration<double>(nw - t0).count();
        uint64_t calls = 0; std::vector<std::pair<uint64_t, Method*>> byOps, byCalls;
        for (auto& kv : classes) for (auto& mk : kv.second->methods) { Method* mm = mk.second.get(); if (mm->ops) byOps.push_back({mm->ops, mm}); if (mm->calls) byCalls.push_back({mm->calls, mm}); calls += mm->calls; }
        auto top = [&](std::vector<std::pair<uint64_t, Method*>>& v) { std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.first > b.first; }); std::string r; for (size_t k = 0; k < v.size() && k < 8; k++) r += "      " + std::to_string(v[k].first) + "  " + v[k].second->cls->name + "." + v[k].second->name + v[k].second->desc + "\n"; return r; };
        fprintf(stderr, "[batimento] %.0fs rodando; %.1f M ops/s, %.0f mil chamadas/s, %.0f mil chamadas GL/s; pilha atual:\n%s", sec, (ticks - lastTicks) / dt / 1e6, calls / dt / 1e3, (glCalls - lastGl) / dt / 1e3, currentTrace().c_str());
        fprintf(stderr, "    [perfil] métodos com mais instruções (desde o último batimento):\n%s    [perfil] métodos mais chamados:\n%s", top(byOps).c_str(), top(byCalls).c_str()); fflush(stderr);
        { std::vector<std::pair<uint32_t, const Ref*>> nv; uint64_t tot = 0;
          for (auto& kv : classes) for (auto& rf : kv.second->refs) if (rf.second.nc) { nv.push_back({rf.second.nc, &rf.second}); tot += rf.second.nc; rf.second.nc = 0; }
          std::sort(nv.begin(), nv.end(), [](auto& x, auto& y) { return x.first > y.first; });
          fprintf(stderr, "    [perfil] chamadas a nativos do JDK: %.0f mil/s; mais frequentes:\n", tot / dt / 1e3);
          for (size_t k = 0; k < nv.size() && k < 8; k++) fprintf(stderr, "      %u  %s.%s%s%s\n", nv[k].first, nv[k].second->cls.c_str(), nv[k].second->name.c_str(), nv[k].second->desc.c_str(), nv[k].second->fn > 1 ? " [atalho]" : ""); }
        { long pg = 0, rss = 0; if (FILE* f = fopen("/proc/self/statm", "r")) { if (fscanf(f, "%ld %ld", &pg, &rss) != 2) rss = 0; fclose(f); }
          fprintf(stderr, "    [memória] RSS %.0f MB; %zu objetos Java vivos (sem GC)\n", rss * 4096.0 / 1048576.0, heap.size()); }
        dumpThreads();
        lastTicks = ticks; lastGl = glCalls;
        for (auto& kv : classes) for (auto& mk : kv.second->methods) { mk.second->ops = 0; mk.second->calls = 0; }
    }
    Zip zip;                                      // jar principal
    std::vector<std::unique_ptr<Zip>> libs;       // demais jars do classpath (libs/)
    bool hasEntry(const std::string& n) { if (zip.ents.count(n)) return true; for (auto& l : libs) if (l->ents.count(n)) return true; return false; }
    bool readEntry(const std::string& n, std::vector<uint8_t>& out) {
        if (zip.ents.count(n)) return zip.read(n, out);
        for (auto& l : libs) if (l->ents.count(n)) return l->read(n, out);
        return false;
    }
    std::unordered_map<std::string, std::unique_ptr<Class>> classes;
    std::vector<std::unique_ptr<Obj>> heap;
    std::unordered_map<std::string, Obj*> interned;
    Obj* sysOut = nullptr; Obj* sysErr = nullptr;
    int depth = 0;

    Obj* newObj(Class* c) {
        heap.emplace_back(new Obj()); Obj* o = heap.back().get(); o->cls = c;
        if (c) o->f = c->defaults;
        return o;
    }
    Obj* newStr(const std::string& s) { Obj* o = newObj(load("java/lang/String")); o->isStr = true; o->s = s; return o; }
    Obj* intern(const std::string& s) { auto it = interned.find(s); if (it != interned.end()) return it->second; return interned[s] = newStr(s); }
    Obj* newArr(char type, int n) {
        if (n < 0) die("NegativeArraySizeException");
        Obj* o = newObj(load("java/lang/Object")); o->isArr = true; o->s = std::string(1, type);
        o->arr.assign(n, defFor(type)); return o;
    }

    // ---- carregamento de classes
    Class* load(const std::string& name) {
        auto it = classes.find(name); if (it != classes.end()) return it->second.get();
        std::unique_ptr<Class> up(new Class()); Class* c = up.get(); c->name = name;
        if (name == "java/lang/Object") { c->native = true; classes[name] = std::move(up); return c; }
        std::vector<uint8_t> data;
        if (!readEntry(name + ".class", data)) {
            if (name.rfind("java/", 0) == 0 || name.rfind("javax/", 0) == 0 || name.rfind("sun/", 0) == 0 || name.rfind("jdk/", 0) == 0) {
                c->native = true; classes[name] = std::move(up);
                if (nativeIsIface(name)) c->access = 0x601;   // public interface abstract
                c->sig = nativeSig(name);
                const char* sup = excSuper(name); std::vector<std::string> hs;
                if (!sup && nativeHier(name, hs)) { c->super = load(hs[0]); for (size_t k = 1; k < hs.size(); k++) c->ifaces.push_back(load(hs[k])); }
                else c->super = load(sup ? sup : "java/lang/Object");
                return c;
            }
            die("NoClassDefFoundError: " + name);
        }
        classes[name] = std::move(up);
        parseClass(c, data);
        return c;
    }
    void parseClass(Class* c, const std::vector<uint8_t>& data) {
        Reader r{data.data(), data.size()};
        if (r.u4() != 0xCAFEBABE) die("não é um .class: " + c->name);
        r.u2(); r.u2();
        uint16_t n = r.u2(); c->cp.resize(n);
        for (uint16_t i = 1; i < n; i++) {
            CpEntry& e = c->cp[i]; e.tag = r.u1();
            switch (e.tag) {
                case 1: { uint16_t l = r.u2(); e.s.resize(l); for (uint16_t k = 0; k < l; k++) e.s[k] = (char)r.u1(); break; }
                case 3: e.i = (int32_t)r.u4(); break;
                case 4: { uint32_t b = r.u4(); memcpy(&e.f, &b, 4); break; }
                case 5: { uint64_t h = r.u4(); uint64_t l = r.u4(); e.j = (int64_t)((h << 32) | l); i++; break; }
                case 6: { uint64_t h = r.u4(); uint64_t l = r.u4(); uint64_t b = (h << 32) | l; memcpy(&e.d, &b, 8); i++; break; }
                case 7: case 8: case 16: case 19: case 20: e.a = r.u2(); break;
                case 9: case 10: case 11: case 12: case 17: case 18: e.a = r.u2(); e.b = r.u2(); break;
                case 15: r.u1(); e.a = r.u2(); break;
                default: die("constante inválida no pool");
            }
        }
        c->access = r.u2();                       // access
        r.u2();                                   // this
        uint16_t sup = r.u2();
        if (sup) c->superName = cpClass(c, sup);
        uint16_t ni = r.u2(); std::vector<std::string> inames;
        for (uint16_t k = 0; k < ni; k++) inames.push_back(cpClass(c, r.u2()));
        c->super = c->superName.empty() ? nullptr : load(c->superName);
        if (c->super) { c->slot = c->super->slot; c->defaults = c->super->defaults; }
        for (auto& in : inames) c->ifaces.push_back(load(in));
        uint16_t nf = r.u2();
        for (uint16_t k = 0; k < nf; k++) {
            uint16_t acc = r.u2(); std::string fn = c->cp[r.u2()].s, fd = c->cp[r.u2()].s;
            uint16_t cv = 0; std::string fsig; { uint16_t na = r.u2(); for (uint16_t q = 0; q < na; q++) { uint16_t an = r.u2(); uint32_t l = r.u4(); if (l == 2 && c->cp[an].s == "ConstantValue") cv = r.u2(); else if (l == 2 && c->cp[an].s == "Signature") fsig = c->cp[r.u2()].s; else r.p += l; } }
            c->fields.push_back({fn, fd, acc, fsig});
            if (acc & 8) { c->statics[fn] = defFor(fd[0]); if (cv) c->statics[fn] = pushConst(c, cv); }
            else { c->slot[fn] = c->ownSlot[fn] = (int)c->defaults.size(); c->defaults.push_back(defFor(fd[0])); }
        }
        uint16_t nm = r.u2();
        for (uint16_t k = 0; k < nm; k++) {
            std::unique_ptr<Method> m(new Method()); m->cls = c; m->access = r.u2();
            m->name = c->cp[r.u2()].s; m->desc = c->cp[r.u2()].s; parseDesc(m->desc, m->args, m->ret);
            uint16_t na = r.u2();
            for (uint16_t a = 0; a < na; a++) {
                std::string an = c->cp[r.u2()].s; uint32_t len = r.u4(); size_t end = r.p + len;
                if (an == "Code") {
                    m->maxStack = r.u2(); m->maxLocals = r.u2(); uint32_t cl = r.u4();
                    m->code.assign(r.d + r.p, r.d + r.p + cl); r.p += cl;
                    uint16_t ne = r.u2();
                    for (uint16_t k2 = 0; k2 < ne; k2++) {
                        Handler h; h.start = r.u2(); h.end = r.u2(); h.target = r.u2(); uint16_t ct = r.u2();
                        h.type = ct ? cpClass(c, ct) : ""; m->handlers.push_back(h);
                    }
                }
                r.p = end;
            }
            c->methods[m->name + m->desc] = std::move(m);
        }
        if (c->name == "net/minecraft/server/MinecraftServer") patchSpawnPreload(c);
        if (c->name == "mt") patchSpawnSearch(c);
        { uint16_t na = r.u2(); for (uint16_t q = 0; q < na; q++) { uint16_t an = r.u2(); uint32_t l = r.u4(); if (l == 2 && c->cp[an].s == "Signature") c->sig = c->cp[r.u2()].s; else if (c->cp[an].s == "RuntimeVisibleAnnotations") { size_t end = r.p + l; annParse(c, r, end); r.p = end; } else r.p += l; } }
    }
    void skipAttrs(Reader& r) { uint16_t n = r.u2(); for (uint16_t i = 0; i < n; i++) { r.u2(); uint32_t l = r.u4(); r.p += l; } }
    std::string cpClass(Class* c, uint16_t idx) { return c->cp[c->cp[idx].a].s; }
    Class* clsAt(Class* c, uint16_t idx) {   // classe do índice do pool, com cache
        if (c->ccache.empty()) c->ccache.assign(c->cp.size(), nullptr);
        Class*& p = c->ccache[idx]; if (!p) p = load(cpClass(c, idx)); return p;
    }
    // pilha de operandos rápida: fatia de uma arena grande (sem malloc/checagem de capacidade por push)
    struct FStack {
        Value* b; Value* p;
        void push_back(const Value& v) { *p++ = v; }
        void pop_back() { --p; }
        Value& back() { return p[-1]; }
        size_t size() const { return (size_t)(p - b); }
        bool empty() const { return p == b; }
        Value& operator[](size_t i) { return b[i]; }
        void clear() { p = b; }
    };
    Value* arenaBase = nullptr; Value* arenaTop = nullptr; Value* arenaEnd = nullptr;
    struct FSGuard { Vm* vm; Value* save; ~FSGuard() { vm->arenaTop = save; } };
    void arenaInit() { if (!arenaBase) { size_t cap = (size_t)1 << 22; arenaBase = (Value*)malloc(cap * sizeof(Value)); if (!arenaBase) die("sem memória para a pilha"); arenaTop = arenaBase; arenaEnd = arenaBase + cap; } }
    bool fastOK(Method* m) { if (m->lw < 0) m->lw = lwjglHooked(m) ? 1 : 0; return m->lw == 0 && !m->code.empty(); }
    // chamada rápida: copia os argumentos direto da pilha de operandos do chamador para os locais do chamado
    Value callFast(Method* m, FStack& st, size_t n) {
        if (__builtin_expect(preemptOn, 0)) maybePreempt();
        if (++depth > 1800) { depth = 0; soe(); }
        struct G { int& d; std::vector<Method*>& c; ~G() { if (d > 0) --d; if (!c.empty()) c.pop_back(); } } g{depth, cs};
        cs.push_back(m); m->calls++;
        arenaInit();
        size_t nl = (size_t)m->maxLocals + 2;
        if (arenaTop + nl > arenaEnd) { depth = 0; soe(); }
        Value* L = arenaTop; FSGuard lg{this, arenaTop}; arenaTop += nl;
        Value* src = st.p - n; size_t li = 0, ai = 0;
        if (!m->isStatic()) L[li++] = src[ai++];
        for (char k : m->args) { L[li] = src[ai++]; li += (k == 'J' || k == 'D') ? 2 : 1; }
        for (size_t q = li; q < nl; q++) L[q] = Value();
        st.p -= n;
        return run(m, L);
    }
    // pool de vetores (evita malloc a cada chamada de método)
    std::vector<std::vector<Value>*> vpool;
    struct VBuf {
        Vm* vm; std::vector<Value>* v;
        VBuf(Vm* x, size_t n) : vm(x) { if (vm->vpool.empty()) v = new std::vector<Value>(); else { v = vm->vpool.back(); vm->vpool.pop_back(); } v->assign(n, Value()); }
        ~VBuf() { vm->vpool.push_back(v); }
    };

    Method* findMethod(Class* c, const std::string& key) {
        for (Class* k = c; k; k = k->super) {
            auto it = k->methods.find(key);
            if (it != k->methods.end() && (!it->second->code.empty() || (it->second->access & 0x100))) return it->second.get();
        }
        for (Class* k = c; k; k = k->super)
            for (Class* i : k->ifaces) if (Method* m = findMethod(i, key)) return m;
        return nullptr;
    }
    Value* findStatic(Class* c, const std::string& name) {
        for (Class* k = c; k; k = k->super) {
            auto it = k->statics.find(name); if (it != k->statics.end()) return &it->second;
            for (Class* i : k->ifaces) if (Value* v = findStatic(i, name)) return v;
        }
        return nullptr;
    }
    bool subOf(Class* c, const std::string& name) {
        for (Class* k = c; k; k = k->super) {
            if (k->name == name) return true;
            for (Class* i : k->ifaces) if (subOf(i, name)) return true;
        }
        return false;
    }
    bool nativeInst(Obj* o, const std::string& n) {
        static const char* LIST[] = {"java/util/List","java/util/Collection","java/lang/Iterable","java/util/ArrayList","java/util/LinkedList","java/util/Vector","java/util/Deque","java/util/Queue","java/util/RandomAccess","java/util/concurrent/ConcurrentLinkedQueue","java/util/concurrent/ConcurrentLinkedDeque","java/util/concurrent/LinkedBlockingQueue","java/util/concurrent/LinkedBlockingDeque","java/util/concurrent/ArrayBlockingQueue","java/util/concurrent/BlockingQueue","java/util/concurrent/CopyOnWriteArrayList","java/util/PriorityQueue","java/util/concurrent/PriorityBlockingQueue","java/util/AbstractQueue","java/util/AbstractCollection"};
        static const char* SET[] = {"java/util/Set","java/util/Collection","java/lang/Iterable","java/util/HashSet","java/util/LinkedHashSet","java/util/TreeSet"};
        static const char* MAP[] = {"java/util/Map","java/util/HashMap","java/util/LinkedHashMap","java/util/TreeMap","java/util/AbstractMap","java/util/concurrent/ConcurrentHashMap","java/util/Hashtable","java/util/Properties"};
        if (o->nk == N_LIST) { for (auto x : LIST) if (n == x) return true; }
        if (o->nk == N_SET) { for (auto x : SET) if (n == x) return true; }
        if (o->nk == N_MAP) { for (auto x : MAP) if (n == x) return true; }
        if (o->nk == N_BUF) return n == o->cls->name || n == "java/nio/Buffer" || n == "java/lang/Comparable";
        if (o->nk == N_BOX) return n == o->cls->name || n == "java/lang/Number" || n == "java/lang/Comparable";
        if (o->nk == N_ITER) return n == "java/util/Iterator" || n == "java/util/Enumeration" || n == "java/util/StringTokenizer";
        if (o->nk == N_IN) { if (n == o->cls->name || n == "java/io/Closeable" || n == "java/lang/AutoCloseable") return true; if (n == (o->mode == 1 ? "java/io/Reader" : "java/io/InputStream")) return true; return n == "java/io/DataInput" && o->cls->name == "java/io/DataInputStream"; }
        if (o->nk == N_OUT) { if (n == o->cls->name || n == "java/io/Closeable" || n == "java/io/Flushable" || n == "java/lang/AutoCloseable") return true; if (o->mode == 1) return n == "java/io/Writer" || n == "java/lang/Appendable"; return n == "java/io/OutputStream" || n == "java/io/FilterOutputStream" || (n == "java/io/DataOutput" && o->cls->name == "java/io/DataOutputStream") || (n == "java/lang/Appendable" && o->cls->name == "java/io/PrintStream"); }
        if (o->nk == N_ATOM) return n == o->cls->name || (o->bt != 'Z' && o->bt != 'L' && n == "java/lang/Number");
        if (o->nk == N_DUMMY && (timeInst(o, n) || gtInst(o, n))) return true;
        if (isNativeCmp(o) && (n == "java/util/Comparator" || n == "java/io/Serializable")) return true;
        if (o->nk == N_CONC) return n == o->cls->name || n == o->s2;
        if (o->nk == N_CLASS) return n == "java/lang/Class" || n == "java/lang/reflect/Type" || n == "java/lang/reflect/GenericDeclaration" || n == "java/lang/reflect/AnnotatedElement";
        if (o->nk == N_FILE) return n == "java/io/File" || n == "java/lang/Comparable";
        if (o->nk == N_METHOD) return n == "java/lang/reflect/Method" || n == "java/lang/reflect/AccessibleObject" || n == "java/lang/reflect/Member";
        if (o->nk == N_CTOR) return n == "java/lang/reflect/Constructor" || n == "java/lang/reflect/AccessibleObject" || n == "java/lang/reflect/Member";
        return false;
    }
    bool instOf(Obj* o, const std::string& name) {
        if (!o) return false;
        if (name == "java/lang/Object") return true;
        if (o->isStr) return name == "java/lang/String" || name == "java/lang/CharSequence" || name == "java/lang/Comparable";
        if (o->isSB) return name == "java/lang/StringBuilder" || name == "java/lang/CharSequence";
        if (o->isArr) return name[0] == '[';
        if (o->nk && nativeInst(o, name)) return true;
        return o->cls && subOf(o->cls, name);
    }
    void ensureInit(Class* c) {
        if (c->init) return;
        c->init = 1;
        if (c->super) ensureInit(c->super);
        auto it = c->methods.find("<clinit>()V");
        if (it != c->methods.end()) { std::vector<Value> a; call(it->second.get(), a); }
        c->init = 2;
    }

    Ref& ref(Class* c, uint16_t idx, bool isMethod) {
        if (c->refv.empty()) c->refv.assign(c->cp.size(), nullptr);
        if (Ref* p = c->refv[idx]) return *p;
        const CpEntry& e = c->cp[idx]; const CpEntry& nt = c->cp[e.b];
        Ref r; r.cls = cpClass(c, e.a); r.name = c->cp[nt.a].s; r.desc = c->cp[nt.b].s; r.key = r.name + r.desc;
        if (isMethod) parseDesc(r.desc, r.args, r.ret);
        Ref& ref2 = c->refs[idx] = r; c->refv[idx] = &ref2; return ref2;
    }

    // ---- exceções, strings, conversões
    std::map<std::string, std::string> props; bool propsInit = false;
    std::unordered_map<std::string, Obj*> classObjs;
    std::unordered_map<int64_t, Obj*> boxCache[2];
    Obj* dummyThread = nullptr; Obj* dummyLoader = nullptr; Obj* dummyRuntime = nullptr; Obj* dummyLocale = nullptr;

    static std::string dotted(std::string n) { for (auto& ch : n) if (ch == '/') ch = '.'; return n; }
    int excDiag = 0;
    void diagExc(Obj* o) {   // [exc] mostra as primeiras exceções lançadas (acha a causa original quando o jogo a engole)
        if (!o || excDiag >= 60) return; excDiag++;
        fprintf(stderr, "[exc] %s%s%s | em %s\n", o->cls ? o->cls->name.c_str() : "?", o->hasMsg ? ": " : "", o->hasMsg ? o->s.c_str() : "",
                cs.empty() ? "?" : (cs.back()->cls->name + "." + cs.back()->name + cs.back()->desc).c_str());
    }
    Obj* makeEx(const std::string& cls, const std::string& msg, bool has) { Obj* o = newObj(load(cls)); o->s = msg; o->hasMsg = has; o->trace = currentTrace(); captureFrames(o); diagExc(o); return o; }
    [[noreturn]] void jthrow(const std::string& cls, const std::string& msg) { throw ThrowEx{makeEx(cls, msg, true)}; }
    Obj* convertError(const VmError& e) {          // erros internos com nome de exceção viram exceções Java capturáveis
        size_t c = e.msg.find(':'); std::string head = c == std::string::npos ? e.msg : e.msg.substr(0, c);
        const char* full = excFull(head); if (!full) return nullptr;
        std::string m = c == std::string::npos ? "" : e.msg.substr(c + 1);
        while (!m.empty() && m[0] == ' ') m.erase(0, 1);
        return makeEx(full, m, c != std::string::npos);
    }
    bool dispatch(Method* m, size_t op_pc, Obj* ex, FStack& st, size_t& pc) {
        for (auto& h : m->handlers)
            if (op_pc >= h.start && op_pc < h.end && (h.type.empty() || instOf(ex, h.type))) {
                st.clear(); st.push_back(VA(ex)); pc = h.target; return true;
            }
        return false;
    }
    bool isThrowable(Obj* o) { return o && o->cls && subOf(o->cls, "java/lang/Throwable"); }
    bool isEnum(Obj* o) { return o && o->cls && subOf(o->cls, "java/lang/Enum"); }
    Value msgOf(Obj* o) {
        Method* m = findMethod(o->cls, "getMessage()Ljava/lang/String;");
        if (m) { std::vector<Value> a{VA(o)}; return call(m, a); }
        return VA(o->hasMsg ? newStr(o->s) : nullptr);
    }
    std::string throwableStr(Obj* o) {
        Value m = msgOf(o); std::string n = dotted(o->cls->name);
        return m.a ? n + ": " + m.a->s : n;
    }
    const std::string& S(const Value& v) { if (!v.a) jthrow("java/lang/NullPointerException", ""); return v.a->s; }

    // ---- caixas (Integer, Long, ...)
    static const char* boxName(char bt) {
        switch (bt) { case 'I': return "java/lang/Integer"; case 'J': return "java/lang/Long"; case 'S': return "java/lang/Short"; case 'B': return "java/lang/Byte";
                      case 'F': return "java/lang/Float"; case 'D': return "java/lang/Double"; case 'Z': return "java/lang/Boolean"; default: return "java/lang/Character"; }
    }
    Obj* box(char bt, Value v) {
        bool small = (bt == 'I' || bt == 'J' || bt == 'S' || bt == 'B' || bt == 'C' || bt == 'Z');
        int64_t key = bt == 'J' ? v.j : v.i;
        if (small && key >= -128 && key <= 127) {
            auto& cache = boxCache[0]; int64_t ck = key + 1000 * (int64_t)(unsigned char)bt;
            auto it = cache.find(ck); if (it != cache.end()) return it->second;
            Obj* o = newObj(load(boxName(bt))); o->nk = N_BOX; o->bt = bt; o->bv = v; return cache[ck] = o;
        }
        Obj* o = newObj(load(boxName(bt))); o->nk = N_BOX; o->bt = bt; o->bv = v; return o;
    }
    double bnum(Obj* o) { switch (o->bt) { case 'J': return (double)o->bv.j; case 'F': return o->bv.f; case 'D': return o->bv.d; default: return o->bv.i; } }
    int64_t bint(Obj* o) { switch (o->bt) { case 'J': return o->bv.j; case 'F': return d2l(o->bv.f); case 'D': return d2l(o->bv.d); default: return o->bv.i; } }

    std::string conv(const Value& v, char dc) {
        char b[64];
        switch (dc) {
            case 'Z': return v.i ? "true" : "false";
            case 'C': { std::string s; utf8Append(s, (uint16_t)v.i); return s; }
            case 'J': snprintf(b, sizeof b, "%lld", (long long)v.j); return b;
            case 'F': return fmtD(v.f, true);
            case 'D': return fmtD(v.d);
            case 'L': return objToString(v.a);
            case '[': {
                if (v.a && v.a->isArr && v.a->s == "C") { std::string s; for (auto& e : v.a->arr) utf8Append(s, (uint16_t)e.i); return s; }
                return objToString(v.a);
            }
            default: snprintf(b, sizeof b, "%d", v.i); return b;
        }
    }
    std::string joinVals(const std::vector<Value>& v, Obj* self) {
        std::string r = "[";
        for (size_t i = 0; i < v.size(); i++) { if (i) r += ", "; r += (v[i].a == self) ? "(this Collection)" : objToString(v[i].a); }
        return r + "]";
    }
    std::vector<Value> mkeys(MapData& m) { std::vector<Value> r; for (size_t i = 0; i < m.keys.size(); i++) if (m.live[i]) r.push_back(m.keys[i]); return r; }
    std::vector<Value> mvals(MapData& m) { std::vector<Value> r; for (size_t i = 0; i < m.keys.size(); i++) if (m.live[i]) r.push_back(m.vals[i]); return r; }
    std::string objToString(Obj* o) {
        if (!o) return "null";
        if (o->isStr || o->isSB) return o->s;
        if (o->isArr) { char b[48]; snprintf(b, sizeof b, "[%s@%x", o->s.c_str(), (unsigned)(((uintptr_t)o) >> 4)); return b; }
        switch (o->nk) {
            case N_BOX: return conv(o->bv, (o->bt == 'S' || o->bt == 'B') ? 'I' : o->bt);
            case N_CLASS: if (o->mode == 1) return o->s; return (o->cls && !o->s.empty() && o->s[0] != '[' && load(o->s)->access & 0x200 ? "interface " : "class ") + dotted(o->s);
            case N_FILE: return o->s;
            case N_DUMMY: { std::string ts; if (timeToStr(o, ts) || gtToStr(o, ts) || fmtToStr(o, ts)) return ts; } if (o->cls && (o->cls->name == "java/nio/ByteOrder" || o->cls->name == "java/nio/charset/Charset" || o->cls->name == "java/net/Proxy$Type" || o->cls->name == "java/util/concurrent/TimeUnit" || o->cls->name == "java/util/logging/Level")) return o->s; if (o->cls && o->cls->name == "java/net/Proxy") return "DIRECT"; break;
            case N_FLD: { std::string m; if (o->pos & 1) m += "public "; if (o->pos & 2) m += "private "; if (o->pos & 4) m += "protected "; if (o->pos & 8) m += "static "; if (o->pos & 16) m += "final "; size_t i = 0; return m + dotted(tname(o->trace, i)) + " " + dotted(o->s) + "." + o->s2; }
            case N_PAT: if (o->cls && o->cls->name == "java/util/UUID") return o->s; if (o->cls && o->cls->name == "java/util/regex/Pattern") return o->s; break;
            case N_BUF: { Value r; std::vector<Value> aa{VA(o)}; if (bufMethod(o, "toString", "()Ljava/lang/String;", aa, r)) return r.a->s; break; }
            case N_OUT: if (o->mem) return outBytesOf(o); break;
            case N_ATOM: if (o->mode == 1) { Value r; std::vector<Value> aa{VA(o)}; if (atomArrMethod(o, "toString", "()Ljava/lang/String;", aa, r)) return r.a->s; break; } { Value r; std::vector<Value> aa{VA(o)}; if (atomMethod(o, "toString", "()Ljava/lang/String;", aa, r)) return r.a->s; break; }
            case N_LIST: return joinVals(o->arr, o);
            case N_SET: return joinVals(mkeys(*o->md), o);
            case N_MAP: {
                std::string r = "{"; bool first = true;
                for (size_t i = 0; i < o->md->keys.size(); i++) if (o->md->live[i]) {
                    if (!first) r += ", "; first = false;
                    r += objToString(o->md->keys[i].a) + "=" + objToString(o->md->vals[i].a);
                }
                return r + "}";
            }
            case N_ENTRY: return objToString(o->bv.a) + "=" + objToString(o->ev.a);
            default: break;
        }
        if (o->cls) {
            Method* m = findMethod(o->cls, "toString()Ljava/lang/String;");
            if (m) { std::vector<Value> a{VA(o)}; Value r = call(m, a); return r.a ? r.a->s : "null"; }
            if (isEnum(o)) return o->s;
            if (isThrowable(o)) return throwableStr(o);
        }
        char b[32]; snprintf(b, sizeof b, "@%x", (unsigned)(((uintptr_t)o) >> 4));
        return dotted(o->cls ? o->cls->name : "?") + b;
    }
    Obj* stream(int fd) {
        Obj*& o = fd == 2 ? sysErr : sysOut;
        if (!o) { o = newObj(load("java/io/PrintStream")); o->fd = fd; }
        return o;
    }
    Obj* classObj(const std::string& name) {
        auto it = classObjs.find(name); if (it != classObjs.end()) return it->second;
        Obj* o = newObj(load("java/lang/Class")); o->nk = N_CLASS; o->s = name;
        static const char* P[] = {"int", "long", "short", "byte", "char", "boolean", "float", "double", "void"};
        for (auto q : P) if (name == q) o->mode = 1;
        return classObjs[name] = o;
    }
    Obj* dummy(Obj*& slot, const char* cls) { if (!slot) { slot = newObj(load(cls)); slot->nk = N_DUMMY; } return slot; }

    // ---- hash / igualdade (chamam equals/hashCode dos objetos do jar)
    int32_t hashOf(const Value& v) {
        Obj* o = v.a; if (!o) return 0;
        if (o->isStr) return strHash(o->s);
        if (o->nk == N_PAT && o->cls && o->cls->name == "java/util/UUID") return strHash(o->s);
        if (o->nk == N_BOX) {
            switch (o->bt) {
                case 'J': { int64_t j = o->bv.j; return (int32_t)(j ^ (int64_t)((uint64_t)j >> 32)); }
                case 'Z': return o->bv.i ? 1231 : 1237;
                case 'D': { int64_t b; memcpy(&b, &o->bv.d, 8); return (int32_t)(b ^ (int64_t)((uint64_t)b >> 32)); }
                case 'F': { int32_t b; memcpy(&b, &o->bv.f, 4); return b; }
                default: return o->bv.i;
            }
        }
        if (o->nk == N_DUMMY) { int32_t th; if (timeHash(o, th) || gtHash(o, th)) return th; }
        if (o->nk == N_FILE) { int32_t h = 1234321; for (unsigned char ch : o->s) h = (int32_t)((uint32_t)h * 31u + ch); return h ^ 1234321; }
        if (o->nk == N_CLASS) { int32_t h = 7; for (unsigned char ch : o->s) h = (int32_t)((uint32_t)h * 31u + ch); return h; }
        if (o->cls && !o->isArr) { Method* m = findMethod(o->cls, "hashCode()I"); if (m) { std::vector<Value> a{v}; return call(m, a).i; } }
        return (int32_t)(((uintptr_t)o) >> 4);
    }
    bool eqv(const Value& x, const Value& y) {
        if (x.a == y.a) return true;
        if (!x.a || !y.a) return false;
        Obj *a = x.a, *b = y.a;
        if (a->isStr) return b->isStr && a->s == b->s;
        if (a->nk == N_PAT && a->cls && a->cls->name == "java/util/UUID") return b->nk == N_PAT && b->cls == a->cls && a->s == b->s;
        if (a->nk == N_BOX) return b->nk == N_BOX && a->bt == b->bt &&
            (a->bt == 'J' ? a->bv.j == b->bv.j : a->bt == 'F' ? a->bv.f == b->bv.f : a->bt == 'D' ? a->bv.d == b->bv.d : a->bv.i == b->bv.i);
        if (a->nk == N_DUMMY) { bool tr; if (timeEq(a, b, tr)) return tr; if (gtAny(a)) return gtEq(a, b); }
        if (a->nk == N_CLASS || a->nk == N_FILE) return b->nk == a->nk && a->s == b->s;
        if (a->cls && !a->isArr) { Method* m = findMethod(a->cls, "equals(Ljava/lang/Object;)Z"); if (m) { std::vector<Value> args{x, y}; return call(m, args).i != 0; } }
        return false;
    }
    int mfind(MapData& m, const Value& k) {
        if (m.tree) return treeFind(m, k);
        auto it = m.idx.find(hashOf(k)); if (it == m.idx.end()) return -1;
        for (int i : it->second) if (m.live[i] && eqv(m.keys[i], k)) return i;
        return -1;
    }
    bool mput(MapData& m, const Value& k, const Value& v, Value* old) {
        if (m.tree) return treePut(m, k, v, old);
        int i = mfind(m, k);
        if (i >= 0) { if (old) *old = m.vals[i]; m.vals[i] = v; return true; }
        m.keys.push_back(k); m.vals.push_back(v); m.live.push_back(1); m.idx[hashOf(k)].push_back((int)m.keys.size() - 1); m.count++;
        return false;
    }
    bool mremove(MapData& m, const Value& k, Value* old) {
        if (m.tree) return treeRemove(m, k, old);
        int i = mfind(m, k); if (i < 0) return false;
        if (old) *old = m.vals[i];
        m.live[i] = 0; auto& vec = m.idx[hashOf(k)]; vec.erase(std::find(vec.begin(), vec.end(), i)); m.count--;
        return true;
    }
    void mclear(MapData& m) { bool t = m.tree; Obj* c = m.cmp; m = MapData(); m.tree = t; m.cmp = c; }

    // ---- ordenação
    int cmpNat(const Value& x, const Value& y) {
        Obj *a = x.a, *b = y.a; if (!a || !b) jthrow("java/lang/NullPointerException", "");
        if (a->isStr) { auto x = u16(a->s), y = u16(b->s); size_t i = 0; while (i < x.size() && i < y.size() && x[i] == y[i]) i++; int c = i < x.size() && i < y.size() ? (int)x[i] - (int)y[i] : (int)x.size() - (int)y.size(); return c < 0 ? -1 : c > 0 ? 1 : 0; }
        if (a->nk == N_BOX) {
            if (a->bt == 'J') return a->bv.j < b->bv.j ? -1 : a->bv.j > b->bv.j ? 1 : 0;
            if (a->bt == 'F' || a->bt == 'D') { double p = bnum(a), q = bnum(b); return p < q ? -1 : p > q ? 1 : 0; }
            return a->bv.i < b->bv.i ? -1 : a->bv.i > b->bv.i ? 1 : 0;
        }
        Method* m = a->cls ? findMethod(a->cls, "compareTo(Ljava/lang/Object;)I") : nullptr;
        if (m) { std::vector<Value> args{x, y}; return call(m, args).i; }
        if (isEnum(a)) return a->pos - b->pos;
        jthrow("java/lang/ClassCastException", dotted(a->cls->name) + " cannot be cast to class java.lang.Comparable");
    }
    int cmpWith(Obj* cmp, const Value& x, const Value& y) {
        if (!cmp) return cmpNat(x, y);
        { int nr; if (nativeCmp(cmp, x, y, nr)) return nr; }
        Method* m = findMethod(cmp->cls, "compare(Ljava/lang/Object;Ljava/lang/Object;)I");
        if (!m) die("Comparator sem compare(Object,Object)");
        std::vector<Value> args{VA(cmp), x, y}; return call(m, args).i;
    }
    void sortVals(std::vector<Value>& v, Obj* cmp) {
        std::stable_sort(v.begin(), v.end(), [&](const Value& p, const Value& q) { return cmpWith(cmp, p, q) < 0; });
    }

    // ---- criação de coleções
    Obj* newList() { Obj* o = newObj(load("java/util/ArrayList")); o->nk = N_LIST; return o; }
    Obj* newSet() { Obj* o = newObj(load("java/util/HashSet")); o->nk = N_SET; o->md = std::make_shared<MapData>(); return o; }
    Obj* newMap() { Obj* o = newObj(load("java/util/HashMap")); o->nk = N_MAP; o->md = std::make_shared<MapData>(); return o; }
    Obj* newEntry(const Value& k, const Value& v) { Obj* o = newObj(load("java/util/Map$Entry")); o->nk = N_ENTRY; o->bv = k; o->ev = v; return o; }
    Obj* newIter(Obj* src, std::vector<Value> snap, int mode) {
        Obj* o = newObj(load("java/util/Iterator")); o->nk = N_ITER; o->src = src; o->mode = mode; o->arr = std::move(snap); return o;
    }
    std::vector<Value> elems(Obj* c) {
        if (!c) jthrow("java/lang/NullPointerException", "");
        if (c->nk == N_LIST || c->isArr) return c->arr;
        if (c->nk == N_SET || c->nk == N_MAP) return mkeys(*c->md);
        die("coleção não suportada: " + (c->cls ? c->cls->name : std::string("?")));
    }
    Obj* multiArr(const std::string& t, const std::vector<int>& sz, size_t lvl) {
        char e = t[lvl + 1]; Obj* arr = newArr((e == '[' || e == 'L') ? 'L' : e, sz[lvl]);
        if (e == '[' && lvl + 1 < sz.size()) for (auto& v : arr->arr) v = VA(multiArr(t, sz, lvl + 1));
        return arr;
    }
    Obj* arrOf(const std::vector<Value>& v, char type) { Obj* a = newArr(type, 0); a->arr = v; return a; }

    // ---- java.util.Random (algoritmo idêntico ao do Java: mundos e sorteios iguais)
    int32_t rnext(Obj* o, int bits) {
        int64_t seed = (int64_t)(((uint64_t)o->bv.j * 0x5DEECE66DULL + 0xBULL) & ((1ULL << 48) - 1));
        o->bv.j = seed; return (int32_t)(seed >> (48 - bits));
    }
    void rseed(Obj* o, int64_t s) { o->bv = VJ((int64_t)(((uint64_t)s ^ 0x5DEECE66DULL) & ((1ULL << 48) - 1))); o->mode = 0; }
    int32_t rnextInt(Obj* o, int32_t bound) {
        if (bound <= 0) jthrow("java/lang/IllegalArgumentException", "bound must be positive");
        int32_t r = rnext(o, 31), m = bound - 1;
        if ((bound & m) == 0) return (int32_t)(((int64_t)bound * (int64_t)r) >> 31);
        for (int32_t u = r; (int32_t)((uint32_t)u - (uint32_t)(r = u % bound) + (uint32_t)m) < 0; u = rnext(o, 31)) {}
        return r;
    }
    double rdouble(Obj* o) { return (double)(((int64_t)rnext(o, 26) << 27) + rnext(o, 27)) * (1.0 / (double)(1LL << 53)); }

    // ---- String.format
    static std::string addCommas(const std::string& s) {
        size_t st = (s[0] == '-' || s[0] == '+') ? 1 : 0, dot = s.find('.'); if (dot == std::string::npos) dot = s.size();
        std::string ip = s.substr(st, dot - st), r;
        for (size_t i = 0; i < ip.size(); i++) { if (i && (ip.size() - i) % 3 == 0) r += ','; r += ip[i]; }
        return s.substr(0, st) + r + s.substr(dot);
    }
    std::string jformat(const std::string& f, Obj* arr) {
        std::string out; size_t ai = 0;
        for (size_t i = 0; i < f.size(); i++) {
            if (f[i] != '%') { out += f[i]; continue; }
            i++; if (i >= f.size()) break;
            int argIdx = -1;   // %1$s: índice explícito do argumento (1 = primeiro)
            { size_t j = i; int v = 0; bool dig = false; while (j < f.size() && isdigit((unsigned char)f[j])) { v = v * 10 + (f[j] - '0'); j++; dig = true; }
              if (dig && j < f.size() && f[j] == '$') { argIdx = v; i = j + 1; } }
            std::string flags; while (i < f.size() && strchr("-+0, #(", f[i])) flags += f[i++];
            int width = -1, prec = -1;
            if (i < f.size() && isdigit((unsigned char)f[i])) { width = 0; while (isdigit((unsigned char)f[i])) width = width * 10 + (f[i++] - '0'); }
            if (i < f.size() && f[i] == '.') { i++; prec = 0; while (isdigit((unsigned char)f[i])) prec = prec * 10 + (f[i++] - '0'); }
            char c = f[i];
            if (c == '%') { out += '%'; continue; }
            if (c == 'n') { out += '\n'; continue; }
            if (argIdx > 0) { if (!arr || (size_t)argIdx > arr->arr.size()) jthrow("java/util/MissingFormatArgumentException", std::string("Format specifier '%") + std::to_string(argIdx) + "$" + c + "'"); }
            else if (!arr || ai >= arr->arr.size()) jthrow("java/util/MissingFormatArgumentException", std::string("Format specifier '%") + c + "'");
            Obj* o = argIdx > 0 ? arr->arr[(size_t)argIdx - 1].a : arr->arr[ai++].a; std::string body;
            bool left = flags.find('-') != std::string::npos, zero = flags.find('0') != std::string::npos,
                 plus = flags.find('+') != std::string::npos, comma = flags.find(',') != std::string::npos;
            switch (c) {
                case 'd': { int64_t v = (o && o->nk == N_BOX) ? bint(o) : 0; body = std::to_string(v); if (comma) body = addCommas(body); if (plus && v >= 0) body = "+" + body; break; }
                case 's': case 'S': body = objToString(o); if (prec >= 0 && (int)body.size() > prec) body.resize(prec);
                    if (c == 'S') for (auto& ch : body) ch = toupper(ch); break;
                case 'f': { double v = (o && o->nk == N_BOX) ? bnum(o) : 0; char b[512]; snprintf(b, sizeof b, "%.*f", prec < 0 ? 6 : prec, v); body = b;
                            if (comma) body = addCommas(body); if (plus && v >= 0) body = "+" + body; break; }
                case 'x': case 'X': { char b[32]; if (o && o->bt == 'J') snprintf(b, sizeof b, c == 'x' ? "%llx" : "%llX", (unsigned long long)o->bv.j);
                                      else snprintf(b, sizeof b, c == 'x' ? "%x" : "%X", (unsigned)(o ? o->bv.i : 0)); body = b; break; }
                case 'c': { std::string t; utf8Append(t, (uint16_t)(o ? o->bv.i : 0)); body = t; break; }
                case 'b': case 'B': body = (o && !(o->nk == N_BOX && o->bt == 'Z' && !o->bv.i)) ? "true" : "false"; break;
                default: die("IllegalArgumentException: formato %" + std::string(1, c) + " não suportado");
            }
            if (width > (int)body.size()) {
                size_t pad = width - body.size();
                if (left) body += std::string(pad, ' ');
                else if (zero && (c == 'd' || c == 'f' || c == 'x' || c == 'X')) { size_t sg = (!body.empty() && (body[0] == '-' || body[0] == '+')) ? 1 : 0; body.insert(sg, std::string(pad, '0')); }
                else body = std::string(pad, ' ') + body;
            }
            out += body;
        }
        return out;
    }
    // split simples: texto literal, "\\s+", "\\s", ou caractere escapado
    std::vector<std::string> jsplit(const std::string& s, const std::string& re, int limit) {
        std::vector<std::string> parts;
        auto isWs = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; };
        bool ws = (re == "\\s+" || re == "\\s" || re == "\\s*"), wsPlus = re == "\\s+";
        std::string lit = re;
        if (!ws) {
            std::string u; for (size_t i = 0; i < re.size(); i++) { if (re[i] == '\\' && i + 1 < re.size()) { u += re[++i]; continue; } if (strchr("[](){}*+?^$|.", re[i])) return rxSplit(s, re, limit); if (false) die("UnsupportedOperationException: regex não suportado em split: " + re); u += re[i]; }
            lit = u;
        }
        size_t pos = 0, i = 0;
        while (i <= s.size()) {
            if (limit > 0 && (int)parts.size() == limit - 1) break;
            size_t mlen = 0;
            if (ws) { if (i < s.size() && isWs(s[i])) { mlen = 1; if (wsPlus) while (i + mlen < s.size() && isWs(s[i + mlen])) mlen++; } }
            else if (!lit.empty() && s.compare(i, lit.size(), lit) == 0) mlen = lit.size();
            if (mlen) { if (!(i == 0 && pos == 0 && false)) parts.push_back(s.substr(pos, i - pos)); i += mlen; pos = i; } else i++;
        }
        parts.push_back(s.substr(pos));
        if (limit == 0) while (parts.size() > 1 && parts.back().empty()) parts.pop_back();
        if (parts.size() == 1 && parts[0].empty() && !s.empty()) {}
        return parts;
    }
    void initProps() {
        if (propsInit) return; propsInit = true;
        props = {{"java.version", "1.8.0_NAL"}, {"java.vendor", "NAL"}, {"java.specification.version", "1.8"}, {"java.class.version", "52.0"},
                 {"os.name", "Linux"}, {"os.arch", "aarch64"}, {"os.version", "5.10"}, {"file.separator", "/"}, {"path.separator", ":"},
                 {"line.separator", "\n"}, {"file.encoding", "UTF-8"}, {"sun.arch.data.model", "64"}, {"user.name", "nal"},
                 {"user.dir", "."}, {"user.home", "."}, {"java.io.tmpdir", "."}, {"java.home", "."}, {"user.language", "en"}};
        char cwd[512]; if (getcwd(cwd, sizeof cwd)) { props["user.dir"] = cwd; props["user.home"] = cwd; props["java.io.tmpdir"] = cwd; }
    }
    std::vector<char> rawArgs(const std::string& d) {
        std::vector<char> r; size_t i = 1;
        while (d[i] != ')') {
            char c = d[i]; r.push_back(c == '[' ? '[' : c == 'L' ? 'L' : c);
            if (c == '[') { while (d[i] == '[') i++; if (d[i] == 'L') i = d.find(';', i) + 1; else i++; }
            else if (c == 'L') i = d.find(';', i) + 1; else i++;
        }
        return r;
    }
    std::string strOfChars(Obj* arr, int off = 0, int cnt = -1) {
        std::string s; int n = cnt < 0 ? (int)arr->arr.size() - off : cnt;
        for (int i = off; i < off + n; i++) { if (arr->s == "B") s += (char)arr->arr[i].i; else utf8Append(s, (uint16_t)arr->arr[i].i); }
        return s;
    }

    // ---- reflexão (Class / Method / Constructor / Modifier)
    static const char* primName(char bt) {
        switch (bt) { case 'I': return "int"; case 'J': return "long"; case 'S': return "short"; case 'B': return "byte"; case 'C': return "char";
                      case 'Z': return "boolean"; case 'F': return "float"; case 'D': return "double"; default: return "void"; }
    }
    static char boxOf(const std::string& c) {
        if (c == "java/lang/Integer") return 'I'; if (c == "java/lang/Long") return 'J'; if (c == "java/lang/Short") return 'S'; if (c == "java/lang/Byte") return 'B';
        if (c == "java/lang/Float") return 'F'; if (c == "java/lang/Double") return 'D'; if (c == "java/lang/Boolean") return 'Z'; if (c == "java/lang/Character") return 'C';
        if (c == "java/lang/Void") return 'V'; return 0;
    }
    std::string tname(const std::string& d, size_t& i) {
        char c = d[i];
        switch (c) {
            case 'I': case 'J': case 'S': case 'B': case 'C': case 'Z': case 'F': case 'D': case 'V': i++; return primName(c);
            case 'L': { size_t e = d.find(';', i); std::string r = d.substr(i + 1, e - i - 1); i = e + 1; return r; }
            case '[': { size_t st = i; while (d[i] == '[') i++; if (d[i] == 'L') i = d.find(';', i) + 1; else i++; return d.substr(st, i - st); }
        }
        die("descritor inválido: " + d);
    }
    std::vector<std::string> ptypes(const std::string& desc) { std::vector<std::string> r; size_t i = 1; while (desc[i] != ')') r.push_back(tname(desc, i)); return r; }
    std::string rtype(const std::string& desc) { size_t i = desc.find(')') + 1; return tname(desc, i); }
    std::vector<std::string> classNames(Obj* arr) { std::vector<std::string> r; if (arr) for (auto& v : arr->arr) r.push_back(v.a ? v.a->s : "?"); return r; }
    Obj* newMethodObj(const std::string& cls, const std::string& nd, int mods, Method* m, bool ctor) {
        Obj* o = newObj(load(ctor ? "java/lang/reflect/Constructor" : "java/lang/reflect/Method")); o->nk = ctor ? N_CTOR : N_METHOD;
        o->meth = m; o->s = cls; o->s2 = nd; o->pos = mods; return o;
    }
    // Interface/classe abstrata do JDK -> implementação concreta (a mini-JVM é tolerante: em vez de InstantiationException, devolve a implementação)
    static std::string implFor(const std::string& c) {
        if (c == "java/util/Map" || c == "java/util/AbstractMap") return "java/util/HashMap";
        if (c == "java/util/concurrent/ConcurrentMap") return "java/util/concurrent/ConcurrentHashMap";
        if (c == "java/util/SortedMap" || c == "java/util/NavigableMap") return "java/util/TreeMap";
        if (c == "java/util/List" || c == "java/util/Collection" || c == "java/util/AbstractList" || c == "java/util/AbstractCollection") return "java/util/ArrayList";
        if (c == "java/util/Queue" || c == "java/util/Deque") return "java/util/LinkedList";
        if (c == "java/util/Set" || c == "java/util/AbstractSet") return "java/util/HashSet";
        if (c == "java/util/SortedSet" || c == "java/util/NavigableSet") return "java/util/TreeSet";
        return c;
    }
    bool nativeMethodExists(const std::string& cls, const std::string& name, const std::vector<std::string>& pt, std::string& desc) {
        if (boxOf(cls) && boxOf(cls) != 'V' && name == "valueOf" && pt.size() == 1 && pt[0] == "java/lang/String") { desc = "(Ljava/lang/String;)L" + cls + ";"; return true; }
        return false;
    }
    bool nativeCtorExists(const std::string& cls, const std::vector<std::string>& pt, std::string& desc) {
        if (cls == "java/io/File") {
            if (pt.size() == 1 && pt[0] == "java/lang/String") { desc = "(Ljava/lang/String;)V"; return true; }
            if (pt.size() == 2 && pt[0] == "java/lang/String" && pt[1] == "java/lang/String") { desc = "(Ljava/lang/String;Ljava/lang/String;)V"; return true; }
            if (pt.size() == 2 && pt[0] == "java/io/File" && pt[1] == "java/lang/String") { desc = "(Ljava/io/File;Ljava/lang/String;)V"; return true; }
        }
        if (pt.empty()) { desc = "()V"; return true; }
        return false;
    }
    Method* declaredMethod(Class* c, const std::string& name, const std::vector<std::string>& pt, bool chain) {
        for (Class* k = c; k; k = chain ? k->super : nullptr) {
            for (auto& kv : k->methods) { Method* m = kv.second.get(); if (m->name == name && ptypes(m->desc) == pt) return m; }
            if (!chain) break;
        }
        return nullptr;
    }
    std::vector<Value> unboxArgs(const std::string& desc, Obj* arr) {
        std::vector<char> raw = rawArgs(desc); std::vector<Value> r;
        size_t n = arr ? arr->arr.size() : 0;
        if (n != raw.size()) jthrow("java/lang/IllegalArgumentException", "wrong number of arguments");
        for (size_t i = 0; i < n; i++) {
            Obj* e = arr->arr[i].a; char k = raw[i];
            if (k == 'L' || k == '[') r.push_back(VA(e));
            else {
                if (!e || e->nk != N_BOX) jthrow("java/lang/IllegalArgumentException", "argument type mismatch");
                if (k == 'J') r.push_back(VJ(bint(e))); else if (k == 'F') r.push_back(VF((float)bnum(e))); else if (k == 'D') r.push_back(VD(bnum(e)));
                else r.push_back(VI((int32_t)bint(e)));
            }
        }
        return r;
    }
    Value boxRet(char rc, Value v) { if (rc == 'V') return VA(nullptr); if (rc == 'L' || rc == '[') return v; return VA(box(rc, v)); }
    Value reflectInvoke(Obj* mo, const Value& recv, Obj* argArr) {
        size_t p = mo->s2.find('('); std::string name = mo->s2.substr(0, p), desc = mo->s2.substr(p);
        bool isStatic = (mo->pos & 8) != 0; std::vector<Value> args;
        if (!isStatic) { if (!recv.a) jthrow("java/lang/NullPointerException", ""); args.push_back(recv); }
        for (auto& v : unboxArgs(desc, argArr)) args.push_back(v);
        char rc = desc[desc.find(')') + 1]; Value r;
        if (mo->meth) {
            Method* m = mo->meth;
            if (!isStatic) { Obj* o = recv.a; if (o->cls && !o->isStr && !o->isSB && !o->isArr) if (Method* vm = findMethod(o->cls, name + desc)) m = vm; }
            else ensureInit(m->cls);
            r = call(m, args);
        } else if (!nat(mo->s, name, desc, args, r)) r = missing("reflexão: " + mo->s + "." + name + desc, kindOf(rc));
        return boxRet(rc, r);
    }
    Obj* newInstanceReflect(Obj* co, Obj* argArr) {
        std::string desc = co->s2.substr(co->s2.find('(')); Class* c = load(implFor(co->s)); ensureInit(c);
        Obj* o = newObj(c); std::vector<Value> args{VA(o)}; Value r;
        for (auto& v : unboxArgs(desc, argArr)) args.push_back(v);
        if (co->meth) call(co->meth, args); else if (!nat(c->name, "<init>", desc, args, r)) missing("reflexão: " + co->s + ".<init>" + desc, 'V');
        return o;
    }

    // ---- java.nio (ByteBuffer & cia): memória real (std::vector) ou array Java por trás
    static int bsz(char t) { switch (t) { case 'B': return 1; case 'S': case 'C': return 2; case 'I': case 'F': return 4; default: return 8; } }
    static const char* bufName(char t) {
        switch (t) { case 'B': return "java/nio/ByteBuffer"; case 'S': return "java/nio/ShortBuffer"; case 'C': return "java/nio/CharBuffer";
                     case 'I': return "java/nio/IntBuffer"; case 'J': return "java/nio/LongBuffer"; case 'F': return "java/nio/FloatBuffer"; default: return "java/nio/DoubleBuffer"; }
    }
    static char bufType(const std::string& c) {
        if (c == "java/nio/ByteBuffer") return 'B'; if (c == "java/nio/ShortBuffer") return 'S'; if (c == "java/nio/CharBuffer") return 'C';
        if (c == "java/nio/IntBuffer") return 'I'; if (c == "java/nio/LongBuffer") return 'J'; if (c == "java/nio/FloatBuffer") return 'F';
        if (c == "java/nio/DoubleBuffer") return 'D'; return 0;
    }
    // ---- java.nio.charset.Charset (objeto estável por nome canônico; o nome fica em o->s)
    std::map<std::string, Obj*> charsets; Obj* dummyToolkit = nullptr; Obj* dummyProxyType = nullptr;
    std::map<std::string, Obj*> constStrs;
    static std::string charsetCanon(const std::string& n) {
        std::string u; for (char c : n) u += (char)toupper((unsigned char)c);
        if (u == "UTF-8" || u == "UTF8" || u == "UNICODE-1-1-UTF-8") return "UTF-8";
        if (u == "ISO-8859-1" || u == "ISO8859_1" || u == "ISO_8859_1" || u == "ISO_8859-1" || u == "ISO8859-1" || u == "LATIN1" || u == "L1" || u == "8859_1" || u == "CP819" || u == "IBM819") return "ISO-8859-1";
        if (u == "US-ASCII" || u == "ASCII" || u == "ISO646-US" || u == "646" || u == "ANSI_X3.4-1968" || u == "US" || u == "CP367") return "US-ASCII";
        if (u == "UTF-16" || u == "UTF16" || u == "UNICODE") return "UTF-16";
        if (u == "UTF-16BE" || u == "UTF_16BE" || u == "X-UTF-16BE" || u == "UNICODEBIGUNMARKED") return "UTF-16BE";
        if (u == "UTF-16LE" || u == "UTF_16LE" || u == "X-UTF-16LE" || u == "UNICODELITTLEUNMARKED") return "UTF-16LE";
        return "";
    }
    static bool charsetNameLegal(const std::string& n) {
        if (n.empty()) return false;
        for (size_t i = 0; i < n.size(); i++) {
            unsigned char c = n[i]; bool al = isalnum(c);
            if (al) continue;
            if (i > 0 && (c == '-' || c == '+' || c == '.' || c == ':' || c == '_')) continue;
            return false;
        }
        return true;
    }
    Obj* charsetObj(const std::string& canon) {
        auto it = charsets.find(canon); if (it != charsets.end()) return it->second;
        Obj* o = newObj(load("java/nio/charset/Charset")); o->nk = N_DUMMY; o->s = canon; charsets[canon] = o; return o;
    }
    Obj* charsetForName(const Value& v) {
        if (!v.a) jthrow("java/lang/IllegalArgumentException", "Null charset name");
        std::string n = v.a->s;
        if (!charsetNameLegal(n)) jthrow("java/nio/charset/IllegalCharsetNameException", n);
        std::string c = charsetCanon(n); if (c.empty()) jthrow("java/nio/charset/UnsupportedCharsetException", n);
        return charsetObj(c);
    }
    // argumento "charset" de um método: Charset (objeto) ou String (nome; lança UnsupportedEncodingException)
    std::string charsetArg(const Value& v) {
        if (!v.a) jthrow("java/lang/NullPointerException", "charset");
        if (v.a->isStr) { std::string c = charsetCanon(v.a->s); if (c.empty()) jthrow("java/io/UnsupportedEncodingException", v.a->s); return c; }
        return v.a->s.empty() ? std::string("UTF-8") : v.a->s;
    }
    Obj* constStr(const std::string& s) { auto it = constStrs.find(s); if (it != constStrs.end()) return it->second; Obj* o = newStr(s); constStrs[s] = o; return o; }
    static void utf8Cp(std::string& s, uint32_t c) {
        if (c >= 0x10000) { s += (char)(0xF0 | (c >> 18)); s += (char)(0x80 | ((c >> 12) & 63)); s += (char)(0x80 | ((c >> 6) & 63)); s += (char)(0x80 | (c & 63)); }
        else utf8Append(s, c);
    }
    static std::vector<uint32_t> cpsOf(const std::string& s) {
        std::vector<uint32_t> r; size_t i = 0;
        while (i < s.size()) {
            unsigned char b = s[i]; uint32_t cp; int need;
            if (b < 0x80) { cp = b; need = 0; } else if (b >= 0xF0) { cp = b & 7; need = 3; } else if (b >= 0xE0) { cp = b & 15; need = 2; } else if (b >= 0xC0) { cp = b & 31; need = 1; } else { cp = 0xFFFD; need = 0; }
            i++; for (int k = 0; k < need && i < s.size(); k++, i++) cp = (cp << 6) | ((unsigned char)s[i] & 63);
            r.push_back(cp);
        }
        return r;
    }
    // bytes de um byte[] -> String interna (UTF-8), segundo o charset
    std::string decodeBytes(Obj* arr, int off, int cnt, const std::string& cs) {
        if (!arr) jthrow("java/lang/NullPointerException", "");
        int len = (int)arr->arr.size(); if (cnt < 0) cnt = len - off;
        if (off < 0 || cnt < 0 || off + cnt > len) jthrow("java/lang/StringIndexOutOfBoundsException", "offset " + std::to_string(off) + ", count " + std::to_string(cnt) + ", length " + std::to_string(len));
        std::string r;
        if (cs == "ISO-8859-1") { for (int i = off; i < off + cnt; i++) utf8Append(r, (uint8_t)arr->arr[i].i); return r; }
        if (cs == "US-ASCII") { for (int i = off; i < off + cnt; i++) { int b = (uint8_t)arr->arr[i].i; utf8Append(r, b < 0x80 ? b : 0xFFFD); } return r; }
        if (cs.rfind("UTF-16", 0) == 0) {
            bool le = cs == "UTF-16LE"; int i = off, e = off + cnt;
            if (cs == "UTF-16" && cnt >= 2) { int b0 = (uint8_t)arr->arr[i].i, b1 = (uint8_t)arr->arr[i + 1].i; if (b0 == 0xFE && b1 == 0xFF) i += 2; else if (b0 == 0xFF && b1 == 0xFE) { le = true; i += 2; } }
            for (; i + 1 < e; i += 2) {
                int b0 = (uint8_t)arr->arr[i].i, b1 = (uint8_t)arr->arr[i + 1].i; uint32_t u = le ? (b1 << 8 | b0) : (b0 << 8 | b1);
                if (u >= 0xD800 && u < 0xDC00 && i + 3 < e) {
                    int c0 = (uint8_t)arr->arr[i + 2].i, c1 = (uint8_t)arr->arr[i + 3].i; uint32_t v = le ? (c1 << 8 | c0) : (c0 << 8 | c1);
                    if (v >= 0xDC00 && v < 0xE000) { utf8Cp(r, 0x10000 + ((u - 0xD800) << 10) + (v - 0xDC00)); i += 2; continue; }
                }
                utf8Append(r, (u >= 0xD800 && u < 0xE000) ? 0xFFFD : u);
            }
            if (i < e) utf8Append(r, 0xFFFD);
            return r;
        }
        for (int i = off; i < off + cnt; i++) r += (char)arr->arr[i].i;   // UTF-8: bytes tal qual
        return r;
    }
    // String interna (UTF-8) -> byte[] segundo o charset
    Obj* encodeString(const std::string& str, const std::string& cs) {
        Obj* arr = newArr('B', 0);
        if (cs == "UTF-8") { for (char ch : str) arr->arr.push_back(VI((int8_t)ch)); return arr; }
        auto cps = cpsOf(str);
        if (cs == "ISO-8859-1" || cs == "US-ASCII") { uint32_t lim = cs == "ISO-8859-1" ? 256 : 128; for (uint32_t c : cps) arr->arr.push_back(VI((int8_t)(c < lim ? c : '?'))); return arr; }
        bool le = cs == "UTF-16LE";
        auto put16 = [&](uint32_t u) { if (le) { arr->arr.push_back(VI((int8_t)(u & 255))); arr->arr.push_back(VI((int8_t)(u >> 8))); } else { arr->arr.push_back(VI((int8_t)(u >> 8))); arr->arr.push_back(VI((int8_t)(u & 255))); } };
        if (cs == "UTF-16") { arr->arr.push_back(VI((int8_t)0xFE)); arr->arr.push_back(VI((int8_t)0xFF)); }
        for (uint32_t c : cps) { if (c >= 0x10000) { c -= 0x10000; put16(0xD800 + (c >> 10)); put16(0xDC00 + (c & 0x3FF)); } else put16(c); }
        return arr;
    }
    Obj* byteOrderObj(bool big) {
        Class* c = load("java/nio/ByteOrder"); const char* nm = big ? "BIG_ENDIAN" : "LITTLE_ENDIAN";
        auto it = c->statics.find(nm); if (it != c->statics.end()) return it->second.a;
        Obj* d = newObj(c); d->nk = N_DUMMY; d->s = nm; c->statics[nm] = VA(d); return d;
    }
    Obj* rawBuf(char t) { Obj* o = newObj(load(bufName(t))); o->nk = N_BUF; o->bt = t; o->pos = 0; o->mrk = -1; o->boff = 0; o->big = true; return o; }
    Obj* newBuf(char t, int cap, bool direct) {
        if (cap < 0) jthrow("java/lang/IllegalArgumentException", "capacity < 0: (" + std::to_string(cap) + " < 0)");
        Obj* o = rawBuf(t); o->cap = o->lim = cap;
        if (direct) { o->mode = 0; o->mem = std::make_shared<std::vector<uint8_t>>((size_t)cap * bsz(t) + 8); }   // +8 bytes zero de folga: leitura C (string/ponteiro) nunca passa para a memória vizinha
        else if (t == 'B') { o->mode = 1; o->src = newArr('B', cap); }
        else { o->mode = 2; o->src = newArr(t, cap); }
        return o;
    }
    Obj* wrapBuf(char t, Obj* arr, int off, int len) {
        if (!arr) jthrow("java/lang/NullPointerException", "");
        Obj* o = rawBuf(t); o->mode = t == 'B' ? 1 : 2; o->src = arr; o->cap = (int)arr->arr.size(); o->pos = off; o->lim = off + len; return o;
    }
    Obj* bufView(Obj* o, char t, int boff, int cap) {
        Obj* v = rawBuf(t); v->mode = o->mode; v->mem = o->mem; v->src = o->src; v->boff = boff; v->cap = v->lim = cap; v->big = o->big; v->ro = o->ro; return v;
    }
    uint8_t rb8(Obj* o, size_t a) { return o->mode == 0 ? (*o->mem)[a] : (uint8_t)o->src->arr[a].i; }
    void wb8(Obj* o, size_t a, uint8_t v) { if (o->mode == 0) (*o->mem)[a] = v; else o->src->arr[a] = VI((int8_t)v); }
    Value rawGet(Obj* o, size_t a, char t, bool big) {
        int sz = bsz(t); uint64_t raw = 0;
        for (int k = 0; k < sz; k++) { uint64_t b = rb8(o, a + k); if (big) raw = (raw << 8) | b; else raw |= b << (8 * k); }
        switch (t) {
            case 'B': return VI((int8_t)raw); case 'S': return VI((int16_t)raw); case 'C': return VI((uint16_t)raw); case 'I': return VI((int32_t)raw);
            case 'J': return VJ((int64_t)raw);
            case 'F': { uint32_t u = (uint32_t)raw; float f; memcpy(&f, &u, 4); return VF(f); }
            default: { double dd; memcpy(&dd, &raw, 8); return VD(dd); }
        }
    }
    void rawPut(Obj* o, size_t a, char t, bool big, Value v) {
        int sz = bsz(t); uint64_t raw = 0;
        switch (t) { case 'B': case 'S': case 'C': case 'I': raw = (uint64_t)(uint32_t)v.i; break; case 'J': raw = (uint64_t)v.j; break;
                     case 'F': { uint32_t u; memcpy(&u, &v.f, 4); raw = u; break; } default: memcpy(&raw, &v.d, 8); }
        for (int k = 0; k < sz; k++) wb8(o, a + k, (uint8_t)((big ? raw >> (8 * (sz - 1 - k)) : raw >> (8 * k)) & 0xff));
    }
    Value bget(Obj* o, int i) { if (o->mode == 2) return o->src->arr[o->boff + i]; return rawGet(o, (size_t)o->boff + (size_t)i * bsz(o->bt), o->bt, o->big); }
    void bput(Obj* o, int i, Value v) {
        if (o->mode == 2) { Value& s = o->src->arr[o->boff + i]; s = o->bt == 'B' ? VI((int8_t)v.i) : o->bt == 'S' ? VI((int16_t)v.i) : o->bt == 'C' ? VI((uint16_t)v.i) : v; return; }
        rawPut(o, (size_t)o->boff + (size_t)i * bsz(o->bt), o->bt, o->big, v);
    }
    bool bufMethod(Obj* o, const std::string& n, const std::string& d, std::vector<Value>& a, Value& ret) {
        auto B = [&](bool v) { ret = VI(v ? 1 : 0); return true; };
        auto SELF = [&]() { ret = VA(o); return true; };
        char t = o->bt; int sz = bsz(t); int argc = (int)a.size() - 1;
        auto unit = [&](int cnt) { return o->mode == 2 ? cnt : cnt * sz; };
        auto chk = [&](int i, int lim) { if (i < 0 || i >= lim) jthrow("java/lang/IndexOutOfBoundsException", ""); };
        auto wr = [&]() { if (o->ro) jthrow("java/nio/ReadOnlyBufferException", ""); };
        auto under = [&](int cnt) { if (o->lim - o->pos < cnt) jthrow("java/nio/BufferUnderflowException", ""); };
        auto over = [&](int cnt) { if (o->lim - o->pos < cnt) jthrow("java/nio/BufferOverflowException", ""); };
        if (n == "capacity") { ret = VI(o->cap); return true; }
        if (n == "position") {
            if (argc == 0) { ret = VI(o->pos); return true; }
            int np = a[1].i; if (np < 0 || np > o->lim) jthrow("java/lang/IllegalArgumentException", "newPosition > limit: (" + std::to_string(np) + " > " + std::to_string(o->lim) + ")");
            o->pos = np; if (o->mrk > np) o->mrk = -1; return SELF();
        }
        if (n == "limit") {
            if (argc == 0) { ret = VI(o->lim); return true; }
            int nl = a[1].i; if (nl < 0 || nl > o->cap) jthrow("java/lang/IllegalArgumentException", "newLimit > capacity: (" + std::to_string(nl) + " > " + std::to_string(o->cap) + ")");
            o->lim = nl; if (o->pos > nl) o->pos = nl; if (o->mrk > nl) o->mrk = -1; return SELF();
        }
        if (n == "mark") { o->mrk = o->pos; return SELF(); }
        if (n == "reset") { if (o->mrk < 0) jthrow("java/nio/InvalidMarkException", ""); o->pos = o->mrk; return SELF(); }
        if (n == "clear") { o->pos = 0; o->lim = o->cap; o->mrk = -1; return SELF(); }
        if (n == "flip") { o->lim = o->pos; o->pos = 0; o->mrk = -1; return SELF(); }
        if (n == "rewind") { o->pos = 0; o->mrk = -1; return SELF(); }
        if (n == "remaining") { ret = VI(o->lim - o->pos > 0 ? o->lim - o->pos : 0); return true; }
        if (n == "hasRemaining") return B(o->pos < o->lim);
        if (n == "isDirect") return B(o->mode == 0);
        if (n == "isReadOnly") return B(o->ro);
        if (n == "hasArray") return B(o->mode != 0 && !o->ro);
        if (n == "array") { if (o->mode == 0) jthrow("java/lang/UnsupportedOperationException", ""); wr(); ret = VA(o->src); return true; }
        if (n == "arrayOffset") { if (o->mode == 0) jthrow("java/lang/UnsupportedOperationException", ""); ret = VI(o->boff); return true; }
        if (n == "order") {
            if (argc == 0) { ret = VA(byteOrderObj(o->big)); return true; }
            o->big = a[1].a && a[1].a->s == "BIG_ENDIAN"; return SELF();
        }
        if (n == "slice" || n == "duplicate" || n == "asReadOnlyBuffer") {
            Obj* v;
            if (n == "slice") { v = bufView(o, t, o->boff + unit(o->pos), o->lim - o->pos); }
            else { v = bufView(o, t, o->boff, o->cap); v->pos = o->pos; v->lim = o->lim; v->mrk = o->mrk; }
            if (t == 'B') v->big = true;
            if (n == "asReadOnlyBuffer") v->ro = true;
            ret = VA(v); return true;
        }
        if (n == "compact") { wr(); int r = o->lim - o->pos; for (int k = 0; k < r; k++) bput(o, k, bget(o, o->pos + k)); o->pos = r; o->lim = o->cap; o->mrk = -1; return SELF(); }
        if (n == "toString") {
            std::string nm = o->cls->name.substr(o->cls->name.rfind('/') + 1);
            ret = VA(newStr(std::string("java.nio.") + (o->mode == 0 ? "Direct" : "Heap") + nm + (o->ro ? "R" : "") + "[pos=" + std::to_string(o->pos) + " lim=" + std::to_string(o->lim) + " cap=" + std::to_string(o->cap) + "]")); return true;
        }
        if (n == "get") {
            if (argc == 0) { under(1); ret = bget(o, o->pos++); return true; }
            if (d[1] == 'I' && d[2] == ')') { chk(a[1].i, o->lim); ret = bget(o, a[1].i); return true; }
            int idx = -1, off = 0, len; Obj* arr;
            if (d[1] == 'I') { idx = a[1].i; arr = a[2].a; len = (int)arr->arr.size(); }
            else { arr = a[1].a; off = argc == 3 ? a[2].i : 0; len = argc == 3 ? a[3].i : (int)arr->arr.size(); }
            if (!arr) jthrow("java/lang/NullPointerException", "");
            if (off < 0 || len < 0 || (size_t)(off + len) > arr->arr.size()) jthrow("java/lang/IndexOutOfBoundsException", "");
            int from = idx >= 0 ? idx : o->pos;
            if (idx >= 0) { if (idx < 0 || idx + len > o->lim) jthrow("java/lang/IndexOutOfBoundsException", ""); } else under(len);
            for (int k = 0; k < len; k++) arr->arr[off + k] = bget(o, from + k);
            if (idx < 0) o->pos += len;
            return SELF();
        }
        if (n == "put") {
            wr();
            if (d[1] == '[' || (d[1] == 'I' && d[2] == '[')) {
                int idx = -1, off = 0, len; Obj* arr;
                if (d[1] == 'I') { idx = a[1].i; arr = a[2].a; len = (int)arr->arr.size(); }
                else { arr = a[1].a; off = argc == 3 ? a[2].i : 0; len = argc == 3 ? a[3].i : (int)arr->arr.size(); }
                if (!arr) jthrow("java/lang/NullPointerException", "");
                if (off < 0 || len < 0 || (size_t)(off + len) > arr->arr.size()) jthrow("java/lang/IndexOutOfBoundsException", "");
                int to = idx >= 0 ? idx : o->pos;
                if (idx >= 0) { if (idx + len > o->lim) jthrow("java/lang/IndexOutOfBoundsException", ""); } else over(len);
                for (int k = 0; k < len; k++) bput(o, to + k, arr->arr[off + k]);
                if (idx < 0) o->pos += len;
                return SELF();
            }
            if (d.rfind("(Ljava/nio/", 0) == 0) {
                Obj* s = a[1].a; if (!s) jthrow("java/lang/NullPointerException", "");
                if (s == o) jthrow("java/lang/IllegalArgumentException", "The source buffer is this buffer");
                int len = s->lim - s->pos; over(len);
                for (int k = 0; k < len; k++) bput(o, o->pos + k, bget(s, s->pos + k));
                o->pos += len; s->pos += len; return SELF();
            }
            if (argc == 2) { chk(a[1].i, o->lim); bput(o, a[1].i, a[2]); return SELF(); }
            over(1); bput(o, o->pos++, a[1]); return SELF();
        }
        if (t == 'B') {
            if (n.size() > 3 && (n.compare(0, 3, "get") == 0 || n.compare(0, 3, "put") == 0)) {
                std::string sfx = n.substr(3); char t2 = sfx == "Int" ? 'I' : sfx == "Long" ? 'J' : sfx == "Short" ? 'S' : sfx == "Char" ? 'C' : sfx == "Float" ? 'F' : sfx == "Double" ? 'D' : 0;
                if (t2) {
                    int s2 = bsz(t2); bool isGet = n[0] == 'g'; if (!isGet) wr();
                    bool abs = isGet ? argc == 1 : argc == 2; int at;
                    if (abs) { at = a[1].i; if (at < 0 || at + s2 > o->lim) jthrow("java/lang/IndexOutOfBoundsException", ""); }
                    else { if (isGet) under(s2); else over(s2); at = o->pos; o->pos += s2; }
                    if (isGet) ret = rawGet(o, (size_t)o->boff + at, t2, o->big); else { rawPut(o, (size_t)o->boff + at, t2, o->big, a[abs ? 2 : 1]); ret = VA(o); }
                    return true;
                }
            }
            if (n.size() > 8 && n.compare(0, 2, "as") == 0 && n.compare(n.size() - 6, 6, "Buffer") == 0) {
                std::string sfx = n.substr(2, n.size() - 8); char t2 = sfx == "Int" ? 'I' : sfx == "Long" ? 'J' : sfx == "Short" ? 'S' : sfx == "Char" ? 'C' : sfx == "Float" ? 'F' : sfx == "Double" ? 'D' : 0;
                if (t2) { ret = VA(bufView(o, t2, o->boff + o->pos, (o->lim - o->pos) / bsz(t2))); return true; }
            }
        }
        return false;
    }

    // ---- métodos de objetos nativos (coleções, caixas, Random, Class...)
#include "io.inc"
#include "img.inc"
#include "misc.inc"
#include "regex.inc"
#include "field.inc"
#include "glfw.inc"
#include "threads.inc"
#include "time.inc"
#include "reflect.inc"
#include "tree.inc"
#include "extra.inc"

    bool natObj(Obj* o, const std::string& n, const std::string& d, std::vector<Value>& a, Value& ret) {
        auto B = [&](bool v) { ret = VI(v ? 1 : 0); return true; };
        auto bounds = [&](int i, size_t sz) { if (i < 0 || (size_t)i >= sz) jthrow("java/lang/IndexOutOfBoundsException", "Index " + std::to_string(i) + " out of bounds for length " + std::to_string(sz)); };
        switch (o->nk) {
        case N_CONC: return concObj(o, n, d, a, ret);
        case N_LIST: {
            std::vector<Value>& L = o->arr; bool stack = o->cls && o->cls->name == "java/util/Stack";
            if (n == "add" || n == "addLast" || n == "offer" || n == "offerLast" || n == "addElement" || n == "put" || n == "putLast") {
                if (d == "(ILjava/lang/Object;)V") { if (a[1].i < 0 || (size_t)a[1].i > L.size()) bounds(a[1].i, L.size()); L.insert(L.begin() + a[1].i, a[2]); return true; }
                if (o->bt == 'P') {   // PriorityQueue: insere mantendo a ordem (estável)
                    if (!a[1].a) jthrow("java/lang/NullPointerException", "");
                    size_t lo = 0, hi = L.size();
                    while (lo < hi) { size_t mid = (lo + hi) / 2; if (cmpWith(o->src, a[1], L[mid]) < 0) hi = mid; else lo = mid + 1; }
                    L.insert(L.begin() + lo, a[1]); ret = VI(1); return true;
                }
                L.push_back(a[1]); ret = VI(1); return true;
            }
            if (n == "take" || n == "takeFirst") { waitQueue(o, 0); ret = L.front(); L.erase(L.begin()); return true; }
            if ((n == "poll" || n == "pollFirst") && d.size() > 3 && d[1] == 'J') {
                int64_t ns = tuConv(a[1].j, a[2].a->pos, 0);
                if (L.empty() && (ns <= 0 || !waitQueue(o, ns))) { ret = VA(nullptr); return true; }
                ret = L.front(); L.erase(L.begin()); return true;
            }
            if (n == "remainingCapacity") { ret = VI(INT_MAX); return true; }
            if (n == "comparator") { ret = VA(o->src); return true; }
            if (n == "drainTo") { int mx = a.size() > 2 ? a[2].i : INT_MAX; int k = 0; while (!L.empty() && k < mx) { Value v = L.front(); L.erase(L.begin()); std::vector<Value> aa{a[1], v}; Value rr; natObj(a[1].a, "add", "(Ljava/lang/Object;)Z", aa, rr); k++; } ret = VI(k); return true; }
            if (n == "push") { if (stack) { L.push_back(a[1]); ret = a[1]; } else L.insert(L.begin(), a[1]); return true; }
            if (n == "addFirst" || n == "offerFirst") { L.insert(L.begin(), a[1]); return true; }
            if (n == "get" || n == "elementAt") { bounds(a[1].i, L.size()); ret = L[a[1].i]; return true; }
            if (n == "set") { bounds(a[1].i, L.size()); ret = L[a[1].i]; L[a[1].i] = a[2]; return true; }
            if (n == "size") { ret = VI((int32_t)L.size()); return true; }
            if (n == "isEmpty" || n == "empty") return B(L.empty());
            if (n == "clear" || n == "removeAllElements") { L.clear(); return true; }
            if (n == "contains") { for (auto& v : L) if (eqv(v, a[1])) return B(true); return B(false); }
            if (n == "indexOf") { for (size_t i = 0; i < L.size(); i++) if (eqv(L[i], a[1])) { ret = VI((int)i); return true; } ret = VI(-1); return true; }
            if (n == "lastIndexOf") { for (size_t i = L.size(); i-- > 0;) if (eqv(L[i], a[1])) { ret = VI((int)i); return true; } ret = VI(-1); return true; }
            if (n == "remove" && d == "(I)Ljava/lang/Object;") { bounds(a[1].i, L.size()); ret = L[a[1].i]; L.erase(L.begin() + a[1].i); return true; }
            if (n == "remove" && d == "(Ljava/lang/Object;)Z") { for (size_t i = 0; i < L.size(); i++) if (eqv(L[i], a[1])) { L.erase(L.begin() + i); return B(true); } return B(false); }
            if (n == "removeFirstOccurrence") { for (size_t i = 0; i < L.size(); i++) if (eqv(L[i], a[1])) { L.erase(L.begin() + i); return B(true); } return B(false); }
            if (n == "removeFirst" || n == "remove" || n == "pop" || n == "poll" || n == "pollFirst") {
                if (L.empty()) { if (n == "poll" || n == "pollFirst") { ret = VA(nullptr); return true; } jthrow("java/util/NoSuchElementException", ""); }
                if (stack && n == "pop") { ret = L.back(); L.pop_back(); return true; }
                ret = L.front(); L.erase(L.begin()); return true;
            }
            if (n == "removeLast" || n == "pollLast") { if (L.empty()) { if (n == "pollLast") { ret = VA(nullptr); return true; } jthrow("java/util/NoSuchElementException", ""); } ret = L.back(); L.pop_back(); return true; }
            if (n == "getFirst" || n == "element" || n == "firstElement") { if (L.empty()) jthrow("java/util/NoSuchElementException", ""); ret = L.front(); return true; }
            if (n == "getLast" || n == "lastElement") { if (L.empty()) jthrow("java/util/NoSuchElementException", ""); ret = L.back(); return true; }
            if (n == "peek" || n == "peekFirst") { if (stack) { if (L.empty()) jthrow("java/util/NoSuchElementException", ""); ret = L.back(); return true; } ret = L.empty() ? VA(nullptr) : L.front(); return true; }
            if (n == "peekLast") { ret = L.empty() ? VA(nullptr) : L.back(); return true; }
            if (n == "iterator" || n == "listIterator") { ret = VA(newIter(o, {}, 0)); return true; }
            if (n == "addAll") {
                if (d == "(ILjava/util/Collection;)Z") { auto e = elems(a[2].a); L.insert(L.begin() + a[1].i, e.begin(), e.end()); return B(!e.empty()); }
                auto e = elems(a[1].a); L.insert(L.end(), e.begin(), e.end()); return B(!e.empty());
            }
            if (n == "removeAll") { auto e = elems(a[1].a); bool ch = false; for (size_t i = L.size(); i-- > 0;) for (auto& x : e) if (eqv(L[i], x)) { L.erase(L.begin() + i); ch = true; break; } return B(ch); }
            if (n == "containsAll") { for (auto& x : elems(a[1].a)) { bool f = false; for (auto& v : L) if (eqv(v, x)) { f = true; break; } if (!f) return B(false); } return B(true); }
            if (n == "toArray") { ret = VA(arrOf(L, 'L')); return true; }
            if (n == "subList") { if (a[1].i < 0 || a[2].i > (int)L.size() || a[1].i > a[2].i) jthrow("java/lang/IndexOutOfBoundsException", "fromIndex: " + std::to_string(a[1].i) + ", toIndex: " + std::to_string(a[2].i)); Obj* r = newList(); r->arr.assign(L.begin() + a[1].i, L.begin() + a[2].i); ret = VA(r); return true; }
            if (n == "sort") { sortVals(L, a[1].a); return true; }
            if (n == "trimToSize" || n == "ensureCapacity") return true;
            if (n == "hashCode") { int32_t h = 1; for (auto& v : L) h = (int32_t)((uint32_t)h * 31u + (uint32_t)hashOf(v)); ret = VI(h); return true; }
            if (n == "equals") { Obj* p = a[1].a; if (!p || p->nk != N_LIST || p->arr.size() != L.size()) return B(false); for (size_t i = 0; i < L.size(); i++) if (!eqv(L[i], p->arr[i])) return B(false); return B(true); }
            break;
        }
        case N_SET: {
            MapData& M = *o->md;
            if (M.tree && treeNav(o, false, n, a, ret)) return true;
            if (n == "add") { Value nul = VA(nullptr); return B(!mput(M, a[1], nul, nullptr)); }
            if (n == "contains") return B(mfind(M, a[1]) >= 0);
            if (n == "remove") return B(mremove(M, a[1], nullptr));
            if (n == "size") { ret = VI(M.count); return true; }
            if (n == "isEmpty") return B(M.count == 0);
            if (n == "clear") { mclear(M); return true; }
            if (n == "iterator") { ret = VA(newIter(o, mkeys(M), 1)); return true; }
            if (n == "addAll") { bool ch = false; Value nul = VA(nullptr); for (auto& v : elems(a[1].a)) if (!mput(M, v, nul, nullptr)) ch = true; return B(ch); }
            if (n == "removeAll") { bool ch = false; for (auto& v : elems(a[1].a)) if (mremove(M, v, nullptr)) ch = true; return B(ch); }
            if (n == "retainAll") { Obj* other = a[1].a; bool ch = false; for (auto& k : mkeys(M)) { bool keep = false; for (auto& v : elems(other)) if (eqv(v, k)) { keep = true; break; } if (!keep) { mremove(M, k, nullptr); ch = true; } } return B(ch); }
            if (n == "containsAll") { for (auto& v : elems(a[1].a)) if (mfind(M, v) < 0) return B(false); return B(true); }
            if (n == "toArray") { ret = VA(arrOf(mkeys(M), 'L')); return true; }
            break;
        }
        case N_MAP: {
            MapData& M = *o->md;
            if (M.tree && treeNav(o, true, n, a, ret)) return true;
            if (n == "put") { Value old = VA(nullptr); mput(M, a[1], a[2], &old); ret = old; return true; }
            if (n == "get") { int i = mfind(M, a[1]); ret = i >= 0 ? M.vals[i] : VA(nullptr); return true; }
            if (n == "getProperty") { int i = mfind(M, a[1]); ret = i >= 0 && M.vals[i].a && M.vals[i].a->isStr ? M.vals[i] : (d.find(";Ljava/lang/String;)") != std::string::npos ? a[2] : VA(nullptr)); return true; }
            if (n == "setProperty") { Value old = VA(nullptr); mput(M, a[1], a[2], &old); ret = old; return true; }
            if (n == "load") { std::vector<uint8_t> raw; drainIn(a[1].a, raw); propsParse(M, std::string(raw.begin(), raw.end())); return true; }
            if (n == "store") {
                std::string t; if (a[2].a) t += "#" + a[2].a->s + "\n"; t += "#Thu Jan 01 00:00:00 UTC 1970\n";
                for (size_t i = 0; i < M.keys.size(); i++) if (M.live[i]) t += propsEsc(objToString(M.keys[i].a), true) + "=" + propsEsc(objToString(M.vals[i].a), false) + "\n";
                outStr(a[1].a, t); return true;
            }
            if (n == "stringPropertyNames") { Obj* st = newSet(); Value nul = VA(nullptr); for (auto& k : mkeys(M)) mput(*st->md, k, nul, nullptr); ret = VA(st); return true; }
            if (n == "getOrDefault") { int i = mfind(M, a[1]); ret = i >= 0 ? M.vals[i] : a[2]; return true; }
            if (n == "containsKey") return B(mfind(M, a[1]) >= 0);
            if (n == "containsValue") { for (auto& v : mvals(M)) if (eqv(v, a[1])) return B(true); return B(false); }
            if (n == "remove") { Value old = VA(nullptr); mremove(M, a[1], &old); ret = old; return true; }
            if (n == "putIfAbsent") { int i = mfind(M, a[1]); if (i >= 0 && M.vals[i].a) { ret = M.vals[i]; return true; } mput(M, a[1], a[2], nullptr); ret = VA(nullptr); return true; }
            if (n == "size") { ret = VI(M.count); return true; }
            if (n == "isEmpty") return B(M.count == 0);
            if (n == "clear") { mclear(M); return true; }
            if (n == "keySet") { Obj* s = newSet(); Value nul = VA(nullptr); for (auto& k : mkeys(M)) mput(*s->md, k, nul, nullptr); ret = VA(s); return true; }
            if (n == "values") { Obj* l = newList(); l->arr = mvals(M); ret = VA(l); return true; }
            if (n == "entrySet") { Obj* l = newList(); for (size_t i = 0; i < M.keys.size(); i++) if (M.live[i]) { Obj* e = newEntry(M.keys[i], M.vals[i]); e->src = o; l->arr.push_back(VA(e)); } ret = VA(l); return true; }
            if (n == "putAll") { Obj* m2 = a[1].a; for (size_t i = 0; i < m2->md->keys.size(); i++) if (m2->md->live[i]) mput(M, m2->md->keys[i], m2->md->vals[i], nullptr); return true; }
            break;
        }
        case N_ITER: {
            Obj* src = o->src;
            size_t total = o->mode == 0 ? src->arr.size() : o->arr.size();
            if (n == "hasNext" || n == "hasMoreElements" || n == "hasMoreTokens") return B((size_t)o->pos < total);
            if (n == "countTokens") { ret = VI((int)(total - o->pos)); return true; }
            if (n == "next" || n == "nextElement" || n == "nextToken") { if ((size_t)o->pos >= total) jthrow("java/util/NoSuchElementException", ""); ret = o->mode == 0 ? src->arr[o->pos] : o->arr[o->pos]; o->pos++; return true; }
            if (n == "remove") {
                if (o->pos <= 0) jthrow("java/lang/IllegalStateException", "");
                if (o->mode == 0) { src->arr.erase(src->arr.begin() + (o->pos - 1)); o->pos--; } else mremove(*src->md, o->arr[o->pos - 1], nullptr);
                return true;
            }
            break;
        }
        case N_ENTRY:
            if (n == "getKey") { ret = o->bv; return true; }
            if (n == "getValue") { ret = o->ev; return true; }
            if (n == "setValue") { ret = o->ev; o->ev = a[1]; if (o->src && o->src->md) mput(*o->src->md, o->bv, a[1], nullptr); return true; }   // entrada de entrySet(): escreve no mapa
            break;
        case N_BOX: {
            if (n == "intValue") { ret = VI((int32_t)bint(o)); return true; }
            if (n == "longValue") { ret = VJ(bint(o)); return true; }
            if (n == "doubleValue") { ret = VD(bnum(o)); return true; }
            if (n == "floatValue") { ret = VF((float)bnum(o)); return true; }
            if (n == "shortValue") { ret = VI((int16_t)bint(o)); return true; }
            if (n == "byteValue") { ret = VI((int8_t)bint(o)); return true; }
            if (n == "booleanValue" || n == "charValue") { ret = VI(o->bv.i); return true; }
            if (n == "isNaN") return B(std::isnan(bnum(o)));
            if (n == "equals") return B(eqv(a[0], a[1]));
            if (n == "hashCode") { ret = VI(hashOf(a[0])); return true; }
            if (n == "toString") { ret = VA(newStr(objToString(o))); return true; }
            if (n == "compareTo") { ret = VI(cmpNat(a[0], a[1])); return true; }
            break;
        }
        case N_PAT: case N_MAT: if (rxMethod(o, n, d, a, ret)) return true; break;
        case N_FLD: if (fldMethod(o, n, d, a, ret)) return true; break;
        case N_BUF: if (bufMethod(o, n, d, a, ret)) return true; break;
        case N_IN: if (inMethod(o, n, d, a, ret)) return true; break;
        case N_OUT: if (outMethod(o, n, d, a, ret)) return true; break;
        case N_ATOM: if (o->mode == 1 ? atomArrMethod(o, n, d, a, ret) : atomMethod(o, n, d, a, ret)) return true; break;
        case N_RANDOM:
            if (n == "nextInt") { ret = VI(d == "()I" ? rnext(o, 32) : rnextInt(o, a[1].i)); return true; }
            if (n == "nextLong") { int64_t hi = (int64_t)rnext(o, 32); int64_t lo = (int64_t)rnext(o, 32); ret = VJ((int64_t)((uint64_t)hi << 32) + lo); return true; }
            if (n == "nextBytes") { Obj* arr = a[1].a; if (!arr) jthrow("java/lang/NullPointerException", ""); size_t len = arr->arr.size();
                for (size_t i = 0; i < len;) { int32_t rnd = rnext(o, 32); for (int k = std::min<size_t>(len - i, 4); k-- > 0; rnd >>= 8) arr->arr[i++] = VI((int8_t)rnd); } return true; }
            if (n == "nextBoolean") return B(rnext(o, 1) != 0);
            if (n == "nextFloat") { ret = VF(rnext(o, 24) / (float)(1 << 24)); return true; }
            if (n == "nextDouble") { ret = VD(rdouble(o)); return true; }
            if (n == "setSeed") { rseed(o, a[1].j); return true; }
            if (n == "nextGaussian") {
                if (o->mode) { o->mode = 0; ret = VD(o->ev.d); return true; }
                double v1, v2, s2;
                do { v1 = 2 * rdouble(o) - 1; v2 = 2 * rdouble(o) - 1; s2 = v1 * v1 + v2 * v2; } while (s2 >= 1 || s2 == 0);
                double mul = std::sqrt(-2 * std::log(s2) / s2); o->ev = VD(v2 * mul); o->mode = 1; ret = VD(v1 * mul); return true;
            }
            break;
        case N_CLASS: {
            if (n == "getName") { ret = VA(newStr(dotted(o->s))); return true; }
            if (n == "getSimpleName") { size_t p = o->s.find_last_of("/$"); ret = VA(newStr(p == std::string::npos ? o->s : o->s.substr(p + 1))); return true; }
            if (n == "toString") { ret = VA(newStr(o->mode == 1 ? o->s : objToString(o))); return true; }
            if (n == "desiredAssertionStatus") return B(false);
            if (n == "hashCode") { ret = VI(hashOf(a[0])); return true; }
            if (n == "equals") return B(a[1].a == o);
            if (n == "isInstance") return B(instOf(a[1].a, o->s));
            if (n == "cast") { ret = a[1]; return true; }
            if (n == "isPrimitive") return B(o->mode == 1);
            if (n == "isArray") return B(!o->s.empty() && o->s[0] == '[');
            if (n == "getSigners") { ret = VA(nullptr); return true; }
            if (n == "getClassLoader") { ret = VA(dummy(dummyLoader, "java/lang/ClassLoader")); return true; }
            if (n == "getResourceAsStream") { ret = VA(resStream(S(a[1]), o->mode == 1 ? "" : o->s)); return true; }
            if (n == "isAnonymousClass" || n == "isLocalClass" || n == "isMemberClass" || n == "getEnclosingClass" || n == "getDeclaringClass") {
                size_t p = o->mode == 1 || o->s[0] == '[' ? std::string::npos : o->s.rfind('$');
                std::string suf = p == std::string::npos ? "" : o->s.substr(p + 1);
                bool hasSuf = !suf.empty(), digit = hasSuf && isdigit((unsigned char)suf[0]);
                bool allDig = hasSuf && std::all_of(suf.begin(), suf.end(), [](char ch) { return isdigit((unsigned char)ch); });
                if (n == "isAnonymousClass") return B(allDig);
                if (n == "isLocalClass") return B(digit && !allDig);
                if (n == "isMemberClass") return B(hasSuf && !digit);
                if (!hasSuf) { ret = VA(nullptr); return true; }
                if (n == "getDeclaringClass" && digit) { ret = VA(nullptr); return true; }
                ret = VA(classObj(o->s.substr(0, p))); return true;
            }
            bool jar = o->mode != 1 && o->s[0] != '[';
            Class* c = jar ? load(o->s) : nullptr;
            if (n == "isInterface") return B(c && (c->access & 0x200));
            if (n == "isEnum") return B(c && c->super && c->super->name == "java/lang/Enum");
            if (n == "getModifiers") { ret = VI(c ? c->access : 1); return true; }
            if (n == "getFields" || n == "getDeclaredFields" || n == "getField" || n == "getDeclaredField") return clsFields(o, c, n, a, ret);
            if (n == "getComponentType") { if (o->s.empty() || o->s[0] != '[') { ret = VA(nullptr); return true; } size_t ci = 1; ret = VA(classObj(tname(o->s, ci))); return true; }
            if (n == "isAnnotationPresent") { bool has = false; if (c && !c->native && a[1].a) for (auto& t : c->annos) if (t == a[1].a->s) { has = true; break; } return B(has); }
            if (n == "getAnnotation" || n == "getDeclaredAnnotation") { ret = VA(nullptr); return true; }
            if (n == "getAnnotations" || n == "getDeclaredAnnotations") { ret = VA(newArr('L', 0)); return true; }
            if (n == "getInterfaces" || n == "getGenericSuperclass" || n == "getGenericInterfaces" || n == "getTypeParameters" || n == "getTypeName") { if (clsGeneric(o, c, n, ret)) return true; }
            if (n == "getSuperclass") { ret = VA(c && c->super && !(c->access & 0x200) ? classObj(c->super->name) : nullptr); return true; }
            if (n == "isAssignableFrom") { Obj* ot = a[1].a; if (!ot) jthrow("java/lang/NullPointerException", ""); ret = VI(ot->s == o->s || o->s == "java/lang/Object" || (ot->mode != 1 && ot->s[0] != '[' && subOf(load(ot->s), o->s))); return true; }
            if (n == "getEnumConstants") { if (!c) { ret = VA(nullptr); return true; } ensureInit(c); Value* v = findStatic(c, "$VALUES"); if (!v || !v->a) { ret = VA(nullptr); return true; } Obj* cp = newObj(v->a->cls); cp->isArr = true; cp->s = "L"; cp->arr = v->a->arr; ret = VA(cp); return true; }
            if (n == "getDeclaredMethod" || n == "getMethod") {
                std::string nm = S(a[1]); auto pt = classNames(a[2].a); std::string desc;
                if (c) { ensureInit(c); Method* m = declaredMethod(c, nm, pt, n == "getMethod"); if (m) { ret = VA(newMethodObj(m->cls->name, m->name + m->desc, m->access, m, false)); return true; } }
                if (nativeMethodExists(o->s, nm, pt, desc)) { ret = VA(newMethodObj(o->s, nm + desc, 0x9, nullptr, false)); return true; }
                jthrow("java/lang/NoSuchMethodException", dotted(o->s) + "." + nm);
            }
            if (n == "getDeclaredConstructor" || n == "getConstructor") {
                auto pt = classNames(a[1].a); std::string desc;
                if (c) { for (auto& kv : c->methods) { Method* m = kv.second.get(); if (m->name == "<init>" && ptypes(m->desc) == pt) { ret = VA(newMethodObj(o->s, "<init>" + m->desc, m->access, m, true)); return true; } } }
                if (nativeCtorExists(o->s, pt, desc)) { ret = VA(newMethodObj(o->s, "<init>" + desc, 1, nullptr, true)); return true; }
                jthrow("java/lang/NoSuchMethodException", dotted(o->s) + ".<init>");
            }
            if (n == "getDeclaredMethods" || n == "getMethods") {
                Obj* arr = newArr('L', 0);
                for (Class* k = c; k; k = (n == "getMethods" ? k->super : nullptr)) { for (auto& kv : k->methods) { Method* m = kv.second.get(); if (m->name[0] != '<') arr->arr.push_back(VA(newMethodObj(m->cls->name, m->name + m->desc, m->access, m, false))); } if (n == "getDeclaredMethods") break; }
                ret = VA(arr); return true;
            }
            if (n == "getDeclaredConstructors" || n == "getConstructors") {
                Obj* arr = newArr('L', 0);
                if (c) for (auto& kv : c->methods) { Method* m = kv.second.get(); if (m->name == "<init>") arr->arr.push_back(VA(newMethodObj(o->s, "<init>" + m->desc, m->access, m, true))); }
                ret = VA(arr); return true;
            }
            if (n == "newInstance") {
                if (!c) jthrow("java/lang/InstantiationException", o->s);
                if (c->native) c = load(implFor(c->name));
                ensureInit(c); Method* m = findMethod(c, "<init>()V"); Obj* r = newObj(c); std::vector<Value> args{VA(r)}; Value rr;
                if (m) call(m, args); else nat(c->name, "<init>", "()V", args, rr);
                ret = VA(r); return true;
            }
            break;
        }
        case N_METHOD: case N_CTOR: {
            size_t p = o->s2.find('('); std::string nm = o->s2.substr(0, p), desc = o->s2.substr(p);
            if (n == "getModifiers") { ret = VI(o->pos); return true; }
            if (n == "getName") { ret = VA(newStr(o->nk == N_CTOR ? dotted(o->s) : nm)); return true; }
            if (n == "getDeclaringClass") { ret = VA(classObj(o->s)); return true; }
            if (n == "setAccessible" || n == "trySetAccessible") return true;
            if (n == "isAccessible" || n == "canAccess") return B(true);
            if (n == "getParameterCount") { ret = VI((int32_t)ptypes(desc).size()); return true; }
            if (n == "getParameterTypes") { Obj* arr = newArr('L', 0); for (auto& t : ptypes(desc)) arr->arr.push_back(VA(classObj(t))); ret = VA(arr); return true; }
            if (n == "getReturnType") { ret = VA(classObj(o->nk == N_CTOR ? "void" : rtype(desc))); return true; }
            if (n == "isVarArgs" || n == "isSynthetic" || n == "isBridge") return B(false);
            if (n == "toString") { ret = VA(newStr(dotted(o->s) + "." + nm)); return true; }
            if (n == "invoke" && o->nk == N_METHOD) { ret = reflectInvoke(o, a[1], a[2].a); return true; }
            if (n == "newInstance" && o->nk == N_CTOR) { ret = VA(newInstanceReflect(o, a[1].a)); return true; }
            break;
        }
        case N_FILE: {
            const std::string& p = o->s; struct stat st2; bool ex = stat(p.c_str(), &st2) == 0;
            auto absPath = [&]() { if (!p.empty() && p[0] == '/') return p; char cwd[1024]; if (!getcwd(cwd, sizeof cwd)) cwd[0] = 0; return std::string(cwd) + (p.empty() ? "" : "/" + p); };
            if (n == "exists") return B(ex);
            if (n == "isDirectory") return B(ex && S_ISDIR(st2.st_mode));
            if (n == "isFile") return B(ex && S_ISREG(st2.st_mode));
            if (n == "canRead" || n == "canWrite") return B(ex);
            if (n == "length") { ret = VJ(ex ? (int64_t)st2.st_size : 0); return true; }
            if (n == "lastModified") { ret = VJ(ex ? (int64_t)st2.st_mtime * 1000 : 0); return true; }
            if (n == "getPath" || n == "toString") { ret = VA(newStr(p)); return true; }
            if (n == "getAbsolutePath" || n == "getCanonicalPath") { ret = VA(newStr(absPath())); return true; }
            if (n == "getAbsoluteFile" || n == "getCanonicalFile") { Obj* f = newObj(o->cls); f->nk = N_FILE; f->s = absPath(); ret = VA(f); return true; }
            if (n == "getName") { size_t q = p.rfind('/'); ret = VA(newStr(q == std::string::npos ? p : p.substr(q + 1))); return true; }
            if (n == "getParent") { size_t q = p.rfind('/'); ret = VA(q == std::string::npos ? nullptr : newStr(q == 0 ? "/" : p.substr(0, q))); return true; }
            if (n == "getParentFile") { size_t q = p.rfind('/'); if (q == std::string::npos) { ret = VA(nullptr); return true; } Obj* f = newObj(o->cls); f->nk = N_FILE; f->s = q == 0 ? "/" : p.substr(0, q); ret = VA(f); return true; }
            if (n == "mkdir") return B(mkdir(p.c_str(), 0777) == 0);
            if (n == "mkdirs") { std::string cur; bool ok = true; for (size_t i = 0; i <= p.size(); i++) { if (i == p.size() || p[i] == '/') { if (!cur.empty()) { struct stat t; if (stat(cur.c_str(), &t) != 0) ok = mkdir(cur.c_str(), 0777) == 0; } } if (i < p.size()) cur += p[i]; } struct stat t2; return B(stat(p.c_str(), &t2) == 0 && S_ISDIR(t2.st_mode) && ok); }
            if (n == "delete") return B(remove(p.c_str()) == 0);
            if (n == "isAbsolute") return B(!p.empty() && p[0] == '/');
            if (n == "hashCode") { ret = VI(hashOf(a[0])); return true; }
            if (n == "equals") return B(a[1].a && a[1].a->nk == N_FILE && a[1].a->s == p);
            if (n == "list" || n == "listFiles") {
                DIR* dr = opendir(p.c_str()); if (!dr) { ret = VA(nullptr); return true; }
                std::vector<std::string> names; while (dirent* e = readdir(dr)) { std::string nm = e->d_name; if (nm != "." && nm != "..") names.push_back(nm); }
                closedir(dr); std::sort(names.begin(), names.end());
                Obj* arr = newArr('L', 0);
                for (auto& nm : names) { if (n == "list") arr->arr.push_back(VA(newStr(nm))); else { Obj* f = newObj(o->cls); f->nk = N_FILE; f->s = p + "/" + nm; arr->arr.push_back(VA(f)); } }
                ret = VA(arr); return true;
            }
            break;
        }
        case N_DUMMY:
            if (miscMethod(o, n, d, a, ret)) return true;
            if (imgMethod(o, n, d, a, ret)) return true;
            if (timeMethod(o, n, d, a, ret)) return true;
            if (gtMethod(o, n, d, a, ret)) return true;
            if (fmtMethod(o, n, d, a, ret)) return true;
            if (cmpMethod(o, n, a, ret)) return true;
            if (o->cls && o->cls->name == "java/nio/ByteOrder" && n == "toString") { ret = VA(newStr(o->s)); return true; }
            if (o->cls && o->cls->name == "java/nio/charset/Charset") {
                if (n == "name" || n == "displayName" || n == "toString") { ret = VA(newStr(o->s)); return true; }
                if (n == "aliases") { ret = VA(newSet()); return true; }
                if (n == "canEncode" || n == "isRegistered") return B(true);
                if (n == "hashCode") { ret = VI(strHash(o->s)); return true; }
                if (n == "equals") { ret = VI(a.size() > 1 && a[1].a == o); return true; }
                if (n == "compareTo") { Obj* b = a[1].a; if (!b) jthrow("java/lang/NullPointerException", ""); std::string x, y; for (char c : o->s) x += (char)tolower((unsigned char)c); for (char c : b->s) y += (char)tolower((unsigned char)c); ret = VI(x < y ? -1 : x > y ? 1 : 0); return true; }
                if (n == "contains") { ret = VI(a[1].a == o || o->s.rfind("UTF", 0) == 0); return true; }
            }
            if (o->cls && o->cls->name == "java/net/Proxy") {
                if (n == "type") { ret = VA(dummy(dummyProxyType, "java/net/Proxy$Type")); if (dummyProxyType) dummyProxyType->s = "DIRECT"; return true; }
                if (n == "address") { ret = VA(nullptr); return true; }
                if (n == "toString") { ret = VA(newStr("DIRECT")); return true; }
            }
            if (o->cls && o->cls->name == "java/lang/StackTraceElement") {
                if (n == "getClassName") { ret = VA(newStr(o->s)); return true; }
                if (n == "getMethodName") { ret = VA(newStr(o->s2)); return true; }
                if (n == "getFileName") { ret = VA(newStr("SourceFile")); return true; }
                if (n == "getLineNumber") { ret = VI(-1); return true; }
                if (n == "isNativeMethod") return B(false);
                if (n == "toString") { ret = VA(newStr(o->s + "." + o->s2 + "(Unknown Source)")); return true; }
            }
            if (o->cls && o->cls->name.rfind("java/util/concurrent/locks/", 0) == 0) {
                if (n == "lock" || n == "unlock" || n == "lockInterruptibly" || n == "signal" || n == "signalAll" || (n == "await" && d.back() == 'V')) return true;
                if (n == "tryLock" || n == "isHeldByCurrentThread" || n == "await") return B(true);
                if (n == "isLocked" || n == "hasQueuedThreads") return B(false);
                if (n == "awaitNanos") { ret = VJ(0); return true; }
                if (n == "getHoldCount" || n == "getQueueLength") { ret = VI(0); return true; }
                if (n == "newCondition") { Obj* c = newObj(load("java/util/concurrent/locks/Condition")); c->nk = N_DUMMY; ret = VA(c); return true; }
                if (n == "readLock" || n == "writeLock") { Obj* c = newObj(load("java/util/concurrent/locks/ReentrantLock")); c->nk = N_DUMMY; ret = VA(c); return true; }
            }
            if (o->cls && o->cls->name == "java/lang/ClassLoader") {
                if (n == "getResourceAsStream") { ret = VA(resStream(S(a[1]), "")); return true; }
                if (n == "findLibrary") { ret = VA(nullptr); return true; }
                if (n == "getResources") { ret = VA(newIter(newList(), {}, 0)); return true; }   // Enumeration vazia
                if (n == "getResource" || n == "getResourceAsStream" || n == "getParent") { ret = VA(nullptr); return true; }
                if (n == "loadClass") {
                    std::string nm = S(a[1]); for (auto& ch : nm) if (ch == '.') ch = '/';
                    if (!hasEntry(nm + ".class") && nm.rfind("java/", 0) != 0) jthrow("java/lang/ClassNotFoundException", S(a[1]));
                    ret = VA(classObj(nm)); return true;
                }
                if (n == "setDefaultAssertionStatus" || n == "setClassAssertionStatus") return true;
            }
            if (n == "getStackTrace") {
                Obj* arr = newArr('L', 0); arr->arr.push_back(VA(makeSTE("java/lang/Thread", "getStackTrace")));
                for (size_t i = cs.size(); i-- > 0 && arr->arr.size() < 64;) arr->arr.push_back(VA(makeSTE(cs[i]->cls->name, cs[i]->name)));
                ret = VA(arr); return true;
            }
            if (n == "getContextClassLoader") { ret = VA(dummy(dummyLoader, "java/lang/ClassLoader")); return true; }
            if (n == "setContextClassLoader") return true;
            if (n == "getName") { ret = VA(newStr("main")); return true; }
            if (n == "getId") { ret = VJ(1); return true; }
            if (n == "isInterrupted" || n == "isAlive" || n == "isDaemon") return B(false);
            if (n == "interrupt" || n == "setName" || n == "setDaemon" || n == "setPriority" || n == "gc") return true;
            if (n == "addShutdownHook") return true;
            if (n == "removeShutdownHook") { ret = VI(0); return true; }
            if (n == "availableProcessors") { ret = VI(4); return true; }
            if (n == "maxMemory" || n == "totalMemory") { ret = VJ(1024LL * 1024 * 1024); return true; }
            if (n == "freeMemory") { ret = VJ(512LL * 1024 * 1024); return true; }
            break;
        }
        return false;
    }

    // ---- JDK em C++ (classes estáticas e construtores)
    bool nat(const std::string& cls, const std::string& n, const std::string& d, std::vector<Value>& a, Value& ret) {
        auto B = [&](bool v) { ret = VI(v ? 1 : 0); return true; };
        auto STR = [&](const std::string& s) { ret = VA(newStr(s)); return true; };
        std::vector<char> ra; bool haveRa = false;
        auto RA = [&]() -> std::vector<char>& { if (!haveRa) { ra = rawArgs(d); haveRa = true; } return ra; };
        char dc = d.size() > 1 ? d[1] : 'V';
        if (concStatic(cls, n, d, a, ret)) return true;

        if (n == "<init>") {
            Obj* o = a[0].a;
            if (boxOf(cls) && boxOf(cls) != 'V' && a.size() > 1) {   // new Byte(b), new Integer(5), new Double("2.5")... (o jogo usa em DataWatcher)
                char bt = boxOf(cls); o->nk = N_BOX; o->bt = bt;
                if (d.find("Ljava/lang/String;") != std::string::npos) {
                    std::string t = S(a[1]); char* e = nullptr; errno = 0;
                    if (bt == 'Z') { for (auto& ch : t) ch = tolower(ch); o->bv = VI(a[1].a && t == "true"); return true; }
                    if (t.empty()) jthrow("java/lang/NumberFormatException", a[1].a ? "For input string: \"\"" : "Cannot parse null string");
                    if (bt == 'F' || bt == 'D') { double v = strtod(t.c_str(), &e); if (*e) jthrow("java/lang/NumberFormatException", "For input string: \"" + t + "\""); o->bv = bt == 'F' ? VF((float)v) : VD(v); return true; }
                    long long v = strtoll(t.c_str(), &e, 10); if (*e || errno) jthrow("java/lang/NumberFormatException", "For input string: \"" + t + "\"");
                    o->bv = bt == 'J' ? VJ(v) : VI((int32_t)v); return true;
                }
                switch (bt) {
                    case 'B': o->bv = VI((int8_t)a[1].i); break; case 'S': o->bv = VI((int16_t)a[1].i); break;
                    case 'J': o->bv = a[1].t == TJ ? a[1] : VJ(a[1].i); break;
                    case 'F': o->bv = a[1].t == TD ? VF((float)a[1].d) : a[1]; break;
                    case 'D': o->bv = a[1].t == TF ? VD(a[1].f) : a[1]; break;
                    default: o->bv = a[1]; break;
                }
                return true;
            }
            if (cls == "java/lang/StringBuilder" || cls == "java/lang/StringBuffer") { o->isSB = true; o->s.clear(); if (d == "(Ljava/lang/String;)V" || d == "(Ljava/lang/CharSequence;)V") o->s = S(a[1]); return true; }
            if (cls == "java/lang/String") {
                o->isStr = true; o->s.clear();
                if (d == "(Ljava/lang/String;)V") o->s = S(a[1]);
                else if (d.rfind("([B", 0) == 0) {
                    bool rng = d.compare(3, 2, "II") == 0; bool hasCs = d.find("Charset;") != std::string::npos || d.find("Ljava/lang/String;") != std::string::npos;
                    std::string cs = hasCs ? charsetArg(a.back()) : std::string("UTF-8");
                    o->s = decodeBytes(a[1].a, rng ? a[2].i : 0, rng ? a[3].i : -1, cs);
                }
                else if (d == "([C)V") o->s = strOfChars(a[1].a);
                else if (d == "([CII)V") o->s = strOfChars(a[1].a, a[2].i, a[3].i);
                return true;
            }
            if (cls == "java/util/ArrayList" || cls == "java/util/LinkedList" || cls == "java/util/Vector" || cls == "java/util/Stack" || cls == "java/util/ArrayDeque" ||
                cls == "java/util/concurrent/CopyOnWriteArrayList" || cls == "java/util/concurrent/ConcurrentLinkedDeque" || cls == "java/util/concurrent/LinkedBlockingDeque" || cls == "java/util/concurrent/ArrayBlockingQueue" || cls == "java/util/concurrent/ConcurrentLinkedQueue" || cls == "java/util/concurrent/LinkedBlockingQueue" || cls == "java/util/PriorityQueue" || cls == "java/util/concurrent/PriorityBlockingQueue") {
                o->nk = N_LIST;
                if (cls == "java/util/PriorityQueue" || cls == "java/util/concurrent/PriorityBlockingQueue") {   // fila de prioridade: lista ordenada (bt='P'), comparador em src
                    o->bt = 'P';
                    if (d == "(Ljava/util/Comparator;)V") o->src = a[1].a; else if (d == "(ILjava/util/Comparator;)V") o->src = a[2].a;
                    else if (d == "(Ljava/util/Collection;)V" || d == "(Ljava/util/PriorityQueue;)V") { o->arr = elems(a[1].a); sortVals(o->arr, nullptr); }
                    return true;
                }
                if (d == "(Ljava/util/Collection;)V") o->arr = elems(a[1].a); return true;
            }
            if (cls == "java/util/HashSet" || cls == "java/util/LinkedHashSet" || cls == "java/util/TreeSet") {
                o->nk = N_SET; o->md = std::make_shared<MapData>();
                if (cls == "java/util/TreeSet") {
                    o->md->tree = true;
                    if (d == "(Ljava/util/Comparator;)V") o->md->cmp = a[1].a;
                    else if (d == "(Ljava/util/SortedSet;)V" && a[1].a && a[1].a->md) o->md->cmp = a[1].a->md->cmp;
                }
                if (d == "(Ljava/util/Collection;)V" || d == "(Ljava/util/SortedSet;)V") { Value nul = VA(nullptr); for (auto& v : elems(a[1].a)) mput(*o->md, v, nul, nullptr); }
                return true;
            }
            if (cls == "java/util/HashMap" || cls == "java/util/LinkedHashMap" || cls == "java/util/TreeMap" || cls == "java/util/Hashtable" || cls == "java/util/Properties" ||
                cls == "java/util/concurrent/ConcurrentHashMap" || cls == "java/util/IdentityHashMap" || cls == "java/util/WeakHashMap" || cls == "java/util/EnumMap") {
                o->nk = N_MAP; o->md = std::make_shared<MapData>();
                if (cls == "java/util/TreeMap") {
                    o->md->tree = true;
                    if (d == "(Ljava/util/Comparator;)V") o->md->cmp = a[1].a;
                    else if (d == "(Ljava/util/SortedMap;)V" && a[1].a && a[1].a->md) o->md->cmp = a[1].a->md->cmp;
                }
                if (d == "(Ljava/util/Map;)V" || d == "(Ljava/util/SortedMap;)V") { Obj* m2 = a[1].a; for (size_t i = 0; i < m2->md->keys.size(); i++) if (m2->md->live[i]) mput(*o->md, m2->md->keys[i], m2->md->vals[i], nullptr); }
                return true;
            }
            if (cls == "java/util/Random" || cls == "java/security/SecureRandom") {
                o->nk = N_RANDOM;
                if (d == "(J)V") rseed(o, a[1].j);
                else { static int64_t uniq = 8682522807148012LL; uniq = (int64_t)((uint64_t)uniq * 1181783497276652981ULL);
                       rseed(o, uniq ^ std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()); }
                return true;
            }
            if (cls == "java/lang/Enum") { o->s = S(a[1]); o->pos = a[2].i; return true; }
            if (cls == "java/io/File") {
                o->nk = N_FILE;
                if (d == "(Ljava/lang/String;)V") o->s = S(a[1]);
                else { std::string par = a[1].a ? (a[1].a->nk == N_FILE || a[1].a->isStr ? a[1].a->s : "") : "", ch = S(a[2]);
                       o->s = par.empty() ? ch : (par.back() == '/' ? par + ch : par + "/" + ch); }
                while (o->s.size() > 1 && o->s.back() == '/') o->s.pop_back();
                return true;
            }
            if (miscStatic(cls, n, d, a, ret)) return true;
                        if (ioInit(cls, d, a, o)) return true;
            if (imgInit(cls, d, a, o)) return true;
            if (timeInit(cls, d, a, o)) return true;
            if (fmtInit(cls, d, a, o)) return true;
            if (cls == "java/lang/Object") return true;
            if (cls.rfind("java/util/concurrent/locks/", 0) == 0) { o->nk = N_CONC; o->s2 = cls; return true; }
            if (cls == "java/util/concurrent/ThreadPoolExecutor") { poolCtor(o, a); return true; }
            Class* kc = load(cls);
            if (subOf(kc, "java/lang/Throwable")) {
                if (o->trace.empty()) o->trace = currentTrace();
                captureFrames(o);
                if (d == "(Ljava/lang/String;)V") { o->s = S(a[1]); o->hasMsg = a[1].a != nullptr; if (!a[1].a) o->hasMsg = false; }
                else if (d == "(Ljava/lang/String;Ljava/lang/Throwable;)V") { o->hasMsg = a[1].a != nullptr; if (a[1].a) o->s = a[1].a->s; o->cause = a[2].a; }
                else if (d == "(Ljava/lang/Throwable;)V") { o->cause = a[1].a; if (a[1].a) { o->hasMsg = true; o->s = objToString(a[1].a); } }
                return true;
            }
            return true;
        }

        if ((cls == "java/lang/ThreadLocal" || cls == "java/lang/InheritableThreadLocal") && n != "<init>" && !a.empty() && a[0].a) {
            Obj* o = a[0].a; JT* me = curJT();   // um valor por thread, guardado no próprio ThreadLocal (tl)
            if (!o->tl) o->tl = std::make_shared<std::unordered_map<void*, Value>>();
            auto& M = *o->tl;
            if (n == "get") {
                auto it = M.find(me);
                if (it == M.end()) {
                    Value init = VA(nullptr); Method* m = o->cls ? findMethod(o->cls, "initialValue()Ljava/lang/Object;") : nullptr;
                    if (m) { std::vector<Value> aa{a[0]}; init = call(m, aa); }
                    M[me] = init; ret = init; return true;
                }
                ret = it->second; return true;
            }
            if (n == "set") { M[me] = a[1]; return true; }
            if (n == "remove") { M.erase(me); return true; }
        }
        if (cls == "java/lang/Object") {
            Obj* o = a.empty() ? nullptr : a[0].a;
            // super.hashCode()/equals()/toString() (invokespecial em Object) de uma classe Java que sobrescreve o método:
            // tem de dar a versão de identidade; hashOf/eqv/objToString chamariam o método sobrescrito de novo (recursão infinita, ex. Netty UniqueName).
            bool plainJava = o && o->cls && !o->isStr && !o->isSB && !o->isArr && !o->nk && !o->cls->native;
            if (n == "hashCode") { ret = VI(plainJava ? (int32_t)(((uintptr_t)o) >> 4) : hashOf(a[0])); return true; }
            if (n == "equals") return B(plainJava ? a[0].a == a[1].a : eqv(a[0], a[1]));
            if (n == "toString" && plainJava) { std::string nm = o->cls->name; for (auto& ch : nm) if (ch == '/') ch = '.'; char b2[24]; snprintf(b2, sizeof b2, "@%x", (unsigned)(((uintptr_t)o) >> 4)); return STR(nm + b2); }
            if (n == "toString") return STR(objToString(o));
            if (n == "getClass") { std::string nm = o->isArr ? "[" + o->s : o->cls->name; ret = VA(classObj(nm)); return true; }
            if (n == "clone" && o && o->isArr) { Obj* c = newObj(o->cls); c->isArr = true; c->s = o->s; c->arr = o->arr; ret = VA(c); return true; }
            if (n == "notify" || n == "notifyAll") { if (o) notifyOn(o, n == "notifyAll"); return true; }
            if (n == "wait") { int64_t ms = a.size() > 1 ? a[1].j : 0, ns = a.size() > 2 ? (int64_t)a[2].i : 0; if (ms < 0) jthrow("java/lang/IllegalArgumentException", "timeout value is negative"); int64_t t = ms > 1000000000000LL ? INT64_MAX / 8 : ms * 1000000LL + ns; waitOn(o, o, t > 0 ? t : 0); return true; }
        }
        if (cls == "java/lang/Throwable") {
            Obj* o = a[0].a;
            if (n == "getMessage" || n == "getLocalizedMessage") { ret = VA(o->hasMsg ? newStr(o->s) : nullptr); return true; }
            if (n == "toString") return STR(throwableStr(o));
            if (n == "getCause") { ret = VA(o->cause); return true; }
            if (n == "initCause") { o->cause = a[1].a; ret = a[0]; return true; }
            if (n == "fillInStackTrace") { ret = a[0]; return true; }
            if (n == "getStackTrace" && o->mode == 1) { Obj* arr = newArr('L', 0); arr->arr = o->arr; ret = VA(arr); return true; }
            if (n == "getStackTrace") { Obj* arr = newArr('L', 0); for (Method* m : o->frames) arr->arr.push_back(VA(makeSTE(m->cls->name, m->name))); ret = VA(arr); return true; }
            if (n == "setStackTrace") { o->mode = 1; o->arr = a[1].a ? a[1].a->arr : std::vector<Value>(); return true; }
            if (n == "addSuppressed") return true;
            if (n == "printStackTrace") {
                std::string s = throwableStr(o) + "\n";
                for (Obj* c = o->cause; c; c = c->cause) s += "Caused by: " + throwableStr(c) + "\n";
                fwrite(s.data(), 1, s.size(), stderr); return true;
            }
        }
        if (cls == "java/lang/Enum") {
            if (n == "name" || n == "toString") return STR(a[0].a->s);
            if (n == "ordinal") { ret = VI(a[0].a->pos); return true; }
            if (n == "compareTo") { ret = VI(a[0].a->pos - a[1].a->pos); return true; }
            if (n == "getDeclaringClass") { Class* k = a[0].a->cls; while (k->super && k->super->name != "java/lang/Enum") k = k->super; ret = VA(classObj(k->name)); return true; }
            if (n == "valueOf") {
                Class* ec = load(a[0].a->s); ensureInit(ec); Value* vals = findStatic(ec, "$VALUES");
                if (vals && vals->a) for (auto& v : vals->a->arr) if (v.a->s == S(a[1])) { ret = v; return true; }
                jthrow("java/lang/IllegalArgumentException", "No enum constant " + dotted(a[0].a->s) + "." + S(a[1]));
            }
        }
        if (cls == "java/io/PrintStream") {
            FILE* f = a[0].a->fd == 2 ? stderr : stdout;
            if (n == "println" || n == "print") {
                std::string s = d == "()V" ? "" : conv(a[1], dc);
                if (n == "println") s += "\n";
                fwrite(s.data(), 1, s.size(), f); return true;
            }
            if (n == "printf" || n == "format") { std::string s = jformat(S(a[d[1] == 'L' && d.find("Locale") != std::string::npos ? 2 : 1]), a.back().a); fwrite(s.data(), 1, s.size(), f); ret = a[0]; return true; }
            if (n == "flush" || n == "close") { fflush(f); return true; }
            if (n == "write") { fputc(a[1].i, f); return true; }
        }
        if (cls == "java/lang/StringBuilder" || cls == "java/lang/StringBuffer") {
            std::string& s = a[0].a->s;
            if (n == "append") {
                if (d == "([CII)Ljava/lang/StringBuilder;") s += strOfChars(a[1].a, a[2].i, a[3].i);
                else if (d == "(Ljava/lang/CharSequence;II)Ljava/lang/StringBuilder;") s += S(a[1]).substr(a[2].i, a[3].i - a[2].i);
                else s += conv(a[1], dc);
                ret = a[0]; return true;
            }
            if (n == "toString") return STR(s);
            if (!isAscii(s) && (n == "length" || n == "charAt" || n == "insert" || n == "setLength" || n == "deleteCharAt" || n == "delete" || n == "setCharAt" || n == "indexOf" || n == "reverse" || n == "substring")) {
                std::vector<uint16_t> w = u16(s); int len = (int)w.size();
                if (n == "length") { ret = VI(len); return true; }
                if (n == "charAt") { if ((uint32_t)a[1].i >= (uint32_t)len) jthrow("java/lang/StringIndexOutOfBoundsException", "index " + std::to_string(a[1].i) + ",length " + std::to_string(len)); ret = VI(w[a[1].i]); return true; }
                if (n == "insert") { if (a[1].i < 0 || a[1].i > len) jthrow("java/lang/StringIndexOutOfBoundsException", "offset " + std::to_string(a[1].i)); auto ins = u16(conv(a[2], RA()[1])); w.insert(w.begin() + a[1].i, ins.begin(), ins.end()); s = fromU16(w); ret = a[0]; return true; }
                if (n == "setLength") { w.resize(a[1].i, 0); s = fromU16(w); return true; }
                if (n == "deleteCharAt") { if ((uint32_t)a[1].i >= (uint32_t)len) jthrow("java/lang/StringIndexOutOfBoundsException", "index " + std::to_string(a[1].i) + ",length " + std::to_string(len)); w.erase(w.begin() + a[1].i); s = fromU16(w); ret = a[0]; return true; }
                if (n == "delete") { int e = std::min(a[2].i, len); if (a[1].i < 0 || a[1].i > e) jthrow("java/lang/StringIndexOutOfBoundsException", ""); w.erase(w.begin() + a[1].i, w.begin() + e); s = fromU16(w); ret = a[0]; return true; }
                if (n == "setCharAt") { if ((uint32_t)a[1].i >= (uint32_t)len) jthrow("java/lang/StringIndexOutOfBoundsException", ""); w[a[1].i] = (uint16_t)a[2].i; s = fromU16(w); return true; }
                if (n == "indexOf") { ret = VI(u16find(w, u16(S(a[1])), a.size() > 2 ? std::max(0, a[2].i) : 0)); return true; }
                if (n == "reverse") { std::reverse(w.begin(), w.end()); s = fromU16(w); ret = a[0]; return true; }
                if (n == "substring") { int b = a[1].i, e = a.size() > 2 ? a[2].i : len; if (b < 0 || e > len || b > e) jthrow("java/lang/StringIndexOutOfBoundsException", "start " + std::to_string(b) + ", end " + std::to_string(e) + ", length " + std::to_string(len)); return STR(fromU16(w.data() + b, e - b)); }
            }
            if (n == "length") { ret = VI((int32_t)s.size()); return true; }
            if (n == "charAt") { if ((uint32_t)a[1].i >= s.size()) jthrow("java/lang/StringIndexOutOfBoundsException", "index " + std::to_string(a[1].i) + ",length " + std::to_string(s.size())); ret = VI((uint8_t)s[a[1].i]); return true; }
            if (n == "insert") { if (a[1].i < 0 || (size_t)a[1].i > s.size()) jthrow("java/lang/StringIndexOutOfBoundsException", "offset " + std::to_string(a[1].i)); s.insert(a[1].i, conv(a[2], RA()[1])); ret = a[0]; return true; }
            if (n == "reverse") { std::reverse(s.begin(), s.end()); ret = a[0]; return true; }
            if (n == "setLength") { s.resize(a[1].i, '\0'); return true; }
            if (n == "deleteCharAt") { if ((uint32_t)a[1].i >= s.size()) jthrow("java/lang/StringIndexOutOfBoundsException", "index " + std::to_string(a[1].i) + ",length " + std::to_string(s.size())); s.erase(a[1].i, 1); ret = a[0]; return true; }
            if (n == "delete") { int e = std::min<int>(a[2].i, (int)s.size()); if (a[1].i < 0 || a[1].i > e) jthrow("java/lang/StringIndexOutOfBoundsException", ""); s.erase(a[1].i, e - a[1].i); ret = a[0]; return true; }
            if (n == "setCharAt") { if ((uint32_t)a[1].i >= s.size()) jthrow("java/lang/StringIndexOutOfBoundsException", ""); s[a[1].i] = (char)a[2].i; return true; }
            if (n == "indexOf") { size_t p = s.find(S(a[1])); ret = VI(p == std::string::npos ? -1 : (int)p); return true; }
            if (n == "substring" || n == "subSequence") {
                int len = (int)s.size(), b = a[1].i, e = a.size() > 2 ? a[2].i : len;
                if (b < 0 || e > len || b > e) jthrow("java/lang/StringIndexOutOfBoundsException", "start " + std::to_string(b) + ", end " + std::to_string(e) + ", length " + std::to_string(len));
                ret = VA(newStr(s.substr(b, e - b))); return true;
            }
            if (n == "lastIndexOf") { size_t p = a.size() > 2 ? s.rfind(S(a[1]), a[2].i < 0 ? std::string::npos : (size_t)a[2].i) : s.rfind(S(a[1])); ret = VI(p == std::string::npos ? -1 : (int)p); return true; }
            if (n == "replace" && a.size() == 4) {
                int len = (int)s.size(), b = a[1].i, e = std::min<int>(a[2].i, len);
                if (b < 0 || b > len || b > e) jthrow("java/lang/StringIndexOutOfBoundsException", "start " + std::to_string(b) + ", end " + std::to_string(a[2].i) + ", length " + std::to_string(len));
                s.replace(b, e - b, S(a[3])); ret = a[0]; return true;
            }
            if (n == "isEmpty") return B(s.empty());
            if (n == "capacity") { ret = VI((int32_t)std::max<size_t>(16, s.size())); return true; }
        }
        if (cls == "java/lang/String") {
            if (n == "valueOf" || n == "copyValueOf") { if (d == "([C)Ljava/lang/String;") return STR(strOfChars(a[0].a)); return STR(conv(a[0], dc)); }
            if (n == "format") {
                if (d == "(Ljava/lang/String;[Ljava/lang/Object;)Ljava/lang/String;") return STR(jformat(S(a[0]), a[1].a));
                return STR(jformat(S(a[1]), a[2].a));
            }
            if (n == "join") {
                std::string sep = S(a[0]); std::vector<Value> items = elems(a[1].a); std::string r;
                for (size_t i = 0; i < items.size(); i++) { if (i) r += sep; r += objToString(items[i].a); }
                return STR(r);
            }
            const std::string& s = S(a[0]);
            if (!isAscii(s) && (n == "length" || n == "charAt" || n == "codePointAt" || n == "toCharArray" || n == "substring" || n == "subSequence" || n == "indexOf" || n == "lastIndexOf" || n == "getChars" || n == "compareTo" || (n == "replace" && d[1] == 'C'))) {
                std::vector<uint16_t> w = u16(s); int len = (int)w.size();
                if (n == "length") { ret = VI(len); return true; }
                if (n == "charAt" || n == "codePointAt") {
                    if ((uint32_t)a[1].i >= (uint32_t)len) jthrow("java/lang/StringIndexOutOfBoundsException", "index " + std::to_string(a[1].i) + ",length " + std::to_string(len));
                    uint32_t c = w[a[1].i];
                    if (n == "codePointAt" && c >= 0xD800 && c < 0xDC00 && a[1].i + 1 < len && w[a[1].i + 1] >= 0xDC00 && w[a[1].i + 1] < 0xE000) c = 0x10000 + ((c - 0xD800) << 10) + (w[a[1].i + 1] - 0xDC00);
                    ret = VI((int32_t)c); return true;
                }
                if (n == "toCharArray") { Obj* arr = newArr('C', 0); for (uint16_t ch : w) arr->arr.push_back(VI(ch)); ret = VA(arr); return true; }
                if (n == "substring" || n == "subSequence") {
                    int b = a[1].i, e = a.size() > 2 ? a[2].i : len;
                    if (b < 0 || e > len || b > e) jthrow("java/lang/StringIndexOutOfBoundsException", "begin " + std::to_string(b) + ", end " + std::to_string(e) + ", length " + std::to_string(len));
                    return STR(fromU16(w.data() + b, e - b));
                }
                if (n == "indexOf" || n == "lastIndexOf") {
                    std::vector<uint16_t> nd; if (d[1] == 'I') { uint32_t c = (uint32_t)a[1].i; if (c >= 0x10000) { c -= 0x10000; nd = {(uint16_t)(0xD800 + (c >> 10)), (uint16_t)(0xDC00 + (c & 0x3FF))}; } else nd = {(uint16_t)c}; } else nd = u16(S(a[1]));
                    ret = VI(n == "indexOf" ? u16find(w, nd, a.size() > 2 ? (size_t)std::max(0, a[2].i) : 0) : u16rfind(w, nd, a.size() > 2 ? a[2].i : (long)len)); return true;
                }
                if (n == "getChars") { int sb = a[1].i, se = a[2].i, db = a[4].i; Obj* dst = a[3].a; if (!dst) jthrow("java/lang/NullPointerException", ""); if (sb < 0 || se > len || sb > se || db < 0 || db + (se - sb) > (int)dst->arr.size()) jthrow("java/lang/StringIndexOutOfBoundsException", "getChars"); for (int i = sb; i < se; i++) dst->arr[db + i - sb] = VI(w[i]); return true; }
                if (n == "compareTo") { auto t = u16(S(a[1])); size_t i = 0; while (i < w.size() && i < t.size() && w[i] == t[i]) i++; ret = VI(i < w.size() && i < t.size() ? (int)w[i] - (int)t[i] : (int)w.size() - (int)t.size()); return true; }
                if (n == "replace") { for (auto& ch : w) if (ch == (uint16_t)a[1].i) ch = (uint16_t)a[2].i; return STR(fromU16(w)); }
            }
            if (n == "length") { ret = VI((int32_t)s.size()); return true; }
            if (n == "isEmpty") return B(s.empty());
            if (n == "charAt") { if ((uint32_t)a[1].i >= s.size()) jthrow("java/lang/StringIndexOutOfBoundsException", "index " + std::to_string(a[1].i) + ",length " + std::to_string(s.size())); ret = VI((uint8_t)s[a[1].i]); return true; }
            if (n == "equals") return B(a[1].a && a[1].a->isStr && a[1].a->s == s);
            if (n == "equalsIgnoreCase") { if (!a[1].a) return B(false); const std::string& t = a[1].a->s; if (t.size() != s.size()) return B(false); for (size_t i = 0; i < s.size(); i++) if (tolower((unsigned char)s[i]) != tolower((unsigned char)t[i])) return B(false); return B(true); }
            if (n == "hashCode") { ret = VI(hashOf(a[0])); return true; }
            if (n == "toString" || n == "intern" || n == "trim" || n == "strip") {
                if (n == "toString") { ret = a[0]; return true; }
                if (n == "intern") { ret = VA(intern(s)); return true; }
                size_t b = 0, e = s.size(); while (b < e && (unsigned char)s[b] <= ' ') b++; while (e > b && (unsigned char)s[e - 1] <= ' ') e--;
                return STR(s.substr(b, e - b));
            }
            if (n == "getChars") { int sb = a[1].i, se = a[2].i, db = a[4].i; Obj* dst = a[3].a; if (!dst) jthrow("java/lang/NullPointerException", ""); if (sb < 0 || se > (int)s.size() || sb > se || db < 0 || db + (se - sb) > (int)dst->arr.size()) jthrow("java/lang/StringIndexOutOfBoundsException", "getChars"); for (int i = sb; i < se; i++) dst->arr[db + i - sb] = VI((uint8_t)s[i]); return true; }
            if (n == "codePointAt") { if ((uint32_t)a[1].i >= s.size()) jthrow("java/lang/StringIndexOutOfBoundsException", "index " + std::to_string(a[1].i)); ret = VI((uint8_t)s[a[1].i]); return true; }
            if (n == "concat") return STR(s + S(a[1]));
            if (n == "compareTo" && !isAscii(S(a[1]))) { auto w = u16(s), t = u16(S(a[1])); size_t i = 0; while (i < w.size() && i < t.size() && w[i] == t[i]) i++; ret = VI(i < w.size() && i < t.size() ? (int)w[i] - (int)t[i] : (int)w.size() - (int)t.size()); return true; }
            if (n == "compareTo") { int c = s.compare(S(a[1])); ret = VI(c); if (c) { size_t i = 0; const std::string& t = a[1].a->s; while (i < s.size() && i < t.size() && s[i] == t[i]) i++; ret = VI(i < s.size() && i < t.size() ? (int)(unsigned char)s[i] - (int)(unsigned char)t[i] : (int)s.size() - (int)t.size()); } return true; }
            if (n == "compareToIgnoreCase") { std::string x = s, y = S(a[1]); for (auto& c : x) c = tolower(c); for (auto& c : y) c = tolower(c); ret = VI(x.compare(y) < 0 ? -1 : x.compare(y) > 0 ? 1 : 0); return true; }
            if (n == "indexOf" || n == "lastIndexOf") {
                std::string needle = (d[1] == 'I') ? std::string(1, (char)a[1].i) : S(a[1]);
                size_t p;
                if (n == "indexOf") p = s.find(needle, a.size() > 2 ? (size_t)std::max(0, a[2].i) : 0);
                else p = a.size() > 2 ? s.rfind(needle, a[2].i) : s.rfind(needle);
                ret = VI(p == std::string::npos ? -1 : (int)p); return true;
            }
            if (n == "contains") return B(s.find(S(a[1])) != std::string::npos);
            if (n == "startsWith") { size_t off = a.size() > 2 ? a[2].i : 0; const std::string& t = S(a[1]); return B(off <= s.size() && s.compare(off, t.size(), t) == 0); }
            if (n == "endsWith") { const std::string& t = S(a[1]); return B(s.size() >= t.size() && s.compare(s.size() - t.size(), t.size(), t) == 0); }
            if (n == "substring" || n == "subSequence") {
                int b = a[1].i, e = a.size() > 2 ? a[2].i : (int)s.size();
                if (b < 0 || e > (int)s.size() || b > e) jthrow("java/lang/StringIndexOutOfBoundsException", "begin " + std::to_string(b) + ", end " + std::to_string(e) + ", length " + std::to_string(s.size()));
                return STR(s.substr(b, e - b));
            }
            if (n == "toUpperCase" || n == "toLowerCase") { std::string t = s; for (auto& ch : t) ch = n == "toUpperCase" ? toupper(ch) : tolower(ch); return STR(t); }
            if (n == "replace") {
                std::string from = (d[1] == 'C') ? std::string(1, (char)a[1].i) : S(a[1]), to = (d[1] == 'C') ? std::string(1, (char)a[2].i) : S(a[2]), r;
                if (from.empty()) return STR(s);
                size_t p = 0, q; while ((q = s.find(from, p)) != std::string::npos) { r += s.substr(p, q - p) + to; p = q + from.size(); }
                return STR(r + s.substr(p));
            }
            if (n == "toCharArray") { Obj* arr = newArr('C', 0); for (unsigned char ch : s) arr->arr.push_back(VI(ch)); ret = VA(arr); return true; }
            if (n == "getBytes") { ret = VA(encodeString(s, a.size() > 1 ? charsetArg(a[1]) : std::string("UTF-8"))); return true; }
            if (n == "split") { auto parts = jsplit(s, S(a[1]), a.size() > 2 ? a[2].i : 0); Obj* arr = newArr('L', 0); for (auto& p : parts) arr->arr.push_back(VA(newStr(p))); ret = VA(arr); return true; }
        }
        if (cls == "java/lang/System") {
            if (n == "currentTimeMillis") { ret = VJ(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count()); return true; }
            if (n == "nanoTime") { ret = VJ(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()); return true; }
            if (n == "exit") { fflush(stdout); fflush(stderr); throw (int)a[0].i; }
            if (n == "lineSeparator") return STR("\n");
            if (n == "identityHashCode") { ret = VI((int32_t)(((uintptr_t)a[0].a) >> 4)); return true; }
            if (n == "getSecurityManager") { ret = VA(nullptr); return true; }
            if (n == "getProperties") { initProps(); Obj* pr = newObj(load("java/util/Properties")); pr->nk = N_MAP; pr->md = std::make_shared<MapData>(); for (auto& kv : props) mput(*pr->md, VA(newStr(kv.first)), VA(newStr(kv.second)), nullptr); ret = VA(pr); return true; }
            if (n == "getenv") { ret = VA(nullptr); return true; }
            if (n == "setOut" || n == "setErr") { (n == "setErr" ? sysErr : sysOut) = a[0].a; return true; }
            if (n == "setIn") return true;
            if (n == "gc" || n == "setOut" || n == "setErr" || n == "load" || n == "loadLibrary") return true;
            if (n == "setProperty") { initProps(); std::string k = S(a[0]); auto it = props.find(k); Value old = VA(it == props.end() ? nullptr : newStr(it->second)); props[k] = S(a[1]); ret = old; return true; }
            if (n == "getProperty") { initProps(); auto it = props.find(S(a[0])); if (it != props.end()) return STR(it->second); ret = a.size() > 1 ? a[1] : VA(nullptr); return true; }
            if (n == "clearProperty") { initProps(); auto it = props.find(S(a[0])); ret = VA(it == props.end() ? nullptr : newStr(it->second)); if (it != props.end()) props.erase(it); return true; }
            if (n == "arraycopy") {
                Obj *s2 = a[0].a, *t = a[2].a; int sp = a[1].i, tp = a[3].i, len = a[4].i;
                if (!s2 || !t) jthrow("java/lang/NullPointerException", "");
                if (sp < 0 || tp < 0 || len < 0 || sp + len > (int)s2->arr.size() || tp + len > (int)t->arr.size()) jthrow("java/lang/ArrayIndexOutOfBoundsException", "arraycopy: last source index " + std::to_string(sp + len) + " out of bounds for length " + std::to_string(s2->arr.size()));
                std::vector<Value> tmp(s2->arr.begin() + sp, s2->arr.begin() + sp + len);
                std::copy(tmp.begin(), tmp.end(), t->arr.begin() + tp); return true;
            }
        }
        if (cls == "java/lang/Math" || cls == "java/lang/StrictMath") {
            char k = d[1];
            if (n == "abs") { ret = k == 'I' ? VI(a[0].i < 0 ? (int32_t)(0u - (uint32_t)a[0].i) : a[0].i) : k == 'J' ? VJ(a[0].j < 0 ? -a[0].j : a[0].j) : k == 'F' ? VF(std::fabs(a[0].f)) : VD(std::fabs(a[0].d)); return true; }
            if (n == "max" || n == "min") {
                bool mx = n == "max";
                if (k == 'I') ret = VI(mx ? std::max(a[0].i, a[1].i) : std::min(a[0].i, a[1].i));
                else if (k == 'J') ret = VJ(mx ? std::max(a[0].j, a[1].j) : std::min(a[0].j, a[1].j));
                else if (k == 'F') ret = VF(mx ? std::max(a[0].f, a[1].f) : std::min(a[0].f, a[1].f));
                else ret = VD(mx ? std::max(a[0].d, a[1].d) : std::min(a[0].d, a[1].d));
                return true;
            }
            if (n == "round" && k == 'F') { ret = VI(d2i(std::floor((double)a[0].f + 0.5))); return true; }
            if (n == "round" && k == 'D') { ret = VJ(d2l(std::floor(a[0].d + 0.5))); return true; }
            if (n == "floorMod") { if (k == 'I') { int32_t m = a[1].i; if (!m) jthrow("java/lang/ArithmeticException", "/ by zero"); int32_t r = a[0].i % m; if (r != 0 && ((r ^ m) < 0)) r += m; ret = VI(r); } else { int64_t m = a[1].j; if (!m) jthrow("java/lang/ArithmeticException", "/ by zero"); int64_t r = a[0].j % m; if (r != 0 && ((r ^ m) < 0)) r += m; ret = VJ(r); } return true; }
            if (n == "floorDiv") { if (k == 'I') { int32_t m = a[1].i; if (!m) jthrow("java/lang/ArithmeticException", "/ by zero"); int32_t q = a[0].i / m; if ((a[0].i % m != 0) && ((a[0].i ^ m) < 0)) q--; ret = VI(q); } else { int64_t m = a[1].j; if (!m) jthrow("java/lang/ArithmeticException", "/ by zero"); int64_t q = a[0].j / m; if ((a[0].j % m != 0) && ((a[0].j ^ m) < 0)) q--; ret = VJ(q); } return true; }
            if (n == "random") { ret = VD(rand() / (RAND_MAX + 1.0)); return true; }
            double x = a.empty() ? 0 : a[0].d;
            if (n == "sqrt") { ret = VD(std::sqrt(x)); return true; } if (n == "sin") { ret = VD(std::sin(x)); return true; }
            if (n == "cos") { ret = VD(std::cos(x)); return true; } if (n == "tan") { ret = VD(std::tan(x)); return true; }
            if (n == "floor") { ret = VD(std::floor(x)); return true; } if (n == "ceil") { ret = VD(std::ceil(x)); return true; }
            if (n == "atan") { ret = VD(std::atan(x)); return true; } if (n == "asin") { ret = VD(std::asin(x)); return true; }
            if (n == "acos") { ret = VD(std::acos(x)); return true; } if (n == "exp") { ret = VD(std::exp(x)); return true; }
            if (n == "log") { ret = VD(std::log(x)); return true; } if (n == "log10") { ret = VD(std::log10(x)); return true; }
            if (n == "cbrt") { ret = VD(std::cbrt(x)); return true; } if (n == "rint") { ret = VD(std::nearbyint(x)); return true; }
            if (n == "toRadians") { ret = VD(x / 180.0 * M_PI); return true; } if (n == "toDegrees") { ret = VD(x * 180.0 / M_PI); return true; }
            if (n == "signum") { ret = VD(x > 0 ? 1.0 : x < 0 ? -1.0 : x); return true; }
            if (n == "pow") { ret = VD(std::pow(a[0].d, a[1].d)); return true; }
            if (n == "atan2") { ret = VD(std::atan2(a[0].d, a[1].d)); return true; }
            if (n == "hypot") { ret = VD(std::hypot(a[0].d, a[1].d)); return true; }
        }
        // ---- caixas: Integer, Long, Short, Byte, Float, Double, Boolean, Character
        {
            char bt = 0;
            if (cls == "java/lang/Integer") bt = 'I'; else if (cls == "java/lang/Long") bt = 'J'; else if (cls == "java/lang/Short") bt = 'S';
            else if (cls == "java/lang/Byte") bt = 'B'; else if (cls == "java/lang/Float") bt = 'F'; else if (cls == "java/lang/Double") bt = 'D';
            else if (cls == "java/lang/Boolean") bt = 'Z'; else if (cls == "java/lang/Character") bt = 'C';
            if (bt) {
                auto mk = [&](double dv, int64_t iv) -> Value { switch (bt) { case 'J': return VJ(iv); case 'F': return VF((float)dv); case 'D': return VD(dv); default: return VI((int32_t)iv); } };
                if (n == "valueOf" && d[1] != 'L') { ret = VA(box(bt, a[0])); return true; }
                if (n == "valueOf" || n == "parseInt" || n == "parseLong" || n == "parseShort" || n == "parseByte" || n == "parseDouble" || n == "parseFloat" || n == "parseBoolean" || n == "decode") {
                    if (bt == 'Z') { std::string t = a[0].a ? a[0].a->s : ""; for (auto& c : t) c = tolower(c); Value v = VI(t == "true"); if (n == "valueOf") ret = VA(box('Z', v)); else ret = v; return true; }
                    const std::string& t = S(a[0]); char* e = nullptr;
                    int radix = (d.find("I)") != std::string::npos && a.size() > 1) ? a[1].i : 10;
                    if (bt == 'F' || bt == 'D') {
                        double v = strtod(t.c_str(), &e); size_t b = t.find_first_not_of(" \t");
                        if (t.empty() || b == std::string::npos || (*e && !(e[0] == 'f' || e[0] == 'F' || e[0] == 'd' || e[0] == 'D'))) jthrow("java/lang/NumberFormatException", t.empty() ? "empty String" : "For input string: \"" + t + "\"");
                        Value r = bt == 'F' ? VF((float)v) : VD(v); if (n == "valueOf") ret = VA(box(bt, r)); else ret = r; return true;
                    }
                    errno = 0; long long v = strtoll(t.c_str(), &e, radix);
                    if (t.empty() || *e || errno == ERANGE || (bt == 'I' && (v > INT_MAX || v < INT_MIN)) || (bt == 'S' && (v > 32767 || v < -32768)) || (bt == 'B' && (v > 127 || v < -128)))
                        { errno = 0; jthrow("java/lang/NumberFormatException", "For input string: \"" + t + "\"" + (radix != 10 ? " under radix " + std::to_string(radix) : "")); }
                    Value r = mk(0, v); if (n == "valueOf") ret = VA(box(bt, r)); else ret = r; return true;
                }
                if (n == "toString" && d[1] != ')') {
                    char rc = d[1]; char b[64];
                    if (a.size() == 2 && bt == 'I') { std::string r; int64_t v = a[0].i; int radix = a[1].i; bool neg = v < 0; uint64_t u = neg ? -v : v; if (!u) r = "0"; while (u) { r += "0123456789abcdefghijklmnopqrstuvwxyz"[u % radix]; u /= radix; } if (neg) r += '-'; std::reverse(r.begin(), r.end()); return STR(r); }
                    (void)b; return STR(conv(a[0], rc == 'S' || rc == 'B' ? 'I' : rc));
                }
                if (n == "toHexString") { char b[32]; if (bt == 'J') snprintf(b, sizeof b, "%llx", (unsigned long long)a[0].j); else snprintf(b, sizeof b, "%x", (unsigned)a[0].i); return STR(b); }
                if (n == "toBinaryString") { uint64_t u = bt == 'J' ? (uint64_t)a[0].j : (uint32_t)a[0].i; std::string r; if (!u) r = "0"; while (u) { r += (u & 1) ? '1' : '0'; u >>= 1; } std::reverse(r.begin(), r.end()); return STR(r); }
                if (n == "compare") { if (bt == 'J') ret = VI(a[0].j < a[1].j ? -1 : a[0].j > a[1].j ? 1 : 0); else if (bt == 'F') ret = VI(a[0].f < a[1].f ? -1 : a[0].f > a[1].f ? 1 : 0); else if (bt == 'D') ret = VI(a[0].d < a[1].d ? -1 : a[0].d > a[1].d ? 1 : 0); else ret = VI(a[0].i < a[1].i ? -1 : a[0].i > a[1].i ? 1 : 0); return true; }
                if (n == "hashCode" && d[1] != ')') { Obj* t = box(bt, a[0]); ret = VI(hashOf(VA(t))); return true; }
                if (n == "isNaN") { ret = VI(bt == 'F' ? std::isnan(a[0].f) : std::isnan(a[0].d)); return true; }
                if (n == "isInfinite") { ret = VI(bt == 'F' ? std::isinf(a[0].f) : std::isinf(a[0].d)); return true; }
                if (n == "signum" && bt == 'I') { ret = VI(a[0].i > 0 ? 1 : a[0].i < 0 ? -1 : 0); return true; }
                if (n == "bitCount") { ret = VI(bt == 'J' ? __builtin_popcountll((uint64_t)a[0].j) : __builtin_popcount((uint32_t)a[0].i)); return true; }
                if (n == "numberOfTrailingZeros") { ret = VI(bt == 'J' ? (a[0].j ? __builtin_ctzll((uint64_t)a[0].j) : 64) : (a[0].i ? __builtin_ctz((uint32_t)a[0].i) : 32)); return true; }
                if (n == "numberOfLeadingZeros") { ret = VI(bt == 'J' ? (a[0].j ? __builtin_clzll((uint64_t)a[0].j) : 64) : (a[0].i ? __builtin_clz((uint32_t)a[0].i) : 32)); return true; }
                if ((bt == 'I' || bt == 'J' || bt == 'S') && !a.empty()) {
                    bool L64 = bt == 'J'; uint64_t u = L64 ? (uint64_t)a[0].j : (uint32_t)a[0].i; int bits = L64 ? 64 : 32;
                    auto R = [&](uint64_t x) { ret = L64 ? VJ((int64_t)x) : VI((int32_t)(uint32_t)x); return true; };
                    if (n == "highestOneBit") return R(u ? (1ULL << (63 - __builtin_clzll(u))) : 0);
                    if (n == "lowestOneBit") return R(u & (~u + 1));
                    if (n == "reverse" && bt != 'S') { uint64_t r = 0; for (int i = 0; i < bits; i++) if (u & (1ULL << i)) r |= 1ULL << (bits - 1 - i); return R(r); }
                    if (n == "reverseBytes") { if (bt == 'S') { ret = VI((int16_t)__builtin_bswap16((uint16_t)a[0].i)); return true; } return R(L64 ? __builtin_bswap64(u) : __builtin_bswap32((uint32_t)u)); }
                    if ((n == "rotateLeft" || n == "rotateRight") && a.size() == 2) {
                        int dd = a[1].i & (bits - 1); if (n == "rotateRight") dd = (bits - dd) & (bits - 1);
                        uint64_t mask = L64 ? ~0ULL : 0xFFFFFFFFULL; uint64_t r = dd ? (((u << dd) | (u >> (bits - dd))) & mask) : u; return R(r);
                    }
                    if (n == "toOctalString") { char b[40]; snprintf(b, sizeof b, "%llo", (unsigned long long)u); return STR(b); }
                    if (n == "compareUnsigned") { uint64_t v = L64 ? (uint64_t)a[1].j : (uint32_t)a[1].i; ret = VI(u < v ? -1 : u > v ? 1 : 0); return true; }
                    if (n == "divideUnsigned" || n == "remainderUnsigned") {
                        uint64_t v = L64 ? (uint64_t)a[1].j : (uint32_t)a[1].i; if (!v) jthrow("java/lang/ArithmeticException", "/ by zero");
                        return R(n == "divideUnsigned" ? u / v : u % v);
                    }
                    if (n == "toUnsignedLong" && !L64) { ret = VJ((int64_t)(uint32_t)a[0].i); return true; }
                    if (n == "toUnsignedString") return STR(std::to_string((unsigned long long)u));
                }
                if (n == "doubleToLongBits" || n == "doubleToRawLongBits") { int64_t b2; memcpy(&b2, &a[0].d, 8); ret = VJ(b2); return true; }
                if (n == "longBitsToDouble") { double dv; memcpy(&dv, &a[0].j, 8); ret = VD(dv); return true; }
                if (n == "floatToIntBits" || n == "floatToRawIntBits") { int32_t b2; memcpy(&b2, &a[0].f, 4); ret = VI(b2); return true; }
                if (n == "intBitsToFloat") { float fv; memcpy(&fv, &a[0].i, 4); ret = VF(fv); return true; }
                if (bt == 'C') {
                    int c = a.empty() ? 0 : a[0].i;
                    if (n == "isDigit") return B(c >= '0' && c <= '9'); if (n == "isLetter" || n == "isAlphabetic") return B(isalpha(c) || c > 127);
                    if (n == "isLetterOrDigit") return B(isalnum(c) || c > 127); if (n == "isWhitespace" || n == "isSpaceChar") return B(c == ' ' || (c >= 9 && c <= 13));
                    if (n == "isUpperCase") return B(c >= 'A' && c <= 'Z'); if (n == "isLowerCase") return B(c >= 'a' && c <= 'z');
                    if (n == "toUpperCase") { ret = VI(c >= 'a' && c <= 'z' ? c - 32 : c); return true; } if (n == "toLowerCase") { ret = VI(c >= 'A' && c <= 'Z' ? c + 32 : c); return true; }
                    if (n == "getNumericValue" || n == "digit") { int v = isdigit(c) ? c - '0' : isalpha(c) ? tolower(c) - 'a' + 10 : -1; if (n == "digit" && v >= a[1].i) v = -1; ret = VI(v); return true; }
                }
            }
        }
        if (cls == "java/security/AccessController") {
            if (n == "doPrivileged" || n == "doPrivilegedWithCombiner") {
                Obj* act = a[0].a; if (!act) jthrow("java/lang/NullPointerException", "");
                Method* m = findMethod(act->cls, "run()Ljava/lang/Object;"); if (!m) die("PrivilegedAction sem run()");
                std::vector<Value> args{VA(act)}; ret = call(m, args); return true;
            }
            if (n == "getContext") { ret = VA(dummy(dummyThread, "java/lang/Thread")); return true; }
            if (n == "checkPermission") return true;
        }
        if (n == "getBoolean" && cls == "java/lang/Boolean") { initProps(); auto it = props.find(S(a[0])); std::string v = it == props.end() ? "" : it->second; for (auto& ch : v) ch = (char)tolower(ch); return B(v == "true"); }
        if ((n == "getInteger" && cls == "java/lang/Integer") || (n == "getLong" && cls == "java/lang/Long")) {
            initProps(); auto it = props.find(S(a[0])); bool isI = cls == "java/lang/Integer";
            if (it != props.end()) { char* e = nullptr; long long v = strtoll(it->second.c_str(), &e, 10); if (e && *e == 0 && !it->second.empty()) { ret = VA(box(isI ? 'I' : 'J', isI ? VI((int32_t)v) : VJ(v))); return true; } }
            ret = a.size() > 1 ? (d.find(";)") != std::string::npos || d.find("Ljava/lang/Integer;)") != std::string::npos || d.find("Ljava/lang/Long;)") != std::string::npos ? a[1] : VA(box(isI ? 'I' : 'J', a[1]))) : VA(nullptr); return true;
        }
        if (cls == "java/nio/ByteOrder" && n == "nativeOrder") { ret = VA(byteOrderObj(false)); return true; }
        if (cls.rfind("java/nio/", 0) == 0 && bufType(cls)) {
            char bt = bufType(cls);
            if (n == "allocate" || n == "allocateDirect") { ret = VA(newBuf(bt, a[0].i, n == "allocateDirect")); return true; }
            if (n == "wrap") { Obj* arr = a[0].a; int len = arr ? (int)arr->arr.size() : 0; ret = VA(a.size() == 3 ? wrapBuf(bt, arr, a[1].i, a[2].i) : wrapBuf(bt, arr, 0, len)); return true; }
        }
        if (miscStatic(cls, n, d, a, ret)) return true;
        if (imgStatic(cls, n, d, a, ret)) return true;
        if (timeStatic(cls, n, d, a, ret)) return true;
        if (cmpStatic(cls, n, d, a, ret)) return true;
        if (rxStatic(cls, n, d, a, ret)) return true;
        if (cls == "java/nio/charset/Charset") {
            if (n == "forName") { ret = VA(charsetForName(a[0])); return true; }
            if (n == "defaultCharset") { ret = VA(charsetObj("UTF-8")); return true; }
            if (n == "isSupported") {
                if (!a[0].a) jthrow("java/lang/IllegalArgumentException", "Null charset name");
                if (!charsetNameLegal(a[0].a->s)) jthrow("java/nio/charset/IllegalCharsetNameException", a[0].a->s);
                ret = VI(!charsetCanon(a[0].a->s).empty()); return true;
            }
        }
        if (cls == "java/awt/Toolkit" && n == "getDefaultToolkit") { ret = VA(dummy(dummyToolkit, "java/awt/Toolkit")); return true; }
        if (cls == "java/lang/ClassLoader") {
            if (n == "getSystemResourceAsStream") { ret = VA(resStream(S(a[0]), "")); return true; }
            if (n == "getSystemClassLoader" || n == "getPlatformClassLoader") { ret = VA(dummy(dummyLoader, "java/lang/ClassLoader")); return true; }
            if (n == "getSystemResources") { ret = VA(newIter(newList(), {}, 0)); return true; }
            if (n == "getSystemResource" || n == "getSystemResourceAsStream") { ret = VA(nullptr); return true; }
        }
        if (cls == "java/lang/Thread") {
            if (n == "sleep") { std::this_thread::sleep_for(std::chrono::milliseconds(a[0].j)); return true; }
            if (n == "currentThread") { ret = VA(dummy(dummyThread, "java/lang/Thread")); return true; }
        }
        if (cls == "java/lang/Runtime" && n == "getRuntime") { ret = VA(dummy(dummyRuntime, "java/lang/Runtime")); return true; }
        if (cls == "java/lang/Class" && n == "forName") {
            std::string nm = S(a[0]); for (auto& ch : nm) if (ch == '.') ch = '/';
            std::vector<uint8_t> tmp;
            if (!hasEntry(nm + ".class") && nm.rfind("java/", 0) != 0) jthrow("java/lang/ClassNotFoundException", S(a[0]));
            ret = VA(classObj(nm)); return true;
        }
        if (cls == "java/lang/reflect/Modifier") {
            struct MF { const char* n; int bit; };
            static const MF F[] = {{"isPublic",1},{"isPrivate",2},{"isProtected",4},{"isStatic",8},{"isFinal",16},{"isSynchronized",32},{"isVolatile",64},{"isTransient",128},{"isNative",256},{"isInterface",512},{"isAbstract",1024}};
            for (auto& f : F) if (n == f.n) return B((a[0].i & f.bit) != 0);
        }
        if (cls == "java/util/Objects") {
            if (n == "equals") return B(eqv(a[0], a[1]));
            if (n == "hashCode") { ret = VI(hashOf(a[0])); return true; }
            if (n == "toString") return STR(objToString(a[0].a));
            if (n == "isNull") return B(!a[0].a); if (n == "nonNull") return B(a[0].a != nullptr);
            if (n == "requireNonNull") { if (!a[0].a) jthrow("java/lang/NullPointerException", a.size() > 1 && a[1].a ? a[1].a->s : ""); ret = a[0]; return true; }
            if (n == "hash") { int32_t h = 1; for (auto& v : a[0].a->arr) h = (int32_t)((uint32_t)h * 31u + (uint32_t)hashOf(v)); ret = VI(h); return true; }
        }
        if (cls == "java/util/Arrays") {
            if (n == "hashCode" || n == "deepHashCode") {
                Obj* arr = a[0].a; if (!arr) { ret = VI(0); return true; }
                char t = arr->s.empty() ? 'L' : arr->s[0]; uint32_t h = 1;
                for (auto& v : arr->arr) {
                    int32_t e = 0;
                    if (t == 'J') e = (int32_t)(v.j ^ (int64_t)((uint64_t)v.j >> 32));
                    else if (t == 'F') { int32_t b; memcpy(&b, &v.f, 4); e = b; }
                    else if (t == 'D') { int64_t b; memcpy(&b, &v.d, 8); e = (int32_t)(b ^ (int64_t)((uint64_t)b >> 32)); }
                    else if (t == 'Z') e = v.i ? 1231 : 1237;
                    else if (t == 'L' || t == '[') e = v.a ? hashOf(v) : 0;
                    else e = v.i;
                    h = h * 31u + (uint32_t)e;
                }
                ret = VI((int32_t)h); return true;
            }
            if (n == "asList") { Obj* l = newList(); l->arr = a[0].a->arr; ret = VA(l); return true; }
            if (n == "fill") { if (a.size() == 2) for (auto& v : a[0].a->arr) v = a[1]; else for (int i = a[1].i; i < a[2].i; i++) a[0].a->arr[i] = a[3]; return true; }
            if (n == "copyOf") { Obj* src = a[0].a; Obj* r = newArr(src->s.empty() ? 'L' : src->s[0], a[1].i); for (size_t i = 0; i < r->arr.size() && i < src->arr.size(); i++) r->arr[i] = src->arr[i]; ret = VA(r); return true; }
            if (n == "copyOfRange") { Obj* src = a[0].a; int len = a[2].i - a[1].i; if (len < 0) jthrow("java/lang/IllegalArgumentException", std::to_string(a[1].i) + " > " + std::to_string(a[2].i)); Obj* r = newArr(src->s.empty() ? 'L' : src->s[0], len); for (int i = 0; i < len; i++) if ((size_t)(a[1].i + i) < src->arr.size()) r->arr[i] = src->arr[a[1].i + i]; ret = VA(r); return true; }
            if (n == "sort") {
                Obj* arr = a[0].a; char t = arr->s.empty() ? 'L' : arr->s[0];
                if (t == 'L') { if (a.size() == 2) sortVals(arr->arr, a[1].a); else sortVals(arr->arr, nullptr); }
                else std::stable_sort(arr->arr.begin(), arr->arr.end(), [&](const Value& p, const Value& q) { return t == 'J' ? p.j < q.j : t == 'F' ? p.f < q.f : t == 'D' ? p.d < q.d : p.i < q.i; });
                return true;
            }
            if (n == "toString") { if (!a[0].a) return STR("null"); std::string r = "["; char t = a[0].a->s.empty() ? 'L' : a[0].a->s[0]; for (size_t i = 0; i < a[0].a->arr.size(); i++) { if (i) r += ", "; r += conv(a[0].a->arr[i], t == 'L' ? 'L' : t); } return STR(r + "]"); }
            if (n == "equals") { Obj *p = a[0].a, *q = a[1].a; if (p == q) return B(true); if (!p || !q || p->arr.size() != q->arr.size()) return B(false); for (size_t i = 0; i < p->arr.size(); i++) { char t = p->s.empty() ? 'L' : p->s[0]; bool e = t == 'L' ? eqv(p->arr[i], q->arr[i]) : t == 'J' ? p->arr[i].j == q->arr[i].j : t == 'F' ? p->arr[i].f == q->arr[i].f : t == 'D' ? p->arr[i].d == q->arr[i].d : p->arr[i].i == q->arr[i].i; if (!e) return B(false); } return B(true); }
        }
        if (cls == "java/awt/GraphicsEnvironment" && n == "isHeadless") return B(true);
        if (cls == "java/util/Arrays" && n == "binarySearch") {
            Obj* arr = a[0].a; if (!arr) jthrow("java/lang/NullPointerException", "");
            char t = arr->s.empty() ? 'L' : arr->s[0]; bool rng = a.size() >= 4 && a[1].t == TI && a[2].t == TI;
            int lo = rng ? a[1].i : 0, hi = (rng ? a[2].i : (int)arr->arr.size()) - 1; Value key = a[rng ? 3 : 1]; Obj* cmp = (a.size() == (rng ? 5u : 3u)) ? a.back().a : nullptr;
            while (lo <= hi) {
                int mid = (int)(((unsigned)lo + (unsigned)hi) >> 1); const Value& v = arr->arr[mid]; int c;
                if (t == 'J') c = v.j < key.j ? -1 : v.j > key.j ? 1 : 0; else if (t == 'F') c = v.f < key.f ? -1 : v.f > key.f ? 1 : 0; else if (t == 'D') c = v.d < key.d ? -1 : v.d > key.d ? 1 : 0;
                else if (t == 'L' || t == '[') c = cmpWith(cmp, v, key); else c = v.i < key.i ? -1 : v.i > key.i ? 1 : 0;
                if (c < 0) lo = mid + 1; else if (c > 0) hi = mid - 1; else { ret = VI(mid); return true; }
            }
            ret = VI(-(lo + 1)); return true;
        }
        if (cls == "java/util/Collections" && n == "shuffle") {
            Obj* l = a[0].a; if (!l || l->nk != N_LIST) jthrow("java/lang/NullPointerException", "");
            Obj* rn = a.size() > 1 ? a[1].a : nullptr;
            for (int i = (int)l->arr.size(); i > 1; i--) { int j = (rn && rn->nk == N_RANDOM) ? rnextInt(rn, i) : (int)(rand() % i); std::swap(l->arr[i - 1], l->arr[j]); }
            return true;
        }
        if (cls == "java/util/Collections") {
            if (n == "emptyList" || n == "emptySet" || n == "emptyMap") { ret = VA(n == "emptyList" ? newList() : n == "emptySet" ? newSet() : newMap()); return true; }
            if (n == "newSetFromMap") { ret = VA(newSet()); return true; }
            if (n == "singletonList") { Obj* l = newList(); l->arr.push_back(a[0]); ret = VA(l); return true; }
            if (n == "singleton") { Obj* s2 = newSet(); mput(*s2->md, a[0], VA(nullptr), nullptr); ret = VA(s2); return true; }
            if (n == "singletonMap") { Obj* m = newMap(); mput(*m->md, a[0], a[1], nullptr); ret = VA(m); return true; }
            if (n.rfind("unmodifiable", 0) == 0 || n.rfind("synchronized", 0) == 0) { ret = a[0]; return true; }
            if (n == "sort") { sortVals(a[0].a->arr, a.size() > 1 ? a[1].a : nullptr); return true; }
            if (n == "reverse") { std::reverse(a[0].a->arr.begin(), a[0].a->arr.end()); return true; }
            if (n == "addAll") { bool ch = false; for (auto& v : a[1].a->arr) { Value r2; std::vector<Value> args{a[0], v}; if (natObj(a[0].a, "add", "(Ljava/lang/Object;)Z", args, r2) && r2.i) ch = true; } return B(ch); }
            if (n == "max" || n == "min") { auto v = elems(a[0].a); if (v.empty()) jthrow("java/util/NoSuchElementException", ""); Value best = v[0]; Obj* cmp = a.size() > 1 ? a[1].a : nullptr; for (auto& x : v) { int c = cmpWith(cmp, x, best); if (n == "max" ? c > 0 : c < 0) best = x; } ret = best; return true; }
        }
        return false;
    }

    bool natVirtual(Obj* o, Ref& r, std::vector<Value>& a, Value& ret) {
        if (o->cls && o->cls->name == "java/util/Timer" && (r.name == "schedule" || r.name == "scheduleAtFixedRate" || r.name == "cancel" || r.name == "purge")) { ret = VI(0); return true; }   // sem threads: tarefas agendadas não rodam
        if (!o->nk && !o->isStr && !o->isSB && !o->isArr && o->cls && o->cls->native) {   // objeto "cru" de interface do JDK: vira a implementação
            std::string impl = implFor(o->cls->name);
            if (impl != o->cls->name) { o->cls = load(impl); std::vector<Value> aa{VA(o)}; Value rr; nat(impl, "<init>", "()V", aa, rr); }
        }
        if (o->nk && natObj(o, r.name, r.desc, a, ret)) return true;
        std::string dyn = o->isStr ? "java/lang/String" : o->isSB ? "java/lang/StringBuilder" : o->isArr ? "java/lang/Object" : o->cls->name;
        if (nat(dyn, r.name, r.desc, a, ret)) return true;
        if (!o->isStr && !o->isSB && !o->isArr) for (Class* k = o->cls; k; k = k->super) if (nat(k->name, r.name, r.desc, a, ret)) return true;
        if (nat(r.cls, r.name, r.desc, a, ret)) return true;
        return nat("java/lang/Object", r.name, r.desc, a, ret);
    }
    // ---- atalhos para métodos nativos do JDK muito chamados (Math, Float/Double bits, Random, List.get/size)
    enum FastN : uint16_t { FN_NONE = 1, FN_ABS_I, FN_ABS_J, FN_ABS_F, FN_ABS_D, FN_MAX_I, FN_MIN_I, FN_MAX_J, FN_MIN_J, FN_MAX_F, FN_MIN_F, FN_MAX_D, FN_MIN_D,
        FN_SQRT, FN_SIN, FN_COS, FN_FLOOR, FN_CEIL, FN_POW, FN_ATAN2, FN_F2I, FN_I2F, FN_D2L, FN_L2D, FN_RND_NI, FN_RND_NIB, FN_RND_NF, FN_RND_ND, FN_LIST_GET, FN_LIST_SIZE };
    uint16_t classifyFast(uint8_t op, const Ref& r) {
        const std::string &c = r.cls, &n = r.name, &d = r.desc;
        if (op == 184) {
            if (c == "java/lang/Math" || c == "java/lang/StrictMath") {
                if (n == "abs") return d == "(I)I" ? FN_ABS_I : d == "(J)J" ? FN_ABS_J : d == "(F)F" ? FN_ABS_F : d == "(D)D" ? FN_ABS_D : FN_NONE;
                if (n == "max" || n == "min") { bool mx = n == "max"; return d == "(II)I" ? (mx ? FN_MAX_I : FN_MIN_I) : d == "(JJ)J" ? (mx ? FN_MAX_J : FN_MIN_J) : d == "(FF)F" ? (mx ? FN_MAX_F : FN_MIN_F) : d == "(DD)D" ? (mx ? FN_MAX_D : FN_MIN_D) : FN_NONE; }
                if (d == "(D)D") { if (n == "sqrt") return FN_SQRT; if (n == "sin") return FN_SIN; if (n == "cos") return FN_COS; if (n == "floor") return FN_FLOOR; if (n == "ceil") return FN_CEIL; }
                if (d == "(DD)D") { if (n == "pow") return FN_POW; if (n == "atan2") return FN_ATAN2; }
                return FN_NONE;
            }
            if (c == "java/lang/Float") { if (d == "(F)I" && (n == "floatToRawIntBits" || n == "floatToIntBits")) return FN_F2I; if (n == "intBitsToFloat" && d == "(I)F") return FN_I2F; }
            if (c == "java/lang/Double") { if (d == "(D)J" && (n == "doubleToRawLongBits" || n == "doubleToLongBits")) return FN_D2L; if (n == "longBitsToDouble" && d == "(J)D") return FN_L2D; }
            return FN_NONE;
        }
        if (op == 182 || op == 185) {
            if (c == "java/util/Random") {
                if (n == "nextInt") return d == "()I" ? FN_RND_NI : d == "(I)I" ? FN_RND_NIB : FN_NONE;
                if (n == "nextFloat" && d == "()F") return FN_RND_NF;
                if (n == "nextDouble" && d == "()D") return FN_RND_ND;
            }
            if (n == "get" && d == "(I)Ljava/lang/Object;" && (c == "java/util/List" || c == "java/util/ArrayList")) return FN_LIST_GET;
            if (n == "size" && d == "()I" && (c == "java/util/List" || c == "java/util/ArrayList" || c == "java/util/Collection")) return FN_LIST_SIZE;
        }
        return FN_NONE;
    }
    bool fastNat(Ref& r, FStack& st, size_t n) {
        Value* p = st.p;
        auto done1 = [&](const Value& v) { p[-(ptrdiff_t)n] = v; st.p = p - (ptrdiff_t)n + 1; return true; };   // resultado no lugar do 1º argumento
        switch (r.fn) {
            case FN_ABS_I: { int32_t x = p[-1].i; p[-1] = VI(x < 0 ? (int32_t)(0u - (uint32_t)x) : x); return true; }
            case FN_ABS_J: { int64_t x = p[-1].j; p[-1] = VJ(x < 0 ? -x : x); return true; }
            case FN_ABS_F: p[-1] = VF(std::fabs(p[-1].f)); return true;
            case FN_ABS_D: p[-1] = VD(std::fabs(p[-1].d)); return true;
            case FN_MAX_I: return done1(VI(std::max(p[-2].i, p[-1].i)));
            case FN_MIN_I: return done1(VI(std::min(p[-2].i, p[-1].i)));
            case FN_MAX_J: return done1(VJ(std::max(p[-2].j, p[-1].j)));
            case FN_MIN_J: return done1(VJ(std::min(p[-2].j, p[-1].j)));
            case FN_MAX_F: return done1(VF(std::max(p[-2].f, p[-1].f)));
            case FN_MIN_F: return done1(VF(std::min(p[-2].f, p[-1].f)));
            case FN_MAX_D: return done1(VD(std::max(p[-2].d, p[-1].d)));
            case FN_MIN_D: return done1(VD(std::min(p[-2].d, p[-1].d)));
            case FN_SQRT: p[-1] = VD(std::sqrt(p[-1].d)); return true;
            case FN_SIN: p[-1] = VD(std::sin(p[-1].d)); return true;
            case FN_COS: p[-1] = VD(std::cos(p[-1].d)); return true;
            case FN_FLOOR: p[-1] = VD(std::floor(p[-1].d)); return true;
            case FN_CEIL: p[-1] = VD(std::ceil(p[-1].d)); return true;
            case FN_POW: return done1(VD(std::pow(p[-2].d, p[-1].d)));
            case FN_ATAN2: return done1(VD(std::atan2(p[-2].d, p[-1].d)));
            case FN_F2I: { int32_t b; memcpy(&b, &p[-1].f, 4); p[-1] = VI(b); return true; }
            case FN_I2F: { float f; memcpy(&f, &p[-1].i, 4); p[-1] = VF(f); return true; }
            case FN_D2L: { int64_t b; memcpy(&b, &p[-1].d, 8); p[-1] = VJ(b); return true; }
            case FN_L2D: { double dv; memcpy(&dv, &p[-1].j, 8); p[-1] = VD(dv); return true; }
            case FN_RND_NI: { Obj* o = p[-1].a; if (!o || o->nk != N_RANDOM) return false; p[-1] = VI(rnext(o, 32)); return true; }
            case FN_RND_NIB: { Obj* o = p[-2].a; if (!o || o->nk != N_RANDOM) return false; return done1(VI(rnextInt(o, p[-1].i))); }
            case FN_RND_NF: { Obj* o = p[-1].a; if (!o || o->nk != N_RANDOM) return false; p[-1] = VF(rnext(o, 24) / (float)(1 << 24)); return true; }
            case FN_RND_ND: { Obj* o = p[-1].a; if (!o || o->nk != N_RANDOM) return false; p[-1] = VD(rdouble(o)); return true; }
            case FN_LIST_GET: { Obj* o = p[-2].a; if (!o || o->nk != N_LIST || o->mode != 0) return false; uint32_t i = (uint32_t)p[-1].i; if (i >= o->arr.size()) return false; return done1(o->arr[i]); }
            case FN_LIST_SIZE: { Obj* o = p[-1].a; if (!o || o->nk != N_LIST || o->mode != 0) return false; p[-1] = VI((int32_t)o->arr.size()); return true; }
        }
        return false;
    }
    void doInvoke(Class* cur, uint8_t op, uint16_t idx, FStack& st) {
        Ref& r = ref(cur, idx, true);
        size_t n = r.args.size() + (op == 184 ? 0 : 1);
        Method* m = nullptr;
        if (op == 184) {
            if (!r.m && !r.mt) { if (!r.c) r.c = load(r.cls); ensureInit(r.c); r.m = findMethod(r.c, r.key); r.mt = true; }
            m = r.m;
        } else if (op == 183) {
            if (!r.m && !r.mt) { if (!r.c) r.c = load(r.cls); r.m = findMethod(r.c, r.key); r.mt = true; }
            m = r.m;
        } else {
            Obj* o = st.p[-(ptrdiff_t)n].a; if (!o) jthrow("java/lang/NullPointerException", r.cls + "." + r.name);
            if (o->cls && !o->isStr && !o->isSB && !o->isArr) {
                if (r.vcls == o->cls) m = r.vm;
                else { auto& vc = o->cls->vcache; auto it = vc.find(&r); if (it != vc.end()) m = it->second; else { m = findMethod(o->cls, r.key); vc[&r] = m; } r.vcls = o->cls; r.vm = m; }
            }
        }
        if (m && fastOK(m)) { Value rv = callFast(m, st, n); if (r.ret != 'V') st.push_back(rv); return; }
        if (!m) {   // chamada a método do JDK implementado em C++: tenta o atalho direto na pilha (sem vetor, sem comparar strings)
            if (r.fn == 0) r.fn = classifyFast(op, r);
            r.nc++;
            if (r.fn > 1 && fastNat(r, st, n)) return;
        }
        VBuf ab(this, n); std::vector<Value>& a = *ab.v;
        for (size_t k = n; k-- > 0;) { a[k] = st.back(); st.pop_back(); }
        Value ret;
        if (op == 184) {
            if (m) ret = call(m, a);
            else if (!nat(r.cls, r.name, r.desc, a, ret)) ret = missing(r.cls + "." + r.name + r.desc, r.ret);
        } else if (op == 183) {
            if (m) ret = call(m, a);
            else if (r.name != "<init>" && a[0].a && a[0].a->nk && natObj(a[0].a, r.name, r.desc, a, ret)) {}
            else if (!nat(r.cls, r.name, r.desc, a, ret) && !nat("java/lang/Object", r.name, r.desc, a, ret)) ret = missing(r.cls + "." + r.name + r.desc, r.ret);
        } else {
            Obj* o = a[0].a;
            if (m) ret = call(m, a);
            else if (!natVirtual(o, r, a, ret)) ret = missing(r.cls + "." + r.name + r.desc + "  [objeto: " + (o->isStr ? "String" : o->isArr ? "array" : o->cls ? o->cls->name : "?") + (o->nk ? " nk=" + std::to_string(o->nk) : "") + "]", r.ret);
        }
        if (r.ret != 'V') st.push_back(ret);
    }

    // ---- métodos "native" do próprio jar (LWJGL etc.): registro cls/nome -> função C++
    bool jniNative(Method* m, std::vector<Value>& a, Value& ret) {
        const std::string& c = m->cls->name; const std::string& n = m->name;
        if (c == "org/lwjgl/BufferUtils" && n == "zeroBuffer0") {
            Obj* b = a[0].a; int64_t off = a[1].j, size = a[2].j; if (!b || size <= 0) return true;
            if (b->mode == 0) memset(b->mem->data() + b->boff + off, 0, (size_t)size);
            else if (b->mode == 1) { for (int64_t k = 0; k < size; k++) b->src->arr[b->boff + off + k] = VI(0); }
            else { int sz = bsz(b->bt); for (int64_t k = 0; k < size / sz; k++) b->src->arr[b->boff + off / sz + k] = defFor(b->bt); }
            return true;
        }
        if ((c == "org/lwjgl/BufferUtils" && n == "getBufferAddress") || (c == "org/lwjgl/MemoryUtil" && n == "getAddress0")) {
            Obj* b = a[0].a; ret = VJ(b && b->nk == N_BUF && b->mode == 0 ? (int64_t)(uintptr_t)(b->mem->data() + b->boff) : 0); return true;
        }
        if (c == "org/lwjgl/DefaultSysImplementation") {
            if (n == "getJNIVersion") { Class* k = load("org/lwjgl/Sys"); ensureInit(k); Value* v = findStatic(k, "JNI_VERSION"); ret = VI(v ? v->i : 19); return true; }
            if (n == "getPointerSize") { ret = VI(8); return true; }
            if (n == "setDebug") return true;
        }
        if (c == "org/lwjgl/Sys" && (n == "getJNIVersion" || n == "nGetJNIVersion")) {
            Class* k = load("org/lwjgl/Sys"); ensureInit(k); Value* v = findStatic(k, "JNI_VERSION"); ret = VI(v ? v->i : 24); return true;
        }
        if (c == "org/lwjgl/Sys" && n == "setDebug") return true;
        return glfwNative(m, a, ret);
    }

    Value call(Method* m, std::vector<Value>& args) {
        if (m->code.empty()) {
            if (!(m->access & 0x100)) die("método sem código: " + m->cls->name + "." + m->name);
            Value r = defFor(m->ret);
            if (m->glk < 0) m->glk = (m->cls->name.compare(0, 17, "org/lwjgl/opengl/") == 0 && m->name.compare(0, 3, "ngl") == 0 && !m->args.empty() && m->args.back() == 'J') ? 1 : 0;
            if (m->glk == 1) { glCalls++; if (glGeneric(m, args, r)) return r; }
            if (!jniNative(m, args, r)) r = missing("native " + m->cls->name + "." + m->name + m->desc, m->ret);
            return r;
        }
        if (m->lw < 0) m->lw = lwjglHooked(m) ? 1 : 0;
        if (m->lw == 1) { Value hr; if (lwjglHook(m, args, hr)) return hr; }
        struct NPG { int& n; NPG(int& x) : n(x) { n++; } ~NPG() { n--; } } npg(noPreempt);   // código Java chamado pelo C++ não é preemptado
        if (++depth > 1800) { depth = 0; soe(); }
        struct G { int& d; std::vector<Method*>& c; ~G() { if (d > 0) --d; if (!c.empty()) c.pop_back(); } } g{depth, cs};
        cs.push_back(m);
        arenaInit();
        size_t nl = (size_t)m->maxLocals + 2;
        if (arenaTop + nl > arenaEnd) { depth = 0; soe(); }
        Value* L = arenaTop; FSGuard lg{this, arenaTop}; arenaTop += nl;
        size_t li = 0, ai = 0;
        if (!m->isStatic()) L[li++] = args[ai++];
        for (char k : m->args) { L[li] = args[ai++]; li += (k == 'J' || k == 'D') ? 2 : 1; }
        for (size_t q = li; q < nl; q++) L[q] = Value();
        return run(m, L);
    }

    Value pushConst(Class* c, uint16_t idx) {
        const CpEntry& e = c->cp[idx];
        switch (e.tag) {
            case 3: return VI(e.i); case 4: return VF(e.f); case 5: return VJ(e.j); case 6: return VD(e.d);
            case 8: return VA(intern(c->cp[e.a].s));
            case 7: return VA(classObj(c->cp[e.a].s));
            default: die("ldc de tipo não suportado (tag " + std::to_string(e.tag) + ")");
        }
    }

    // Resolve o campo de instância como a JVM: começa na classe citada no Fieldref e sobe pelas
    // superclasses (nomes ofuscados repetem: sub e super podem ter campos "b" diferentes).
    int fieldSlot(Ref& r, Obj* o) {
        if (r.fslot >= 0) return r.fslot;
        for (Class* k = load(r.cls); k; k = k->super) {
            auto it = k->ownSlot.find(r.name);
            if (it != k->ownSlot.end()) return r.fslot = it->second;
        }
        auto it = o->cls->slot.find(r.name);
        if (it == o->cls->slot.end()) die("campo não encontrado: " + r.name);
        return it->second;
    }
    const Ref* lastGetRef = nullptr; int aioobeDiag = 0;
    void diagAioobe(Method* m, size_t pc, Obj* o, int32_t i) {
        if (aioobeDiag++ >= 20) return;
        std::string birth = o->birthM ? o->birthM->cls->name + "." + o->birthM->name + o->birthM->desc + " pc=" + std::to_string(o->birthPc) : std::string("(origem desconhecida: criado pelo JDK em C++)");
        std::string fld = lastGetRef ? lastGetRef->cls + "." + lastGetRef->name : std::string("?");
        fprintf(stderr, "[diag] ArrayIndexOutOfBounds: %s.%s%s pc=%zu indice=%d tamanho=%zu tipo=%s | ultimo getfield/getstatic: %s | array criado em: %s\n",
                m->cls->name.c_str(), m->name.c_str(), m->desc.c_str(), pc, i, o->arr.size(), o->s.c_str(), fld.c_str(), birth.c_str());
    }
    Value run(Method* m, Value* L) {
        Class* cls = m->cls; const uint8_t* code = m->code.data(); size_t pc = 0;
        arenaInit();
        size_t need = (size_t)m->maxStack + 4;
        if (arenaTop + need > arenaEnd) { depth = 0; soe(); }
        size_t op_pc = 0;
        FSGuard fsg{this, arenaTop}; FStack st{arenaTop, arenaTop}; arenaTop += need;
        struct SyncG { Vm* vm; Obj* o; ~SyncG() { if (o) vm->monExit(o); } } syncg{this, nullptr};
        if (m->access & 0x20) { Obj* lo = m->isStatic() ? classObj(cls->name) : L[0].a; monEnter(lo); syncg.o = lo; }   // método synchronized
        auto pop = [&]() { Value v = st.back(); st.pop_back(); return v; };
        auto u2 = [&](size_t o) { return (uint16_t)((code[o] << 8) | code[o + 1]); };
        auto s2 = [&](size_t o) { return (int16_t)u2(o); };
        auto s4 = [&](size_t o) { return (int32_t)(((uint32_t)code[o] << 24) | ((uint32_t)code[o + 1] << 16) | ((uint32_t)code[o + 2] << 8) | code[o + 3]); };
        auto arrCheck = [&](Obj* o, int32_t i) { if (!o) die("NullPointerException (array)"); if ((uint32_t)i >= o->arr.size()) diagAioobe(m, op_pc, o, i); if ((uint32_t)i >= o->arr.size()) die("ArrayIndexOutOfBoundsException: Index " + std::to_string(i) + " out of bounds for length " + std::to_string(o->arr.size())); };
#define BIN_I(expr) { uint32_t b = (uint32_t)pop().i, a = (uint32_t)pop().i; st.push_back(VI((int32_t)(expr))); break; }
#define BIN_J(expr) { uint64_t b = (uint64_t)pop().j, a = (uint64_t)pop().j; st.push_back(VJ((int64_t)(expr))); break; }
#define BIN_F(expr) { float b = pop().f, a = pop().f; st.push_back(VF(expr)); break; }
#define BIN_D(expr) { double b = pop().d, a = pop().d; st.push_back(VD(expr)); break; }
#define IF1(cond) { int32_t v = pop().i; if (cond) pc = op_pc + s2(pc); else pc += 2; break; }
#define IF2(cond) { int32_t b = pop().i, a = pop().i; if (cond) pc = op_pc + s2(pc); else pc += 2; break; }
        for (;;) try {
          for (;;) {
            if ((++ticks & 0xFFFFF) == 0) heartbeat();
            op_pc = pc; m->ops++; uint8_t op = code[pc++];
            switch (op) {
                case 0: break;
                case 1: st.push_back(VA(nullptr)); break;
                case 2: case 3: case 4: case 5: case 6: case 7: case 8: st.push_back(VI((int)op - 3)); break;
                case 9: case 10: st.push_back(VJ(op - 9)); break;
                case 11: case 12: case 13: st.push_back(VF((float)(op - 11))); break;
                case 14: case 15: st.push_back(VD((double)(op - 14))); break;
                case 16: st.push_back(VI((int8_t)code[pc++])); break;
                case 17: st.push_back(VI(s2(pc))); pc += 2; break;
                case 18: st.push_back(pushConst(cls, code[pc++])); break;
                case 19: case 20: st.push_back(pushConst(cls, u2(pc))); pc += 2; break;
                case 21: case 22: case 23: case 24: case 25: st.push_back(L[code[pc++]]); break;
                case 26: case 27: case 28: case 29: st.push_back(L[(op - 26) % 4]); break;
                case 30: case 31: case 32: case 33: st.push_back(L[(op - 26) % 4]); break;
                case 34: case 35: case 36: case 37: st.push_back(L[(op - 26) % 4]); break;
                case 38: case 39: case 40: case 41: st.push_back(L[(op - 26) % 4]); break;
                case 42: case 43: case 44: case 45: st.push_back(L[(op - 26) % 4]); break;
                case 46: case 47: case 48: case 49: case 50: case 51: case 52: case 53: {
                    int32_t i = pop().i; Obj* o = pop().a; arrCheck(o, i); st.push_back(o->arr[i]); break; }
                case 54: case 55: case 56: case 57: case 58: L[code[pc++]] = pop(); break;
                case 59: case 60: case 61: case 62: case 63: case 64: case 65: case 66: case 67: case 68: case 69:
                case 70: case 71: case 72: case 73: case 74: case 75: case 76: case 77: case 78: L[(op - 59) % 4] = pop(); break;
                case 79: case 80: case 81: case 82: case 83: case 84: case 85: case 86: {
                    Value v = pop(); int32_t i = pop().i; Obj* o = pop().a; arrCheck(o, i);
                    if (op == 84) v.i = (int8_t)v.i; else if (op == 85) v.i = (uint16_t)v.i; else if (op == 86) v.i = (int16_t)v.i;
                    o->arr[i] = v; break; }
                case 87: st.pop_back(); break;
                case 88: if (cat2(st.back())) st.pop_back(); else { st.pop_back(); st.pop_back(); } break;
                case 89: st.push_back(st.back()); break;
                case 90: { Value a = pop(), b = pop(); st.push_back(a); st.push_back(b); st.push_back(a); break; }
                case 91: { Value a = pop(), b = pop();
                    if (cat2(b)) { st.push_back(a); st.push_back(b); st.push_back(a); }
                    else { Value c = pop(); st.push_back(a); st.push_back(c); st.push_back(b); st.push_back(a); } break; }
                case 92: if (cat2(st.back())) st.push_back(st.back()); else { Value a = st[st.size() - 1], b = st[st.size() - 2]; st.push_back(b); st.push_back(a); } break;
                case 93: { Value a = pop();
                    if (cat2(a)) { Value b = pop(); st.push_back(a); st.push_back(b); st.push_back(a); }
                    else { Value b = pop(), c = pop(); st.push_back(b); st.push_back(a); st.push_back(c); st.push_back(b); st.push_back(a); } break; }
                case 95: { Value a = pop(), b = pop(); st.push_back(a); st.push_back(b); break; }
                case 96: BIN_I(a + b) case 97: BIN_J(a + b) case 98: BIN_F(a + b) case 99: BIN_D(a + b)
                case 100: BIN_I(a - b) case 101: BIN_J(a - b) case 102: BIN_F(a - b) case 103: BIN_D(a - b)
                case 104: BIN_I(a * b) case 105: BIN_J(a * b) case 106: BIN_F(a * b) case 107: BIN_D(a * b)
                case 108: { int32_t b = pop().i, a = pop().i; if (!b) die("ArithmeticException: / by zero");
                    st.push_back(VI(a == INT_MIN && b == -1 ? INT_MIN : a / b)); break; }
                case 109: { int64_t b = pop().j, a = pop().j; if (!b) die("ArithmeticException: / by zero");
                    st.push_back(VJ(a == INT64_MIN && b == -1 ? INT64_MIN : a / b)); break; }
                case 110: BIN_F(a / b) case 111: BIN_D(a / b)
                case 112: { int32_t b = pop().i, a = pop().i; if (!b) die("ArithmeticException: / by zero");
                    st.push_back(VI(b == -1 ? 0 : a % b)); break; }
                case 113: { int64_t b = pop().j, a = pop().j; if (!b) die("ArithmeticException: / by zero");
                    st.push_back(VJ(b == -1 ? 0 : a % b)); break; }
                case 114: BIN_F(std::fmod(a, b)) case 115: BIN_D(std::fmod(a, b))
                case 116: { uint32_t a = (uint32_t)pop().i; st.push_back(VI((int32_t)(0u - a))); break; }
                case 117: { uint64_t a = (uint64_t)pop().j; st.push_back(VJ((int64_t)(0ull - a))); break; }
                case 118: st.push_back(VF(-pop().f)); break;
                case 119: st.push_back(VD(-pop().d)); break;
                case 120: { int32_t b = pop().i; uint32_t a = (uint32_t)pop().i; st.push_back(VI((int32_t)(a << (b & 31)))); break; }
                case 121: { int32_t b = pop().i; uint64_t a = (uint64_t)pop().j; st.push_back(VJ((int64_t)(a << (b & 63)))); break; }
                case 122: { int32_t b = pop().i; int32_t a = pop().i; st.push_back(VI(a >> (b & 31))); break; }
                case 123: { int32_t b = pop().i; int64_t a = pop().j; st.push_back(VJ(a >> (b & 63))); break; }
                case 124: { int32_t b = pop().i; uint32_t a = (uint32_t)pop().i; st.push_back(VI((int32_t)(a >> (b & 31)))); break; }
                case 125: { int32_t b = pop().i; uint64_t a = (uint64_t)pop().j; st.push_back(VJ((int64_t)(a >> (b & 63)))); break; }
                case 126: BIN_I(a & b) case 127: BIN_J(a & b)
                case 128: BIN_I(a | b) case 129: BIN_J(a | b)
                case 130: BIN_I(a ^ b) case 131: BIN_J(a ^ b)
                case 132: { uint8_t i = code[pc]; int8_t c = (int8_t)code[pc + 1]; pc += 2; L[i].i = (int32_t)((uint32_t)L[i].i + (uint32_t)(int32_t)c); break; }
                case 133: st.push_back(VJ(pop().i)); break;
                case 134: st.push_back(VF((float)pop().i)); break;
                case 135: st.push_back(VD((double)pop().i)); break;
                case 136: st.push_back(VI((int32_t)pop().j)); break;
                case 137: st.push_back(VF((float)pop().j)); break;
                case 138: st.push_back(VD((double)pop().j)); break;
                case 139: st.push_back(VI(d2i(pop().f))); break;
                case 140: st.push_back(VJ(d2l(pop().f))); break;
                case 141: st.push_back(VD((double)pop().f)); break;
                case 142: st.push_back(VI(d2i(pop().d))); break;
                case 143: st.push_back(VJ(d2l(pop().d))); break;
                case 144: st.push_back(VF((float)pop().d)); break;
                case 145: st.push_back(VI((int8_t)pop().i)); break;
                case 146: st.push_back(VI((uint16_t)pop().i)); break;
                case 147: st.push_back(VI((int16_t)pop().i)); break;
                case 148: { int64_t b = pop().j, a = pop().j; st.push_back(VI(a < b ? -1 : a > b ? 1 : 0)); break; }
                case 149: case 150: { float b = pop().f, a = pop().f;
                    st.push_back(VI(std::isnan(a) || std::isnan(b) ? (op == 149 ? -1 : 1) : a < b ? -1 : a > b ? 1 : 0)); break; }
                case 151: case 152: { double b = pop().d, a = pop().d;
                    st.push_back(VI(std::isnan(a) || std::isnan(b) ? (op == 151 ? -1 : 1) : a < b ? -1 : a > b ? 1 : 0)); break; }
                case 153: IF1(v == 0) case 154: IF1(v != 0) case 155: IF1(v < 0) case 156: IF1(v >= 0) case 157: IF1(v > 0) case 158: IF1(v <= 0)
                case 159: IF2(a == b) case 160: IF2(a != b) case 161: IF2(a < b) case 162: IF2(a >= b) case 163: IF2(a > b) case 164: IF2(a <= b)
                case 165: { Obj* b = pop().a; Obj* a = pop().a; if (a == b) pc = op_pc + s2(pc); else pc += 2; break; }
                case 166: { Obj* b = pop().a; Obj* a = pop().a; if (a != b) pc = op_pc + s2(pc); else pc += 2; break; }
                case 167: pc = op_pc + s2(pc); break;
                case 170: { size_t p = (op_pc + 4) & ~(size_t)3; int32_t def = s4(p), lo = s4(p + 4), hi = s4(p + 8), v = pop().i;
                    pc = op_pc + (v < lo || v > hi ? def : s4(p + 12 + 4 * (size_t)(v - lo))); break; }
                case 171: { size_t p = (op_pc + 4) & ~(size_t)3; int32_t def = s4(p), np = s4(p + 4), v = pop().i, off = def;
                    for (int32_t k = 0; k < np; k++) if (s4(p + 8 + 8 * k) == v) { off = s4(p + 12 + 8 * k); break; }
                    pc = op_pc + off; break; }
                case 172: case 173: case 174: case 175: case 176: return pop();
                case 177: return Value();
                case 178: case 179: {
                    Ref& r = ref(cls, u2(pc), false); pc += 2; lastGetRef = &r;
                    if (r.sp) { if (op == 178) st.push_back(*r.sp); else *r.sp = pop(); break; }
                    if (op == 178 && r.cvSet) { st.push_back(r.cv); break; }
                    if (op == 178 && r.cls == "java/lang/System" && (r.name == "out" || r.name == "err")) { st.push_back(VA(stream(r.name == "err" ? 2 : 1))); break; }   // sem cache: System.setOut/setErr troca o objeto
                    if (op == 178 && r.cls == "java/lang/System" && r.name == "in") { static Obj* sin = nullptr; if (!sin) sin = newMemIn("java/io/InputStream", {}, 0); st.push_back(VA(sin)); r.cv = st.back(); r.cvSet = true; break; }
                    if (op == 178 && r.cls == "java/lang/String" && r.name == "CASE_INSENSITIVE_ORDER") { st.push_back(VA(ciComparator())); break; }
                    if (op == 178 && r.cls == "java/lang/Boolean" && (r.name == "TRUE" || r.name == "FALSE")) { st.push_back(VA(box('Z', VI(r.name == "TRUE")))); r.cv = st.back(); r.cvSet = true; break; }
                    if (op == 178 && r.name == "TYPE" && boxOf(r.cls)) { st.push_back(VA(classObj(primName(boxOf(r.cls))))); r.cv = st.back(); r.cvSet = true; break; }
                    if (op == 178 && r.cls == "java/nio/ByteOrder" && (r.name == "BIG_ENDIAN" || r.name == "LITTLE_ENDIAN")) { st.push_back(VA(byteOrderObj(r.name == "BIG_ENDIAN"))); r.cv = st.back(); r.cvSet = true; break; }
                    if (op == 178 && r.cls == "java/nio/charset/StandardCharsets") {
                        static const char* const SC[][2] = {{"UTF_8", "UTF-8"}, {"ISO_8859_1", "ISO-8859-1"}, {"US_ASCII", "US-ASCII"}, {"UTF_16", "UTF-16"}, {"UTF_16BE", "UTF-16BE"}, {"UTF_16LE", "UTF-16LE"}};
                        bool done = false; for (auto& e : SC) if (r.name == e[0]) { st.push_back(VA(charsetObj(e[1]))); done = true; r.cv = st.back(); r.cvSet = true; break; }
                        if (done) { r.cv = st.back(); r.cvSet = true; break; }
                    }
                    if (op == 178 && r.cls == "java/io/File") {
                        if (r.name == "separatorChar") { st.push_back(VI('/')); r.cv = st.back(); r.cvSet = true; break; }
                        if (r.name == "pathSeparatorChar") { st.push_back(VI(':')); r.cv = st.back(); r.cvSet = true; break; }
                        if (r.name == "separator") { st.push_back(VA(constStr("/"))); r.cv = st.back(); r.cvSet = true; break; }
                        if (r.name == "pathSeparator") { st.push_back(VA(constStr(":"))); r.cv = st.back(); r.cvSet = true; break; }
                    }
                    if (op == 178) { Value mv; if (miscGetStatic(r.cls, r.name, mv)) { st.push_back(mv); r.cv = st.back(); r.cvSet = true; break; } }
                    if (op == 178 && r.cls == "java/net/Proxy" && r.name == "NO_PROXY") {
                        Class* pc = load("java/net/Proxy"); auto it = pc->statics.find("NO_PROXY");
                        if (it == pc->statics.end()) { Obj* d = newObj(pc); d->nk = N_DUMMY; pc->statics["NO_PROXY"] = VA(d); it = pc->statics.find("NO_PROXY"); }
                        st.push_back(it->second); r.cv = st.back(); r.cvSet = true; break;
                    }
                    if (op == 178 && r.cls == "java/util/Locale") { st.push_back(VA(dummy(dummyLocale, "java/util/Locale"))); r.cv = st.back(); r.cvSet = true; break; }
                    if (!r.sp) {
                        Class* c = load(r.cls); ensureInit(c); r.sp = findStatic(c, r.name);
                        if (!r.sp && c->native) {
                            // campo estático do JDK que não existe: objeto de enfeite estável (sempre o mesmo) ou zero
                            Value dv = missing("campo estático " + r.cls + "." + r.name, r.desc[0]);
                            if (r.desc[0] == 'L') { Obj* d = newObj(load(r.desc.substr(1, r.desc.size() - 2))); d->nk = N_DUMMY; dv = VA(d); }
                            c->statics[r.name] = dv; r.sp = &c->statics[r.name];
                        }
                        if (!r.sp) die("campo estático não encontrado: " + r.cls + "." + r.name);
                    }
                    if (op == 178) st.push_back(*r.sp); else *r.sp = pop();
                    break; }
                case 180: { Ref& r = ref(cls, u2(pc), false); pc += 2; lastGetRef = &r; Obj* o = pop().a; if (!o) die("NullPointerException: " + r.name);
                    if (r.fslot < 0 && o->nk == N_OUT && o->mem && (r.name == "buf" || r.name == "count")) {   // campos protegidos de ByteArrayOutputStream, lidos por subclasses Java
                        if (r.name == "count") { st.push_back(VI((int)o->mem->size())); break; }
                        Obj* arr = newArr('B', (int)o->mem->size()); for (size_t i = 0; i < o->mem->size(); i++) arr->arr[i] = VI((int8_t)(*o->mem)[i]);
                        st.push_back(VA(arr)); break;
                    }
                    st.push_back(o->f[fieldSlot(r, o)]); break; }
                case 181: { Ref& r = ref(cls, u2(pc), false); pc += 2; Value v = pop(); Obj* o = pop().a; if (!o) die("NullPointerException: " + r.name);
                    o->f[fieldSlot(r, o)] = v; break; }
                case 182: case 183: case 184: { uint16_t i = u2(pc); pc += 2; doInvoke(cls, op, i, st); break; }
                case 185: { uint16_t i = u2(pc); pc += 4; doInvoke(cls, op, i, st); break; }
                case 186: die("invokedynamic (lambda / concatenação do Java 9+) ainda não suportado: compile com --release 8");
                case 187: { Class* c = clsAt(cls, u2(pc)); pc += 2; ensureInit(c); st.push_back(VA(newObj(c))); break; }
                case 188: { static const char T[] = {0,0,0,0,'Z','C','F','D','B','S','I','J'}; uint8_t t = code[pc++]; Obj* na = newArr(T[t], pop().i); na->birthM = m; na->birthPc = (int)op_pc; st.push_back(VA(na)); break; }
                case 189: { pc += 2; Obj* na = newArr('L', pop().i); na->birthM = m; na->birthPc = (int)op_pc; st.push_back(VA(na)); break; }
                case 190: { Obj* o = pop().a; if (!o) die("NullPointerException (length)"); st.push_back(VI((int32_t)o->arr.size())); break; }
                case 191: { Obj* o = pop().a; if (!o) jthrow("java/lang/NullPointerException", ""); diagExc(o); throw ThrowEx{o}; }
                case 192: pc += 2; break;
                case 193: { std::string n = cpClass(cls, u2(pc)); pc += 2; st.push_back(VI(instOf(pop().a, n))); break; }
                case 194: { Obj* mo = pop().a; monEnter(mo); break; }
                case 195: { Obj* mo = pop().a; monExit(mo); break; }
                case 196: { uint8_t o2 = code[pc++]; uint16_t i = u2(pc); pc += 2;
                    if (o2 == 132) { int16_t c = s2(pc); pc += 2; L[i].i = (int32_t)((uint32_t)L[i].i + (uint32_t)(int32_t)c); }
                    else if (o2 >= 21 && o2 <= 25) st.push_back(L[i]);
                    else if (o2 >= 54 && o2 <= 58) L[i] = pop();
                    else die("wide não suportado");
                    break; }
                case 197: { std::string t = cpClass(cls, u2(pc)); uint8_t dims = code[pc + 2]; pc += 3;
                    std::vector<int> sz(dims); for (int k = dims - 1; k >= 0; k--) sz[k] = pop().i;
                    Obj* na = multiArr(t, sz, 0); if (na) { na->birthM = m; na->birthPc = (int)op_pc; } st.push_back(VA(na)); break; }
                case 198: { Obj* a = pop().a; if (!a) pc = op_pc + s2(pc); else pc += 2; break; }
                case 199: { Obj* a = pop().a; if (a) pc = op_pc + s2(pc); else pc += 2; break; }
                case 200: pc = op_pc + s4(pc); break;
                default: die("opcode não suportado: " + std::to_string(op) + " em " + cls->name + "." + m->name);
            }
          }
        } catch (ThrowEx& t) {
            if (!dispatch(m, op_pc, t.ex, st, pc)) throw;
        } catch (VmError& e) {
            Obj* ex = convertError(e); if (!ex) throw;
            if (!dispatch(m, op_pc, ex, st, pc)) throw ThrowEx{ex};
        }
    }
};


// ---------------------------------------------------------------- Diagnóstico do jar
bool readCp(Reader& r, std::vector<CpEntry>& cp) {
    if (r.u4() != 0xCAFEBABE) return false;
    r.u2(); r.u2();
    uint16_t n = r.u2(); cp.assign(n, CpEntry());
    for (uint16_t i = 1; i < n; i++) {
        CpEntry& e = cp[i]; e.tag = r.u1();
        switch (e.tag) {
            case 1: { uint16_t l = r.u2(); e.s.assign((const char*)r.d + r.p, l); r.p += l; break; }
            case 3: case 4: r.u4(); break;
            case 5: case 6: r.u4(); r.u4(); i++; break;
            case 7: case 8: case 16: case 19: case 20: e.a = r.u2(); break;
            case 9: case 10: case 11: case 12: case 17: case 18: e.a = r.u2(); e.b = r.u2(); break;
            case 15: r.u1(); e.a = r.u2(); break;
            default: return false;
        }
    }
    return true;
}
std::vector<std::pair<std::string, int>> topN(const std::unordered_map<std::string, int>& m, size_t n) {
    std::vector<std::pair<std::string, int>> v(m.begin(), m.end());
    std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.second != b.second ? a.second > b.second : a.first < b.first; });
    if (v.size() > n) v.resize(n);
    return v;
}
// Por que o main não carregou + o que o jar pede do JDK e de bibliotecas (tamanho real do trabalho).
void diagnoseJar(Vm& vm, const std::string& mainName) {
    Zip& z = vm.zip;
    std::vector<std::string> cls, mains;
    for (auto& kv : z.ents) {
        const std::string& n = kv.first;
        if (n.size() > 6 && n.compare(n.size() - 6, 6, ".class") == 0) {
            cls.push_back(n);
            if (n.size() >= 10 && n.compare(n.size() - 10, 10, "/Main.class") == 0) mains.push_back(n);
        }
    }
    std::sort(cls.begin(), cls.end()); std::sort(mains.begin(), mains.end());
    fprintf(stderr, "\n== diagnóstico do jar ==\n");
    fprintf(stderr, "entradas: %zu, classes: %zu\n", z.ents.size(), cls.size());
    std::vector<uint8_t> man;
    if (z.read("META-INF/MANIFEST.MF", man)) {
        std::string t(man.begin(), man.end()); if (t.size() > 500) t.resize(500);
        fprintf(stderr, "manifesto:\n%s\n", t.c_str());
    } else fprintf(stderr, "(sem META-INF/MANIFEST.MF)\n");
    if (!mainName.empty()) {
        auto it = z.ents.find(mainName + ".class");
        if (it == z.ents.end()) fprintf(stderr, "%s.class NÃO existe no jar.\n", mainName.c_str());
        else {
            std::vector<uint8_t> d; bool ok = z.read(mainName + ".class", d);
            fprintf(stderr, "%s.class existe (método %u, %u bytes); leitura %s\n", mainName.c_str(),
                    it->second.method, it->second.usize, ok ? "ok" : "FALHOU (problema no leitor de zip)");
        }
    }
    fprintf(stderr, "classes \"Main\" no jar (%zu):\n", mains.size());
    for (size_t i = 0; i < mains.size() && i < 10; i++) fprintf(stderr, "  %s\n", mains[i].c_str());
    fprintf(stderr, "amostra de classes:\n");
    for (size_t i = 0; i < cls.size() && i < 12; i++) fprintf(stderr, "  %s\n", cls[i].c_str());

    std::unordered_map<std::string, int> jdkCls, jdkMeth, extPkg;
    int indy = 0, bad = 0, local = 0;
    std::vector<std::string> withMain;
    {
        std::map<std::string, int> top;
        for (auto& kv : z.ents) {
            const std::string& n = kv.first; size_t sl = n.find('/');
            bool isC = n.size() > 6 && n.compare(n.size() - 6, 6, ".class") == 0;
            top[sl == std::string::npos ? (isC ? "(raiz) .class" : "(raiz) outros") : n.substr(0, sl)]++;
        }
        fprintf(stderr, "entradas por pasta de topo:\n");
        for (auto& kv : top) fprintf(stderr, "  %5d %s\n", kv.second, kv.first.c_str());
    }
    for (auto& cn : cls) {
        std::vector<uint8_t> d; if (!z.read(cn, d)) { bad++; continue; }
        Reader r{d.data(), d.size()}; std::vector<CpEntry> cp;
        try {
            if (!readCp(r, cp)) { bad++; continue; }
            r.u2(); uint16_t ti = r.u2(); r.u2();
            uint16_t ni = r.u2(); for (uint16_t k = 0; k < ni; k++) r.u2();
            uint16_t nf = r.u2();
            for (uint16_t k = 0; k < nf; k++) { r.u2(); r.u2(); r.u2(); uint16_t na = r.u2(); for (uint16_t a = 0; a < na; a++) { r.u2(); uint32_t l = r.u4(); r.p += l; } }
            uint16_t nm = r.u2();
            for (uint16_t k = 0; k < nm; k++) {
                uint16_t acc = r.u2(); const std::string& mn = cp[r.u2()].s; const std::string& md = cp[r.u2()].s;
                uint16_t na = r.u2(); for (uint16_t a = 0; a < na; a++) { r.u2(); uint32_t l = r.u4(); r.p += l; }
                if ((acc & 8) && mn == "main" && md == "([Ljava/lang/String;)V") withMain.push_back(cp[cp[ti].a].s);
            }
        } catch (VmError&) { bad++; continue; }
        local++;
        auto cname = [&](uint16_t i) -> std::string { return i < cp.size() ? cp[cp[i].a].s : ""; };
        for (size_t i = 1; i < cp.size(); i++) {
            const CpEntry& e = cp[i];
            if (e.tag == 18) indy++;
            std::string c;
            if (e.tag == 7) c = cp[e.a].s;
            else if (e.tag == 10 || e.tag == 11) c = cname(e.a);
            else continue;
            if (c.empty() || c[0] == '[') continue;
            bool isJdk = c.rfind("java/", 0) == 0 || c.rfind("javax/", 0) == 0 || c.rfind("sun/", 0) == 0;
            if (isJdk) {
                if (e.tag == 7) jdkCls[c]++;
                else jdkMeth[c + "." + cp[cp[e.b].a].s + cp[cp[e.b].b].s]++;
            } else if (!vm.hasEntry(c + ".class") && e.tag == 7) {
                size_t a = c.find('/'); size_t b = a == std::string::npos ? a : c.find('/', a + 1);
                size_t c3 = b == std::string::npos ? b : c.find('/', b + 1);
                extPkg[c.substr(0, c3)]++;
            }
        }
    }
    fprintf(stderr, "\n== o que o jar pede (de %d classes lidas, %d com erro) ==\n", local, bad);
    fprintf(stderr, "classes com public static main(String[]) (%zu):\n", withMain.size());
    for (size_t i = 0; i < withMain.size() && i < 15; i++) fprintf(stderr, "  %s\n", withMain[i].c_str());
    fprintf(stderr, "classes do JDK referenciadas: %zu | métodos do JDK distintos: %zu | invokedynamic: %d\n",
            jdkCls.size(), jdkMeth.size(), indy);
    fprintf(stderr, "classes do JDK mais usadas:\n");
    for (auto& kv : topN(jdkCls, 30)) fprintf(stderr, "  %5d %s\n", kv.second, kv.first.c_str());
    fprintf(stderr, "métodos do JDK mais usados:\n");
    for (auto& kv : topN(jdkMeth, 25)) fprintf(stderr, "  %5d %s\n", kv.second, kv.first.c_str());
    fprintf(stderr, "bibliotecas externas que NÃO estão no jar (pacote: referências):\n");
    for (auto& kv : topN(extPkg, 15)) fprintf(stderr, "  %5d %s\n", kv.second, kv.first.c_str());
}

std::string manifestMain(Zip& z) {
    std::vector<uint8_t> d; if (!z.read("META-INF/MANIFEST.MF", d)) return "";
    std::string t(d.begin(), d.end()), u;
    for (size_t i = 0; i < t.size(); i++) {
        if (t[i] == '\r') continue;
        if (t[i] == '\n' && i + 1 < t.size() && t[i + 1] == ' ') { i++; continue; }
        u += t[i];
    }
    size_t p = 0;
    while (p < u.size()) {
        size_t e = u.find('\n', p); if (e == std::string::npos) e = u.size();
        std::string line = u.substr(p, e - p);
        if (line.rfind("Main-Class:", 0) == 0) {
            std::string v = line.substr(11); size_t a = v.find_first_not_of(' ');
            v = a == std::string::npos ? "" : v.substr(a);
            for (auto& ch : v) if (ch == '.') ch = '/';
            return v;
        }
        p = e + 1;
    }
    return "";
}


// ---------------------------------------------------------------------------
// Host "sem tela": usado nos testes no PC (e como padrão enquanto nenhum host real foi registrado).
// Sem janela e sem GL de verdade: as funções GL são stubs. Com NAL_TEST_EVENTS=1 injeta teclas/mouse de teste.
// ---------------------------------------------------------------------------
NalHost* gNalHostPtr = nullptr;
extern "C" {
static const char* nal_fake_glGetString(unsigned name) {
    switch (name) { case 0x1F00: return "NAL"; case 0x1F01: return "NAL Headless"; case 0x1F02: return "2.1 NAL"; case 0x8B8C: return "1.20"; default: return ""; }
}
static void nal_fake_glGetIntegerv(unsigned, int* v) { if (v) *v = 4096; }
static unsigned nal_fake_glGetError() { return 0; }
static void nal_fake_noop() {}
}
struct HeadlessHost : NalHost {
    int polls = 0;
    void screenSize(int* w, int* h) override { *w = 1280; *h = 720; }
    void* glProc(const char* name) override {
        std::string n = name ? name : "";
        if (n == "glGetString") return (void*)nal_fake_glGetString;
        if (n == "glGetIntegerv") return (void*)nal_fake_glGetIntegerv;
        if (n == "glGetError") return (void*)nal_fake_glGetError;
        return (void*)nal_fake_noop;
    }
    int pollEvents(NalInputEvent* out, int max) override {
        if (!getenv("NAL_TEST_EVENTS") || polls++ != 1 || max < 12) return 0;       // só no 2º poll
        int n = 0;
        auto add = [&](int t, int a, int b) { out[n].type = t; out[n].a = a; out[n].b = b; out[n].c = 0; out[n].nanos = 1000 * (n + 1); n++; };
        add(4, 100, 50);            // cursor em (100,50)
        add(1, 65, 1); add(2, 'a', 0); add(1, 65, 0);     // tecla A: aperta, caractere 'a', solta
        add(1, 256, 1); add(1, 256, 0);                    // ESC
        add(3, 0, 1); add(3, 0, 0);                        // clique esquerdo
        add(5, 1, 0);                                      // rolagem para cima
        add(4, 130, 60);           // mexe o cursor
        return n;
    }
};
NalHost* nalHeadless() { static HeadlessHost h; return &h; }

} // namespace

namespace { Vm* gVm = nullptr; void captureTrace() { if (gVm) gVm->lastTrace = gVm->currentTrace(); } }
static void printMissing(Vm& vm) {
    if (vm.missingSeen.empty()) return;
    std::vector<std::pair<std::string, int>> v(vm.missingSeen.begin(), vm.missingSeen.end());
    std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.second != b.second ? a.second > b.second : a.first < b.first; });
    fprintf(stderr, "\n== ainda não implementado no JDK em C++ (%zu itens, %d chamadas) ==\n", v.size(), vm.missingCalls);
    for (auto& kv : v) fprintf(stderr, "  %5dx %s\n", kv.second, kv.first.c_str());
}
#include "mcdir.inc"
int minijvm_run_jar(const char* jarPath, const char* mainOverride, const char* libsDir) {
    Vm vm; gVm = &vm;
    // Modo "Minecraft de uma pasta .minecraft": o app escreve mc.cfg (dir=..., version=...) na pasta de trabalho.
    // O jar do cliente, as libs (libraries/) e os assets são lidos NO LUGAR, sem copiar nada.
    mcdir::Launch ML; bool mcMode = false;
    { std::string mdir, mver; char cw[1024]; std::string wd0 = getcwd(cw, sizeof cw) ? cw : ".";
      if (mcdir::readCfg(wd0 + "/mc.cfg", mdir, mver)) {
          if (mcdir::resolve(mdir, mver, wd0 + "/mc", ML)) {
              mcMode = true;
              fprintf(stderr, "[mc] pasta: %s | versão: %s | jar: %s\n[mc] main: %s | assets: %s (índice %s) | %zu libs no classpath, %zu ausentes, %zu ignoradas\n",
                      mdir.c_str(), mver.c_str(), ML.jarPath.c_str(), ML.mainClass.c_str(), ML.assetsDir.c_str(), ML.assetIndex.c_str(), ML.cp.size(), ML.missing.size(), ML.skipped.size());
              for (size_t i = 0; i < ML.missing.size() && i < 12; i++) fprintf(stderr, "[mc] lib ausente: %s\n", ML.missing[i].c_str());
              if (!mcdir::fileOk(ML.assetsDir + "/indexes/" + ML.assetIndex + ".json")) fprintf(stderr, "[mc] AVISO: não achei %s/indexes/%s.json (sem sons/idiomas)\n", ML.assetsDir.c_str(), ML.assetIndex.c_str());
          } else fprintf(stderr, "[mc] não deu para usar %s versão %s: %s (seguindo com o client.jar do app)\n", mdir.c_str(), mver.c_str(), ML.err.c_str());
      } }
    const char* useJar = mcMode ? ML.jarPath.c_str() : jarPath;
    if (!vm.zip.open(useJar)) { fprintf(stderr, "[minijvm] não consegui abrir o jar: %s\n", useJar); return 1; }
    if ((libsDir && *libsDir) || mcMode) {
        std::vector<std::string> names;
        if (libsDir && *libsDir) if (DIR* d = opendir(libsDir)) {
            while (dirent* e = readdir(d)) { std::string n = e->d_name; if (n.size() > 4 && n.compare(n.size() - 4, 4, ".jar") == 0) names.push_back(n); }
            closedir(d);
        }
        // Ordem do classpath: a pasta mistura versões de vários Minecraft. Regras:
        //  1) jars sem versão no nome (lwjgl.jar, lwjgl_util.jar = o LWJGL alterado do NAL) vêm primeiro;
        //  2) jars "lwjgl-*" (LWJGL 3) e de natives são descartados;
        //  3) de cada biblioteca com várias versões, fica só a mais antiga (jar do Minecraft 1.7.x).
        struct Lib { std::string file, family; std::vector<long> ver; bool versioned; };
        std::vector<Lib> all;
        for (auto& n : names) {
            std::string stem = n.substr(0, n.size() - 4);
            if (stem.rfind("lwjgl-", 0) == 0 || stem.find("natives") != std::string::npos) { fprintf(stderr, "[minijvm] ignorada: %s\n", n.c_str()); continue; }
            Lib l; l.file = n; l.versioned = false; l.family = stem;
            for (size_t i = 0; i + 1 < stem.size(); i++)
                if (stem[i] == '-' && isdigit((unsigned char)stem[i + 1])) {
                    l.family = stem.substr(0, i); l.versioned = true;
                    long cur = -1;
                    for (size_t k = i + 1; k < stem.size(); k++) {
                        if (isdigit((unsigned char)stem[k])) cur = (cur < 0 ? 0 : cur) * 10 + (stem[k] - '0');
                        else if (cur >= 0) { l.ver.push_back(cur); cur = -1; }
                    }
                    if (cur >= 0) l.ver.push_back(cur);
                    break;
                }
            all.push_back(l);
        }
        std::map<std::string, size_t> best;                 // família -> índice da versão mais antiga
        for (size_t i = 0; i < all.size(); i++) {
            if (!all[i].versioned) continue;
            auto it = best.find(all[i].family);
            if (it == best.end() || all[i].ver < all[it->second].ver) best[all[i].family] = i;
        }
        std::vector<std::string> ordered; size_t nUnver = 0;
        { std::vector<std::string> uv; for (auto& l : all) if (!l.versioned) uv.push_back(l.file); std::sort(uv.begin(), uv.end()); for (auto& f : uv) ordered.push_back(f); nUnver = uv.size(); }
        std::vector<size_t> keep;
        for (size_t i = 0; i < all.size(); i++) {
            if (!all[i].versioned) continue;
            if (best[all[i].family] == i) keep.push_back(i);
            else fprintf(stderr, "[minijvm] versão duplicada ignorada: %s\n", all[i].file.c_str());
        }
        // mais antigo primeiro: bibliotecas de famílias diferentes podem ter classes com o mesmo nome
        // (netty-all 4.0 x netty-common 4.1, icu4j-core-mojang x icu4j...): ganha a de versão menor
        std::sort(keep.begin(), keep.end(), [&](size_t x, size_t y) { return all[x].ver != all[y].ver ? all[x].ver < all[y].ver : all[x].file < all[y].file; });
        for (size_t i : keep) ordered.push_back(all[i].file);
        names = ordered;
        // Modo .minecraft: da pasta de libs do app só ficam os jars SEM versão no nome (o lwjgl.jar alterado);
        // o resto do classpath vem do JSON da versão, na ordem certa.
        std::vector<std::string> libPaths;
        for (size_t k = 0; k < names.size(); k++) { if (mcMode && k >= nUnver) break; libPaths.push_back(std::string(libsDir ? libsDir : "") + "/" + names[k]); }
        if (mcMode) for (auto& p : ML.cp) libPaths.push_back(p);
        for (auto& lp : libPaths) {
            std::string n = lp.substr(lp.rfind('/') + 1);
            std::unique_ptr<Zip> z(new Zip());
            if (z->open(lp.c_str())) { fprintf(stderr, "[minijvm] lib: %s (%zu entradas)\n", n.c_str(), z->ents.size()); vm.libs.push_back(std::move(z)); }
            else fprintf(stderr, "[minijvm] lib inválida: %s\n", n.c_str());
        }
        fprintf(stderr, "[minijvm] %zu jars de bibliotecas no classpath\n", vm.libs.size());
    }
    std::string mainName = (mainOverride && *mainOverride) ? std::string(mainOverride) : (mcMode && !ML.mainClass.empty() ? ML.mainClass : manifestMain(vm.zip));
    for (auto& ch : mainName) if (ch == '.') ch = '/';
    // Manifesto com Main-Class errado (ou ausente): tenta a Main padrão do Minecraft.
    if (mainName.empty() || !vm.hasEntry(mainName + ".class")) {
        const char* alt = "net/minecraft/client/main/Main";
        if (vm.hasEntry(std::string(alt) + ".class")) {
            fprintf(stderr, "[minijvm] Main-Class do manifesto (%s) não existe; usando %s\n", mainName.c_str(), alt);
            mainName = alt;
        }
    }
    if (mainName.empty()) {
        fprintf(stderr, "[minijvm] o jar não tem Main-Class no manifesto\n");
        try { diagnoseJar(vm, ""); } catch (...) { fprintf(stderr, "(diagnóstico falhou)\n"); }
        return 1;
    }
    fprintf(stderr, "[minijvm] Main-Class: %s\n", mainName.c_str());
    bool started = false;
    try {
        Class* c = vm.load(mainName);
        auto it = c->methods.find("main([Ljava/lang/String;)V");
        if (it == c->methods.end()) die("main(String[]) não encontrado em " + mainName);
        started = true;
        vm.ensureInit(c);
        // argumentos do main: o Minecraft 1.7.x exige --accessToken/--version/--userProperties.
        // Se existir "args.txt" na pasta de trabalho, ele manda (um argumento por palavra); senão usa o padrão.
        std::vector<std::string> margs;
        { FILE* af = fopen("args.txt", "r"); if (af) { char buf[4096]; size_t nr = fread(buf, 1, sizeof buf - 1, af); fclose(af); buf[nr] = 0;
            std::string w; for (size_t i = 0; i <= nr; i++) { if (i == nr || buf[i] == ' ' || buf[i] == '\n' || buf[i] == '\r' || buf[i] == '\t') { if (!w.empty()) margs.push_back(w); w.clear(); } else w += buf[i]; } } }
        if (margs.empty() && mcMode && !ML.args.empty()) {   // argumentos do JSON da versão (minecraftArguments / arguments.game)
            std::string w; bool hasW = false;
            for (size_t i = 0; i <= ML.args.size(); i++) { if (i == ML.args.size() || ML.args[i] == ' ') { if (!w.empty()) { if (w == "--width") hasW = true; margs.push_back(w); } w.clear(); } else w += ML.args[i]; }
            if (!hasW) { margs.push_back("--width"); margs.push_back("854"); margs.push_back("--height"); margs.push_back("480"); }
        }
        if (margs.empty() && mainName.size() >= 16 && mainName.compare(mainName.size() - 16, 16, "client/main/Main") == 0) {
            char cw[1024]; std::string wd = getcwd(cw, sizeof cw) ? cw : ".";
            margs = {"--username", "Player", "--version", "NA", "--accessToken", "0", "--userProperties", "{}", "--gameDir", wd + "/mc",
                     "--assetsDir", wd + "/mc/assets", "--assetIndex", "1.7.10", "--uuid", "00000000000000000000000000000000", "--userType", "legacy",
                     "--width", "854", "--height", "480"};
        }
        // Opções leves na primeira execução (só se não existir options.txt): distância de render curta etc.
        // deixa o mundo carregar bem mais rápido no interpretador. O jogador pode mudar depois no menu.
        for (size_t i = 0; i + 1 < margs.size(); i++) if (margs[i] == "--gameDir") {
            std::string gd = margs[i + 1], of = gd + "/options.txt"; mkdir(gd.c_str(), 0755);
            if (access(of.c_str(), F_OK) != 0) if (FILE* f = fopen(of.c_str(), "w")) {
                fputs("renderDistance:2\nfancyGraphics:false\nparticles:2\nao:0\nsoundCategory_master:0.0\nviewBobbing:false\nentityShadows:false\nclouds:false\nfboEnable:false\nenableVsync:false\n", f);
                fclose(f); fprintf(stderr, "[mc] options.txt padrão leve criado em %s\n", of.c_str());
            }
        }
        if (!margs.empty()) { fprintf(stderr, "[minijvm] argumentos do main:"); for (auto& w : margs) fprintf(stderr, " %s", w.c_str()); fprintf(stderr, "\n"); }
        Obj* argArr = vm.newArr('L', 0); for (auto& w : margs) argArr->arr.push_back(VA(vm.newStr(w)));
        std::vector<Value> args{VA(argArr)};
        vm.callTop(it->second.get(), args);
        vm.waitNonDaemon();
        fflush(stdout); fflush(stderr);
        printMissing(vm);
        return 0;
    } catch (ThrowEx& t) {
        fflush(stdout);
        fprintf(stderr, "\nException in thread \"main\" %s\n%s", vm.throwableStr(t.ex).c_str(), t.ex->trace.c_str());
        for (Obj* c = t.ex->cause; c; c = c->cause) fprintf(stderr, "Caused by: %s\n%s", vm.throwableStr(c).c_str(), c->trace.c_str());
        printMissing(vm);
        return 1;
    } catch (VmError& e) {
        fflush(stdout);
        fprintf(stderr, "\nErro fatal da mini-JVM: %s\n%s", e.msg.c_str(), vm.lastTrace.c_str());
        if (!started) { try { diagnoseJar(vm, mainName); } catch (...) { fprintf(stderr, "(diagnóstico falhou)\n"); } }
        printMissing(vm);
        return 1;
    } catch (int code) { printMissing(vm); return code; }
}
void minijvm_set_host(NalHost* host) { gNalHostPtr = host; }
