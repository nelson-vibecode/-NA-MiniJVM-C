// =====================================================================
// mcdir.inc — carrega o Minecraft DIRETO de uma pasta .minecraft (somente leitura; nada é copiado).
// Lê <mc>/versions/<id>/<id>.json e monta: o jar do cliente, o classpath (libraries/**.jar na ordem do JSON),
// a classe principal, o índice de assets e os argumentos do main.
// Incluído FORA do Vm (escopo global do minijvm.cpp). Não depende do resto da mini-JVM: dá para testar sozinho.
// =====================================================================
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include <utility>
#include <unistd.h>

namespace mcdir {

// ---------------------------------------------------------------- JSON mínimo
struct J {
    char t = 'n';                                   // n=null s=string d=número b=bool a=array o=objeto
    std::string s; double d = 0; bool b = false;
    std::vector<J> a; std::vector<std::pair<std::string, J>> o;
    const J* get(const std::string& k) const { if (t != 'o') return nullptr; for (auto& kv : o) if (kv.first == k) return &kv.second; return nullptr; }
    const std::string* str(const std::string& k) const { const J* v = get(k); return v && v->t == 's' ? &v->s : nullptr; }
};

static void skipWs(const std::string& s, size_t& i) { while (i < s.size() && (s[i] == ' ' || s[i] == '\n' || s[i] == '\r' || s[i] == '\t')) i++; }

static void putUtf8(std::string& r, unsigned c) {
    if (c < 0x80) r += (char)c;
    else if (c < 0x800) { r += (char)(0xC0 | (c >> 6)); r += (char)(0x80 | (c & 63)); }
    else if (c < 0x10000) { r += (char)(0xE0 | (c >> 12)); r += (char)(0x80 | ((c >> 6) & 63)); r += (char)(0x80 | (c & 63)); }
    else { r += (char)(0xF0 | (c >> 18)); r += (char)(0x80 | ((c >> 12) & 63)); r += (char)(0x80 | ((c >> 6) & 63)); r += (char)(0x80 | (c & 63)); }
}

static bool parseString(const std::string& s, size_t& i, std::string& out) {
    if (i >= s.size() || s[i] != '"') return false;
    i++; out.clear();
    while (i < s.size()) {
        char c = s[i++];
        if (c == '"') return true;
        if (c != '\\') { out += c; continue; }
        if (i >= s.size()) return false;
        char e = s[i++];
        switch (e) {
            case 'n': out += '\n'; break; case 't': out += '\t'; break; case 'r': out += '\r'; break;
            case 'b': out += '\b'; break; case 'f': out += '\f'; break;
            case 'u': {
                if (i + 4 > s.size()) return false;
                unsigned u = (unsigned)strtoul(s.substr(i, 4).c_str(), nullptr, 16); i += 4;
                if (u >= 0xD800 && u < 0xDC00 && i + 6 <= s.size() && s[i] == '\\' && s[i + 1] == 'u') {
                    unsigned v = (unsigned)strtoul(s.substr(i + 2, 4).c_str(), nullptr, 16);
                    if (v >= 0xDC00 && v < 0xE000) { u = 0x10000 + ((u - 0xD800) << 10) + (v - 0xDC00); i += 6; }
                }
                putUtf8(out, u); break;
            }
            default: out += e;   // \" \\ \/
        }
    }
    return false;
}

static bool parseValue(const std::string& s, size_t& i, J& out, int depth) {
    if (depth > 64) return false;
    skipWs(s, i);
    if (i >= s.size()) return false;
    char c = s[i];
    if (c == '{') {
        out.t = 'o'; i++; skipWs(s, i);
        if (i < s.size() && s[i] == '}') { i++; return true; }
        for (;;) {
            skipWs(s, i); std::string k; if (!parseString(s, i, k)) return false;
            skipWs(s, i); if (i >= s.size() || s[i] != ':') return false; i++;
            J v; if (!parseValue(s, i, v, depth + 1)) return false;
            out.o.emplace_back(std::move(k), std::move(v));
            skipWs(s, i); if (i >= s.size()) return false;
            if (s[i] == ',') { i++; continue; }
            if (s[i] == '}') { i++; return true; }
            return false;
        }
    }
    if (c == '[') {
        out.t = 'a'; i++; skipWs(s, i);
        if (i < s.size() && s[i] == ']') { i++; return true; }
        for (;;) {
            J v; if (!parseValue(s, i, v, depth + 1)) return false;
            out.a.push_back(std::move(v));
            skipWs(s, i); if (i >= s.size()) return false;
            if (s[i] == ',') { i++; continue; }
            if (s[i] == ']') { i++; return true; }
            return false;
        }
    }
    if (c == '"') { out.t = 's'; return parseString(s, i, out.s); }
    if (s.compare(i, 4, "true") == 0) { out.t = 'b'; out.b = true; i += 4; return true; }
    if (s.compare(i, 5, "false") == 0) { out.t = 'b'; out.b = false; i += 5; return true; }
    if (s.compare(i, 4, "null") == 0) { out.t = 'n'; i += 4; return true; }
    char* end = nullptr; double d = strtod(s.c_str() + i, &end);
    if (end == s.c_str() + i) return false;
    out.t = 'd'; out.d = d; i = (size_t)(end - s.c_str()); return true;
}

static bool readFile(const std::string& path, std::string& out) {
    FILE* f = fopen(path.c_str(), "rb"); if (!f) return false;
    char buf[65536]; size_t n; out.clear();
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
    fclose(f); return true;
}

static bool fileOk(const std::string& p) { return access(p.c_str(), R_OK) == 0; }

// ---------------------------------------------------------------- resultado
struct Launch {
    std::string versionId, mainClass, assetIndex, assetsDir, jarPath, args;
    std::vector<std::string> cp;          // caminhos completos dos .jar, na ordem do classpath
    std::vector<std::string> missing;     // libs do JSON que não existem em libraries/
    std::vector<std::string> skipped;     // libs deliberadamente ignoradas (LWJGL padrão, natives)
    std::string err;
};

// "grupo:artefato:versão[:classificador][@ext]" -> "grupo/com/barras/artefato/versão/artefato-versão[-classificador].jar"
static std::string mavenPath(const std::string& name) {
    std::string n = name, ext = "jar"; size_t at = n.find('@');
    if (at != std::string::npos) { ext = n.substr(at + 1); n = n.substr(0, at); }
    std::vector<std::string> p; size_t st = 0;
    for (size_t i = 0; i <= n.size(); i++) if (i == n.size() || n[i] == ':') { p.push_back(n.substr(st, i - st)); st = i + 1; }
    if (p.size() < 3) return "";
    std::string g = p[0]; for (auto& c : g) if (c == '.') c = '/';
    std::string file = p[1] + "-" + p[2]; if (p.size() > 3 && !p[3].empty()) file += "-" + p[3];
    return g + "/" + p[1] + "/" + p[2] + "/" + file + "." + ext;
}

// regras do launcher: sem regras = permitido; com regras o padrão é negar e cada regra que se aplica manda.
// Aqui o sistema é "linux" (o app é Android/Linux); regras com "features" (demo, resolução) não se aplicam.
static bool rulesAllow(const J* rules) {
    if (!rules || rules->t != 'a' || rules->a.empty()) return true;
    bool res = false;
    for (auto& r : rules->a) {
        if (r.get("features")) continue;
        bool applies = true;
        if (const J* os = r.get("os")) { const std::string* nm = os->str("name"); if (nm && *nm != "linux") applies = false; if (os->str("arch")) applies = false; }
        if (!applies) continue;
        const std::string* act = r.str("action"); res = act && *act == "allow";
    }
    return res;
}

// LWJGL padrão (2.x e 3.x) e jars de natives NÃO entram: o app usa o lwjgl.jar alterado (GLFW) que fica em files/libs.
static bool isReplaced(const std::string& name) {
    std::vector<std::string> p; size_t st = 0;
    for (size_t i = 0; i <= name.size(); i++) if (i == name.size() || name[i] == ':') { p.push_back(name.substr(st, i - st)); st = i + 1; }
    if (p.size() < 2) return false;
    const std::string& g = p[0]; const std::string& a = p[1];
    if (g == "org.lwjgl" || g.rfind("org.lwjgl.", 0) == 0) return true;
    if (a == "lwjgl" || a == "lwjgl_util" || a == "lwjgl-platform" || a == "jinput-platform") return true;
    if (p.size() > 3 && p[3].rfind("natives", 0) == 0) return true;
    return false;
}

static std::string subst(std::string s, const std::vector<std::pair<std::string, std::string>>& vars) {
    for (size_t pos = 0; (pos = s.find("${", pos)) != std::string::npos;) {
        size_t e = s.find('}', pos); if (e == std::string::npos) break;
        std::string key = s.substr(pos + 2, e - pos - 2), val = "0"; bool found = false;
        for (auto& kv : vars) if (kv.first == key) { val = kv.second; found = true; break; }
        (void)found; s.replace(pos, e - pos + 1, val); pos += val.size();
    }
    return s;
}

static bool loadVersion(const std::string& mc, const std::string& id, J& out, std::string& err) {
    std::string txt, path = mc + "/versions/" + id + "/" + id + ".json";
    if (!readFile(path, txt)) { err = "não consegui ler " + path; return false; }
    size_t i = 0; if (!parseValue(txt, i, out, 0) || out.t != 'o') { err = "JSON inválido: " + path; return false; }
    return true;
}

static void addLibs(const J& v, const std::string& mc, Launch& L) {
    const J* libs = v.get("libraries"); if (!libs || libs->t != 'a') return;
    for (auto& lib : libs->a) {
        const std::string* name = lib.str("name"); if (!name) continue;
        if (!rulesAllow(lib.get("rules"))) { L.skipped.push_back(*name + " (regra)"); continue; }
        if (lib.get("natives") || isReplaced(*name)) { L.skipped.push_back(*name); continue; }
        std::string rel;
        if (const J* dl = lib.get("downloads")) {
            const J* art = dl->get("artifact");
            if (art) { const std::string* p = art->str("path"); if (p) rel = *p; }
            else if (dl->get("classifiers")) { L.skipped.push_back(*name + " (só classificadores)"); continue; }
        }
        if (rel.empty()) rel = mavenPath(*name);
        if (rel.empty()) continue;
        std::string full = mc + "/libraries/" + rel;
        bool dup = false; for (auto& e : L.cp) if (e == full) { dup = true; break; }
        if (dup) continue;
        if (fileOk(full)) L.cp.push_back(full); else L.missing.push_back(full);
    }
}

// Resolve a versão `ver` da pasta `mc`. gameDir = onde o jogo ESCREVE (pasta privada do app; a .minecraft só é lida).
static bool resolve(const std::string& mc, const std::string& ver, const std::string& gameDir, Launch& L) {
    L.versionId = ver; L.assetsDir = mc + "/assets";
    J v; if (!loadVersion(mc, ver, v, L.err)) return false;
    J parent; bool hasParent = false;
    if (const std::string* inh = v.str("inheritsFrom")) {
        std::string e2; if (loadVersion(mc, *inh, parent, e2)) hasParent = true; else { L.err = "versão-base: " + e2; return false; }
    }
    // jar do cliente: o da própria versão; senão o da versão-base
    std::string own = mc + "/versions/" + ver + "/" + ver + ".jar";
    if (fileOk(own)) L.jarPath = own;
    else if (hasParent) { std::string pid = *v.str("inheritsFrom"); std::string pj = mc + "/versions/" + pid + "/" + pid + ".jar"; if (fileOk(pj)) L.jarPath = pj; }
    if (L.jarPath.empty()) { L.err = "não achei o .jar do cliente em " + own; return false; }
    // bibliotecas: as da versão primeiro, depois as da base (como o launcher oficial)
    addLibs(v, mc, L); if (hasParent) addLibs(parent, mc, L);
    // classe principal, índice de assets e argumentos: o filho manda; o que faltar vem da base
    auto pick = [&](const char* key) -> std::string { if (const std::string* s = v.str(key)) return *s; if (hasParent) if (const std::string* s = parent.str(key)) return *s; return ""; };
    L.mainClass = pick("mainClass");
    std::vector<const J*> srcs; srcs.push_back(&v); if (hasParent) srcs.push_back(&parent);
    for (const J* src : srcs) {
        if (!L.assetIndex.empty()) continue;
        if (const J* ai = src->get("assetIndex")) if (const std::string* id = ai->str("id")) L.assetIndex = *id;
        if (L.assetIndex.empty()) if (const std::string* as = src->str("assets")) L.assetIndex = *as;
    }
    if (L.assetIndex.empty()) L.assetIndex = "legacy";
    std::string raw = pick("minecraftArguments");
    if (raw.empty()) {
        for (const J* src : srcs) {
            const J* ar = src->get("arguments"); const J* g = ar ? ar->get("game") : nullptr;
            if (g && g->t == 'a') for (auto& it : g->a) if (it.t == 's') { if (!raw.empty()) raw += ' '; raw += it.s; }
        }
    }
    std::vector<std::pair<std::string, std::string>> vars = {
        {"auth_player_name", "Player"}, {"version_name", ver}, {"game_directory", gameDir}, {"assets_root", L.assetsDir},
        {"assets_index_name", L.assetIndex}, {"auth_uuid", "00000000000000000000000000000000"}, {"auth_access_token", "0"},
        {"user_properties", "{}"}, {"user_type", "legacy"}, {"version_type", "release"}, {"auth_session", "0"},
        {"game_assets", L.assetsDir + "/virtual/legacy"}, {"clientid", "0"}, {"auth_xuid", "0"}};
    L.args = raw.empty() ? "" : subst(raw, vars);
    return true;
}

// Lê o "mc.cfg" (dir=... / version=...) que o app escreve na pasta de trabalho.
static bool readCfg(const std::string& path, std::string& dir, std::string& ver) {
    std::string t; if (!readFile(path, t)) return false;
    size_t st = 0;
    for (size_t i = 0; i <= t.size(); i++) if (i == t.size() || t[i] == '\n') {
        std::string line = t.substr(st, i - st); st = i + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line.rfind("dir=", 0) == 0) dir = line.substr(4); else if (line.rfind("version=", 0) == 0) ver = line.substr(8);
    }
    while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
    return !dir.empty() && !ver.empty();
}

}  // namespace mcdir
