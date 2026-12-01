// =====================================================================
// threads.inc — threads Java de verdade. Incluído DENTRO de struct Vm.
//
// Modelo: cada thread Java é uma thread do sistema, mas só UMA roda por vez (quem tem o "bastão" = cur).
// A troca acontece (1) quando a thread bloqueia: sleep, wait, join, park, monitor ocupado, fila vazia,
// Future pendente; (2) a cada ~3000 chamadas de método (preempção), exceto dentro de <clinit> e dentro
// de callbacks de C++ para Java (comparadores, hashCode...) para não deixar coleções nativas pela metade.
// O contexto da mini-JVM por thread (arena de pilha, pilha de chamadas, profundidade) é trocado junto.
// =====================================================================
std::mutex smx;
std::vector<JT*> jts; JT* cur = nullptr; JT* mainJT = nullptr;
int preemptOn = 0, noPreempt = 0, initDepth = 0, preCnt = 0; uint64_t waitSeq = 0; int tidCtr = 1;
bool termReq = false; int termKind = 0, termCode = 0; std::string termMsg;   // 1 = System.exit(code), 2 = erro fatal numa thread

static int64_t nowNs() { return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
static int64_t deadlineAfter(int64_t ns) { int64_t n = nowNs(); return ns > INT64_MAX / 4 ? INT64_MAX / 4 : n + (ns < 0 ? 0 : ns); }
void updPreempt() { preemptOn = (jts.size() > 1 || termReq) ? 1 : 0; }

JT* curJT() {
    if (cur) return cur;
    JT* t = new JT(); t->st = JT::READY; t->osStarted = true; t->name = "main";
    jts.push_back(t); cur = mainJT = t;
    Obj* o = dummy(dummyThread, "java/lang/Thread"); o->jt = t; t->obj = o; o->s2 = "main"; o->tid = tidCtr++; t->daemon = false;
    return t;
}
void saveCtx(JT* t) { t->aBase = arenaBase; t->aTop = arenaTop; t->aEnd = arenaEnd; t->cs = std::move(cs); cs.clear(); t->depth = depth; t->noPre = noPreempt; }
void loadCtx(JT* t) { arenaBase = t->aBase; arenaTop = t->aTop; arenaEnd = t->aEnd; cs = std::move(t->cs); t->cs.clear(); depth = t->depth; noPreempt = t->noPre; }

bool jtReady(JT* t, int64_t now) {
    if (termReq && t == mainJT && t->st != JT::DEAD) return true;
    switch (t->st) {
        case JT::READY: return true;
        case JT::SLEEP: return t->interrupted || now >= t->wakeAt;
        case JT::MONWAIT: return !t->on->mown;
        case JT::WAIT: return t->notified || t->interrupted || (t->wakeAt && now >= t->wakeAt);
        case JT::PARK: return t->permit || t->interrupted || (t->wakeAt && now >= t->wakeAt);
        case JT::JOIN: return !t->on->jt || t->on->jt->st == JT::DEAD || t->interrupted || (t->wakeAt && now >= t->wakeAt);
        case JT::QUEUE: return !t->on->arr.empty() || t->interrupted || (t->wakeAt && now >= t->wakeAt);
        case JT::FUT: return t->on->mode != 0 || t->interrupted || (t->wakeAt && now >= t->wakeAt);
        default: return false;
    }
}
static const char* jtStName(int s) { static const char* N[] = {"NEW", "READY", "SLEEP", "MONWAIT", "WAIT", "PARK", "JOIN", "QUEUE", "FUT", "DEAD"}; return N[s]; }
void dumpThreads() {
    for (JT* t : jts) {
        fprintf(stderr, "    [thread] %s: %s%s\n", t->name.c_str(), jtStName(t->st), t->daemon ? " (daemon)" : "");
        const std::vector<Method*>& c = (t == cur) ? cs : t->cs;
        for (size_t i = c.size(), k = 0; i-- > 0 && k < 5; k++) fprintf(stderr, "        em %s.%s%s\n", c[i]->cls->name.c_str(), c[i]->name.c_str(), c[i]->desc.c_str());
    }
}
std::string curThreadName() { JT* t = curJT(); return t ? t->name : std::string("?"); }
// pega a próxima thread pronta (round-robin a partir de 'from', 'from' por último). nullptr = ninguém.
JT* pickNext(JT* from, int64_t now) {
    size_t n = jts.size(), si = 0; for (size_t i = 0; i < n; i++) if (jts[i] == from) si = i;
    for (size_t k = 1; k <= n; k++) { JT* t = jts[(si + k) % n]; if (t->osStarted && t->st != JT::DEAD && jtReady(t, now)) return t; }
    return nullptr;
}
int64_t earliestDeadline() { int64_t dl = 0; for (JT* t : jts) if (t->st != JT::READY && t->st != JT::DEAD && t->wakeAt && (!dl || t->wakeAt < dl)) dl = t->wakeAt; return dl; }

void checkTerm() {
    if (termReq && cur == mainJT) { if (termKind == 1) throw (int)termCode; throw VmError{termMsg}; }
}
void requestTerm(int kind, int code, const std::string& msg) { if (termReq) return; termReq = true; termKind = kind; termCode = code; termMsg = msg; updPreempt(); }

// A thread atual já ajustou seu estado (st/wakeAt/on). Cede o bastão até estar pronta de novo.
void schedule() {
    JT* me = curJT();
    std::unique_lock<std::mutex> lk(smx);
    bool warned = false;
    for (;;) {
        int64_t now = nowNs();
        JT* nx = pickNext(me, now);
        if (nx == me) break;
        if (nx) {
            saveCtx(me); cur = nx; nx->cv.notify_one();
            me->cv.wait(lk, [&] { return cur == me; });
            loadCtx(me); break;
        }
        int64_t dl = earliestDeadline();
        if (dl) { lk.unlock(); if (dl > now) std::this_thread::sleep_for(std::chrono::nanoseconds(std::min<int64_t>(dl - now, 1000000000000LL))); lk.lock(); continue; }
        if (!warned) { warned = true; fprintf(stderr, "[thread] impasse: nenhuma thread pode continuar (estados abaixo)\n"); dumpThreads(); fflush(stderr); }
        lk.unlock(); std::this_thread::sleep_for(std::chrono::milliseconds(200)); lk.lock();
    }
    lk.unlock();
    checkTerm();
}
void yieldNow() { JT* me = curJT(); me->st = JT::READY; schedule(); }
void maybePreempt() { if (noPreempt == 0 && initDepth == 0 && ++preCnt >= 3000) { preCnt = 0; yieldNow(); } }

// a thread terminou: tira da lista e passa o bastão
void exitHandoff(JT* me) {
    std::unique_lock<std::mutex> lk(smx);
    me->st = JT::DEAD;
    jts.erase(std::remove(jts.begin(), jts.end(), me), jts.end()); updPreempt();
    if (me->aBase) { free(me->aBase); me->aBase = nullptr; }
    for (;;) {
        int64_t now = nowNs();
        JT* nx = nullptr; { size_t n = jts.size(); for (size_t k = 0; k < n; k++) { JT* t = jts[k]; if (t->osStarted && jtReady(t, now)) { nx = t; break; } } }
        if (nx) { cur = nx; nx->cv.notify_one(); return; }
        int64_t dl = earliestDeadline();
        if (dl) { lk.unlock(); if (dl > now) std::this_thread::sleep_for(std::chrono::nanoseconds(std::min<int64_t>(dl - now, 1000000000000LL))); lk.lock(); continue; }
        lk.unlock(); std::this_thread::sleep_for(std::chrono::milliseconds(200)); lk.lock();
    }
}

// ---- chamar métodos Java de dentro do C++ (run(), call()...)
Value jinvoke(Obj* o, const std::string& name, const std::string& desc, std::vector<Value> args) {
    std::string key = name + desc;
    Method* m = o->cls ? findMethod(o->cls, key) : nullptr;
    std::vector<Value> a; a.push_back(VA(o)); for (auto& v : args) a.push_back(v);
    if (m && !m->code.empty()) return call(m, a);
    Ref r; r.cls = o->cls ? o->cls->name : std::string("java/lang/Object"); r.name = name; r.desc = desc; r.key = key; parseDesc(desc, r.args, r.ret);
    Value ret = defFor(r.ret);
    if (!natVirtual(o, r, a, ret)) ret = missing(r.cls + "." + name + desc, r.ret);
    return ret;
}
Value callTop(Method* m, std::vector<Value>& a) { noPreempt--; struct R { Vm* v; ~R() { v->noPreempt++; } } rr{this}; return call(m, a); }
// corpo de uma thread Java: run() da subclasse, ou do Runnable passado ao construtor
void runThreadObj(Obj* o) {
    Method* m = o->cls ? findMethod(o->cls, "run()V") : nullptr;
    if (m && !m->code.empty()) { std::vector<Value> a{VA(o)}; callTop(m, a); return; }
    if (o->target) {
        Method* rm = o->target->cls ? findMethod(o->target->cls, "run()V") : nullptr;
        if (rm && !rm->code.empty()) { std::vector<Value> a{VA(o->target)}; callTop(rm, a); return; }
        jinvoke(o->target, "run", "()V", {});
    }
}

struct ThrArg { Vm* vm; JT* t; };
static void* thrEntry(void* p) { ThrArg* a = (ThrArg*)p; Vm* vm = a->vm; JT* t = a->t; delete a; vm->threadMain(t); return nullptr; }
void threadMain(JT* me) {
    { std::unique_lock<std::mutex> lk(smx); me->cv.wait(lk, [&] { return cur == me; }); loadCtx(me); }
    try {
        if (me->body) me->body(); else runThreadObj(me->obj);
    } catch (ThrowEx& t) {
        Obj* h = me->obj ? me->obj->ev.a : nullptr; bool handled = false;
        if (h) { try { jinvoke(h, "uncaughtException", "(Ljava/lang/Thread;Ljava/lang/Throwable;)V", {VA(me->obj), VA(t.ex)}); handled = true; } catch (...) {} }
        if (!handled) {
            fflush(stdout);
            fprintf(stderr, "Exception in thread \"%s\" %s\n%s", me->name.c_str(), throwableStr(t.ex).c_str(), t.ex->trace.c_str());
            for (Obj* c = t.ex->cause; c; c = c->cause) fprintf(stderr, "Caused by: %s\n%s", throwableStr(c).c_str(), c->trace.c_str());
            fflush(stderr);
        }
    } catch (VmError& e) {
        fprintf(stderr, "\nErro fatal da mini-JVM na thread \"%s\": %s\n%s", me->name.c_str(), e.msg.c_str(), lastTrace.c_str()); fflush(stderr);
        requestTerm(2, 1, "thread \"" + me->name + "\": " + e.msg);
    } catch (int code) {
        requestTerm(1, code, "");
    } catch (...) {
        fprintf(stderr, "[thread] exceção C++ inesperada na thread \"%s\"\n", me->name.c_str()); fflush(stderr);
    }
    exitHandoff(me);
}
// cria e liga uma thread (corpo Java em 'o', ou 'body' em C++). Devolve o JT.
JT* spawnThread(Obj* o, std::function<void()> body, const std::string& name, bool daemon) {
    curJT();
    JT* t = new JT(); t->obj = o; t->name = name; t->daemon = daemon; t->body = std::move(body); t->st = JT::READY;
    size_t cap = (size_t)1 << 20;
    t->aBase = (Value*)malloc(cap * sizeof(Value)); if (!t->aBase) die("sem memória para a pilha da thread");
    t->aTop = t->aBase; t->aEnd = t->aBase + cap; t->depth = 0; t->noPre = 0;
    if (o) o->jt = t;
    { std::unique_lock<std::mutex> lk(smx); jts.push_back(t); t->osStarted = true; updPreempt(); }
    pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setstacksize(&at, (size_t)24 << 20); pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    pthread_t th; ThrArg* ar = new ThrArg{this, t};
    if (pthread_create(&th, &at, thrEntry, ar) != 0) {
        std::unique_lock<std::mutex> lk(smx); jts.erase(std::remove(jts.begin(), jts.end(), t), jts.end()); updPreempt();
        delete ar; free(t->aBase); t->aBase = nullptr; if (o) o->jt = nullptr;
        jthrow("java/lang/OutOfMemoryError", "unable to create native thread");
    }
    pthread_attr_destroy(&at);
    return t;
}

// ---- bloqueios
void throwInterrupted() { jthrow("java/lang/InterruptedException", ""); }
void jsleep(int64_t ns) {
    JT* me = curJT();
    if (me->interrupted) { me->interrupted = false; throwInterrupted(); }
    if (ns <= 0) { yieldNow(); return; }
    me->st = JT::SLEEP; me->wakeAt = deadlineAfter(ns); schedule();
    me->st = JT::READY; me->wakeAt = 0;
    if (me->interrupted) { me->interrupted = false; throwInterrupted(); }
}
void monEnter(Obj* o) {
    if (!o) jthrow("java/lang/NullPointerException", "");
    JT* me = cur ? cur : curJT();
    if (o->mown == me) { o->mcnt++; return; }
    while (o->mown) { me->st = JT::MONWAIT; me->on = o; schedule(); }
    me->st = JT::READY; me->on = nullptr; o->mown = me; o->mcnt = 1;
}
void monExit(Obj* o) {
    if (!o || !cur || o->mown != cur) return;
    if (--o->mcnt <= 0) { o->mown = nullptr; o->mcnt = 0; }
}
bool monTry(Obj* o) { JT* me = curJT(); if (!o->mown) { o->mown = me; o->mcnt = 1; return true; } if (o->mown == me) { o->mcnt++; return true; } return false; }
// espera em 'w' (Object.wait / Condition.await), soltando o monitor 'mon'. ms<=0 e ns<=0: sem prazo. Devolve true se foi acordada por notify.
bool waitOn(Obj* w, Obj* mon, int64_t ns) {
    JT* me = curJT();
    if (me->interrupted) { me->interrupted = false; throwInterrupted(); }
    int saved = 0; if (mon && mon->mown == me) { saved = mon->mcnt; mon->mown = nullptr; mon->mcnt = 0; }
    me->st = JT::WAIT; me->on = w; me->notified = false; me->waitSeq = ++waitSeq; me->wakeAt = ns > 0 ? deadlineAfter(ns) : 0;
    schedule();
    bool wasNotified = me->notified; bool intr = me->interrupted && !wasNotified;
    me->st = JT::READY; me->on = nullptr; me->wakeAt = 0; me->notified = false;
    if (saved) { while (mon->mown) { me->st = JT::MONWAIT; me->on = mon; schedule(); } me->st = JT::READY; me->on = nullptr; mon->mown = me; mon->mcnt = saved; }
    if (intr) { me->interrupted = false; throwInterrupted(); }
    return wasNotified;
}
void notifyOn(Obj* w, bool all) {
    JT* best = nullptr;
    for (JT* t : jts) if (t->st == JT::WAIT && t->on == w && !t->notified) {
        if (all) t->notified = true; else if (!best || t->waitSeq < best->waitSeq) best = t;
    }
    if (best) best->notified = true;
}
void joinThread(Obj* o, int64_t ns) {
    JT* me = curJT(); JT* t = o->jt;
    if (!t || t->st == JT::DEAD) return;
    if (me->interrupted) { me->interrupted = false; throwInterrupted(); }
    int64_t dl = ns > 0 ? deadlineAfter(ns) : 0;
    while (o->jt && o->jt->st != JT::DEAD) {
        me->st = JT::JOIN; me->on = o; me->wakeAt = dl; schedule();
        me->st = JT::READY; me->wakeAt = 0; me->on = nullptr;
        if (me->interrupted) { me->interrupted = false; throwInterrupted(); }
        if (dl && nowNs() >= dl) break;
    }
}
// espera a fila 'q' ter elemento (take / poll com prazo). Devolve false se estourou o prazo.
bool waitQueue(Obj* q, int64_t ns) {
    JT* me = curJT(); int64_t dl = ns > 0 ? deadlineAfter(ns) : 0;
    while (q->arr.empty()) {
        if (me->interrupted) { me->interrupted = false; throwInterrupted(); }
        if (dl && nowNs() >= dl) return false;
        me->st = JT::QUEUE; me->on = q; me->wakeAt = dl; schedule();
        me->st = JT::READY; me->wakeAt = 0; me->on = nullptr;
    }
    return true;
}
bool waitFuture(Obj* f, int64_t ns) {
    JT* me = curJT(); int64_t dl = ns > 0 ? deadlineAfter(ns) : 0;
    while (f->mode == 0) {
        if (me->interrupted) { me->interrupted = false; throwInterrupted(); }
        if (dl && nowNs() >= dl) return false;
        me->st = JT::FUT; me->on = f; me->wakeAt = dl; schedule();
        me->st = JT::READY; me->wakeAt = 0; me->on = nullptr;
    }
    return true;
}
void parkThread(int64_t ns) {
    JT* me = curJT();
    if (me->permit) { me->permit = false; return; }
    if (me->interrupted) return;
    me->st = JT::PARK; me->wakeAt = ns > 0 ? deadlineAfter(ns) : 0; schedule();
    me->st = JT::READY; me->wakeAt = 0; me->permit = false;
}

// ---- pool de executores (ExecutorService simples)
struct PoolData { int max = 1; int running = 0; std::vector<Obj*> q; bool shut = false; Obj* tf = nullptr; int started = 0; };
std::unordered_map<Obj*, PoolData> pools;
void runFutureTask(Obj* f) {   // executa a tarefa de um Future (Runnable ou Callable) guardando resultado ou exceção
    Obj* t = f->target;
    try {
        Value r = VA(nullptr);
        if (t) {
            if (f->bt == 'C') r = jinvoke(t, "call", "()Ljava/lang/Object;", {});
            else { jinvoke(t, "run", "()V", {}); r = f->bv; }
        }
        f->bv = r; f->mode = 1;
    } catch (ThrowEx& e) { f->cause = e.ex; f->mode = 2; }
}
void poolWorker(Obj* pool) {
    PoolData& pd = pools[pool];
    for (;;) {
        if (pd.q.empty()) break;
        Obj* f = pd.q.front(); pd.q.erase(pd.q.begin());
        runFutureTask(f);
    }
    pd.running--;
}
void poolSubmit(Obj* pool, Obj* f) {
    PoolData& pd = pools[pool];
    if (pd.shut) jthrow("java/util/concurrent/RejectedExecutionException", "executor shut down");
    pd.q.push_back(f);
    if (pd.running < pd.max) {
        pd.running++;
        std::string nm = "pool-" + std::to_string(++pd.started);
        Obj* tobj = nullptr;
        if (pd.tf) { try { Value v = jinvoke(pd.tf, "newThread", "(Ljava/lang/Runnable;)Ljava/lang/Thread;", {VA(nullptr)}); tobj = v.a; } catch (ThrowEx&) { tobj = nullptr; } }
        bool dm = true; if (tobj) { nm = tobj->s2.empty() ? nm : tobj->s2; dm = tobj->pos != 0; }
        spawnThread(tobj, [this, pool] { poolWorker(pool); }, nm, dm);
    }
}
Obj* newFuture(Obj* task, bool callable, const Value& res) {
    Obj* f = newObj(load("java/util/concurrent/FutureTask")); f->nk = N_CONC; f->s2 = "java/util/concurrent/Future"; f->target = task; f->bt = callable ? 'C' : 'R'; f->bv = res; f->mode = 0; return f;
}
// new ThreadPoolExecutor(core, max, keepAlive, unit, queue[, factory][, handler]) — o jogo (skins, texturas) cria o pool assim, sem Executors.*
void poolCtor(Obj* o, std::vector<Value>& a) {
    o->nk = N_CONC; o->s2 = "java/util/concurrent/ExecutorService"; PoolData& pd = pools[o];
    pd.max = (a.size() > 1 && a[1].t == TI) ? std::max(1, a[1].i) : 1;   // fila ilimitada: o Java só usa o núcleo (mín. 1)
    for (size_t i = 1; i < a.size(); i++) {
        Obj* x = a[i].t == TA ? a[i].a : nullptr; if (!x) continue;
        if ((x->nk == N_CONC && x->s2 == "java/util/concurrent/ThreadFactory") || (x->cls && findMethod(x->cls, "newThread(Ljava/lang/Runnable;)Ljava/lang/Thread;"))) pd.tf = x;
    }
}
Obj* newConc(const char* cls, const char* iface) { Obj* o = newObj(load(cls)); o->nk = N_CONC; o->s2 = iface; return o; }
bool isCallableObj(Obj* t) { return t && (t->nk == N_CONC ? t->s2 == "java/util/concurrent/Callable" : (t->cls && findMethod(t->cls, "call()Ljava/lang/Object;"))); }

void waitNonDaemon() {   // fim do main: como a JVM, espera as threads não-daemon
    if (!cur) return; JT* me = cur;
    for (;;) {
        bool any = false; for (JT* t : jts) if (t != me && !t->daemon && t->st != JT::DEAD) any = true;
        if (!any) break;
        me->st = JT::SLEEP; me->wakeAt = deadlineAfter(20000000LL); schedule(); me->st = JT::READY; me->wakeAt = 0;
    }
}
int fieldUpdSlot(Obj* u, Obj* target) {
    if (u->pos > 0) return u->pos - 1;
    Class* k = load(u->src ? u->src->s : target->cls->name);
    for (; k; k = k->super) { auto it = k->ownSlot.find(u->s); if (it != k->ownSlot.end()) { u->pos = it->second + 1; return it->second; } }
    auto it = target->cls->slot.find(u->s); if (it == target->cls->slot.end()) die("AtomicFieldUpdater: campo não encontrado: " + u->s);
    u->pos = it->second + 1; return it->second;
}

// métodos estáticos / de classes do JDK ligadas a concorrência e rede. true = tratou.
bool concStatic(const std::string& cls, const std::string& n, const std::string& d, std::vector<Value>& a, Value& ret) {
    auto B = [&](bool v) { ret = VI(v ? 1 : 0); return true; };
    if (cls == "javax/naming/spi/NamingManager" && n == "setInitialContextFactoryBuilder") return true;
    if (cls.compare(0, 5, "java/") != 0) return false;
    if (cls == "java/util/concurrent/Executors") {
        if (n == "defaultThreadFactory") { ret = VA(newConc("java/util/concurrent/Executors$DefaultThreadFactory", "java/util/concurrent/ThreadFactory")); return true; }
        if (n == "callable") { Obj* c = newConc("java/util/concurrent/Executors$RunnableAdapter", "java/util/concurrent/Callable"); c->target = a[0].a; c->bv = a.size() > 1 ? a[1] : VA(nullptr); ret = VA(c); return true; }
        if (n.compare(0, 3, "new") == 0) {
            Obj* p = newConc("java/util/concurrent/ThreadPoolExecutor", "java/util/concurrent/ExecutorService"); PoolData& pd = pools[p];
            pd.max = (n == "newCachedThreadPool") ? 64 : (n == "newSingleThreadExecutor" ? 1 : (n == "newWorkStealingPool" ? 4 : (a.size() > 0 && a[0].t == TI ? std::max(1, a[0].i) : 1)));
            for (auto& v : a) if (v.t == TA && v.a) pd.tf = v.a;
            ret = VA(p); return true;
        }
    }
    if (cls == "java/lang/Thread") {
        if (n == "sleep") { int64_t ms = a[0].j; if (ms < 0) jthrow("java/lang/IllegalArgumentException", "timeout value is negative"); int64_t ns = ms > 1000000000000LL ? INT64_MAX / 8 : ms * 1000000LL + (a.size() > 1 ? a[1].i : 0); jsleep(ns); return true; }
        if (n == "currentThread") { ret = VA(curJT()->obj); return true; }
        if (n == "yield") { yieldNow(); return true; }
        if (n == "interrupted") { JT* me = curJT(); bool f = me->interrupted; me->interrupted = false; return B(f); }
        if (n == "holdsLock") { return B(a[0].a && a[0].a->mown == curJT()); }
        if (n == "setDefaultUncaughtExceptionHandler" || n == "getDefaultUncaughtExceptionHandler") { if (n[0] == 'g') ret = VA(nullptr); return true; }
        if (n == "onSpinWait") { yieldNow(); return true; }
    }
    if (cls == "java/util/concurrent/locks/LockSupport") {
        if (n == "park" || n == "parkNanos") { parkThread(n == "parkNanos" ? a.back().j : 0); return true; }
        if (n == "parkUntil") { int64_t ms = a.back().j - (int64_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count(); parkThread(ms > 0 ? ms * 1000000LL : 1); return true; }
        if (n == "unpark") { if (a[0].a && a[0].a->jt) a[0].a->jt->permit = true; return true; }
    }
    if (cls == "java/util/concurrent/atomic/AtomicIntegerFieldUpdater" || cls == "java/util/concurrent/atomic/AtomicLongFieldUpdater" || cls == "java/util/concurrent/atomic/AtomicReferenceFieldUpdater") {
        if (n == "newUpdater") {
            Obj* u = newConc(cls.c_str(), cls.c_str()); u->src = a[0].a; u->s = a.back().a ? a.back().a->s : ""; ret = VA(u); return true;
        }
    }
    if (cls == "java/nio/channels/spi/SelectorProvider" && n == "provider") { ret = VA(newConc("java/nio/channels/spi/SelectorProvider", "java/nio/channels/spi/SelectorProvider")); return true; }
    if (cls == "java/nio/channels/Selector" && n == "open") { ret = VA(newConc("java/nio/channels/Selector", "java/nio/channels/Selector")); return true; }
    // ---- métodos de instância de classes JDK que chegam sem objeto nativo
    if (cls == "java/lang/Runtime" && n == "exec") jthrow("java/io/IOException", "Cannot run program: exec não suportado");
    if (cls == "java/net/ServerSocket" || cls == "java/net/Socket" || cls == "java/net/DatagramSocket") {
        if (n == "<init>" || n == "bind" || n == "setReuseAddress" || n == "close" || n == "setSoTimeout" || n == "setTcpNoDelay" || n == "setKeepAlive" || n == "setReceiveBufferSize" || n == "setSendBufferSize") return true;
        if (n == "isClosed" || n == "isBound") return B(n == "isBound");
        if (n == "getLocalPort") { ret = VI(0); return true; }
    }
    if (cls == "java/util/logging/LogRecord" && n.compare(0, 3, "set") == 0) return true;
    if (cls == "java/io/File" && n == "renameTo" && a.size() == 2 && a[0].a && a[1].a) { return B(rename(a[0].a->s.c_str(), a[1].a->s.c_str()) == 0); }
    if (cls == "java/lang/Class" && !a.empty() && a[0].a && a[0].a->nk == N_CLASS) {
        if (n == "getCanonicalName") { std::string s = a[0].a->s; for (auto& ch : s) if (ch == '/' || ch == '$') ch = '.'; ret = VA(newStr(s)); return true; }
        if (n == "getPackage") { std::string s = a[0].a->s; size_t p = s.rfind('/'); Obj* pk = newConc("java/lang/Package", "java/lang/Package"); pk->s = p == std::string::npos ? "" : s.substr(0, p); for (auto& ch : pk->s) if (ch == '/') ch = '.'; ret = VA(pk); return true; }
    }
    return false;
}

// métodos de instância dos objetos nk = N_CONC
bool concObj(Obj* o, const std::string& n, const std::string& d, std::vector<Value>& a, Value& ret) {
    auto B = [&](bool v) { ret = VI(v ? 1 : 0); return true; };
    Class* nc = o->cls; while (nc && !nc->native && nc->super) nc = nc->super;   // subclasse Java de lock do JDK
    const std::string& c = nc->name;
    if (n == "hashCode" && a.size() == 1) { ret = VI((int32_t)(((uintptr_t)o >> 4) & 0x7fffffff)); return true; }
    if (n == "equals" && a.size() == 2) return B(a[1].a == o);
    if (n == "toString" && a.size() == 1 && c == "java/lang/Package") { ret = VA(newStr("package " + o->s)); return true; }
    if (n == "toString" && a.size() == 1) { ret = VA(newStr(dotted(c) + "@" + std::to_string(((uintptr_t)o >> 4) & 0xffffff))); return true; }
    if (n == "getClass" && a.size() == 1) { ret = VA(classObj(c)); return true; }
    // ---- locks e conditions (o->target = lock dono, para Condition)
    if (c.compare(0, 27, "java/util/concurrent/locks/") == 0) {
        if (c == "java/util/concurrent/locks/Condition") {
            Obj* lk = o->target;
            if (n == "await" || n == "awaitUninterruptibly") {
                if (d == "(JLjava/util/concurrent/TimeUnit;)Z") { int64_t ns = tuConv(a[1].j, a[2].a->pos, 0); if (ns <= 0) return B(false); return B(waitOn(o, lk, ns)); }
                waitOn(o, lk, 0); return true;
            }
            if (n == "awaitNanos") { int64_t ns = a[1].j; if (ns <= 0) { ret = VJ(0); return true; } int64_t t0 = nowNs(); waitOn(o, lk, ns); int64_t left = ns - (nowNs() - t0); ret = VJ(left); return true; }
            if (n == "signal") { notifyOn(o, false); return true; }
            if (n == "signalAll") { notifyOn(o, true); return true; }
            return false;
        }
        if (n == "lock" || n == "lockInterruptibly") { monEnter(o); return true; }
        if (n == "unlock") { if (o->mown != curJT()) jthrow("java/lang/IllegalMonitorStateException", ""); monExit(o); return true; }
        if (n == "tryLock") {
            if (d == "()Z") return B(monTry(o));
            int64_t ns = tuConv(a[1].j, a[2].a->pos, 0); int64_t dl = deadlineAfter(ns);
            for (;;) { if (monTry(o)) return B(true); if (nowNs() >= dl) return B(false); jsleep(std::min<int64_t>(1000000, std::max<int64_t>(1, dl - nowNs()))); }
        }
        if (n == "newCondition") { Obj* cd = newConc("java/util/concurrent/locks/Condition", "java/util/concurrent/locks/Condition"); cd->target = o; ret = VA(cd); return true; }
        if (n == "readLock" || n == "writeLock") { ret = VA(o); return true; }
        if (n == "isHeldByCurrentThread" || n == "isWriteLockedByCurrentThread") return B(o->mown == curJT());
        if (n == "isLocked" || n == "isWriteLocked") return B(o->mown != nullptr);
        if (n == "getHoldCount" || n == "getWriteHoldCount") { ret = VI(o->mown == curJT() ? o->mcnt : 0); return true; }
        if (n == "hasQueuedThreads") { for (JT* t : jts) if (t->st == JT::MONWAIT && t->on == o) return B(true); return B(false); }
        if (n == "getQueueLength") { int k = 0; for (JT* t : jts) if (t->st == JT::MONWAIT && t->on == o) k++; ret = VI(k); return true; }
        if (n == "isFair") return B(false);
        return false;
    }
    if (c == "java/util/concurrent/Executors$DefaultThreadFactory") {
        if (n == "newThread") {
            Obj* t = newObj(load("java/lang/Thread")); t->target = a[1].a; t->s2 = "pool-1-thread-" + std::to_string(threadCounter++); t->tid = tidCtr++; ret = VA(t); return true;
        }
        return false;
    }
    if (c == "java/util/concurrent/Executors$RunnableAdapter") {
        if (n == "call") { if (o->target) jinvoke(o->target, "run", "()V", {}); ret = o->bv; return true; }
        return false;
    }
    if (c == "java/util/concurrent/ThreadPoolExecutor") {
        PoolData& pd = pools[o];
        if (n == "execute") { Obj* f = newFuture(a[1].a, false, VA(nullptr)); poolSubmit(o, f); return true; }
        if (n == "submit") {
            bool callable = isCallableObj(a[1].a) && d.find("Callable") != std::string::npos;
            Obj* f = newFuture(a[1].a, callable, a.size() > 2 ? a[2] : VA(nullptr)); poolSubmit(o, f); ret = VA(f); return true;
        }
        if (n == "shutdown") { pd.shut = true; return true; }
        if (n == "shutdownNow") { pd.shut = true; Obj* l = newList(); for (Obj* f : pd.q) l->arr.push_back(VA(f->target)); pd.q.clear(); ret = VA(l); return true; }
        if (n == "isShutdown") return B(pd.shut);
        if (n == "isTerminated") return B(pd.shut && pd.running == 0 && pd.q.empty());
        if (n == "awaitTermination") {
            int64_t ns = tuConv(a[1].j, a[2].a->pos, 0); int64_t dl = deadlineAfter(ns);
            while (!(pd.running == 0 && pd.q.empty())) { if (nowNs() >= dl) return B(false); jsleep(1000000); }
            return B(true);
        }
        if (n == "invokeAll") { Obj* l = newList(); for (auto& t : elems(a[1].a)) { Obj* f = newFuture(t.a, true, VA(nullptr)); poolSubmit(o, f); l->arr.push_back(VA(f)); } for (auto& f : l->arr) waitFuture(f.a, 0); ret = VA(l); return true; }
        if (n == "schedule") { Obj* f = newFuture(a[1].a, d.find("Callable") != std::string::npos, VA(nullptr)); poolSubmit(o, f); ret = VA(f); return true; }
        if (n == "getPoolSize" || n == "getActiveCount") { ret = VI(pd.running); return true; }
        return false;
    }
    if (c == "java/util/concurrent/FutureTask") {
        if (n == "get") {
            int64_t ns = 0; if (a.size() == 3) { ns = tuConv(a[1].j, a[2].a->pos, 0); if (ns <= 0) ns = 1; }
            if (!waitFuture(o, ns)) jthrow("java/util/concurrent/TimeoutException", "");
            if (o->mode == 2) { Obj* ex = makeEx("java/util/concurrent/ExecutionException", o->cause ? throwableStr(o->cause) : "", true); ex->cause = o->cause; throw ThrowEx{ex}; }
            if (o->mode == 3) jthrow("java/util/concurrent/CancellationException", "");
            ret = o->bv; return true;
        }
        if (n == "isDone") return B(o->mode != 0);
        if (n == "isCancelled") return B(o->mode == 3);
        if (n == "cancel") { if (o->mode == 0) { o->mode = 3; return B(true); } return B(false); }
        if (n == "run") { if (o->mode == 0) runFutureTask(o); return true; }
        return false;
    }
    if (c == "java/util/concurrent/atomic/AtomicIntegerFieldUpdater" || c == "java/util/concurrent/atomic/AtomicLongFieldUpdater" || c == "java/util/concurrent/atomic/AtomicReferenceFieldUpdater") {
        Obj* t = a.size() > 1 ? a[1].a : nullptr; if (!t) jthrow("java/lang/NullPointerException", "");
        Value& f = t->f[fieldUpdSlot(o, t)];
        bool isI = c[34] == 'I', isJ = c[34] == 'L';   // ...atomic/AtomicIntegerFieldUpdater: índice 34 = I/L/R
        auto get = [&]() -> int64_t { return isI ? (int64_t)f.i : f.j; };
        auto put = [&](int64_t v) { if (isI) { f.t = TI; f.i = (int32_t)v; } else { f.t = TJ; f.j = v; } };
        auto mk = [&](int64_t v) { ret = isI ? VI((int32_t)v) : VJ(v); return true; };
        if (!isI && !isJ) {   // referência
            if (n == "get") { ret = f; return true; }
            if (n == "set" || n == "lazySet") { f = a[2]; return true; }
            if (n == "compareAndSet" || n == "weakCompareAndSet") { if (f.a == a[2].a) { f = a[3]; return B(true); } return B(false); }
            if (n == "getAndSet") { ret = f; f = a[2]; return true; }
            return false;
        }
        if (n == "get") return mk(get());
        if (n == "set" || n == "lazySet") { put(isI ? (int64_t)a[2].i : a[2].j); return true; }
        if (n == "compareAndSet" || n == "weakCompareAndSet") { int64_t e = isI ? (int64_t)a[2].i : a[2].j, v = isI ? (int64_t)a[3].i : a[3].j; if (get() == e) { put(v); return B(true); } return B(false); }
        if (n == "getAndSet") { int64_t old = get(); put(isI ? (int64_t)a[2].i : a[2].j); return mk(old); }
        if (n == "getAndAdd") { int64_t old = get(); put(old + (isI ? (int64_t)a[2].i : a[2].j)); return mk(old); }
        if (n == "addAndGet") { put(get() + (isI ? (int64_t)a[2].i : a[2].j)); return mk(get()); }
        if (n == "incrementAndGet") { put(get() + 1); return mk(get()); }
        if (n == "decrementAndGet") { put(get() - 1); return mk(get()); }
        if (n == "getAndIncrement") { int64_t old = get(); put(old + 1); return mk(old); }
        if (n == "getAndDecrement") { int64_t old = get(); put(old - 1); return mk(old); }
        return false;
    }
    if (c == "java/nio/channels/spi/SelectorProvider") {
        if (n == "openSelector") { ret = VA(newConc("java/nio/channels/Selector", "java/nio/channels/Selector")); return true; }
        return false;
    }
    if (c == "java/nio/channels/Selector") {   // seletor "vazio": nunca há canais NIO de rede
        if (n == "select" || n == "selectNow") {
            int64_t ns = (n == "select" && a.size() > 1) ? a[1].j * 1000000LL : (n == "selectNow" ? -1 : 0);
            if (n == "select" && a.size() == 1) ns = 0;
            if (ns < 0) { ret = VI(0); return true; }
            if (!o->ro) { JT* me = curJT(); me->permit = false; o->jt = me; me->st = JT::PARK; me->wakeAt = ns ? deadlineAfter(ns) : 0; schedule(); me->st = JT::READY; me->wakeAt = 0; me->permit = false; o->jt = nullptr; }
            o->ro = false; ret = VI(0); return true;
        }
        if (n == "wakeup") { if (o->jt) o->jt->permit = true; else o->ro = true; return true; }   // acorda de verdade quem está em select()
        if (n == "selectedKeys" || n == "keys") { ret = VA(newSet()); return true; }
        if (n == "isOpen") return B(true);
        if (n == "close") return true;
        if (n == "provider") { ret = VA(newConc("java/nio/channels/spi/SelectorProvider", "java/nio/channels/spi/SelectorProvider")); return true; }
        return false;
    }
    if (c == "java/lang/Package") {
        if (n == "getName") { ret = VA(newStr(o->s)); return true; }
        if (n == "getImplementationVersion" || n == "getImplementationTitle" || n == "getImplementationVendor" || n == "getSpecificationVersion" || n == "getSpecificationTitle" || n == "getSpecificationVendor") { ret = VA(nullptr); return true; }
        return false;
    }
    return false;
}
