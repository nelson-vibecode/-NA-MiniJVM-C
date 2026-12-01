// android_host.cpp — host de tela do Android para a mini-JVM (NalHost): EGL (do sistema) + SurfaceView + gl4es.
//
//  - A SurfaceView (Kotlin, JarRunActivity) entrega a Surface por JNI (nativeSetSurface); toques e teclas entram por nativeInput.
//  - O contexto EGL é GLES 2 criado pelo EGL do sistema, na thread da mini-JVM (a mesma que chama o GL).
//  - As funções GL que o LWJGL pede vêm do gl4es (libgl4es_114.so): ele traduz o OpenGL 1.x/2.1 do Minecraft 1.7.10 para GLES 2.
//    O eglXxx que o gl4es exporta só repassa para o EGL do sistema, por isso não é usado aqui.
#include <jni.h>
#include <dlfcn.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <android/log.h>
#include <android/native_window.h>
#include <android/native_window_jni.h>
#include <EGL/egl.h>
#include <mutex>
#include <condition_variable>
#include <vector>
#include <atomic>
#include <chrono>
#include <string>
#include "minijvm/minijvm.hpp"

#define TAG "najvm"
// Formata UMA vez e manda o mesmo texto para o logcat e para o stderr. Antes __VA_ARGS__ era avaliado duas
// vezes: em HLOG("...", eglGetError()) a 2a chamada sempre devolvia 0x3000 (EGL_SUCCESS), escondendo o erro real.
#define HLOG(...) do { char hl_[768]; snprintf(hl_, sizeof(hl_), __VA_ARGS__); \
                       __android_log_print(ANDROID_LOG_INFO, TAG, "%s", hl_); \
                       fprintf(stderr, "[tela] %s\n", hl_); } while (0)

namespace {

int64_t nowNanos() { timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec; }

struct AndroidHost;
AndroidHost* gHost = nullptr;

struct AndroidHost : NalHost {
    // ---- estado compartilhado com a thread da interface (JNI) ----
    std::mutex mu;
    std::condition_variable cv;
    ANativeWindow* win = nullptr;       // janela atual (nullptr = sem Surface)
    int winGen = 0;                     // aumenta a cada Surface nova
    int surfW = 854, surfH = 480;       // tamanho real da Surface
    int fixedW = 854, fixedH = 480;     // tamanho pedido à SurfaceView (setFixedSize)
    std::vector<NalInputEvent> queue;
    bool grab = false;
    // ponteiro virtual (cursor preso): soma só o deslocamento do dedo, para não dar saltos a cada toque novo
    int vx = 0, vy = 0, lastX = 0, lastY = 0; bool touching = false;
    int primaryId = -1, secondId = -1;
    std::atomic<long> frames{0};
    std::string libDir;

    // ---- só a thread do jogo ----
    EGLDisplay dpy = EGL_NO_DISPLAY; EGLConfig cfg = nullptr; EGLContext ctx = EGL_NO_CONTEXT; EGLSurface surf = EGL_NO_SURFACE;
    int surfGen = 0; bool current = false, glReady = false, announced = false;
    void* gl4es = nullptr;
    void* (*gl4esProc)(const char*) = nullptr;

    // ------------------------------------------------------------------ JNI (thread da interface)
    void setSurface(ANativeWindow* w, int sw, int sh) {
        std::lock_guard<std::mutex> g(mu);
        if (win) ANativeWindow_release(win);
        win = w; if (w) { winGen++; surfW = sw; surfH = sh; }
        announced = false;               // avisa o jogo do tamanho novo
        cv.notify_all();
    }
    void push(int type, int a, int b, int c = 0) {
        NalInputEvent e; e.type = type; e.a = a; e.b = b; e.c = c; e.nanos = nowNanos();
        if (queue.size() < 4096) queue.push_back(e);
    }
    // entrada de toque/teclado vinda do Kotlin. type: 10 down, 11 move, 12 up (a=x, b=y, c=id do dedo); 1 tecla; 2 caractere; 5 rolagem
    void input(int type, int a, int b, int c) {
        std::lock_guard<std::mutex> g(mu);
        if (type == 10) {                                   // dedo encostou
            if (primaryId < 0) {
                primaryId = c; lastX = a; lastY = b; touching = true;
                if (!grab) { vx = a; vy = b; }
                push(4, vx, vy); push(3, 0, 1);              // move até lá e aperta o botão esquerdo
            } else if (secondId < 0) {
                secondId = c; push(3, 1, 1);                 // segundo dedo = botão direito (usar/colocar)
            }
        } else if (type == 11) {                            // dedo andou
            if (c == primaryId) {
                if (grab) { vx += a - lastX; vy += b - lastY; } else { vx = a; vy = b; }
                lastX = a; lastY = b; push(4, vx, vy);
            }
        } else if (type == 12) {                            // dedo saiu
            if (c == primaryId) { push(3, 0, 0); primaryId = -1; touching = false;
                                  if (secondId >= 0) { push(3, 1, 0); secondId = -1; } }
            else if (c == secondId) { push(3, 1, 0); secondId = -1; }
        } else if (type == 1 || type == 2 || type == 5) {
            push(type, a, b, c);
        }
    }

    // ------------------------------------------------------------------ NalHost
    void screenSize(int* w, int* h) override { std::lock_guard<std::mutex> g(mu); *w = fixedW; *h = fixedH; }

    bool loadGL() override {
        if (glReady) return true;
        setenv("LIBGL_ES", "2", 1);            // GLES 2 por baixo
        setenv("LIBGL_GL", "21", 1);           // diz ao jogo que é OpenGL 2.1
        setenv("LIBGL_NOBANNER", "1", 1);
        setenv("LIBGL_GLES", "libGLESv2.so", 1);
        setenv("LIBGL_EGL", "libEGL.so", 1);
        gl4es = dlopen("libgl4es_114.so", RTLD_NOW | RTLD_LOCAL);
        if (!gl4es && !libDir.empty()) gl4es = dlopen((libDir + "/libgl4es_114.so").c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!gl4es) { HLOG("gl4es: dlopen falhou: %s", dlerror()); return false; }
        auto setProc = (void (*)(void*))dlsym(gl4es, "set_getprocaddress");
        if (setProc) setProc((void*)eglGetProcAddress);
        auto setFb = (void (*)(void*))dlsym(gl4es, "set_getmainfbsize");
        if (setFb) setFb((void*)&AndroidHost::mainFbSize);
        gl4esProc = (void* (*)(const char*))dlsym(gl4es, "gl4es_GetProcAddress");
        if (!gl4esProc) gl4esProc = (void* (*)(const char*))dlsym(gl4es, "gl4es_glXGetProcAddress");
        if (!gl4esProc) { HLOG("gl4es: sem GetProcAddress"); return false; }
        glReady = true; HLOG("gl4es carregado"); return true;
    }
    static void mainFbSize(int* w, int* h) { if (gHost) { std::lock_guard<std::mutex> g(gHost->mu); *w = gHost->surfW; *h = gHost->surfH; } }

    void* glProc(const char* name) override {
        if (!name) return nullptr;
        if (!glReady && !loadGL()) return nullptr;
        // o gl4es exporta cada função GL com o próprio nome (glAccum, glBegin...): dlsym é o caminho mais direto;
        // a tabela do gl4es_GetProcAddress (nomes de extensão, aliases) fica de reserva
        void* p = dlsym(gl4es, name);
        if (!p) p = gl4esProc(name);
        if (!p) { static int shown = 0; if (shown < 60) { shown++; HLOG("gl4es sem a função: %s", name); } }
        return p;
    }

    bool initEgl() {
        if (dpy != EGL_NO_DISPLAY) return true;
        dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if (dpy == EGL_NO_DISPLAY || !eglInitialize(dpy, nullptr, nullptr)) { HLOG("EGL: eglInitialize falhou (0x%x)", eglGetError()); dpy = EGL_NO_DISPLAY; return false; }
        eglBindAPI(EGL_OPENGL_ES_API);
        const EGLint base[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8};
        EGLint n = 0; bool ok = false;
        for (int t = 0; t < 2 && !ok; t++) {      // 1ª: profundidade 24 + stencil 8; 2ª: profundidade 16
            std::vector<EGLint> attr(base, base + 10);
            attr.push_back(EGL_DEPTH_SIZE); attr.push_back(t == 0 ? 24 : 16);
            if (t == 0) { attr.push_back(EGL_STENCIL_SIZE); attr.push_back(8); }
            attr.push_back(EGL_NONE);
            ok = eglChooseConfig(dpy, attr.data(), &cfg, 1, &n) && n > 0;
        }
        if (!ok) { HLOG("EGL: nenhuma configuração serve (0x%x)", eglGetError()); return false; }
        const EGLint ca[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
        ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ca);
        if (ctx == EGL_NO_CONTEXT) { HLOG("EGL: eglCreateContext falhou (0x%x)", eglGetError()); return false; }
        return true;
    }

    // (re)cria a EGLSurface quando a janela mudou; espera a Surface existir
    bool ensureSurface(int waitMs) {
        ANativeWindow* w = nullptr; int gen = 0;
        {
            std::unique_lock<std::mutex> lk(mu);
            cv.wait_for(lk, std::chrono::milliseconds(waitMs), [&] { return win != nullptr; });
            w = win; gen = winGen;
        }
        if (!w) return false;
        if (surf != EGL_NO_SURFACE && gen == surfGen) return true;
        if (!initEgl()) return false;
        if (surf != EGL_NO_SURFACE) { eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT); eglDestroySurface(dpy, surf); surf = EGL_NO_SURFACE; current = false; }
        surf = eglCreateWindowSurface(dpy, cfg, (EGLNativeWindowType)w, nullptr);
        if (surf == EGL_NO_SURFACE) { HLOG("EGL: eglCreateWindowSurface falhou (0x%x)", eglGetError()); return false; }
        surfGen = gen; return true;
    }

    bool createWindow(int, int) override {
        if (!ensureSurface(20000)) { HLOG("sem Surface (a SurfaceView não ficou pronta)"); return false; }
        return true;
    }
    void destroyWindow() override { makeCurrent(false); }

    void makeCurrent(bool on) override {
        if (dpy == EGL_NO_DISPLAY) return;
        if (!on) { if (current) eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT); current = false; return; }
        if (!ensureSurface(20000)) return;
        if (!eglMakeCurrent(dpy, surf, surf, ctx)) { HLOG("EGL: eglMakeCurrent falhou (0x%x)", eglGetError()); return; }
        if (!current) {
            current = true;
            if (!glReady) loadGL();
            // mostra o que o gl4es/GPU anunciam (ajuda a achar problemas no log)
            auto gs = glProc("glGetString");
            if (gs) { auto f = (const unsigned char* (*)(unsigned))gs;
                      const char* v = (const char*)f(0x1F02); const char* r = (const char*)f(0x1F01);
                      HLOG("GL (gl4es): versão=%s renderizador=%s", v ? v : "?", r ? r : "?"); }
        }
    }

    void swapBuffers() override {
        if (dpy == EGL_NO_DISPLAY || surf == EGL_NO_SURFACE) return;
        {   // Surface nova (app voltou do segundo plano etc.): recria e continua
            int gen; { std::lock_guard<std::mutex> g(mu); gen = winGen; }
            if (gen != surfGen) { bool was = current; if (ensureSurface(2000) && was) { current = false; makeCurrent(true); } return; }
        }
        if (!eglSwapBuffers(dpy, surf)) {
            EGLint e = eglGetError();
            if (e == EGL_BAD_SURFACE || e == EGL_BAD_NATIVE_WINDOW) { /* Surface morreu; espera a próxima */ }
            else HLOG("EGL: eglSwapBuffers falhou (0x%x)", e);
        }
        long f = ++frames; if (f == 1) HLOG("primeiro quadro apresentado");
    }
    void swapInterval(int n) override { if (dpy != EGL_NO_DISPLAY) eglSwapInterval(dpy, n < 0 ? 0 : n); }
    void setTitle(const char*) override {}
    void grabCursor(bool on) override { std::lock_guard<std::mutex> g(mu); grab = on; }

    int pollEvents(NalInputEvent* out, int max) override {
        std::lock_guard<std::mutex> g(mu);
        int n = 0;
        if (!announced && win && max >= 2) {            // diz ao jogo o tamanho real da Surface e que a janela tem foco
            out[n].type = 6; out[n].a = surfW; out[n].b = surfH; out[n].c = 0; out[n].nanos = nowNanos(); n++;
            out[n].type = 7; out[n].a = 1; out[n].b = 0; out[n].c = 0; out[n].nanos = nowNanos(); n++;
            announced = true;
        }
        size_t i = 0;
        while (i < queue.size() && n < max) out[n++] = queue[i++];
        queue.erase(queue.begin(), queue.begin() + (long)i);
        return n;
    }
};

} // namespace

extern "C" {

// libDir = pasta das .so do app; w,h = tamanho fixo que a SurfaceView vai usar (resolução interna do jogo)
JNIEXPORT void JNICALL Java_com_mynative_na_JvmRunner_nativeInitHost(JNIEnv* env, jclass, jstring jLibDir, jint w, jint h) {
    if (!gHost) gHost = new AndroidHost();
    const char* c = env->GetStringUTFChars(jLibDir, nullptr);
    { std::lock_guard<std::mutex> g(gHost->mu); gHost->libDir = c ? c : ""; gHost->fixedW = w; gHost->fixedH = h; if (!gHost->win) { gHost->surfW = w; gHost->surfH = h; } }
    if (c) env->ReleaseStringUTFChars(jLibDir, c);
    minijvm_set_host(gHost);
}

// surface == null: a Surface foi destruída
JNIEXPORT void JNICALL Java_com_mynative_na_JvmRunner_nativeSetSurface(JNIEnv* env, jclass, jobject surface, jint w, jint h) {
    if (!gHost) gHost = new AndroidHost();
    ANativeWindow* win = surface ? ANativeWindow_fromSurface(env, surface) : nullptr;
    gHost->setSurface(win, w, h);
}

JNIEXPORT void JNICALL Java_com_mynative_na_JvmRunner_nativeInput(JNIEnv*, jclass, jint type, jint a, jint b, jint c) {
    if (gHost) gHost->input(type, a, b, c);
}

JNIEXPORT jlong JNICALL Java_com_mynative_na_JvmRunner_nativeFrames(JNIEnv*, jclass) { return gHost ? (jlong)gHost->frames.load() : 0; }

}
