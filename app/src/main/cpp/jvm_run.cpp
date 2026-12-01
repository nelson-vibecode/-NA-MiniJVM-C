// libnajvm.so: roda um .jar de verdade, com o JRE do próprio app, usando o JLI_Launch
// (o mesmo ponto de entrada do comando `java`). Sem GL: só carrega e chama.
// Deve rodar num processo separado (:jar), porque o JLI_Launch toma conta do processo.
#include <jni.h>
#include <dlfcn.h>
#include <unistd.h>
#include <stdlib.h>
#include <stdio.h>
#include <sys/stat.h>
#include <android/log.h>
#include <string>
#include <vector>
#include "minijvm/minijvm.hpp"

#define TAG "najvm"
#define LOG(...) do { __android_log_print(ANDROID_LOG_INFO, TAG, __VA_ARGS__); \
                      fprintf(stderr, "[najvm] " __VA_ARGS__); fputc('\n', stderr); } while (0)

#if defined(__aarch64__)
#define ARCH "aarch64"
#else
#define ARCH "arm"
#endif

typedef int (*JLI_Launch_t)(int, char**, int, const char**, int, const char**,
                            const char*, const char*, const char*, const char*,
                            jboolean, jboolean, jboolean, jint);

static std::string toStr(JNIEnv* e, jstring s) {
    const char* c = e->GetStringUTFChars(s, nullptr);
    std::string r(c ? c : "");
    if (c) e->ReleaseStringUTFChars(s, c);
    return r;
}

static bool exists(const std::string& p) { struct stat st; return stat(p.c_str(), &st) == 0; }

// Primeiro caminho que existir (JRE 8 usa lib/<arch>/..., JRE 17/21 usam lib/...).
static std::string firstExisting(const std::string& home, const char* rel1, const char* rel2) {
    std::string a = home + "/" + rel1, b = home + "/" + rel2;
    return exists(a) ? a : (exists(b) ? b : "");
}

// Carrega as libs do JRE por caminho completo, na ordem de dependência, para o linker do
// Android achar tudo (ele não relê LD_LIBRARY_PATH depois que o processo começou).
static void preload(const std::string& home) {
    const char* names[][2] = {
        {"lib/server/libjvm.so",   "lib/" ARCH "/server/libjvm.so"},
        {"lib/libjava.so",         "lib/" ARCH "/libjava.so"},
        {"lib/libverify.so",       "lib/" ARCH "/libverify.so"},
        {"lib/libzip.so",          "lib/" ARCH "/libzip.so"},
        {"lib/libnet.so",          "lib/" ARCH "/libnet.so"},
        {"lib/libnio.so",          "lib/" ARCH "/libnio.so"},
    };
    for (auto& n : names) {
        std::string p = firstExisting(home, n[0], n[1]);
        if (p.empty()) continue;
        if (!dlopen(p.c_str(), RTLD_NOW | RTLD_GLOBAL)) LOG("preload falhou: %s (%s)", p.c_str(), dlerror());
    }
}

// args = argumentos do `java` SEM o "java" (ex.: ["-Xmx1g", "-jar", "/.../client.jar"]).
// Devolve o código de saída do programa Java (ou -1 se não conseguiu iniciar).
extern "C" JNIEXPORT jint JNICALL
Java_com_mynative_na_JvmRunner_nativeRun(JNIEnv* env, jclass, jstring jJreHome, jstring jWorkDir,
                                         jstring jLogFile, jobjectArray jArgs) {
    std::string home = toStr(env, jJreHome), work = toStr(env, jWorkDir), logf = toStr(env, jLogFile);

    std::vector<std::string> args = {"java"};
    bool hasHome = false;
    for (jsize i = 0, n = env->GetArrayLength(jArgs); i < n; i++) {
        args.push_back(toStr(env, (jstring)env->GetObjectArrayElement(jArgs, i)));
        if (args.back().rfind("-Djava.home=", 0) == 0) hasHome = true;
    }
    if (!hasHome) args.insert(args.begin() + 1, "-Djava.home=" + home);

    // stdout/stderr do Java vão para um arquivo (no logcat não aparece o System.out).
    if (!logf.empty()) { freopen(logf.c_str(), "w", stdout); freopen(logf.c_str(), "a", stderr); }
    setvbuf(stdout, nullptr, _IONBF, 0); setvbuf(stderr, nullptr, _IONBF, 0);

    chdir(work.c_str());
    setenv("JAVA_HOME", home.c_str(), 1);
    setenv("HOME", work.c_str(), 1);
    setenv("TMPDIR", work.c_str(), 1);

    preload(home);
    std::string jli = firstExisting(home, "lib/libjli.so", "lib/" ARCH "/jli/libjli.so");
    if (jli.empty()) jli = home + "/lib/jli/libjli.so";
    void* h = dlopen(jli.c_str(), RTLD_NOW | RTLD_GLOBAL);
    if (!h) { LOG("dlopen libjli falhou: %s", dlerror()); return -1; }
    auto launch = (JLI_Launch_t)dlsym(h, "JLI_Launch");
    if (!launch) { LOG("JLI_Launch não encontrado"); return -1; }

    std::vector<char*> argv;
    for (auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    LOG("JLI_Launch com %zu argumentos, JRE em %s", argv.size(), home.c_str());

    int rc = launch((int)argv.size(), argv.data(), 0, nullptr, 0, nullptr,
                    "1.8.0-internal", "1.8", "java", "openjdk",
                    JNI_FALSE, JNI_TRUE, JNI_FALSE, JNI_TRUE);
    LOG("Java terminou com código %d", rc);
    return rc;
}

// Mini-JVM própria (sem JRE): interpreta o jar em C++. mainClass pode ser vazio (usa o manifesto).
extern "C" JNIEXPORT jint JNICALL
Java_com_mynative_na_JvmRunner_nativeRunMini(JNIEnv* env, jclass, jstring jJar, jstring jWorkDir,
                                             jstring jLogFile, jstring jMain, jstring jLibs) {
    std::string jar = toStr(env, jJar), work = toStr(env, jWorkDir), logf = toStr(env, jLogFile), mainc = toStr(env, jMain), libs = toStr(env, jLibs);
    if (!logf.empty()) { freopen(logf.c_str(), "w", stdout); freopen(logf.c_str(), "a", stderr); }
    setvbuf(stdout, nullptr, _IONBF, 0); setvbuf(stderr, nullptr, _IONBF, 0);
    chdir(work.c_str());
    LOG("mini-JVM: %s", jar.c_str());
    int rc = minijvm_run_jar(jar.c_str(), mainc.c_str(), libs.c_str());
    LOG("mini-JVM terminou com código %d", rc);
    return rc;
}
