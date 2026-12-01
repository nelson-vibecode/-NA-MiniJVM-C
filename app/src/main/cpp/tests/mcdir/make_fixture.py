#!/usr/bin/env python3
"""Cria uma pasta .minecraft FALSA em <destino> para testar o modo "carregar .minecraft".
uso: make_fixture.py <destino> [jar_do_cliente_para_1.7.10]"""
import sys, os, json, zipfile
dst = sys.argv[1]; client = sys.argv[2] if len(sys.argv) > 2 else None
def empty_jar(path):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with zipfile.ZipFile(path, 'w') as z: z.writestr('META-INF/MANIFEST.MF', 'Manifest-Version: 1.0\n')
def put(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True); open(path, 'w').write(text)
L = dst + '/libraries/'
# --- 1.7.10: formato ANTIGO (name + rules + natives + minecraftArguments)
v1 = {"id": "1.7.10", "mainClass": "TestMc", "assets": "1.7.10",
      "minecraftArguments": "--username ${auth_player_name} --version ${version_name} --gameDir ${game_directory} --assetsDir ${assets_root} --assetIndex ${assets_index_name} --uuid ${auth_uuid} --accessToken ${auth_access_token} --userProperties ${user_properties} --userType ${user_type}",
      "libraries": [
        {"name": "com.google.guava:guava:15.0"},
        {"name": "com.google.code.gson:gson:2.2.4"},
        {"name": "org.lwjgl.lwjgl:lwjgl:2.9.1"},                       # LWJGL padrão: tem de ser ignorado
        {"name": "org.lwjgl.lwjgl:lwjgl-platform:2.9.1", "natives": {"linux": "natives-linux"}},
        {"name": "net.java.jinput:jinput:2.0.5"},
        {"name": "net.java.jinput:jinput-platform:2.0.5", "natives": {"linux": "natives-linux"}},
        {"name": "org.apache.logging.log4j:log4j-api:2.0-beta9"},
        {"name": "com.mojang:ausente:1.0"},                             # não existe em disco: vai para "ausentes"
        {"name": "ca.weblite:java-objc-bridge:1.0.0", "rules": [{"action": "allow", "os": {"name": "osx"}}]},   # só macOS
        {"name": "com.example:so-linux:1.0", "rules": [{"action": "allow"}, {"action": "disallow", "os": {"name": "windows"}}]},
      ]}
for p in ["com/google/guava/guava/15.0/guava-15.0.jar", "com/google/code/gson/gson/2.2.4/gson-2.2.4.jar",
          "org/lwjgl/lwjgl/lwjgl/2.9.1/lwjgl-2.9.1.jar", "net/java/jinput/jinput/2.0.5/jinput-2.0.5.jar",
          "org/apache/logging/log4j/log4j-api/2.0-beta9/log4j-api-2.0-beta9.jar", "com/example/so-linux/1.0/so-linux-1.0.jar",
          "ca/weblite/java-objc-bridge/1.0.0/java-objc-bridge-1.0.0.jar"]:
    empty_jar(L + p)
put(dst + '/versions/1.7.10/1.7.10.json', json.dumps(v1, indent=2))
if client: os.makedirs(dst + '/versions/1.7.10', exist_ok=True); open(dst + '/versions/1.7.10/1.7.10.jar', 'wb').write(open(client, 'rb').read())
else: empty_jar(dst + '/versions/1.7.10/1.7.10.jar')
put(dst + '/assets/indexes/1.7.10.json', '{"objects":{}}')
# --- 1.12.2: formato NOVO (downloads.artifact.path + arguments.game com regras)
v2 = {"id": "1.12.2", "mainClass": "net.minecraft.client.main.Main", "assetIndex": {"id": "1.12", "url": "x"},
      "arguments": {"game": ["--username", "${auth_player_name}", "--version", "${version_name}", "--gameDir", "${game_directory}",
                             "--assetsDir", "${assets_root}", "--assetIndex", "${assets_index_name}",
                             {"rules": [{"action": "allow", "features": {"is_demo_user": True}}], "value": "--demo"},
                             {"rules": [{"action": "allow", "features": {"has_custom_resolution": True}}], "value": ["--width", "${resolution_width}"]}]},
      "libraries": [
        {"name": "x:a:1", "downloads": {"artifact": {"path": "x/a/1/a-1.jar"}}},
        {"name": "org.lwjgl:lwjgl:3.3.1", "downloads": {"artifact": {"path": "org/lwjgl/lwjgl/3.3.1/lwjgl-3.3.1.jar"}}},
        {"name": "org.lwjgl:lwjgl:3.3.1:natives-linux", "downloads": {"artifact": {"path": "org/lwjgl/lwjgl/3.3.1/lwjgl-3.3.1-natives-linux.jar"}}},
        {"name": "x:so-natives:1", "downloads": {"classifiers": {"natives-linux": {"path": "x/so/1/so-1-natives-linux.jar"}}}},
        {"name": "x:b:2", "downloads": {"artifact": {"path": "x/b/2/b-2.jar"}}},
      ]}
for p in ["x/a/1/a-1.jar", "x/b/2/b-2.jar", "org/lwjgl/lwjgl/3.3.1/lwjgl-3.3.1.jar"]: empty_jar(L + p)
put(dst + '/versions/1.12.2/1.12.2.json', json.dumps(v2))
empty_jar(dst + '/versions/1.12.2/1.12.2.jar')
# --- filho com inheritsFrom (estilo Fabric/Forge): sem jar próprio, usa o da base
v3 = {"id": "filho", "inheritsFrom": "1.12.2", "mainClass": "outra.Main",
      "libraries": [{"name": "y:c:3", "downloads": {"artifact": {"path": "y/c/3/c-3.jar"}}}]}
empty_jar(L + "y/c/3/c-3.jar")
put(dst + '/versions/filho/filho.json', json.dumps(v3))
# --- versão quebrada
put(dst + '/versions/quebrada/quebrada.json', '{"id": "quebrada", ')
print("fixture em", dst)
