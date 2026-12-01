// =====================================================================
// io.inc — java.io, StringTokenizer, java.util.concurrent.atomic,
// getResourceAsStream e Properties.load/store.
// Incluído DENTRO de struct Vm (minijvm.cpp). Não compile sozinho.
//
// Modelo:
//  N_IN  (entrada)  : o "root" (ioRoot) é quem tem mem (dados) e pos (posição).
//                     Wrappers apontam para o de baixo em o->src e compartilham a posição.
//                     mode 0 = bytes (InputStream), mode 1 = caracteres (Reader).
//                     root->mrk = marca, root->lim = surrogate pendente.
//  N_OUT (saída)    : o "sink" é o fim da cadeia src. Pode ser memória (mem), arquivo
//                     (bv.j = FILE*) ou System.out/err. mode 0 = bytes, 1 = Writer.
//                     o->pos conta bytes escritos por aquele objeto (DataOutputStream.size()).
//  N_ATOM           : valor em o->bv.
// =====================================================================

static bool ioIsSub(const std::string& c, const char* const* list, size_t n) { for (size_t i = 0; i < n; i++) if (c == list[i]) return true; return false; }

Obj* ioRoot(Obj* o) { while (o && !o->mem && o->src) o = o->src; return o; }
Obj* ioSink(Obj* o) { while (o && o->src) o = o->src; return o; }

int inByteRaw(Obj* r) {
    if (!r) return -1;
    if (r->mem) { if (r->pos >= (int)r->mem->size()) return -1; return (*r->mem)[r->pos++]; }
    if (r->cls) { Method* m = findMethod(r->cls, "read()I"); if (m) { std::vector<Value> a{VA(r)}; return call(m, a).i; } }
    return -1;
}
int inChar(Obj* r) {
    if (r->lim) { int c = r->lim; r->lim = 0; return c; }
    int b = inByteRaw(r); if (b < 0) return -1;
    if (b < 0x80) return b;
    int need = b >= 0xF0 ? 3 : b >= 0xE0 ? 2 : b >= 0xC0 ? 1 : 0;
    if (!need) return 0xFFFD;
    uint32_t cp = need == 3 ? (b & 7) : need == 2 ? (b & 15) : (b & 31);
    for (int i = 0; i < need; i++) { int c = inByteRaw(r); if (c < 0) return 0xFFFD; cp = (cp << 6) | (c & 63); }
    if (cp >= 0x10000) { cp -= 0x10000; r->lim = 0xDC00 + (cp & 0x3FF); return 0xD800 + (cp >> 10); }
    return (int)cp;
}
void drainIn(Obj* in, std::vector<uint8_t>& out) {
    Obj* r = ioRoot(in);
    if (r && r->mem) { if (r->pos < (int)r->mem->size()) out.insert(out.end(), r->mem->begin() + r->pos, r->mem->end()); r->pos = (int)r->mem->size(); return; }
    int b; while ((b = inByteRaw(r)) >= 0) out.push_back((uint8_t)b);
}
Obj* newMemIn(const char* cls, std::vector<uint8_t>&& data, int mode) {
    Obj* o = newObj(load(cls)); o->nk = N_IN; o->mode = mode; o->mrk = 0;
    o->mem = std::make_shared<std::vector<uint8_t>>(std::move(data)); return o;
}
Obj* resStream(std::string name, const std::string& rel) {
    if (!name.empty() && name[0] == '/') name.erase(0, 1);
    else if (!rel.empty() && rel[0] != '[') { size_t p = rel.rfind('/'); if (p != std::string::npos) name = rel.substr(0, p + 1) + name; }
    std::vector<uint8_t> data; if (!readEntry(name, data)) return nullptr;
    return newMemIn("java/io/ByteArrayInputStream", std::move(data), 0);
}
bool inflateAll(const std::vector<uint8_t>& in, std::vector<uint8_t>& out) {
    z_stream s; memset(&s, 0, sizeof s);
    if (inflateInit2(&s, 32 + 15) != Z_OK) return false;
    s.next_in = (Bytef*)in.data(); s.avail_in = (uInt)in.size();
    uint8_t buf[16384]; int r;
    do { s.next_out = buf; s.avail_out = sizeof buf; r = inflate(&s, Z_NO_FLUSH);
         if (r != Z_OK && r != Z_STREAM_END) { inflateEnd(&s); return false; }
         out.insert(out.end(), buf, buf + (sizeof buf - s.avail_out)); } while (r != Z_STREAM_END && (s.avail_in > 0 || s.avail_out == 0));
    inflateEnd(&s); return r == Z_STREAM_END;
}
std::string pathOf(const Value& v) { if (!v.a) jthrow("java/lang/NullPointerException", ""); return v.a->s; }
bool readWholeFile(const std::string& path, std::vector<uint8_t>& out) {
    struct stat st; if (stat(path.c_str(), &st) != 0) jthrow("java/io/FileNotFoundException", path + " (No such file or directory)");
    if (S_ISDIR(st.st_mode)) jthrow("java/io/FileNotFoundException", path + " (Is a directory)");
    FILE* f = fopen(path.c_str(), "rb"); if (!f) jthrow("java/io/FileNotFoundException", path + " (Permission denied)");
    uint8_t buf[16384]; size_t n; while ((n = fread(buf, 1, sizeof buf, f)) > 0) out.insert(out.end(), buf, buf + n);
    fclose(f); return true;
}
FILE* openOut(const std::string& path, bool append) {
    FILE* f = fopen(path.c_str(), append ? "ab" : "wb");
    if (!f) jthrow("java/io/FileNotFoundException", path + (errno == EISDIR ? " (Is a directory)" : errno == EACCES ? " (Permission denied)" : " (No such file or directory)"));
    return f;
}

// ---- saída
void outBytes(Obj* o, const char* p, size_t n) {
    o->pos += (int)n;
    Obj* r = ioSink(o);
    if (r->nk == N_OUT) {
        if (r->mem) r->mem->insert(r->mem->end(), (const uint8_t*)p, (const uint8_t*)p + n);
        else if (r->bv.j) fwrite(p, 1, n, (FILE*)(intptr_t)r->bv.j);
        else if (r->ro) jthrow("java/io/IOException", "Stream Closed");
        return;
    }
    if (r->cls && r->cls->name == "java/io/PrintStream") { fwrite(p, 1, n, r->fd == 2 ? stderr : stdout); return; }
    if (r->cls) {   // subclasse Java de OutputStream/Writer
        Method* m = findMethod(r->cls, "write(I)V");
        if (m) { for (size_t i = 0; i < n; i++) { std::vector<Value> a{VA(r), VI((uint8_t)p[i])}; call(m, a); } return; }
    }
}
void outStr(Obj* o, const std::string& s) { outBytes(o, s.data(), s.size()); }
std::string outBytesOf(Obj* o) { Obj* r = ioSink(o); return r->mem ? std::string(r->mem->begin(), r->mem->end()) : std::string(); }
// GZIPOutputStream / DeflaterOutputStream: juntam os bytes em r->mem (é a raiz da cadeia) e, ao terminar (finish/close),
// comprimem tudo e escrevem no fluxo de baixo (r->ev.a). r->s2 = "gz" ou "zl"; r->lim = 1 depois de terminado.
bool isZOut(Obj* r) { return r && r->nk == N_OUT && (r->s2 == "gz" || r->s2 == "zl"); }
void zoutFinish(Obj* r) {
    if (r->lim) return; r->lim = 1;
    z_stream z; memset(&z, 0, sizeof z);
    if (deflateInit2(&z, Z_DEFAULT_COMPRESSION, Z_DEFLATED, r->s2 == "gz" ? 31 : 15, 8, Z_DEFAULT_STRATEGY) != Z_OK) jthrow("java/io/IOException", "deflateInit");
    std::vector<uint8_t> out; uint8_t buf[16384];
    z.next_in = (Bytef*)r->mem->data(); z.avail_in = (uInt)r->mem->size(); int rc;
    do { z.next_out = buf; z.avail_out = sizeof buf; rc = deflate(&z, Z_FINISH); out.insert(out.end(), buf, buf + (sizeof buf - z.avail_out)); } while (rc == Z_OK);
    deflateEnd(&z);
    // o cabeçalho gzip do Java marca SO desconhecido (byte 9 = 0); o do zlib põe 3 (Unix): igualamos ao Java
    if (r->s2 == "gz" && out.size() > 10) out[9] = 0;
    if (r->ev.a) outBytes(r->ev.a, (const char*)out.data(), out.size());
}
void outFlush(Obj* o) {
    Obj* r = ioSink(o);
    if (isZOut(r)) return;
    if (r->nk == N_OUT && r->bv.j) fflush((FILE*)(intptr_t)r->bv.j);
    else if (r->cls && r->cls->name == "java/io/PrintStream") fflush(r->fd == 2 ? stderr : stdout);
}
Obj* closingObj = nullptr;   // objeto cujo close() Java está rodando (evita laço quando ele chama super.close())
void outClose(Obj* o) {
    Obj* r = ioSink(o);
    // subclasse Java de ByteArrayOutputStream/OutputStream que define close() (ex.: RegionFileChunkBuffer): fechar a cadeia chama o close() dela
    if (r != closingObj && r->cls && r->nk == N_OUT) {
        Method* um = findMethod(r->cls, "close()V");
        if (um && !um->code.empty()) {
            Obj* prev = closingObj; closingObj = r; std::vector<Value> aa{VA(r)};
            try { call(um, aa); } catch (...) { closingObj = prev; throw; }
            closingObj = prev; return;
        }
    }
    if (isZOut(r)) { zoutFinish(r); if (r->ev.a) outClose(r->ev.a); r->ro = true; return; }
    if (r->nk == N_OUT && r->bv.j) { fclose((FILE*)(intptr_t)r->bv.j); r->bv.j = 0; r->ro = true; }
    else outFlush(o);
}

static bool ioInClass(const std::string& c, int& mode) {
    static const char* B[] = {"java/io/ByteArrayInputStream", "java/io/FileInputStream", "java/io/BufferedInputStream", "java/io/DataInputStream",
        "java/io/PushbackInputStream", "java/io/FilterInputStream", "java/util/zip/GZIPInputStream", "java/util/zip/InflaterInputStream"};
    static const char* C[] = {"java/io/StringReader", "java/io/FileReader", "java/io/InputStreamReader", "java/io/BufferedReader",
        "java/io/LineNumberReader", "java/io/PushbackReader", "java/io/CharArrayReader"};
    if (ioIsSub(c, B, sizeof B / sizeof *B)) { mode = 0; return true; }
    if (ioIsSub(c, C, sizeof C / sizeof *C)) { mode = 1; return true; }
    return false;
}
static bool ioOutClass(const std::string& c, int& mode) {
    static const char* B[] = {"java/io/ByteArrayOutputStream", "java/io/FileOutputStream", "java/io/BufferedOutputStream", "java/io/DataOutputStream",
        "java/io/PrintStream", "java/io/FilterOutputStream", "java/util/zip/GZIPOutputStream", "java/util/zip/DeflaterOutputStream"};
    static const char* C[] = {"java/io/StringWriter", "java/io/CharArrayWriter", "java/io/FileWriter", "java/io/BufferedWriter", "java/io/OutputStreamWriter",
        "java/io/PrintWriter"};
    if (ioIsSub(c, B, sizeof B / sizeof *B)) { mode = 0; return true; }
    if (ioIsSub(c, C, sizeof C / sizeof *C)) { mode = 1; return true; }
    return false;
}

// construtores. Devolve true se tratou.
bool ioInit(const std::string& cls, const std::string& d, std::vector<Value>& a, Obj* o) {
    int mode = 0;
    if (cls == "java/util/StringTokenizer") {
        std::string s = S(a[1]), dl = " \t\n\r\f"; bool rd = false;
        if (a.size() > 2) dl = S(a[2]);
        if (a.size() > 3) rd = a[3].i != 0;
        std::vector<Value> toks; size_t i = 0;
        while (i < s.size()) {
            if (dl.find(s[i]) != std::string::npos) { if (rd) toks.push_back(VA(newStr(std::string(1, s[i])))); i++; continue; }
            size_t j = i; while (j < s.size() && dl.find(s[j]) == std::string::npos) j++;
            toks.push_back(VA(newStr(s.substr(i, j - i)))); i = j;
        }
        o->nk = N_ITER; o->mode = 1; o->arr = toks; o->pos = 0; o->src = nullptr; return true;
    }
    if (cls == "java/util/concurrent/atomic/AtomicReferenceArray" || cls == "java/util/concurrent/atomic/AtomicIntegerArray" || cls == "java/util/concurrent/atomic/AtomicLongArray") {
        o->nk = N_ATOM; o->mode = 1;
        char k = cls.find("Integer") != std::string::npos ? 'I' : cls.find("Long") != std::string::npos ? 'J' : 'L'; o->bt = k;
        if (d == "(I)V") { if (a[1].i < 0) jthrow("java/lang/NegativeArraySizeException", std::to_string(a[1].i)); o->arr.assign(a[1].i, k == 'J' ? VJ(0) : k == 'L' ? VA(nullptr) : VI(0)); }
        else { if (!a[1].a) jthrow("java/lang/NullPointerException", ""); o->arr = a[1].a->arr; }
        return true;
    }
    if (cls == "java/util/concurrent/atomic/AtomicInteger" || cls == "java/util/concurrent/atomic/AtomicLong" ||
        cls == "java/util/concurrent/atomic/AtomicBoolean" || cls == "java/util/concurrent/atomic/AtomicReference") {
        o->nk = N_ATOM;
        char k = cls.find("Integer") != std::string::npos ? 'I' : cls.find("Long") != std::string::npos ? 'J' : cls.find("Boolean") != std::string::npos ? 'Z' : 'L';
        o->bt = k;
        o->bv = k == 'J' ? VJ(0) : k == 'L' ? VA(nullptr) : VI(0);
        if (a.size() > 1) o->bv = a[1];
        return true;
    }
    if (ioInClass(cls, mode)) {
        o->nk = N_IN; o->mode = mode; o->mrk = -1;
        if (cls == "java/io/ByteArrayInputStream") {
            Obj* arr = a[1].a; if (!arr) jthrow("java/lang/NullPointerException", "");
            int off = a.size() > 2 ? a[2].i : 0, len = a.size() > 3 ? a[3].i : (int)arr->arr.size() - off;
            if (off < 0) off = 0; if (off > (int)arr->arr.size()) off = (int)arr->arr.size();
            if (len < 0 || off + len > (int)arr->arr.size()) len = (int)arr->arr.size() - off;
            auto v = std::make_shared<std::vector<uint8_t>>(); for (int i = 0; i < len; i++) v->push_back((uint8_t)arr->arr[off + i].i);
            o->mem = v; o->mrk = 0; return true;
        }
        if (cls == "java/io/StringReader") { std::string s = S(a[1]); o->mem = std::make_shared<std::vector<uint8_t>>(s.begin(), s.end()); o->mrk = 0; return true; }
        if (cls == "java/io/CharArrayReader") { std::string s = strOfChars(a[1].a); o->mem = std::make_shared<std::vector<uint8_t>>(s.begin(), s.end()); o->mrk = 0; return true; }
        if (cls == "java/io/FileInputStream" || cls == "java/io/FileReader") {
            std::vector<uint8_t> data; readWholeFile(pathOf(a[1]), data);
            o->mem = std::make_shared<std::vector<uint8_t>>(std::move(data)); return true;
        }
        // wrappers
        if (!a[1].a) jthrow("java/lang/NullPointerException", "");
        o->src = a[1].a;
        if (cls == "java/util/zip/GZIPInputStream" || cls == "java/util/zip/InflaterInputStream") {
            std::vector<uint8_t> raw, out; drainIn(o->src, raw);
            if (raw.empty() && cls == "java/util/zip/GZIPInputStream") jthrow("java/io/EOFException", "");   // arquivo vazio: o Java dá EOFException
            if (!inflateAll(raw, out)) jthrow("java/util/zip/ZipException", cls == "java/util/zip/GZIPInputStream" ? "Not in GZIP format" : "invalid stored block lengths");
            o->mem = std::make_shared<std::vector<uint8_t>>(std::move(out)); o->src = nullptr; o->mrk = 0;
        }
        return true;
    }
    if (ioOutClass(cls, mode)) {
        o->nk = N_OUT; o->mode = mode; o->pos = 0;
        if (cls == "java/io/ByteArrayOutputStream" || cls == "java/io/StringWriter" || cls == "java/io/CharArrayWriter") { o->mem = std::make_shared<std::vector<uint8_t>>(); return true; }
        if (cls == "java/io/FileOutputStream" || cls == "java/io/FileWriter") {
            bool app = a.size() > 2 && d.size() >= 4 && d[d.size() - 3] == 'Z' && a[2].i != 0;
            o->bv = VJ((int64_t)(intptr_t)openOut(pathOf(a[1]), app)); return true;
        }
        if ((cls == "java/io/PrintStream" || cls == "java/io/PrintWriter") && a[1].a && (a[1].a->isStr || a[1].a->nk == N_FILE)) {   // PrintStream(String|File[, csn])
            o->bv = VJ((int64_t)(intptr_t)openOut(a[1].a->s, false)); return true;
        }
        if (!a[1].a) jthrow("java/lang/NullPointerException", "");
        if (cls == "java/util/zip/GZIPOutputStream" || cls == "java/util/zip/DeflaterOutputStream") {
            o->mem = std::make_shared<std::vector<uint8_t>>(); o->ev = VA(a[1].a); o->s2 = cls == "java/util/zip/GZIPOutputStream" ? "gz" : "zl"; o->lim = 0; return true;
        }
        o->src = a[1].a; return true;
    }
    return false;
}

// ---- métodos de entrada
void needBytes(Obj* r, int n, uint8_t* out) {
    for (int i = 0; i < n; i++) { int b = inByteRaw(r); if (b < 0) jthrow("java/io/EOFException", ""); out[i] = (uint8_t)b; }
}
bool inMethod(Obj* o, const std::string& n, const std::string& d, std::vector<Value>& a, Value& ret) {
    Obj* R = ioRoot(o); bool chr = o->mode == 1;
    auto B = [&](bool v) { ret = VI(v ? 1 : 0); return true; };
    auto avail = [&]() -> int { return R->mem ? (int)R->mem->size() - R->pos + (R->lim ? 1 : 0) : 0; };
    if (n == "read") {
        if (d == "()I") { ret = VI(chr ? inChar(R) : inByteRaw(R)); return true; }
        Obj* arr = a[1].a; if (!arr) jthrow("java/lang/NullPointerException", "");
        int off = a.size() > 2 ? a[2].i : 0, len = a.size() > 3 ? a[3].i : (int)arr->arr.size();
        if (off < 0 || len < 0 || off + len > (int)arr->arr.size()) jthrow("java/lang/IndexOutOfBoundsException", "Range [" + std::to_string(off) + ", " + std::to_string(off) + " + " + std::to_string(len) + ") out of bounds for length " + std::to_string(arr->arr.size()));
        if (len == 0) { ret = VI(0); return true; }
        int cnt = 0;
        for (; cnt < len; cnt++) {
            if (cnt > 0 && R->mem && avail() == 0) break;
            int c = chr ? inChar(R) : inByteRaw(R);
            if (c < 0) break;
            arr->arr[off + cnt] = VI(chr ? c : (int8_t)c);
        }
        ret = VI(cnt == 0 ? -1 : cnt); return true;
    }
    if (n == "readAllBytes") { std::vector<uint8_t> v; drainIn(o, v); Obj* arr = newArr('B', (int)v.size()); for (size_t i = 0; i < v.size(); i++) arr->arr[i] = VI((int8_t)v[i]); ret = VA(arr); return true; }
    if (n == "skip" || n == "skipBytes") {
        int64_t want = n == "skip" ? a[1].j : a[1].i, k = 0;
        if (want < 0) want = 0;
        while (k < want) { int c = chr ? inChar(R) : inByteRaw(R); if (c < 0) break; k++; }
        ret = n == "skip" ? VJ(k) : VI((int)k); return true;
    }
    if (n == "available") { ret = VI(avail()); return true; }
    if (n == "close") return true;
    if (n == "mark") { R->mrk = R->pos; o->ro = true; return true; }
    if (n == "reset") {
        const std::string& cn = o->cls->name;
        bool buffered = cn == "java/io/BufferedReader" || cn == "java/io/LineNumberReader" || cn == "java/io/BufferedInputStream";
        if (R->mrk < 0 || (buffered && !o->ro)) jthrow("java/io/IOException", chr ? "Stream not marked" : "Resetting to invalid mark");
        R->pos = R->mrk; R->lim = 0; return true;
    }
    if (n == "markSupported") {
        const std::string& c = o->cls->name;
        return B(c == "java/io/ByteArrayInputStream" || c == "java/io/BufferedInputStream" || c == "java/io/BufferedReader" || c == "java/io/LineNumberReader" ||
                 c == "java/io/StringReader" || c == "java/io/CharArrayReader");
    }
    if (n == "ready") return B(avail() > 0);
    if (n == "getLineNumber") { ret = VI(o->cap); return true; }
    if (n == "setLineNumber") { o->cap = a[1].i; return true; }
    if (n == "readLine" && chr) {
        std::string line; bool any = false;
        for (;;) {
            int b = inByteRaw(R);
            if (b < 0) break;
            any = true;
            if (b == '\n') break;
            if (b == '\r') { int p = R->pos; int nx = inByteRaw(R); if (nx != '\n' && nx >= 0) R->pos = p; break; }
            line += (char)b;
        }
        if (!any) { ret = VA(nullptr); return true; }
        o->cap++; ret = VA(newStr(line)); return true;
    }
    if (n == "readLine") {   // DataInputStream.readLine (obsoleto)
        std::string line; bool any = false;
        for (;;) { int b = inByteRaw(R); if (b < 0) break; any = true; if (b == '\n') break; if (b == '\r') { int p = R->pos; int nx = inByteRaw(R); if (nx != '\n' && nx >= 0) R->pos = p; break; } line += (char)b; }
        ret = VA(any ? newStr(line) : nullptr); return true;
    }
    if (n == "unread") {
        std::vector<uint8_t> bytes;
        if (d == "(I)V") { std::string s; if (chr) utf8Append(s, (uint16_t)a[1].i); else s += (char)a[1].i; bytes.assign(s.begin(), s.end()); }
        else { Obj* arr = a[1].a; int off = a.size() > 2 ? a[2].i : 0, len = a.size() > 3 ? a[3].i : (int)arr->arr.size();
               if (chr) { std::string s = strOfChars(arr, off, len); bytes.assign(s.begin(), s.end()); } else for (int i = 0; i < len; i++) bytes.push_back((uint8_t)arr->arr[off + i].i); }
        if (!R->mem) return true;
        int cnt = (int)bytes.size();
        if (R->pos >= cnt) { R->pos -= cnt; std::copy(bytes.begin(), bytes.end(), R->mem->begin() + R->pos); }
        else { R->mem->insert(R->mem->begin(), bytes.begin(), bytes.end() - R->pos); std::copy(bytes.begin(), bytes.end(), R->mem->begin()); R->pos = 0; }
        return true;
    }
    // DataInput
    uint8_t t[8];
    if (n == "readInt") { needBytes(R, 4, t); ret = VI((int32_t)(((uint32_t)t[0] << 24) | (t[1] << 16) | (t[2] << 8) | t[3])); return true; }
    if (n == "readLong") { needBytes(R, 8, t); uint64_t v = 0; for (int i = 0; i < 8; i++) v = (v << 8) | t[i]; ret = VJ((int64_t)v); return true; }
    if (n == "readShort") { needBytes(R, 2, t); ret = VI((int16_t)((t[0] << 8) | t[1])); return true; }
    if (n == "readUnsignedShort") { needBytes(R, 2, t); ret = VI((t[0] << 8) | t[1]); return true; }
    if (n == "readChar") { needBytes(R, 2, t); ret = VI((t[0] << 8) | t[1]); return true; }
    if (n == "readByte") { needBytes(R, 1, t); ret = VI((int8_t)t[0]); return true; }
    if (n == "readUnsignedByte") { needBytes(R, 1, t); ret = VI(t[0]); return true; }
    if (n == "readBoolean") { needBytes(R, 1, t); return B(t[0] != 0); }
    if (n == "readFloat") { needBytes(R, 4, t); uint32_t v = ((uint32_t)t[0] << 24) | (t[1] << 16) | (t[2] << 8) | t[3]; float f; memcpy(&f, &v, 4); ret = VF(f); return true; }
    if (n == "readDouble") { needBytes(R, 8, t); uint64_t v = 0; for (int i = 0; i < 8; i++) v = (v << 8) | t[i]; double x; memcpy(&x, &v, 8); ret = VD(x); return true; }
    if (n == "readUTF") { needBytes(R, 2, t); int len = (t[0] << 8) | t[1]; std::string s; for (int i = 0; i < len; i++) { int b = inByteRaw(R); if (b < 0) jthrow("java/io/EOFException", ""); s += (char)b; } ret = VA(newStr(s)); return true; }
    if (n == "readFully") {
        Obj* arr = a[1].a; int off = a.size() > 2 ? a[2].i : 0, len = a.size() > 3 ? a[3].i : (int)arr->arr.size();
        for (int i = 0; i < len; i++) { int b = inByteRaw(R); if (b < 0) jthrow("java/io/EOFException", ""); arr->arr[off + i] = VI((int8_t)b); }
        return true;
    }
    return false;
}

// ---- métodos de saída
bool outMethod(Obj* o, const std::string& n, const std::string& d, std::vector<Value>& a, Value& ret) {
    bool chr = o->mode == 1; Obj* sink = ioSink(o);
    char dc = d.size() > 1 ? d[1] : 'V';
    auto self = [&]() { ret = a[0]; return true; };
    if (n == "write") {
        if (dc == 'I') { if (chr) { std::string s; utf8Append(s, (uint16_t)a[1].i); outStr(o, s); } else { char c = (char)a[1].i; outBytes(o, &c, 1); } return true; }
        if (dc == 'L') {   // write(String[,off,len])
            std::string s = S(a[1]); if (a.size() > 3) { if (a[2].i < 0 || a[3].i < 0 || (size_t)(a[2].i + a[3].i) > s.size()) jthrow("java/lang/StringIndexOutOfBoundsException", ""); s = s.substr(a[2].i, a[3].i); }
            outStr(o, s); return true; }
        if (dc == '[') {
            Obj* arr = a[1].a; if (!arr) jthrow("java/lang/NullPointerException", "");
            int off = a.size() > 2 ? a[2].i : 0, len = a.size() > 3 ? a[3].i : (int)arr->arr.size();
            if (off < 0 || len < 0 || off + len > (int)arr->arr.size()) jthrow("java/lang/IndexOutOfBoundsException", "Range [" + std::to_string(off) + ", " + std::to_string(off) + " + " + std::to_string(len) + ") out of bounds for length " + std::to_string(arr->arr.size()));
            if (arr->s == "B") { std::string s; for (int i = 0; i < len; i++) s += (char)arr->arr[off + i].i; outStr(o, s); }
            else outStr(o, strOfChars(arr, off, len));
            return true;
        }
    }
    if (n == "print" || n == "println") {
        std::string s = d == "()V" ? "" : conv(a[1], dc);
        if (n == "println") s += "\n";
        outStr(o, s); return true;
    }
    if (n == "printf" || n == "format") {
        bool loc = d.find("Locale") != std::string::npos;
        outStr(o, jformat(S(a[loc ? 2 : 1]), a.back().a)); return self();
    }
    if (n == "append") {
        if (dc == 'C') { std::string s; utf8Append(s, (uint16_t)a[1].i); outStr(o, s); }
        else { std::string s = objToString(a[1].a); if (a.size() > 3) s = s.substr(a[2].i, a[3].i - a[2].i); outStr(o, s); }
        return self();
    }
    if (n == "newLine") { outStr(o, "\n"); return true; }
    if (n == "finish") { Obj* r = ioSink(o); if (isZOut(r)) zoutFinish(r); return true; }
    if (n == "flush") { outFlush(o); return true; }
    if (n == "close") { outClose(o); return true; }
    if (n == "checkError") { ret = VI(0); return true; }
    if (n == "toByteArray") { Obj* arr = newArr('B', 0); if (sink->mem) for (uint8_t b : *sink->mem) arr->arr.push_back(VI((int8_t)b)); ret = VA(arr); return true; }
    if (n == "toCharArray") { std::string s = outBytesOf(o); Obj* arr = newArr('C', 0); for (unsigned char c : s) arr->arr.push_back(VI(c)); ret = VA(arr); return true; }
    if (n == "toString") { ret = VA(newStr(sink->mem ? outBytesOf(o) : std::string("java.io.PrintStream@") + std::to_string((unsigned)(((uintptr_t)o) >> 4)))); return true; }
    if (n == "getBuffer") { Obj* sb = newObj(load("java/lang/StringBuffer")); sb->isSB = true; sb->s = outBytesOf(o); ret = VA(sb); return true; }
    if (n == "size") { ret = VI(sink == o && sink->mem ? (int)sink->mem->size() : o->pos); return true; }
    if (n == "reset") { if (sink->mem) sink->mem->clear(); return true; }
    if (n == "writeTo") { if (sink->mem) outBytes(a[1].a, (const char*)sink->mem->data(), sink->mem->size()); return true; }
    // DataOutput
    auto be = [&](uint64_t v, int nb) { char b[8]; for (int i = 0; i < nb; i++) b[i] = (char)(v >> (8 * (nb - 1 - i))); outBytes(o, b, nb); return true; };
    if (n == "writeInt") return be((uint32_t)a[1].i, 4);
    if (n == "writeLong") return be((uint64_t)a[1].j, 8);
    if (n == "writeShort" || n == "writeChar") return be((uint16_t)a[1].i, 2);
    if (n == "writeByte" || n == "writeBoolean") return be((uint8_t)a[1].i, 1);
    if (n == "writeFloat") { uint32_t v; memcpy(&v, &a[1].f, 4); return be(v, 4); }
    if (n == "writeDouble") { uint64_t v; memcpy(&v, &a[1].d, 8); return be(v, 8); }
    if (n == "writeBytes") { std::string s = S(a[1]); outStr(o, s); return true; }
    if (n == "writeChars") { std::string s = S(a[1]); for (unsigned char c : s) be(c, 2); return true; }
    if (n == "writeUTF") { std::string s = S(a[1]); if (s.size() > 65535) jthrow("java/io/UTFDataFormatException", "encoded string too long"); be((uint16_t)s.size(), 2); outStr(o, s); return true; }
    return false;
}

// ---- atomics
bool atomMethod(Obj* o, const std::string& n, const std::string& d, std::vector<Value>& a, Value& ret) {
    char k = o->bt; Value& v = o->bv;
    auto num = [&](const Value& x) -> int64_t { return k == 'J' ? x.j : (int64_t)x.i; };
    auto mk = [&](int64_t x) { return k == 'J' ? VJ(x) : VI((int32_t)x); };
    auto B = [&](bool x) { ret = VI(x ? 1 : 0); return true; };
    if (n == "get" || n == "getPlain" || n == "getAcquire" || n == "getOpaque") { ret = v; return true; }
    if (n == "set" || n == "lazySet" || n == "setPlain" || n == "setRelease") { v = a[1]; return true; }
    if (n == "getAndSet") { ret = v; v = a[1]; return true; }
    if (n == "compareAndSet" || n == "weakCompareAndSet" || n == "weakCompareAndSetPlain" || n == "weakCompareAndSetVolatile") {
        bool eq = k == 'L' ? v.a == a[1].a : (k == 'J' ? v.j == a[1].j : v.i == a[1].i);
        if (eq) v = a[2];
        return B(eq);
    }
    if (k == 'I' || k == 'J') {
        if (n == "incrementAndGet") { v = mk(num(v) + 1); ret = v; return true; }
        if (n == "decrementAndGet") { v = mk(num(v) - 1); ret = v; return true; }
        if (n == "getAndIncrement") { ret = v; v = mk(num(v) + 1); return true; }
        if (n == "getAndDecrement") { ret = v; v = mk(num(v) - 1); return true; }
        if (n == "addAndGet") { v = mk(num(v) + num(a[1])); ret = v; return true; }
        if (n == "getAndAdd") { ret = v; v = mk(num(v) + num(a[1])); return true; }
        if (n == "intValue") { ret = VI((int32_t)num(v)); return true; }
        if (n == "longValue") { ret = VJ(num(v)); return true; }
        if (n == "doubleValue") { ret = VD((double)num(v)); return true; }
        if (n == "floatValue") { ret = VF((float)num(v)); return true; }
    }
    if (n == "toString") { ret = VA(newStr(k == 'Z' ? (v.i ? "true" : "false") : k == 'L' ? objToString(v.a) : conv(v, k))); return true; }
    return false;
}

// ---- Properties.load / store
static std::string propsUnesc(const std::string& s) {
    std::string r;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] != '\\' || i + 1 >= s.size()) { r += s[i]; continue; }
        char c = s[++i];
        if (c == 't') r += '\t'; else if (c == 'n') r += '\n'; else if (c == 'r') r += '\r'; else if (c == 'f') r += '\f';
        else if (c == 'u' && i + 4 < s.size() + 0) { uint32_t cp = (uint32_t)strtoul(s.substr(i + 1, 4).c_str(), nullptr, 16); utf8Append(r, cp); i += 4; }
        else r += c;
    }
    return r;
}
void propsParse(MapData& M, const std::string& t) {
    size_t i = 0, n = t.size();
    auto ws = [](char c) { return c == ' ' || c == '\t' || c == '\f'; };
    while (i < n) {
        while (i < n && (ws(t[i]) || t[i] == '\n' || t[i] == '\r')) i++;
        if (i >= n) break;
        if (t[i] == '#' || t[i] == '!') { while (i < n && t[i] != '\n' && t[i] != '\r') i++; continue; }
        std::string line;
        while (i < n) {
            char c = t[i];
            if (c == '\n' || c == '\r') break;
            if (c == '\\') {
                if (i + 1 < n && (t[i + 1] == '\n' || t[i + 1] == '\r')) { i++; if (t[i] == '\r' && i + 1 < n && t[i + 1] == '\n') i++; i++; while (i < n && ws(t[i])) i++; continue; }
                line += c; if (i + 1 < n) { line += t[i + 1]; i += 2; } else i++;
                continue;
            }
            line += c; i++;
        }
        size_t k = 0;
        while (k < line.size()) { char c = line[k]; if (c == '\\') { k += 2; continue; } if (c == '=' || c == ':' || ws(c)) break; k++; }
        if (k > line.size()) k = line.size();
        std::string key = line.substr(0, k);
        while (k < line.size() && ws(line[k])) k++;
        if (k < line.size() && (line[k] == '=' || line[k] == ':')) { k++; while (k < line.size() && ws(line[k])) k++; }
        std::string val = k < line.size() ? line.substr(k) : "";
        Value old = VA(nullptr);
        mput(M, VA(newStr(propsUnesc(key))), VA(newStr(propsUnesc(val))), &old);
    }
}
std::string propsEsc(const std::string& s, bool key) {
    std::string r;
    for (size_t i = 0; i < s.size(); i++) {
        char c = s[i];
        if (c == '\n') r += "\\n"; else if (c == '\r') r += "\\r"; else if (c == '\t') r += "\\t"; else if (c == '\f') r += "\\f";
        else if (c == '\\') r += "\\\\";
        else if (c == ' ' && (key || i == 0)) r += "\\ ";
        else if (c == '=' || c == ':' || c == '#' || c == '!') { r += '\\'; r += c; }
        else r += c;
    }
    return r;
}
