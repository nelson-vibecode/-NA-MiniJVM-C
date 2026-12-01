// =====================================================================
// regex.inc — java.util.regex (Pattern/Matcher via std::regex ECMAScript), java.util.UUID,
// java.text.NumberFormat (mínimo). Incluído DENTRO de struct Vm (minijvm.cpp).
// Pattern/UUID/NumberFormat: nk = N_PAT. Matcher: nk = N_MAT (o->src = Pattern, o->s = texto,
// o->arr = {ini,fim} por grupo da última correspondência, o->pos = onde a próxima busca começa).
// Limitação: sintaxe ECMAScript (cobre o uso comum; sem possessivos, \p{..}, lookbehind).
// =====================================================================

struct RxEntry { std::shared_ptr<std::regex> rx; int flags = 0; int groups = 0; };
std::unordered_map<std::string, RxEntry> rxCache;

RxEntry& rxCompile(const std::string& src, int flags) {
    std::string key = std::to_string(flags) + ":" + src;
    auto it = rxCache.find(key); if (it != rxCache.end()) return it->second;
    std::string t; bool icase = (flags & 2) != 0; size_t i = 0;
    if (src.compare(0, 4, "(?i)") == 0) { icase = true; i = 4; }
    bool inCls = false;
    for (; i < src.size(); i++) {
        char c = src[i];
        if (c == '\\' && i + 1 < src.size()) {
            char e = src[i + 1];
            if (e == 'Q') { size_t q = src.find("\\E", i + 2); std::string lit = src.substr(i + 2, q == std::string::npos ? std::string::npos : q - i - 2);
                for (char ch : lit) { if (strchr("\\^$.|?*+()[]{}", ch)) t += '\\'; t += ch; } i = q == std::string::npos ? src.size() : q + 1; continue; }
            if (e == 'p' || e == 'P') {   // \p{Alpha} etc. (só os básicos)
                size_t q = src.find('}', i); std::string nm = q == std::string::npos ? "" : src.substr(i + 3, q - i - 3); const char* r = nullptr;
                if (nm == "Alpha" || nm == "L" || nm == "IsAlphabetic") r = "a-zA-Z"; else if (nm == "Digit" || nm == "N" || nm == "Nd") r = "0-9";
                else if (nm == "Alnum") r = "a-zA-Z0-9"; else if (nm == "Upper" || nm == "Lu") r = "A-Z"; else if (nm == "Lower" || nm == "Ll") r = "a-z";
                else if (nm == "Punct") r = "!-/:-@\\[-`{-~"; else if (nm == "Space") r = " \\t\\n\\r\\f";
                if (r) { bool neg = e == 'P'; if (inCls) t += r; else t += std::string(neg ? "[^" : "[") + r + "]"; i = q; continue; }
            }
            t += c; t += e; i++; continue;
        }
        if (c == '[') inCls = true; else if (c == ']') inCls = false;
        if (!inCls && (c == '+' || c == '*' || c == '?' || c == '}') && i + 1 < src.size() && src[i + 1] == '+') { t += c; i++; continue; }   // possessivo -> guloso
        if (c == '(' && i + 2 < src.size() && src[i + 1] == '?' && src[i + 2] == '<' && i + 3 < src.size() && src[i + 3] != '=' && src[i + 3] != '!') {   // grupo nomeado -> comum
            size_t q = src.find('>', i); if (q != std::string::npos) { t += '('; i = q; continue; }
        }
        t += c;
    }
    RxEntry e; e.flags = flags;
    try {
        auto f = std::regex::ECMAScript; if (icase) f |= std::regex::icase;
        e.rx = std::make_shared<std::regex>(t, f); e.groups = (int)e.rx->mark_count();
    } catch (std::regex_error& ex) { jthrow("java/util/regex/PatternSyntaxException", std::string(ex.what()) + " near index 0\n" + src); }
    return rxCache[key] = e;
}

int rxIdx(const std::string& s, int b) { return isAscii(s) ? b : u16len(s.substr(0, b)); }

// substitui conforme a sintaxe Java ($1, \$ ...)
std::string rxExpand(const std::string& rep, const std::smatch& m) {
    std::string r;
    for (size_t i = 0; i < rep.size(); i++) {
        if (rep[i] == '\\' && i + 1 < rep.size()) r += rep[++i];
        else if (rep[i] == '$' && i + 1 < rep.size() && isdigit((unsigned char)rep[i + 1])) { size_t g = rep[++i] - '0'; if (g >= m.size()) jthrow("java/lang/IndexOutOfBoundsException", "No group " + std::to_string(g)); r += m[g].str(); }
        else r += rep[i];
    }
    return r;
}
std::string rxReplace(const std::string& s, RxEntry& e, const std::string& rep, bool all) {
    std::string r; auto b = s.cbegin(); std::smatch m; auto flags = std::regex_constants::match_default;
    auto from = s.cbegin();
    while (std::regex_search(from, s.cend(), m, *e.rx, flags)) {
        r.append(b, m[0].first); r += rxExpand(rep, m); b = m[0].second;
        if (m[0].length() == 0) { if (m[0].second == s.cend()) break; r += *b; ++b; from = b; } else from = b;
        flags |= std::regex_constants::match_prev_avail;
        if (!all) break;
    }
    r.append(b, s.cend()); return r;
}
std::vector<std::string> rxSplit(const std::string& s, const std::string& re, int limit) {
    RxEntry& e = rxCompile(re, 0); std::vector<std::string> parts; auto b = s.cbegin(), from = s.cbegin(); std::smatch m;
    auto flags = std::regex_constants::match_default;
    while ((limit <= 0 || (int)parts.size() < limit - 1) && std::regex_search(from, s.cend(), m, *e.rx, flags)) {
        flags |= std::regex_constants::match_prev_avail;
        if (m[0].length() == 0) { if (m[0].first == s.cend()) break; if (m[0].first == b) { from = m[0].first + 1; continue; } }
        if (m[0].first == s.cbegin() && m[0].length() > 0 && b == s.cbegin()) { parts.push_back(""); b = m[0].second; from = b; continue; }
        parts.push_back(std::string(b, m[0].first)); b = m[0].second; from = m[0].length() == 0 ? b + 1 : b;
        if (from > s.cend()) break;
    }
    parts.push_back(std::string(b, s.cend()));
    if (limit == 0) while (parts.size() > 1 && parts.back().empty()) parts.pop_back();
    if (parts.size() == 1 && parts[0].empty() && s.empty()) return parts;
    return parts;
}

Obj* rxMatcher(Obj* pat, const std::string& text) { Obj* m = newObj(load("java/util/regex/Matcher")); m->nk = N_MAT; m->src = pat; m->s = text; m->pos = 0; m->mode = 0; return m; }
bool rxRun(Obj* m, int mode /*0 find, 1 matches, 2 lookingAt*/, int from) {
    RxEntry& e = rxCompile(m->src->s, m->src->pos); std::smatch sm; const std::string& s = m->s; bool ok;
    if (from > (int)s.size()) { m->arr.clear(); return false; }
    auto b = s.cbegin() + from;
    if (mode == 1) ok = std::regex_match(b, s.cend(), sm, *e.rx);
    else if (mode == 2) ok = std::regex_search(b, s.cend(), sm, *e.rx, std::regex_constants::match_continuous);
    else ok = std::regex_search(b, s.cend(), sm, *e.rx, from > 0 ? std::regex_constants::match_prev_avail : std::regex_constants::match_default);
    m->arr.clear();
    if (!ok) { m->mode = 0; return false; }
    for (size_t g = 0; g < sm.size(); g++) { m->arr.push_back(VI(sm[g].matched ? (int)(sm[g].first - s.cbegin()) : -1)); m->arr.push_back(VI(sm[g].matched ? (int)(sm[g].second - s.cbegin()) : -1)); }
    m->mode = 1; m->pos = m->arr[1].i == m->arr[0].i ? m->arr[1].i + 1 : m->arr[1].i; return true;
}

static std::string uuidRand() {
    static std::mt19937_64 g(std::chrono::steady_clock::now().time_since_epoch().count()); uint64_t hi = g(), lo = g();
    hi = (hi & ~0xF000ULL) | 0x4000ULL; lo = (lo & 0x3FFFFFFFFFFFFFFFULL) | 0x8000000000000000ULL;
    char b[40]; snprintf(b, sizeof b, "%08x-%04x-%04x-%04x-%012llx", (unsigned)(hi >> 32), (unsigned)((hi >> 16) & 0xFFFF), (unsigned)(hi & 0xFFFF), (unsigned)(lo >> 48), (unsigned long long)(lo & 0xFFFFFFFFFFFFULL)); return b;
}
static uint64_t uuidHex(const std::string& h) { return strtoull(h.c_str(), nullptr, 16); }
Obj* uuidObj(const std::string& s) { Obj* o = newObj(load("java/util/UUID")); o->nk = N_PAT; o->s = s; return o; }

std::string nfFormat(Obj* nf, double v, bool isLong, int64_t lv) {
    int maxFrac = nf->bt == 'I' ? 0 : nf->lim; bool group = nf->mode != 0; std::string num;
    if (isLong) num = std::to_string(lv < 0 ? -(uint64_t)lv : (uint64_t)lv);
    else {
        double av = std::fabs(v); if (std::isnan(v)) return "NaN"; if (std::isinf(v)) return v < 0 ? "-∞" : "∞";
        char b[400]; snprintf(b, sizeof b, "%.*f", maxFrac, av); num = b;
        if (maxFrac > 0) { while (!num.empty() && num.back() == '0') num.pop_back(); if (!num.empty() && num.back() == '.') num.pop_back(); }
    }
    size_t dot = num.find('.'); std::string ip = num.substr(0, dot), fp = dot == std::string::npos ? "" : num.substr(dot);
    if (group) { std::string g; for (size_t i = 0; i < ip.size(); i++) { if (i && (ip.size() - i) % 3 == 0) g += ','; g += ip[i]; } ip = g; }
    bool neg = isLong ? lv < 0 : (v < 0 && (ip != "0" || !fp.empty()));
    return (neg ? "-" : "") + ip + fp;
}

bool rxStatic(const std::string& cls, const std::string& n, const std::string& d, std::vector<Value>& a, Value& ret) {
    if (cls == "java/util/regex/Pattern") {
        if (n == "compile") { int fl = a.size() > 1 ? a[1].i : 0; rxCompile(S(a[0]), fl); Obj* p = newObj(load(cls)); p->nk = N_PAT; p->s = S(a[0]); p->pos = fl; ret = VA(p); return true; }
        if (n == "matches") { Obj* m = rxMatcher(nullptr, ""); Obj* p = newObj(load(cls)); p->nk = N_PAT; p->s = S(a[0]); m->src = p; m->s = S(a[1]); ret = VI(rxRun(m, 1, 0) ? 1 : 0); return true; }
        if (n == "quote") { std::string r; for (char ch : S(a[0])) { if (strchr("\\^$.|?*+()[]{}", ch)) r += '\\'; r += ch; } ret = VA(newStr(r)); return true; }
    }
    if (cls == "java/lang/management/ManagementFactory" && n == "getRuntimeMXBean") { Obj* o = newObj(load("java/lang/management/RuntimeMXBean")); o->nk = N_PAT; ret = VA(o); return true; }
    if (cls == "java/util/UUID") {
        if (n == "randomUUID") { ret = VA(uuidObj(uuidRand())); return true; }
        if (n == "fromString") {
            std::string s = S(a[0]); int dashes = 0; for (char c : s) dashes += c == '-';
            bool ok = dashes == 4 && s.size() <= 36; for (char c : s) if (c != '-' && !isxdigit((unsigned char)c)) ok = false;
            if (!ok) jthrow("java/lang/IllegalArgumentException", "Invalid UUID string: " + s);
            std::vector<std::string> p; size_t b = 0, q; while ((q = s.find('-', b)) != std::string::npos) { p.push_back(s.substr(b, q - b)); b = q + 1; } p.push_back(s.substr(b));
            char buf[40]; snprintf(buf, sizeof buf, "%08llx-%04llx-%04llx-%04llx-%012llx", (unsigned long long)uuidHex(p[0]), (unsigned long long)uuidHex(p[1]), (unsigned long long)uuidHex(p[2]), (unsigned long long)uuidHex(p[3]), (unsigned long long)uuidHex(p[4]));
            ret = VA(uuidObj(buf)); return true;
        }
    }
    if (cls == "java/text/NumberFormat" || cls == "java/text/DecimalFormat") {
        if (n == "getIntegerInstance" || n == "getInstance" || n == "getNumberInstance") {
            Obj* o = newObj(load("java/text/NumberFormat")); o->nk = N_PAT; o->bt = n == "getIntegerInstance" ? 'I' : 'N'; o->mode = 1; o->lim = 3; ret = VA(o); return true;
        }
    }
    if (cls == "java/lang/String") {
        if (n == "matches") { Obj* p = newObj(load("java/util/regex/Pattern")); p->nk = N_PAT; p->s = S(a[1]); Obj* m = rxMatcher(p, S(a[0])); ret = VI(rxRun(m, 1, 0) ? 1 : 0); return true; }
        if (n == "replaceAll" || n == "replaceFirst") { ret = VA(newStr(rxReplace(S(a[0]), rxCompile(S(a[1]), 0), S(a[2]), n == "replaceAll"))); return true; }
    }
    return false;
}

bool rxMethod(Obj* o, const std::string& n, const std::string& d, std::vector<Value>& a, Value& ret) {
    auto B = [&](bool v) { ret = VI(v ? 1 : 0); return true; };
    if (o->nk == N_PAT && o->cls && o->cls->name == "java/util/UUID") {
        if (n == "toString") { ret = VA(newStr(o->s)); return true; }
        if (n == "equals") return B(a[1].a && a[1].a->nk == N_PAT && a[1].a->cls == o->cls && a[1].a->s == o->s);
        if (n == "hashCode") { uint64_t hi = uuidHex(o->s.substr(0, 8) + o->s.substr(9, 4) + o->s.substr(14, 4)), lo = uuidHex(o->s.substr(19, 4) + o->s.substr(24)); uint64_t x = hi ^ lo; ret = VI((int32_t)(x >> 32) ^ (int32_t)x); return true; }
        if (n == "getMostSignificantBits") { ret = VJ((int64_t)uuidHex(o->s.substr(0, 8) + o->s.substr(9, 4) + o->s.substr(14, 4))); return true; }
        if (n == "getLeastSignificantBits") { ret = VJ((int64_t)uuidHex(o->s.substr(19, 4) + o->s.substr(24))); return true; }
        if (n == "version") { ret = VI((int)uuidHex(o->s.substr(14, 1))); return true; }
        if (n == "compareTo") { ret = VI(o->s.compare(a[1].a->s) < 0 ? -1 : o->s.compare(a[1].a->s) > 0 ? 1 : 0); return true; }
        return false;
    }
    if (o->nk == N_PAT && o->cls && o->cls->name == "java/lang/management/RuntimeMXBean") {
        if (n == "getInputArguments") { ret = VA(newList()); return true; }
        if (n == "getName") { ret = VA(newStr("1@na")); return true; }
        if (n == "getVmName") { ret = VA(newStr("OpenCDK")); return true; }
        if (n == "getVmVendor") { ret = VA(newStr("NA")); return true; }
        if (n == "getVmVersion" || n == "getSpecVersion") { ret = VA(newStr("1.8")); return true; }
        if (n == "getUptime" || n == "getStartTime") { ret = VJ(0); return true; }
        return false;
    }
    if (o->nk == N_PAT && o->cls && o->cls->name == "java/text/NumberFormat") {
        if (n == "format") { char k = d[1]; if (k == 'J' || k == 'I') ret = VA(newStr(nfFormat(o, 0, true, k == 'J' ? a[1].j : a[1].i))); else ret = VA(newStr(nfFormat(o, k == 'F' ? a[1].f : a[1].d, false, 0))); return true; }
        if (n == "setGroupingUsed") { o->mode = a[1].i; return true; }
        if (n == "setMaximumFractionDigits") { o->lim = a[1].i; return true; }
        if (n == "setMinimumFractionDigits" || n == "setMinimumIntegerDigits" || n == "setParseIntegerOnly" || n == "setRoundingMode") return true;
        return false;
    }
    if (o->nk == N_PAT) {   // Pattern
        if (n == "matcher") { ret = VA(rxMatcher(o, objToString(a[1].a))); return true; }
        if (n == "pattern" || n == "toString") { ret = VA(newStr(o->s)); return true; }
        if (n == "flags") { ret = VI(o->pos); return true; }
        if (n == "split") { auto parts = rxSplit(objToString(a[1].a), o->s, a.size() > 2 ? a[2].i : 0); Obj* arr = newArr('L', 0); for (auto& p : parts) arr->arr.push_back(VA(newStr(p))); ret = VA(arr); return true; }
        if (n == "hashCode") { ret = VI(strHash(o->s)); return true; }
        return false;
    }
    // Matcher
    bool has = o->mode == 1 && !o->arr.empty();
    auto needMatch = [&]() { if (!has) jthrow("java/lang/IllegalStateException", "No match found"); };
    auto grp = [&](int g) -> Value {
        needMatch(); if (g < 0 || (size_t)g * 2 >= o->arr.size()) jthrow("java/lang/IndexOutOfBoundsException", "No group " + std::to_string(g));
        int b = o->arr[g * 2].i, e = o->arr[g * 2 + 1].i; if (b < 0) return VA(nullptr); return VA(newStr(o->s.substr(b, e - b)));
    };
    if (n == "matches") return B(rxRun(o, 1, 0));
    if (n == "lookingAt") return B(rxRun(o, 2, 0));
    if (n == "find") { if (a.size() > 1) { if (a[1].i < 0 || a[1].i > (int)o->s.size()) jthrow("java/lang/IndexOutOfBoundsException", "Illegal start index"); o->pos = a[1].i; } return B(rxRun(o, 0, o->pos)); }
    if (n == "group") { ret = d == "()Ljava/lang/String;" ? grp(0) : grp(a[1].i); return true; }
    if (n == "groupCount") { ret = VI(rxCompile(o->src->s, o->src->pos).groups); return true; }
    if (n == "start") { needMatch(); int g = a.size() > 1 ? a[1].i : 0; if (g < 0 || (size_t)g * 2 >= o->arr.size()) jthrow("java/lang/IndexOutOfBoundsException", "No group " + std::to_string(g)); int b = o->arr[g * 2].i; ret = VI(b < 0 ? -1 : rxIdx(o->s, b)); return true; }
    if (n == "end") { needMatch(); int g = a.size() > 1 ? a[1].i : 0; if (g < 0 || (size_t)g * 2 >= o->arr.size()) jthrow("java/lang/IndexOutOfBoundsException", "No group " + std::to_string(g)); int e = o->arr[g * 2 + 1].i; ret = VI(e < 0 ? -1 : rxIdx(o->s, e)); return true; }
    if (n == "reset") { if (a.size() > 1) o->s = objToString(a[1].a); o->pos = 0; o->mode = 0; o->arr.clear(); ret = VA(o); return true; }
    if (n == "replaceAll" || n == "replaceFirst") { ret = VA(newStr(rxReplace(o->s, rxCompile(o->src->s, o->src->pos), S(a[1]), n == "replaceAll"))); return true; }
    if (n == "hitEnd") return B(o->pos >= (int)o->s.size());
    if (n == "pattern") { ret = VA(o->src); return true; }
    if (n == "toString") { ret = VA(newStr("java.util.regex.Matcher[pattern=" + o->src->s + "]")); return true; }
    return false;
}
