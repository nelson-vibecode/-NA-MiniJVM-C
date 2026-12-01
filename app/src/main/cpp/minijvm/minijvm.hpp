#pragma once
// Mini-JVM em C++: lê um .jar, acha o Main-Class e interpreta o bytecode.
// As classes do JDK (String, StringBuilder, System.out, Math...) são escritas em C++ (natives).
// Devolve 0 se o programa terminou normalmente, 1 se houve erro/exceção não tratada.
// libsDir (opcional): pasta com outros .jar que entram no classpath (Guava, Gson, LWJGL...).
int minijvm_run_jar(const char* jarPath, const char* mainClassOrNull, const char* libsDir = nullptr);

// ---------------------------------------------------------------------------
// Host da janela (LWJGL/GLFW): quem fornece a tela, o contexto GL e os eventos de entrada.
// O Android implementa isto com EGL + SurfaceView; no PC existe um host "sem tela" para testes.
// ---------------------------------------------------------------------------
#include <cstdint>
struct NalInputEvent {
    int type;      // 1 tecla(a=tecla GLFW, b=0 solta/1 aperta/2 repete)  2 caractere(a=codepoint)
                   // 3 botão do mouse(a=0 esq/1 dir/2 meio, b=0/1)       4 cursor(a=x, b=y, pixels, origem no topo)
                   // 5 rolagem(a=passos, +1 = para cima)                 6 janela redimensionada(a=larg, b=alt)
                   // 7 foco(a=0/1)                                       8 pedido de fechar
    int a, b, c;
    int64_t nanos;
};
struct NalHost {
    virtual ~NalHost() {}
    virtual void screenSize(int* w, int* h) { *w = 1280; *h = 720; }
    virtual bool createWindow(int w, int h) { (void)w; (void)h; return true; }   // cria/redimensiona a janela + contexto
    virtual void destroyWindow() {}
    virtual void makeCurrent(bool on) { (void)on; }
    virtual void swapBuffers() {}
    virtual void swapInterval(int n) { (void)n; }
    virtual bool loadGL() { return true; }                                     // carrega a biblioteca GL (gl4es / GLES)
    virtual void* glProc(const char* name) { (void)name; return nullptr; }     // endereço de uma função GL
    virtual void setTitle(const char* t) { (void)t; }
    virtual void grabCursor(bool on) { (void)on; }
    virtual int pollEvents(NalInputEvent* out, int max) { (void)out; (void)max; return 0; }   // esvazia a fila de eventos
};
void minijvm_set_host(NalHost* host);     // sem chamar isto, usa o host sem tela (testes)
