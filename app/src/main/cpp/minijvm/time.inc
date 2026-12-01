// =====================================================================
// time.inc — java.util.Date, Calendar/GregorianCalendar, TimeZone, java.text.SimpleDateFormat/DateFormat.
// Incluído DENTRO de struct Vm (minijvm.cpp). Não compile sozinho.
//
// Todos os objetos usam nk = N_DUMMY; a classe diz o que é:
//   java/util/Date                 : bv.j = milissegundos desde 1970-01-01T00:00Z
//   java/util/TimeZone             : s = ID ("UTC", "GMT-03:00", "America/Sao_Paulo")
//   java/util/GregorianCalendar    : bv.j = tempo; s2 = ID do fuso; arr[0..16] = campos;
//                                    lim = 1 quando há campos "crus" ainda não normalizados (set() adiado como no Java);
//                                    mode = primeiro dia da semana (1=domingo); boff = dias mínimos da 1ª semana;
//                                    cap = 1 se HOUR/AM_PM foi o último a definir a hora (senão HOUR_OF_DAY)
//   java/text/SimpleDateFormat     : s = padrão; s2 = ID do fuso
// Calendário gregoriano proléptico (o Java usa o juliano antes de 1582 — não reproduzido). Idioma: inglês.
// Fusos nomeados usam a tzdata do sistema (setenv TZ + localtime_r); no PC/Android funciona igual.
// =====================================================================

struct TmF { int64_t y = 1970; int mon = 0, dom = 1, dow = 5, doy = 1, hh = 0, mi = 0, ss = 0, ms = 0; };
struct TzInfo { int offSec = 0; bool dst = false; std::string abbr; };

static int64_t tFdiv(int64_t a, int64_t b) { int64_t q = a / b; if ((a % b) != 0 && ((a < 0) != (b < 0))) q--; return q; }
static int64_t tFmod(int64_t a, int64_t b) { return a - tFdiv(a, b) * b; }
static int64_t daysFromCivil(int64_t y, int m, int d) {
    y -= m <= 2; int64_t era = tFdiv(y, 400); int64_t yoe = y - era * 400;
    int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1; int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}
static void civilFromDays(int64_t z, int64_t& y, int& m, int& d) {
    z += 719468; int64_t era = tFdiv(z, 146097); int64_t doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365; y = yoe + era * 400;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100); int64_t mp = (5 * doy + 2) / 153;
    d = (int)(doy - (153 * mp + 2) / 5 + 1); m = (int)(mp < 10 ? mp + 3 : mp - 9); y += m <= 2;
}
static bool tLeap(int64_t y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }
static int tDim(int64_t y, int mon0) { static const int D[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31}; return mon0 == 1 && tLeap(y) ? 29 : D[((mon0 % 12) + 12) % 12]; }
static void splitLocal(int64_t local, TmF& f) {
    int64_t days = tFdiv(local, 86400000LL), msd = local - days * 86400000LL; int m, d;
    civilFromDays(days, f.y, m, d); f.mon = m - 1; f.dom = d;
    f.doy = (int)(days - daysFromCivil(f.y, 1, 1) + 1); f.dow = (int)tFmod(days + 4, 7) + 1;
    f.hh = (int)(msd / 3600000); f.mi = (int)((msd / 60000) % 60); f.ss = (int)((msd / 1000) % 60); f.ms = (int)(msd % 1000);
}
static int64_t joinLocal(int64_t y, int64_t mon0, int64_t dom, int64_t h, int64_t mi, int64_t s, int64_t ms) {
    y += tFdiv(mon0, 12); mon0 = tFmod(mon0, 12);
    return (daysFromCivil(y, (int)mon0 + 1, 1) + (dom - 1)) * 86400000LL + ((h * 60 + mi) * 60 + s) * 1000 + ms;
}
static int relDow(int dow, int first) { return ((dow - first) % 7 + 7) % 7; }
static int weekOfMonth(int dom, int dow, int first, int minD) {
    int rel = relDow(dow, first), ws = dom - rel, firstRel = ((rel - (dom - 1)) % 7 + 7) % 7;
    int w1 = (7 - firstRel >= minD) ? 1 - firstRel : 8 - firstRel;
    return (int)tFdiv(ws - w1, 7) + 1;
}
static int weekOfYear(int64_t y, int doy, int dow, int first, int minD) {
    int rel = relDow(dow, first), ws = doy - rel, N = tLeap(y) ? 366 : 365, jan1Rel = ((rel - (doy - 1)) % 7 + 7) % 7;
    int w1 = (7 - jan1Rel >= minD) ? 1 - jan1Rel : 8 - jan1Rel;
    if (ws < w1) { int64_t py = y - 1; int pN = tLeap(py) ? 366 : 365; int pdow = (int)tFmod((int64_t)dow - doy - 1, 7) + 1; return weekOfYear(py, pN, pdow, first, minD); }
    if (ws + 6 > N && ws + 6 - N >= minD) return 1;
    return (ws - w1) / 7 + 1;
}
static constexpr const char* T_MON[12] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};
static constexpr const char* T_DAY[7] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
static std::string tPad(int64_t v, int w) { bool neg = v < 0; std::string s = std::to_string(neg ? -v : v); while ((int)s.size() < w) s = "0" + s; return neg ? "-" + s : s; }

// ---- fusos
static std::string& tzDefaultId() { static std::string d; return d; }          // setDefault(); vazio = o do sistema
static const std::string& tzSysId() {
    static std::string id; static bool init = false;
    if (init) return id;
    init = true;
    const char* e = getenv("TZ"); if (e && *e) { id = e[0] == ':' ? e + 1 : e; }
#ifdef __ANDROID__
    if (id.empty()) { char buf[PROP_VALUE_MAX] = {0}; if (__system_property_get("persist.sys.timezone", buf) > 0) id = buf; }
#endif
    if (id.empty()) { FILE* f = fopen("/etc/timezone", "r"); if (f) { char b[128] = {0}; if (fgets(b, sizeof b, f)) { id = b; while (!id.empty() && isspace((unsigned char)id.back())) id.pop_back(); } fclose(f); } }
    if (id.empty()) { char b[256]; ssize_t n = readlink("/etc/localtime", b, sizeof b - 1); if (n > 0) { b[n] = 0; std::string p = b; size_t k = p.find("zoneinfo/"); if (k != std::string::npos) id = p.substr(k + 9); } }
    if (id.empty()) id = "UTC";
    return id;
}
static std::string tzCurId() { return tzDefaultId().empty() ? tzSysId() : tzDefaultId(); }
static bool tzFixed(const std::string& id, int& offSec, std::string& norm) {
    static const char* Z[] = {"UTC", "GMT", "UCT", "Zulu", "Universal", "Etc/UTC", "Etc/GMT", "Greenwich", "GMT0", "UT", "Z"};
    for (auto z : Z) if (id == z) { offSec = 0; norm = id == "UT" || id == "Z" ? "GMT" : id; return true; }
    if (id.size() > 4 && id.compare(0, 3, "GMT") == 0 && (id[3] == '+' || id[3] == '-')) {
        std::string r = id.substr(4); int h = 0, m = 0; size_t i = 0;
        while (i < r.size() && isdigit((unsigned char)r[i])) i++;
        std::string hs = r.substr(0, i); if (hs.empty() || hs.size() > 4) return false;
        if (i == r.size() && hs.size() <= 2) { h = atoi(hs.c_str()); }
        else if (i == r.size() && hs.size() >= 3) { h = atoi(hs.substr(0, hs.size() - 2).c_str()); m = atoi(hs.substr(hs.size() - 2).c_str()); }
        else if (r[i] == ':' && hs.size() <= 2 && r.size() - i - 1 == 2 && isdigit((unsigned char)r[i + 1]) && isdigit((unsigned char)r[i + 2])) { h = atoi(hs.c_str()); m = atoi(r.substr(i + 1).c_str()); }
        else return false;
        if (h > 23 || m > 59) return false;
        int sg = id[3] == '-' ? -1 : 1; offSec = sg * (h * 3600 + m * 60);
        char b[32]; snprintf(b, sizeof b, "GMT%c%02d:%02d", id[3], h, m); norm = b; return true;
    }
    return false;
}
static std::string tzSysName(const std::string& id) {
    static const char* M[][2] = {{"PST", "America/Los_Angeles"}, {"CST", "America/Chicago"}, {"BRT", "America/Sao_Paulo"}, {"IST", "Asia/Kolkata"}, {"JST", "Asia/Tokyo"},
        {"ECT", "Europe/Paris"}, {"CTT", "Asia/Shanghai"}, {"AET", "Australia/Sydney"}, {"EST", "EST"}, {"MST", "MST"}, {"HST", "HST"}};
    for (auto& m : M) if (id == m[0]) return m[1];
    return id;
}
static bool tzNamedOk(const std::string& id) {
    static std::map<std::string, bool> cache; auto it = cache.find(id); if (it != cache.end()) return it->second;
    bool ok = false;
    if (id.find('/') != std::string::npos) {   // "Foo/Bar": a tzdata devolve UTC com a abreviação sendo o começo do nome
        TzInfo t; tzLocal(id, 0, t); ok = !(t.offSec == 0 && !t.abbr.empty() && id.compare(0, t.abbr.size(), t.abbr) == 0);
    } else {
        static const char* K[] = {"PST", "CST", "BRT", "IST", "JST", "ECT", "CTT", "AET", "EST", "MST", "HST", "CET", "EET", "WET", "MET", "EST5EDT", "CST6CDT", "MST7MDT", "PST8PDT"};
        for (auto k : K) if (id == k) ok = true;
    }
    cache[id] = ok; return ok;
}
static void tzLocal(const std::string& sysName, int64_t sec, TzInfo& out) {
    bool direct = sysName == tzSysId(); const char* old = getenv("TZ"); std::string oldS = old ? old : ""; bool had = old != nullptr;
    if (!direct) { setenv("TZ", sysName.c_str(), 1); tzset(); }
    time_t t = (time_t)sec; struct tm tm; memset(&tm, 0, sizeof tm); localtime_r(&t, &tm);
    out.offSec = (int)tm.tm_gmtoff; out.dst = tm.tm_isdst > 0; out.abbr = tm.tm_zone ? tm.tm_zone : "";
    if (!direct) { if (had) setenv("TZ", oldS.c_str(), 1); else unsetenv("TZ"); tzset(); }
    if (!out.abbr.empty() && (out.abbr[0] == '+' || out.abbr[0] == '-')) {   // tzdata moderna usa "-03"; o Java usa siglas
        static const struct { const char* z; const char* s; const char* d; } AB[] = {
            {"America/Sao_Paulo", "BRT", "BRST"}, {"America/Fortaleza", "BRT", "BRT"}, {"America/Bahia", "BRT", "BRT"}, {"America/Recife", "BRT", "BRT"}, {"America/Belem", "BRT", "BRT"},
            {"America/Maceio", "BRT", "BRT"}, {"America/Araguaina", "BRT", "BRT"}, {"America/Manaus", "AMT", "AMT"}, {"America/Cuiaba", "AMT", "AMST"}, {"America/Campo_Grande", "AMT", "AMST"},
            {"America/Noronha", "FNT", "FNT"}, {"America/Rio_Branco", "ACT", "ACT"}, {"America/Argentina/Buenos_Aires", "ART", "ART"}, {"America/Buenos_Aires", "ART", "ART"},
            {"America/Bogota", "COT", "COT"}, {"America/Lima", "PET", "PET"}, {"America/Santiago", "CLT", "CLST"}, {"America/Caracas", "VET", "VET"}, {"America/Montevideo", "UYT", "UYT"},
            {"America/Asuncion", "PYT", "PYST"}, {"America/La_Paz", "BOT", "BOT"}, {"Asia/Dubai", "GST", "GST"}, {"Asia/Singapore", "SGT", "SGT"}, {"Asia/Bangkok", "ICT", "ICT"},
            {"Asia/Ho_Chi_Minh", "ICT", "ICT"}, {"Asia/Jakarta", "WIB", "WIB"}, {"Asia/Dhaka", "BDT", "BDT"}, {"Asia/Karachi", "PKT", "PKT"}, {"Europe/Moscow", "MSK", "MSK"}};
        for (auto& e : AB) if (sysName == e.z) { out.abbr = out.dst ? e.d : e.s; return; }
        int o = out.offSec; char sg = o < 0 ? '-' : '+'; if (o < 0) o = -o; char b[24]; snprintf(b, sizeof b, "GMT%c%02d:%02d", sg, o / 3600, (o / 60) % 60); out.abbr = b;
    }
}
static TzInfo tzAt(const std::string& id, int64_t utcMs) {
    TzInfo r; int off; std::string norm;
    if (tzFixed(id, off, norm)) { r.offSec = off; r.abbr = norm; return r; }
    tzLocal(tzSysName(id), tFdiv(utcMs, 1000), r); return r;
}
static int64_t tzOffMs(const std::string& id, int64_t utcMs) { return (int64_t)tzAt(id, utcMs).offSec * 1000; }
static int64_t localToUtc(const std::string& id, int64_t local) {
    int off; std::string norm; if (tzFixed(id, off, norm)) return local - (int64_t)off * 1000;
    int64_t o1 = tzOffMs(id, local - 86400000LL), o2 = tzOffMs(id, local + 86400000LL);
    if (o1 == o2) return local - o1;
    int64_t u2 = local - o2; if (tzOffMs(id, u2) == o2) return u2;         // ambíguo (volta do horário de verão): usa o horário padrão (depois)
    int64_t u1 = local - o1; if (tzOffMs(id, u1) == o1) return u1;
    return local - o1;                                                       // lacuna (início do horário de verão): empurra para frente
}
static int64_t tzRawMs(const std::string& id, int64_t utcMs) { TzInfo t = tzAt(id, utcMs); return (int64_t)t.offSec * 1000 - (t.dst ? 3600000LL : 0); }
static std::string tzNormId(const std::string& id) {           // getTimeZone(id): ID desconhecido vira GMT
    int off; std::string norm; if (tzFixed(id, off, norm)) return norm;
    if (tzNamedOk(id)) return id; return "GMT";
}

// ---- construção de objetos
Obj* tNewDate(int64_t ms) { Obj* o = newObj(load("java/util/Date")); o->nk = N_DUMMY; o->bv = VJ(ms); return o; }
Obj* tNewTz(const std::string& id) { Obj* o = newObj(load("java/util/TimeZone")); o->nk = N_DUMMY; o->s = id; return o; }
static bool tIsDate(Obj* o) { return o && o->nk == N_DUMMY && o->cls && (o->cls->name == "java/util/Date" || o->cls->name == "java/sql/Timestamp" || o->cls->name == "java/sql/Date"); }
static bool tIsCal(Obj* o) { return o && o->nk == N_DUMMY && o->cls && (o->cls->name == "java/util/GregorianCalendar" || o->cls->name == "java/util/Calendar"); }
static bool tIsTz(Obj* o) { return o && o->nk == N_DUMMY && o->cls && o->cls->name == "java/util/TimeZone"; }
static bool tIsSdf(Obj* o) { return o && o->nk == N_DUMMY && o->cls && (o->cls->name == "java/text/SimpleDateFormat" || o->cls->name == "java/text/DateFormat"); }
int64_t tMsOf(Obj* o) {
    if (!o) jthrow("java/lang/NullPointerException", "");
    if (tIsDate(o)) return o->bv.j;
    if (o->nk == N_BOX) return o->bt == 'J' ? o->bv.j : (int64_t)o->bv.i;
    jthrow("java/lang/IllegalArgumentException", "Cannot format given Object as a Date"); return 0;
}

// ---- Calendar
enum { C_ERA = 0, C_YEAR, C_MONTH, C_WEEK_OF_YEAR, C_WEEK_OF_MONTH, C_DATE, C_DAY_OF_YEAR, C_DAY_OF_WEEK, C_DOW_IN_MONTH, C_AM_PM, C_HOUR, C_HOUR_OF_DAY, C_MINUTE, C_SECOND, C_MS, C_ZONE_OFFSET, C_DST_OFFSET, C_NFIELDS };
void calFields(Obj* c) {
    int64_t t = c->bv.j; TzInfo ti = tzAt(c->s2, t); int64_t off = (int64_t)ti.offSec * 1000; TmF f; splitLocal(t + off, f);
    if ((int)c->arr.size() < C_NFIELDS) c->arr.resize(C_NFIELDS);
    auto S2 = [&](int i, int64_t v) { c->arr[i] = VI((int32_t)v); };
    S2(C_ERA, f.y > 0 ? 1 : 0); S2(C_YEAR, f.y > 0 ? f.y : 1 - f.y); S2(C_MONTH, f.mon); S2(C_DATE, f.dom); S2(C_DAY_OF_WEEK, f.dow); S2(C_DAY_OF_YEAR, f.doy);
    S2(C_HOUR_OF_DAY, f.hh); S2(C_HOUR, f.hh % 12); S2(C_AM_PM, f.hh >= 12); S2(C_MINUTE, f.mi); S2(C_SECOND, f.ss); S2(C_MS, f.ms);
    S2(C_DOW_IN_MONTH, (f.dom - 1) / 7 + 1);
    S2(C_WEEK_OF_YEAR, weekOfYear(f.y, f.doy, f.dow, c->mode, c->boff)); S2(C_WEEK_OF_MONTH, weekOfMonth(f.dom, f.dow, c->mode, c->boff));
    S2(C_ZONE_OFFSET, off - (ti.dst ? 3600000LL : 0)); S2(C_DST_OFFSET, ti.dst ? 3600000 : 0);
    c->lim = 0; c->ev.i = 0;
}
static int64_t dowOnOrBefore(int64_t date, int dow) { return date - tFmod((tFmod(date + 4, 7) + 1) - dow, 7); }
void calComplete(Obj* c) {
    if (!c->lim) return;
    int64_t y = c->arr[C_ERA].i == 0 ? 1 - (int64_t)c->arr[C_YEAR].i : (int64_t)c->arr[C_YEAR].i;
    int64_t h = c->cap ? (int64_t)c->arr[C_HOUR].i + 12LL * c->arr[C_AM_PM].i : (int64_t)c->arr[C_HOUR_OF_DAY].i;
    int64_t tod = ((h * 60 + c->arr[C_MINUTE].i) * 60 + c->arr[C_SECOND].i) * 1000 + c->arr[C_MS].i, days;
    int64_t mon = c->arr[C_MONTH].i; int first = c->mode, minD = c->boff, dow = c->arr[C_DAY_OF_WEEK].i;
    int64_t ym = y + tFdiv(mon, 12); int mm = (int)tFmod(mon, 12);
    switch (c->ev.i) {
        case 1: days = daysFromCivil(y, 1, 1) + c->arr[C_DAY_OF_YEAR].i - 1; break;
        case 2: { int64_t fd = daysFromCivil(ym, mm + 1, 1); int64_t fw = dowOnOrBefore(fd + 6, first); if (fw - fd >= minD) fw -= 7;
                  fw = dowOnOrBefore(fw + 6, dow); days = fw + 7 * ((int64_t)c->arr[C_WEEK_OF_MONTH].i - 1); break; }
        case 3: { int64_t fd = daysFromCivil(ym, mm + 1, 1); int dim = (int)c->arr[C_DOW_IN_MONTH].i;
                  if (dim >= 0) days = dowOnOrBefore(fd + 7 * (int64_t)dim - 1, dow); else days = dowOnOrBefore(tDim(ym, mm) + fd + 7 * (int64_t)(dim + 1) - 1, dow); break; }
        case 4: { int64_t fd = daysFromCivil(y, 1, 1); int64_t fw = dowOnOrBefore(fd + 6, first); if (fw - fd >= minD) fw -= 7;
                  fw = dowOnOrBefore(fw + 6, dow); days = fw + 7 * ((int64_t)c->arr[C_WEEK_OF_YEAR].i - 1); break; }
        default: days = daysFromCivil(ym, mm + 1, 1) + (c->arr[C_DATE].i - 1); break;
    }
    c->bv = VJ(localToUtc(c->s2, days * 86400000LL + tod)); calFields(c);
}
Obj* newCal(const std::string& zone, int64_t ms) {
    Obj* o = newObj(load("java/util/GregorianCalendar")); o->nk = N_DUMMY; o->s2 = zone; o->bv = VJ(ms); o->mode = 1; o->boff = 1; o->cap = 0; o->lim = 0; calFields(o); return o;
}
static int calMax(int f) { static const int M[C_NFIELDS] = {1, 292278994, 11, 53, 6, 31, 366, 7, 6, 1, 11, 23, 59, 59, 999, 14 * 3600000, 3600000}; return f >= 0 && f < C_NFIELDS ? M[f] : 0; }
static int calMin(int f) { static const int M[C_NFIELDS] = {0, 1, 0, 1, 0, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, -13 * 3600000, 0}; return f >= 0 && f < C_NFIELDS ? M[f] : 0; }
int calActualMax(Obj* c, int f) {
    calComplete(c); int64_t y = c->arr[C_ERA].i == 0 ? 1 - (int64_t)c->arr[C_YEAR].i : c->arr[C_YEAR].i; int mon = c->arr[C_MONTH].i;
    switch (f) {
        case C_DATE: return tDim(y, mon);
        case C_DAY_OF_YEAR: return tLeap(y) ? 366 : 365;
        case C_WEEK_OF_YEAR: { int d = tLeap(y) ? 366 : 365; int dow = (int)tFmod(daysFromCivil(y, 12, 31) + 4, 7) + 1; int w = weekOfYear(y, d, dow, c->mode, c->boff);
                               if (w == 1) { int dow2 = (int)tFmod(daysFromCivil(y, 12, 24) + 4, 7) + 1; w = weekOfYear(y, d - 7, dow2, c->mode, c->boff); } return w; }
        case C_WEEK_OF_MONTH: { int n = tDim(y, mon); int dow = (int)tFmod(daysFromCivil(y, mon + 1, n) + 4, 7) + 1; return weekOfMonth(n, dow, c->mode, c->boff); }
        case C_DOW_IN_MONTH: return (tDim(y, mon) - 1) / 7 + 1;
        default: return calMax(f);
    }
}
int calActualMin(Obj*, int f) { return calMin(f); }
void calSet(Obj* c, int f, int v) {
    if (f < 0 || f >= C_NFIELDS) jthrow("java/lang/ArrayIndexOutOfBoundsException", "Array index out of range: " + std::to_string(f));
    switch (f) {
        case C_DATE: c->arr[f] = VI(v); c->ev.i = 0; break;
        case C_DAY_OF_YEAR: c->arr[f] = VI(v); c->ev.i = 1; break;
        case C_DAY_OF_WEEK: c->arr[f] = VI(v); if (c->ev.i == 0 || c->ev.i == 1) c->ev.i = 2; break;
        case C_WEEK_OF_MONTH: c->arr[f] = VI(v); c->ev.i = 2; break;
        case C_DOW_IN_MONTH: c->arr[f] = VI(v); c->ev.i = 3; break;
        case C_WEEK_OF_YEAR: c->arr[f] = VI(v); c->ev.i = 4; break;
        case C_HOUR: case C_AM_PM: c->arr[f] = VI(v); c->cap = 1; break;
        case C_HOUR_OF_DAY: c->arr[f] = VI(v); c->cap = 0; break;
        case C_ZONE_OFFSET: case C_DST_OFFSET: return;
        default: c->arr[f] = VI(v); break;
    }
    c->lim = 1;
}
void calAdd(Obj* c, int f, int64_t amt) {
    calComplete(c); if (!amt) return;
    int64_t t = c->bv.j; TzInfo ti = tzAt(c->s2, t); TmF x; splitLocal(t + (int64_t)ti.offSec * 1000, x);
    auto wall = [&](int64_t y, int64_t mon, int64_t dom) { return localToUtc(c->s2, joinLocal(y, mon, dom, x.hh, x.mi, x.ss, x.ms)); };
    switch (f) {
        case C_YEAR: { int64_t y = x.y + amt; int dm = std::min(x.dom, tDim(y, x.mon)); c->bv = VJ(wall(y, x.mon, dm)); break; }
        case C_MONTH: { int64_t m = x.mon + amt, y = x.y + tFdiv(m, 12); int mm = (int)tFmod(m, 12); int dm = std::min(x.dom, tDim(y, mm)); c->bv = VJ(wall(y, mm, dm)); break; }
        case C_DATE: case C_DAY_OF_YEAR: case C_DAY_OF_WEEK: c->bv = VJ(wall(x.y, x.mon, x.dom + amt)); break;
        case C_WEEK_OF_YEAR: case C_WEEK_OF_MONTH: case C_DOW_IN_MONTH: c->bv = VJ(wall(x.y, x.mon, x.dom + amt * 7)); break;
        case C_AM_PM: c->bv = VJ(t + amt * 12 * 3600000LL); break;
        case C_HOUR: case C_HOUR_OF_DAY: c->bv = VJ(t + amt * 3600000LL); break;
        case C_MINUTE: c->bv = VJ(t + amt * 60000LL); break;
        case C_SECOND: c->bv = VJ(t + amt * 1000LL); break;
        case C_MS: c->bv = VJ(t + amt); break;
        default: jthrow("java/lang/IllegalArgumentException", ""); break;
    }
    calFields(c);
}
Obj* calClone(Obj* o) {
    Obj* n = newObj(o->cls); n->nk = o->nk; n->s = o->s; n->s2 = o->s2; n->bv = o->bv; n->arr = o->arr; n->mode = o->mode; n->boff = o->boff; n->lim = o->lim; n->cap = o->cap; n->ev = o->ev; return n;
}
std::string calName(int field, int v, int style) {   // style: 1 = SHORT, 2 = LONG (Calendar.SHORT/LONG)
    std::string s;
    if (field == C_MONTH && v >= 0 && v < 12) s = T_MON[v];
    else if (field == C_DAY_OF_WEEK && v >= 1 && v <= 7) s = T_DAY[v - 1];
    else if (field == C_AM_PM) return v ? "PM" : "AM";
    else if (field == C_ERA) return v ? "AD" : "BC";
    else return "";
    return style == 2 ? s : s.substr(0, 3);
}

// ---- SimpleDateFormat
static constexpr const char* T_PAT_LETTERS = "GyYMLwWDdFEuaHkKhmsSzZX";
void sdfCheck(const std::string& p) {
    for (size_t i = 0; i < p.size(); i++) {
        char c = p[i];
        if (c == '\'') { i++; while (i < p.size() && p[i] != '\'') i++; if (i >= p.size()) jthrow("java/lang/IllegalArgumentException", "Unterminated quote"); continue; }
        if (isalpha((unsigned char)c) && !strchr(T_PAT_LETTERS, c)) jthrow("java/lang/IllegalArgumentException", std::string("Illegal pattern character '") + c + "'");
    }
}
std::string zoneLongName(const std::string& id) { if (id == "UTC") return "Coordinated Universal Time"; if (id == "GMT") return "Greenwich Mean Time"; return id; }
std::string sdfFormat(const std::string& p, const std::string& zone, int64_t ms) {
    TzInfo ti = tzAt(zone, ms); int64_t off = (int64_t)ti.offSec * 1000; TmF f; splitLocal(ms + off, f);
    int year = (int)(f.y > 0 ? f.y : 1 - f.y); std::string out;
    int woy = weekOfYear(f.y, f.doy, f.dow, 1, 1), wom = weekOfMonth(f.dom, f.dow, 1, 1);
    for (size_t i = 0; i < p.size();) {
        char c = p[i];
        if (c == '\'') {
            if (i + 1 < p.size() && p[i + 1] == '\'') { out += '\''; i += 2; continue; }
            i++; while (i < p.size()) { if (p[i] == '\'') { if (i + 1 < p.size() && p[i + 1] == '\'') { out += '\''; i += 2; continue; } break; } out += p[i++]; }
            i++; continue;
        }
        if (!isalpha((unsigned char)c)) { out += c; i++; continue; }
        size_t j = i; while (j < p.size() && p[j] == c) j++; int n = (int)(j - i); i = j;
        switch (c) {
            case 'G': out += f.y > 0 ? (n >= 4 ? "Anno Domini" : "AD") : (n >= 4 ? "Before Christ" : "BC"); break;
            case 'y': case 'Y': out += n == 2 ? tPad(year % 100, 2) : tPad(year, n); break;
            case 'M': case 'L': out += n >= 4 ? T_MON[f.mon] : n == 3 ? std::string(T_MON[f.mon]).substr(0, 3) : tPad(f.mon + 1, n); break;
            case 'w': out += tPad(woy, n); break;
            case 'W': out += tPad(wom, n); break;
            case 'D': out += tPad(f.doy, n); break;
            case 'd': out += tPad(f.dom, n); break;
            case 'F': out += tPad((f.dom - 1) / 7 + 1, n); break;
            case 'E': out += n >= 4 ? std::string(T_DAY[f.dow - 1]) : std::string(T_DAY[f.dow - 1]).substr(0, 3); break;
            case 'u': out += tPad(f.dow == 1 ? 7 : f.dow - 1, n); break;
            case 'a': out += f.hh >= 12 ? "PM" : "AM"; break;
            case 'H': out += tPad(f.hh, n); break;
            case 'k': out += tPad(f.hh == 0 ? 24 : f.hh, n); break;
            case 'K': out += tPad(f.hh % 12, n); break;
            case 'h': out += tPad(f.hh % 12 == 0 ? 12 : f.hh % 12, n); break;
            case 'm': out += tPad(f.mi, n); break;
            case 's': out += tPad(f.ss, n); break;
            case 'S': out += tPad(f.ms, n); break;
            case 'z': out += n >= 4 ? zoneLongName(ti.abbr) : ti.abbr; break;
            case 'Z': { int o = ti.offSec; char sg = o < 0 ? '-' : '+'; if (o < 0) o = -o; char b[16]; snprintf(b, sizeof b, "%c%02d%02d", sg, o / 3600, (o / 60) % 60); out += b; break; }
            case 'X': { int o = ti.offSec; if (o == 0) { out += 'Z'; break; } char sg = o < 0 ? '-' : '+'; if (o < 0) o = -o; char b[16];
                        if (n == 1) snprintf(b, sizeof b, "%c%02d", sg, o / 3600); else if (n == 2) snprintf(b, sizeof b, "%c%02d%02d", sg, o / 3600, (o / 60) % 60); else snprintf(b, sizeof b, "%c%02d:%02d", sg, o / 3600, (o / 60) % 60);
                        out += b; break; }
        }
    }
    return out;
}
[[noreturn]] void sdfFail(const std::string& text, int pos) {
    (void)pos;
    jthrow("java/text/ParseException", "Unparseable date: \"" + text + "\"");
    abort();
}
int64_t sdfParse(const std::string& p, const std::string& zone, const std::string& t) {
    size_t pos = 0; int64_t y = 1970; int mon = 0, dom = 1, hh = 0, mi = 0, ss = 0, msv = 0; int ampm = -1; bool hasZone = false; int zoneOff = 0; int hourKind = 0; int hourVal = 0;
    auto isNumField = [&](char c) { return strchr("yYMLwWDdFuHkKhmsS", c) != nullptr; };
    for (size_t i = 0; i < p.size();) {
        char c = p[i];
        if (c == '\'') {
            if (i + 1 < p.size() && p[i + 1] == '\'') { if (pos >= t.size() || t[pos] != '\'') sdfFail(t, (int)pos); pos++; i += 2; continue; }
            i++; while (i < p.size() && p[i] != '\'') { if (pos >= t.size() || t[pos] != p[i]) sdfFail(t, (int)pos); pos++; i++; }
            i++; continue;
        }
        if (!isalpha((unsigned char)c)) { if (pos >= t.size() || t[pos] != c) sdfFail(t, (int)pos); pos++; i++; continue; }
        size_t j = i; while (j < p.size() && p[j] == c) j++; int n = (int)(j - i); bool nextNum = j < p.size() && isalpha((unsigned char)p[j]) && isNumField(p[j]); i = j;
        auto readNum = [&](int64_t& v, bool allowSign) {
            size_t st = pos; bool neg = false;
            if (allowSign && pos < t.size() && (t[pos] == '-' || t[pos] == '+')) { neg = t[pos] == '-'; pos++; }
            size_t ds = pos; size_t maxd = nextNum ? (size_t)n : 18;
            while (pos < t.size() && isdigit((unsigned char)t[pos]) && pos - ds < maxd) pos++;
            if (pos == ds) { pos = st; sdfFail(t, (int)st); }
            v = atoll(t.substr(ds, pos - ds).c_str()); if (neg) v = -v;
        };
        auto matchName = [&](const char* const* names, int cnt, bool& okFull) -> int {
            for (int k = 0; k < cnt; k++) {   // nome completo primeiro, depois abreviação
                std::string nm = names[k];
                if (t.size() - pos >= nm.size() && strncasecmp(t.c_str() + pos, nm.c_str(), nm.size()) == 0) { pos += nm.size(); okFull = true; return k; }
            }
            for (int k = 0; k < cnt; k++) {
                std::string nm = std::string(names[k]).substr(0, 3);
                if (t.size() - pos >= 3 && strncasecmp(t.c_str() + pos, nm.c_str(), 3) == 0) { pos += 3; okFull = false; return k; }
            }
            return -1;
        };
        int64_t v = 0;
        switch (c) {
            case 'y': case 'Y': {
                size_t st = pos; readNum(v, true);
                if (n <= 2 && pos - st == 2 && v >= 0) {   // ano de 2 dígitos: janela de 80 anos antes a 20 depois de agora
                    TmF now; splitLocal((int64_t)time(nullptr) * 1000, now); int64_t base = now.y - 80; int64_t yy = base - tFmod(base, 100) + v; if (yy < base) yy += 100; y = yy;
                } else y = v;
                break; }
            case 'M': case 'L':
                if (n >= 3) { bool full; int k = matchName(T_MON, 12, full); if (k < 0) sdfFail(t, (int)pos); mon = k; }
                else { readNum(v, false); mon = (int)v - 1; }
                break;
            case 'd': readNum(v, false); dom = (int)v; break;
            case 'H': readNum(v, false); hh = (int)v; hourKind = 0; break;
            case 'k': readNum(v, false); hh = (int)(v % 24); hourKind = 0; break;
            case 'K': readNum(v, false); hourVal = (int)v; hourKind = 1; break;
            case 'h': readNum(v, false); hourVal = (int)(v % 12); hourKind = 1; break;
            case 'm': readNum(v, false); mi = (int)v; break;
            case 's': readNum(v, false); ss = (int)v; break;
            case 'S': readNum(v, false); msv = (int)v; break;
            case 'D': readNum(v, false); mon = 0; dom = (int)v; break;
            case 'w': case 'W': case 'F': case 'u': readNum(v, false); break;
            case 'E': { bool full; int k = matchName(T_DAY, 7, full); if (k < 0) sdfFail(t, (int)pos); break; }
            case 'G': { if (t.compare(pos, 2, "AD") == 0) pos += 2; else if (t.compare(pos, 2, "BC") == 0) { pos += 2; y = 1 - y; } else sdfFail(t, (int)pos); break; }
            case 'a': { if (t.size() - pos >= 2 && strncasecmp(t.c_str() + pos, "AM", 2) == 0) ampm = 0; else if (t.size() - pos >= 2 && strncasecmp(t.c_str() + pos, "PM", 2) == 0) ampm = 1; else sdfFail(t, (int)pos); pos += 2; break; }
            case 'z': case 'Z': case 'X': {
                if (c == 'X' && pos < t.size() && t[pos] == 'Z') { pos++; hasZone = true; zoneOff = 0; break; }
                static const struct { const char* n; int h; } AB[] = {{"UTC", 0}, {"GMT", 0}, {"EST", -5}, {"EDT", -4}, {"CST", -6}, {"CDT", -5}, {"MST", -7}, {"MDT", -6}, {"PST", -8}, {"PDT", -7}, {"BRT", -3}, {"CET", 1}, {"CEST", 2}};
                bool done = false;
                if (c == 'z') for (auto& e : AB) if (t.compare(pos, 3, e.n) == 0 && !(std::string(e.n) == "GMT" && pos + 3 < t.size() && (t[pos + 3] == '+' || t[pos + 3] == '-'))) { if (std::string(e.n) == "CET" && t.compare(pos, 4, "CEST") == 0) continue; pos += 3; zoneOff = e.h * 3600; hasZone = true; done = true; break; }
                if (!done && c == 'z' && t.compare(pos, 4, "CEST") == 0) { pos += 4; zoneOff = 7200; hasZone = true; done = true; }
                if (done) break;
                if (t.compare(pos, 3, "GMT") == 0) pos += 3;
                if (pos < t.size() && (t[pos] == '+' || t[pos] == '-')) {
                    int sg = t[pos] == '-' ? -1 : 1; pos++; size_t st = pos; int h = 0, m = 0;
                    while (pos < t.size() && isdigit((unsigned char)t[pos]) && pos - st < 2) pos++;
                    if (pos == st) sdfFail(t, (int)pos); h = atoi(t.substr(st, pos - st).c_str());
                    if (pos < t.size() && t[pos] == ':') pos++;
                    size_t st2 = pos; while (pos < t.size() && isdigit((unsigned char)t[pos]) && pos - st2 < 2) pos++;
                    if (pos > st2) m = atoi(t.substr(st2, pos - st2).c_str());
                    zoneOff = sg * (h * 3600 + m * 60); hasZone = true; break;
                }
                if (t.compare(pos > 3 ? pos - 3 : 0, 3, "GMT") == 0) { zoneOff = 0; hasZone = true; break; }
                sdfFail(t, (int)pos); break; }
        }
    }
    if (hourKind == 1) hh = hourVal + (ampm == 1 ? 12 : 0); else if (ampm == 1 && hh < 12) hh += 12;
    int64_t local = joinLocal(y, mon, dom, hh, mi, ss, msv);
    return hasZone ? local - (int64_t)zoneOff * 1000 : localToUtc(zone, local);
}
Obj* newSdf(const std::string& pat) { sdfCheck(pat); Obj* o = newObj(load("java/text/SimpleDateFormat")); o->nk = N_DUMMY; o->s = pat; o->s2 = tzCurId(); return o; }
static std::string dfPattern(bool date, bool time, int ds, int ts) {
    static const char* D[4] = {"EEEE, MMMM d, yyyy", "MMMM d, yyyy", "MMM d, yyyy", "M/d/yy"};
    static const char* T[4] = {"h:mm:ss a zzzz", "h:mm:ss a z", "h:mm:ss a", "h:mm a"};
    std::string r; if (date) r = D[ds & 3]; if (date && time) r += " "; if (time) r += T[ts & 3]; return r;
}
std::string dateToString(int64_t ms) { return sdfFormat("EEE MMM dd HH:mm:ss zzz yyyy", tzCurId(), ms); }

// ---- entradas para o resto da mini-JVM
bool timeToStr(Obj* o, std::string& out) {
    if (tIsDate(o)) { out = dateToString(o->bv.j); return true; }
    if (tIsTz(o)) { out = "sun.util.calendar.ZoneInfo[id=\"" + o->s + "\"]"; return true; }
    return false;
}
bool timeHash(Obj* o, int32_t& h) {
    if (tIsDate(o)) { int64_t j = o->bv.j; h = (int32_t)(j ^ (int64_t)((uint64_t)j >> 32)); return true; }
    if (tIsTz(o)) { int32_t x = 0; for (unsigned char c : o->s) x = (int32_t)((uint32_t)x * 31u + c); h = x; return true; }
    return false;
}
bool timeEq(Obj* x, Obj* y, bool& r) {
    if (tIsDate(x)) { r = tIsDate(y) && x->bv.j == y->bv.j; return true; }
    if (tIsTz(x)) { r = tIsTz(y) && x->s == y->s; return true; }
    if (tIsCal(x)) { if (tIsCal(y)) { calComplete(x); calComplete(y); r = x->bv.j == y->bv.j && x->s2 == y->s2 && x->mode == y->mode && x->boff == y->boff; } else r = false; return true; }
    return false;
}
bool timeInst(Obj* o, const std::string& n) {
    if (tIsDate(o)) return n == o->cls->name || n == "java/util/Date" || n == "java/lang/Comparable" || n == "java/io/Serializable" || n == "java/lang/Cloneable";
    if (tIsCal(o)) return n == "java/util/GregorianCalendar" || n == "java/util/Calendar" || n == "java/lang/Comparable" || n == "java/io/Serializable" || n == "java/lang/Cloneable";
    if (tIsTz(o)) return n == "java/util/TimeZone" || n == "java/io/Serializable" || n == "java/lang/Cloneable";
    if (tIsSdf(o)) return n == "java/text/SimpleDateFormat" || n == "java/text/DateFormat" || n == "java/text/Format" || n == "java/io/Serializable" || n == "java/lang/Cloneable";
    return false;
}

bool timeInit(const std::string& cls, const std::string& d, std::vector<Value>& a, Obj* o) {
    if (cls == "java/util/Date" || cls == "java/sql/Timestamp" || cls == "java/sql/Date") {
        o->nk = N_DUMMY;
        if (d == "()V") { o->bv = VJ(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count()); return true; }
        if (d == "(J)V") { o->bv = VJ(a[1].j); return true; }
        if (d.size() >= 6 && d.compare(0, 4, "(III") == 0) {   // Date(int ano-1900, int mês, int dia[, h, min[, s]])
            int64_t y = a[1].i + 1900, h = a.size() > 4 ? a[4].i : 0, mi = a.size() > 5 ? a[5].i : 0, s = a.size() > 6 ? a[6].i : 0;
            o->bv = VJ(localToUtc(tzCurId(), joinLocal(y, a[2].i, a[3].i, h, mi, s, 0))); return true;
        }
        return false;
    }
    if (cls == "java/util/GregorianCalendar") {
        o->nk = N_DUMMY; std::string zone = tzCurId(); o->s2 = zone; o->mode = 1; o->boff = 1; o->cap = 0;
        int64_t ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        if (d.compare(0, 4, "(III") == 0) {   // como no Java: só guarda os campos; o instante é calculado depois (no fuso vigente nesse momento)
            o->bv = VJ(ms); calFields(o);
            calSet(o, C_YEAR, a[1].i); calSet(o, C_MONTH, a[2].i); calSet(o, C_DATE, a[3].i);
            calSet(o, C_HOUR_OF_DAY, a.size() > 4 ? a[4].i : 0); calSet(o, C_MINUTE, a.size() > 5 ? a[5].i : 0); calSet(o, C_SECOND, a.size() > 6 ? a[6].i : 0); calSet(o, C_MS, 0);
            return true;
        }
        if (d.find("TimeZone") != std::string::npos) { for (auto& v : a) if (tIsTz(v.a)) o->s2 = v.a->s; }
        o->bv = VJ(ms); calFields(o); return true;
    }
    if (cls == "java/util/TimeZone") { o->nk = N_DUMMY; o->s = "GMT"; return true; }
    if (cls == "java/text/SimpleDateFormat") {
        o->nk = N_DUMMY; o->s2 = tzCurId();
        std::string p = a.size() > 1 && a[1].a && a[1].a->isStr ? a[1].a->s : "M/d/yy h:mm a"; sdfCheck(p); o->s = p; return true;
    }
    return false;
}

bool timeStatic(const std::string& cls, const std::string& n, const std::string& d, std::vector<Value>& a, Value& ret) {
    if (cls == "java/util/Calendar" || cls == "java/util/GregorianCalendar") {
        if (n == "getInstance") {
            std::string zone = tzCurId(); for (auto& v : a) if (tIsTz(v.a)) zone = v.a->s;
            int64_t ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
            ret = VA(newCal(zone, ms)); return true;
        }
        return false;
    }
    if (cls == "java/util/TimeZone") {
        if (n == "getDefault") { ret = VA(tNewTz(tzCurId())); return true; }
        if (n == "setDefault") { tzDefaultId() = a[0].a ? a[0].a->s : ""; return true; }
        if (n == "getTimeZone") { if (!a[0].a) jthrow("java/lang/NullPointerException", ""); ret = VA(tNewTz(tzNormId(a[0].a->s))); return true; }
        if (n == "getAvailableIDs") { Obj* arr = newArr('L', 0); for (auto s : {"UTC", "GMT"}) arr->arr.push_back(VA(newStr(s))); ret = VA(arr); return true; }
        return false;
    }
    if (cls == "java/util/Date" && n == "UTC") { ret = VJ(joinLocal(a[0].i + 1900, a[1].i, a[2].i, a[3].i, a[4].i, a[5].i, 0)); return true; }
    if (cls == "java/text/DateFormat") {
        bool dt = n == "getDateTimeInstance", dOnly = n == "getDateInstance", tOnly = n == "getTimeInstance";
        if (!dt && !dOnly && !tOnly) return false;
        int ds = 2, ts = 2;
        if (dt) { if (a.size() >= 2 && d[1] == 'I') { ds = a[0].i; ts = a[1].i; } }
        else if (!a.empty() && d[1] == 'I') { ds = ts = a[0].i; }
        ret = VA(newSdf(dfPattern(dt || dOnly, dt || tOnly, ds, ts))); return true;
    }
    return false;
}

bool timeMethod(Obj* o, const std::string& n, const std::string& d, std::vector<Value>& a, Value& ret) {
    if (!o->cls) return false;
    auto B = [&](bool v) { ret = VI(v ? 1 : 0); return true; };
    if (tIsDate(o)) {
        int64_t& t = o->bv.j;
        if (n == "getTime") { ret = VJ(t); return true; }
        if (n == "setTime") { t = a[1].j; return true; }
        if (n == "before" || n == "after") { if (!a[1].a) jthrow("java/lang/NullPointerException", ""); int64_t u = tMsOf(a[1].a); return B(n == "before" ? t < u : t > u); }
        if (n == "compareTo" || n == "compare") { int64_t u = tMsOf(a[1].a); ret = VI(t < u ? -1 : t > u ? 1 : 0); return true; }
        if (n == "equals") return B(tIsDate(a[1].a) && a[1].a->bv.j == t);
        if (n == "hashCode") { int32_t h; timeHash(o, h); ret = VI(h); return true; }
        if (n == "clone") { Obj* c = tNewDate(t); c->cls = o->cls; ret = VA(c); return true; }
        if (n == "toString") { ret = VA(newStr(dateToString(t))); return true; }
        if (n == "toInstant") return false;
        TmF f; splitLocal(t + tzOffMs(tzCurId(), t), f);   // getters obsoletos
        if (n == "getYear") { ret = VI((int)(f.y - 1900)); return true; }
        if (n == "getMonth") { ret = VI(f.mon); return true; }
        if (n == "getDate") { ret = VI(f.dom); return true; }
        if (n == "getDay") { ret = VI(f.dow - 1); return true; }
        if (n == "getHours") { ret = VI(f.hh); return true; }
        if (n == "getMinutes") { ret = VI(f.mi); return true; }
        if (n == "getSeconds") { ret = VI(f.ss); return true; }
        if (n == "getTimezoneOffset") { ret = VI((int)(-tzOffMs(tzCurId(), t) / 60000)); return true; }
        return false;
    }
    if (tIsTz(o)) {
        if (n == "getID") { ret = VA(newStr(o->s)); return true; }
        if (n == "setID") { o->s = S(a[1]); return true; }
        if (n == "getRawOffset") { ret = VI((int32_t)tzRawMs(o->s, std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count())); return true; }
        if (n == "getOffset") { int64_t t = d == "(J)I" ? a[1].j : 0; if (d != "(J)I") { int64_t y = a[2].i; t = localToUtc(o->s, joinLocal(a[1].i == 0 ? 1 - y : y, a[3].i, a[4].i, 0, 0, 0, a[6].i)); } ret = VI((int32_t)tzOffMs(o->s, t)); return true; }
        if (n == "inDaylightTime") return B(tzAt(o->s, tMsOf(a[1].a)).dst);
        if (n == "useDaylightTime" || n == "observesDaylightTime") { int off; std::string nm; if (tzFixed(o->s, off, nm)) return B(false);
            int64_t y0 = 1767225600000LL; return B(tzAt(o->s, y0).dst || tzAt(o->s, y0 + 15724800000LL).dst); }
        if (n == "getDSTSavings") { int off; std::string nm; bool dst = !tzFixed(o->s, off, nm) && (tzAt(o->s, 1767225600000LL).dst || tzAt(o->s, 1767225600000LL + 15724800000LL).dst); ret = VI(dst ? 3600000 : 0); return true; }
        if (n == "getDisplayName") {
            if (d == "()Ljava/lang/String;" || d == "(Ljava/util/Locale;)Ljava/lang/String;") { ret = VA(newStr(zoneLongName(o->s))); return true; }
            bool dl = a[1].i != 0; int style = a[2].i; int64_t t = 1767225600000LL + (dl ? 15724800000LL : 0);   // jan/jul de 2026
            TzInfo ti = tzAt(o->s, t); ret = VA(newStr(style == 0 ? ti.abbr : zoneLongName(o->s))); return true;
        }
        if (n == "hasSameRules") return B(a[1].a && tIsTz(a[1].a) && a[1].a->s == o->s);
        if (n == "equals") return B(a[1].a && tIsTz(a[1].a) && a[1].a->s == o->s);
        if (n == "hashCode") { int32_t h; timeHash(o, h); ret = VI(h); return true; }
        if (n == "clone") { ret = VA(tNewTz(o->s)); return true; }
        if (n == "toString") { std::string s; timeToStr(o, s); ret = VA(newStr(s)); return true; }
        return false;
    }
    if (tIsCal(o)) {
        if ((int)o->arr.size() < C_NFIELDS) o->arr.resize(C_NFIELDS);
        if (n == "get") { calComplete(o); int f = a[1].i; if (f < 0 || f >= C_NFIELDS) jthrow("java/lang/ArrayIndexOutOfBoundsException", "Array index out of range: " + std::to_string(f)); ret = VI(o->arr[f].i); return true; }
        if (n == "set") {
            if (d == "(II)V") { calSet(o, a[1].i, a[2].i); return true; }
            calSet(o, C_YEAR, a[1].i); calSet(o, C_MONTH, a[2].i); calSet(o, C_DATE, a[3].i);
            if (a.size() > 5) { calSet(o, C_HOUR_OF_DAY, a[4].i); calSet(o, C_MINUTE, a[5].i); }
            if (a.size() > 6) calSet(o, C_SECOND, a[6].i);
            return true;
        }
        if (n == "getTime") { calComplete(o); ret = VA(tNewDate(o->bv.j)); return true; }
        if (n == "setTime") { if (!a[1].a) jthrow("java/lang/NullPointerException", ""); o->bv = VJ(tMsOf(a[1].a)); calFields(o); return true; }
        if (n == "getTimeInMillis") { calComplete(o); ret = VJ(o->bv.j); return true; }
        if (n == "setTimeInMillis") { o->bv = VJ(a[1].j); calFields(o); return true; }
        if (n == "add") { calAdd(o, a[1].i, a[2].i); return true; }
        if (n == "roll") {
            int f = a[1].i; int64_t amt = d == "(IZ)V" ? (a[2].i ? 1 : -1) : a[2].i; calComplete(o);
            if (f == C_YEAR) { o->arr[C_YEAR] = VI((int32_t)(o->arr[C_YEAR].i + amt)); o->lim = 1; calComplete(o); return true; }
            int mn = calActualMin(o, f), mx = calActualMax(o, f), range = mx - mn + 1; if (range <= 0) return true;
            int v = mn + (int)tFmod((int64_t)o->arr[f].i + amt - mn, range);
            if (f == C_MONTH) { int64_t y = o->arr[C_YEAR].i; o->arr[C_DATE] = VI(std::min((int)o->arr[C_DATE].i, tDim(y, v))); }
            calSet(o, f, v); calComplete(o); return true;
        }
        if (n == "clear") { if (d == "()V") { for (int i = 0; i < C_NFIELDS; i++) o->arr[i] = VI(0); o->arr[C_ERA] = VI(1); o->arr[C_YEAR] = VI(1970); o->arr[C_DATE] = VI(1); o->lim = 1; o->cap = 0; o->ev.i = 0; }
                            else { int f = a[1].i; o->arr[f] = VI(f == C_YEAR ? 1970 : f == C_DATE ? 1 : 0); o->lim = 1; } return true; }
        if (n == "isSet") return B(true);
        if (n == "getTimeZone") { ret = VA(tNewTz(o->s2)); return true; }
        if (n == "setTimeZone") { if (o->lim) { o->s2 = a[1].a->s; return true; } o->s2 = a[1].a->s; calFields(o); return true; }
        if (n == "getActualMaximum") { ret = VI(calActualMax(o, a[1].i)); return true; }
        if (n == "getActualMinimum") { ret = VI(calActualMin(o, a[1].i)); return true; }
        if (n == "getMaximum" || n == "getLeastMaximum" || n == "getGreatestMinimum") { ret = VI(calMax(a[1].i)); return true; }
        if (n == "getMinimum" || n == "getGreatestMinimum") { ret = VI(calMin(a[1].i)); return true; }
        if (n == "getFirstDayOfWeek") { ret = VI(o->mode); return true; }
        if (n == "setFirstDayOfWeek") { calComplete(o); o->mode = a[1].i; calFields(o); return true; }
        if (n == "getMinimalDaysInFirstWeek") { ret = VI(o->boff); return true; }
        if (n == "setMinimalDaysInFirstWeek") { calComplete(o); o->boff = a[1].i; calFields(o); return true; }
        if (n == "setLenient") return true;
        if (n == "isLenient") return B(true);
        if (n == "isLeapYear") return B(tLeap(a[1].i));
        if (n == "before" || n == "after" || n == "compareTo") {
            if (!tIsCal(a[1].a)) { if (n == "compareTo") jthrow("java/lang/ClassCastException", ""); return B(false); }
            calComplete(o); calComplete(a[1].a); int64_t x = o->bv.j, y = a[1].a->bv.j;
            if (n == "compareTo") { ret = VI(x < y ? -1 : x > y ? 1 : 0); return true; }
            return B(n == "before" ? x < y : x > y);
        }
        if (n == "equals") { bool r = false; timeEq(o, a[1].a, r); return B(r); }
        if (n == "hashCode") { calComplete(o); int64_t j = o->bv.j; ret = VI((int32_t)(j ^ (int64_t)((uint64_t)j >> 32)) ^ o->mode); return true; }
        if (n == "clone") { calComplete(o); ret = VA(calClone(o)); return true; }
        if (n == "getDisplayName") { calComplete(o); ret = VA(newStr(calName(a[1].i, o->arr[a[1].i].i, a[2].i))); return true; }
        if (n == "getTimeZoneOffset") return false;
        return false;
    }
    if (tIsSdf(o)) {
        if (n == "format") {
            if (d.compare(0, 18, "(Ljava/util/Date;)") == 0 || d.compare(0, 20, "(Ljava/lang/Object;)") == 0) { ret = VA(newStr(sdfFormat(o->s, o->s2, tMsOf(a[1].a)))); return true; }
            if (d[1] == 'J') { ret = VA(newStr(sdfFormat(o->s, o->s2, a[1].j))); return true; }
            return false;
        }
        if (n == "parse") {
            if (d != "(Ljava/lang/String;)Ljava/util/Date;" && d != "(Ljava/lang/String;)Ljava/lang/Object;") return false;
            if (!a[1].a) jthrow("java/lang/NullPointerException", "");
            ret = VA(tNewDate(sdfParse(o->s, o->s2, a[1].a->s))); return true;
        }
        if (n == "setTimeZone") { if (!a[1].a) jthrow("java/lang/NullPointerException", ""); o->s2 = a[1].a->s; return true; }
        if (n == "getTimeZone") { ret = VA(tNewTz(o->s2)); return true; }
        if (n == "toPattern" || n == "toLocalizedPattern") { ret = VA(newStr(o->s)); return true; }
        if (n == "applyPattern") { std::string p = S(a[1]); sdfCheck(p); o->s = p; return true; }
        if (n == "setLenient") return true;
        if (n == "isLenient") return B(true);
        if (n == "clone") { Obj* c = newObj(o->cls); c->nk = N_DUMMY; c->s = o->s; c->s2 = o->s2; ret = VA(c); return true; }
        if (n == "equals") return B(a[1].a && tIsSdf(a[1].a) && a[1].a->s == o->s && a[1].a->s2 == o->s2);
        if (n == "hashCode") { int32_t h = 0; for (unsigned char c : o->s) h = (int32_t)((uint32_t)h * 31u + c); ret = VI(h); return true; }
        return false;
    }
    return false;
}
