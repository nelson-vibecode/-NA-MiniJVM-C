// =====================================================================
// tree.inc — TreeSet/TreeMap ORDENADOS de verdade (antes eram HashSet/HashMap na ordem de inserção).
// Incluído DENTRO de struct Vm (minijvm.cpp). Não compile sozinho.
// O servidor depende disso: WorldServer.pendingTickListEntriesTreeSet precisa sair ordenado por horário do tick.
// Representação: MapData com tree=true; keys/vals/live ficam SEMPRE ordenados (sem tombstones), busca binária
// por compareTo (ordem natural) ou pelo Comparator (cmp). Visões (headSet, subMap, descendingSet...) são cópias.
// =====================================================================
int treeLB(MapData& m, const Value& k, bool& found) {   // primeiro índice com chave >= k
    int lo = 0, hi = (int)m.keys.size(); found = false;
    while (lo < hi) { int mid = (lo + hi) >> 1; if (cmpWith(m.cmp, m.keys[mid], k) < 0) lo = mid + 1; else hi = mid; }
    if (lo < (int)m.keys.size()) found = cmpWith(m.cmp, m.keys[lo], k) == 0;
    return lo;
}
int treeFind(MapData& m, const Value& k) { if (!k.a && !m.cmp) jthrow("java/lang/NullPointerException", ""); bool f; int i = treeLB(m, k, f); return f ? i : -1; }
bool treePut(MapData& m, const Value& k, const Value& v, Value* old) {
    if (!k.a && !m.cmp) jthrow("java/lang/NullPointerException", "");
    bool f; int i = treeLB(m, k, f);
    if (f) { if (old) *old = m.vals[i]; m.vals[i] = v; return true; }
    m.keys.insert(m.keys.begin() + i, k); m.vals.insert(m.vals.begin() + i, v); m.live.insert(m.live.begin() + i, 1); m.count++;
    return false;
}
void treeErase(MapData& m, int i) { m.keys.erase(m.keys.begin() + i); m.vals.erase(m.vals.begin() + i); m.live.erase(m.live.begin() + i); m.count--; }
bool treeRemove(MapData& m, const Value& k, Value* old) { int i = treeFind(m, k); if (i < 0) return false; if (old) *old = m.vals[i]; treeErase(m, i); return true; }

Obj* treeCopy(Obj* o, int lo, int hi) {   // cópia ordenada do intervalo [lo,hi)
    MapData& M = *o->md; Obj* c = newObj(o->cls); c->nk = o->nk; c->md = std::make_shared<MapData>(); c->md->tree = true; c->md->cmp = M.cmp;
    for (int i = lo; i < hi; i++) { c->md->keys.push_back(M.keys[i]); c->md->vals.push_back(M.vals[i]); c->md->live.push_back(1); c->md->count++; }
    return c;
}
// métodos de NavigableSet/NavigableMap. isMap: variantes ...Key/...Entry.
bool treeNav(Obj* o, bool isMap, const std::string& n, std::vector<Value>& a, Value& ret) {
    MapData& M = *o->md; int sz = (int)M.keys.size();
    auto ent = [&](int i) { return VA(newEntry(M.keys[i], M.vals[i])); };
    if (n == "first" || n == "firstKey" || n == "last" || n == "lastKey") {
        if (!sz) jthrow("java/util/NoSuchElementException", "");
        ret = M.keys[(n == "first" || n == "firstKey") ? 0 : sz - 1]; return true;
    }
    if (n == "firstEntry" || n == "lastEntry") { ret = sz ? ent(n == "firstEntry" ? 0 : sz - 1) : VA(nullptr); return true; }
    if (n == "pollFirst" || n == "pollLast" || n == "pollFirstEntry" || n == "pollLastEntry") {
        if (!sz) { ret = VA(nullptr); return true; }
        int i = n.compare(0, 9, "pollFirst") == 0 ? 0 : sz - 1; ret = isMap ? ent(i) : M.keys[i]; treeErase(M, i); return true;
    }
    static const char* P[] = {"floor", "lower", "ceiling", "higher"};
    for (int p = 0; p < 4; p++) {
        size_t L = strlen(P[p]); if (n.compare(0, L, P[p]) != 0) continue;
        std::string rest = n.substr(L); if (!(rest.empty() || rest == "Key" || rest == "Entry")) continue;
        if (!rest.empty() != isMap) continue;
        bool f; int lb = treeLB(M, a[1], f); int i;
        if (p == 0) i = f ? lb : lb - 1; else if (p == 1) i = lb - 1; else if (p == 2) i = lb; else i = f ? lb + 1 : lb;
        if (i < 0 || i >= sz) ret = VA(nullptr); else ret = rest == "Entry" ? ent(i) : M.keys[i];
        return true;
    }
    bool isHead = n == "headSet" || n == "headMap", isTail = n == "tailSet" || n == "tailMap", isSub = n == "subSet" || n == "subMap";
    if (isHead || isTail || isSub) {
        auto lowerBound = [&](const Value& k, bool incl) { bool f; int lb = treeLB(M, k, f); return incl ? lb : (f ? lb + 1 : lb); };
        auto upperEnd = [&](const Value& k, bool incl) { bool f; int lb = treeLB(M, k, f); return incl ? (f ? lb + 1 : lb) : lb; };
        int lo = 0, hi = sz;
        if (isHead) hi = upperEnd(a[1], a.size() > 2 && a[2].i != 0);
        else if (isTail) lo = lowerBound(a[1], a.size() > 2 ? a[2].i != 0 : true);
        else if (a.size() == 3) { lo = lowerBound(a[1], true); hi = upperEnd(a[2], false); }
        else { lo = lowerBound(a[1], a[2].i != 0); hi = upperEnd(a[3], a[4].i != 0); }
        if (hi < lo) hi = lo;
        ret = VA(treeCopy(o, lo, hi)); return true;
    }
    if (n == "descendingSet" || n == "descendingMap" || n == "descendingKeySet") {
        Obj* c = (isMap && n == "descendingMap") ? newMap() : newSet(); Value nul = VA(nullptr);
        for (int i = sz - 1; i >= 0; i--) mput(*c->md, M.keys[i], c->nk == N_MAP ? M.vals[i] : nul, nullptr);
        ret = VA(c); return true;
    }
    if (n == "descendingIterator") { std::vector<Value> r(M.keys.rbegin(), M.keys.rend()); ret = VA(newIter(o, r, 1)); return true; }
    if (n == "comparator") { ret = VA(M.cmp); return true; }
    return false;
}
