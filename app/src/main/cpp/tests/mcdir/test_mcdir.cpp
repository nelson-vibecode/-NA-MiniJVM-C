// Teste do resolvedor da pasta .minecraft:  g++ -std=c++17 -I. -o test_mcdir tests/mcdir/test_mcdir.cpp && ./test_mcdir <pasta_falsa>
#include "minijvm/mcdir.inc"
#include <cstdio>
static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FALHOU: %s (linha %d)\n", #c, __LINE__); fails++; } } while (0)
static bool has(const std::vector<std::string>& v, const std::string& end) { for (auto& s : v) if (s.size() >= end.size() && s.compare(s.size() - end.size(), end.size(), end) == 0) return true; return false; }
int main(int argc, char** argv) {
    std::string mc = argv[1];
    mcdir::Launch L;
    // 1.7.10 (formato antigo)
    CHECK(mcdir::resolve(mc, "1.7.10", "/g/mc", L));
    CHECK(L.mainClass == "TestMc");
    CHECK(L.assetIndex == "1.7.10");
    CHECK(L.assetsDir == mc + "/assets");
    CHECK(L.jarPath == mc + "/versions/1.7.10/1.7.10.jar");
    CHECK(has(L.cp, "guava-15.0.jar") && has(L.cp, "gson-2.2.4.jar") && has(L.cp, "jinput-2.0.5.jar") && has(L.cp, "log4j-api-2.0-beta9.jar") && has(L.cp, "so-linux-1.0.jar"));
    CHECK(!has(L.cp, "lwjgl-2.9.1.jar"));                 // LWJGL padrão fica de fora
    CHECK(!has(L.cp, "java-objc-bridge-1.0.0.jar"));      // regra só-macOS
    CHECK(L.cp.size() == 5);
    CHECK(L.missing.size() == 1 && has(L.missing, "ausente-1.0.jar"));
    CHECK(L.cp[0].find("guava-15.0.jar") != std::string::npos);   // ordem do JSON
    CHECK(L.args.find("--gameDir /g/mc ") != std::string::npos);
    CHECK(L.args.find("--assetsDir " + mc + "/assets --assetIndex 1.7.10 ") != std::string::npos);
    CHECK(L.args.find("--version 1.7.10") != std::string::npos && L.args.find("--userProperties {}") != std::string::npos);
    CHECK(L.args.find("${") == std::string::npos);
    printf("1.7.10 -> args: %s\n", L.args.c_str());
    // 1.12.2 (formato novo)
    mcdir::Launch M;
    CHECK(mcdir::resolve(mc, "1.12.2", "/g/mc", M));
    CHECK(M.mainClass == "net.minecraft.client.main.Main");
    CHECK(M.assetIndex == "1.12");
    CHECK(M.cp.size() == 2 && has(M.cp, "a-1.jar") && has(M.cp, "b-2.jar"));
    CHECK(M.args.find("--demo") == std::string::npos && M.args.find("--width") == std::string::npos);   // regras com "features" não valem
    CHECK(M.args.find("--assetIndex 1.12") != std::string::npos);
    // filho (inheritsFrom)
    mcdir::Launch F;
    CHECK(mcdir::resolve(mc, "filho", "/g/mc", F));
    CHECK(F.mainClass == "outra.Main");
    CHECK(F.jarPath == mc + "/versions/1.12.2/1.12.2.jar");
    CHECK(F.cp.size() == 3 && has(F.cp, "c-3.jar") && F.cp[0].find("c-3.jar") != std::string::npos);   // filho primeiro, depois a base
    CHECK(F.assetIndex == "1.12");
    // erros
    mcdir::Launch Q; CHECK(!mcdir::resolve(mc, "quebrada", "/g", Q) && !Q.err.empty());
    mcdir::Launch N; CHECK(!mcdir::resolve(mc, "naoexiste", "/g", N) && !N.err.empty());
    mcdir::Launch E; CHECK(!mcdir::resolve("/nao/existe", "1.7.10", "/g", E));
    // JSON: escapes, \u, números, aninhamento
    { mcdir::J j; std::string t = "{\"a\":\"x\\u00e9\\n\\\"q\\\"\",\"n\":-1.5e2,\"l\":[1,2,{\"z\":null}],\"b\":true}"; size_t i = 0;
      CHECK(mcdir::parseValue(t, i, j, 0)); CHECK(*j.str("a") == "x\xc3\xa9\n\"q\""); CHECK(j.get("n")->d == -150.0); CHECK(j.get("l")->a.size() == 3); CHECK(j.get("b")->b); }
    { mcdir::J j; std::string t = "{\"a\":"; size_t i = 0; CHECK(!mcdir::parseValue(t, i, j, 0)); }
    // mc.cfg
    { FILE* f = fopen("/tmp/_mc.cfg", "w"); fputs("dir=/storage/emulated/0/.minecraft/\nversion=1.7.10\n", f); fclose(f);
      std::string d, v; CHECK(mcdir::readCfg("/tmp/_mc.cfg", d, v)); CHECK(d == "/storage/emulated/0/.minecraft" && v == "1.7.10"); CHECK(!mcdir::readCfg("/tmp/nao_existe.cfg", d, v)); }
    if (fails == 0) printf("PASSARAM (0 falhas)\n"); else printf("%d falha(s)\n", fails);
    return fails ? 1 : 0;
}
