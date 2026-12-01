// =====================================================================
// field.inc — java.lang.reflect.Field (nk = N_FLD). Incluído DENTRO de struct Vm.
// o->s = classe dona, o->s2 = nome, o->trace = descritor, o->pos = modificadores.
// =====================================================================

Obj* newFieldObj(Class* c, const Class::FInfo& f) {
    Obj* o = newObj(load("java/lang/reflect/Field")); o->nk = N_FLD; o->s = c->name; o->s2 = f.name; o->trace = f.desc; o->pos = f.acc; return o;
}
// n: getFields / getDeclaredFields / getField / getDeclaredField
bool clsFields(Obj* co, Class* c, const std::string& n, std::vector<Value>& a, Value& ret) {
    bool declared = n == "getDeclaredFields" || n == "getDeclaredField";
    std::vector<Obj*> out;
    std::function<void(Class*)> walk = [&](Class* k) {
        if (!k) return;
        for (auto& f : k->fields) if (declared || (f.acc & 1)) out.push_back(newFieldObj(k, f));
        if (declared) return;
        for (Class* i : k->ifaces) walk(i);
        walk(k->super);
    };
    if (c) walk(c);
    if (n == "getFields" || n == "getDeclaredFields") { Obj* arr = newArr('L', 0); arr->birthM = nullptr; for (Obj* f : out) arr->arr.push_back(VA(f)); ret = VA(arr); return true; }
    std::string want = S(a[1]);
    for (Obj* f : out) if (f->s2 == want) { ret = VA(f); return true; }
    jthrow("java/lang/NoSuchFieldException", want);
}
Value* fldRef(Obj* f, Obj* target) {
    Class* k = load(f->s);
    if (f->pos & 8) { ensureInit(k); auto it = k->statics.find(f->s2); if (it == k->statics.end()) jthrow("java/lang/NoSuchFieldException", f->s2); return &it->second; }
    if (!target) jthrow("java/lang/NullPointerException", "");
    for (Class* q = k; q; q = q->super) { auto it = q->ownSlot.find(f->s2); if (it != q->ownSlot.end()) return &target->f[it->second]; }
    jthrow("java/lang/NoSuchFieldException", f->s2);
}
bool fldMethod(Obj* o, const std::string& n, const std::string& d, std::vector<Value>& a, Value& ret) {
    auto B = [&](bool v) { ret = VI(v ? 1 : 0); return true; };
    char t = o->trace[0];
    if (n == "getName") { ret = VA(newStr(o->s2)); return true; }
    if (n == "getModifiers") { ret = VI(o->pos); return true; }
    if (n == "getDeclaringClass") { ret = VA(classObj(o->s)); return true; }
    if (n == "getType") { size_t i = 0; ret = VA(classObj(tname(o->trace, i))); return true; }
    if (n == "getGenericType") { ret = VA(fieldGenericType(o)); return true; }
    if (n == "setAccessible" || n == "trySetAccessible") return true;
    if (n == "isAccessible" || n == "canAccess") return B(true);
    if (n == "isSynthetic") return B((o->pos & 0x1000) != 0);
    if (n == "isEnumConstant") return B((o->pos & 0x4000) != 0);
    if (n == "isAnnotationPresent") return B(false);
    if (n == "getAnnotation" || n == "getAnnotations" || n == "getDeclaredAnnotations") { ret = d.find("[") != std::string::npos && n != "getAnnotation" ? VA(newArr('L', 0)) : VA(nullptr); return true; }
    if (n == "equals") return B(a[1].a && a[1].a->nk == N_FLD && a[1].a->s == o->s && a[1].a->s2 == o->s2);
    if (n == "hashCode") { ret = VI(strHash(o->s) ^ strHash(o->s2)); return true; }
    if (n == "toString") { ret = VA(newStr(objToString(o))); return true; }
    if (n.compare(0, 3, "get") == 0) {   // get, getInt, getLong, getBoolean...
        Value v = *fldRef(o, a[1].a);
        if (n == "get") { ret = (t == 'L' || t == '[') ? VA(v.a) : VA(box(t, v)); return true; }
        if (t == 'L' || t == '[') jthrow("java/lang/IllegalArgumentException", "Attempt to get " + o->trace + " field as " + n.substr(3));
        ret = v; return true;
    }
    if (n.compare(0, 3, "set") == 0) {
        Value* r = fldRef(o, a[1].a);
        if (n == "set") { Obj* x = a[2].a; if (t == 'L' || t == '[') *r = VA(x); else { if (!x || x->nk != N_BOX) jthrow("java/lang/IllegalArgumentException", "Can not set " + o->trace + " field to non-primitive"); *r = x->bv; } return true; }
        *r = a[2]; return true;
    }
    return false;
}
