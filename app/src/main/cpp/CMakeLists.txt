cmake_minimum_required(VERSION 3.22.1)

project("na")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ---------------------------------------------------------------------------
# libmyapplication.so: motor de blocos (estilo Minecraft legacy) em C++ + OpenGL ES 3.
# NativeLib.kt carrega esta biblioteca pelo nome. As texturas chegam do client.jar
# (AtlasBuilder.kt monta o atlas e entrega os pixels em nativeInit).
# net/ e tools/ nao entram no APK (so o cliente de rede de teste, em dev).
# ---------------------------------------------------------------------------
add_library(myapplication SHARED
        native-lib.cpp
        game/World.cpp)
target_compile_options(myapplication PRIVATE -O2 -Wall)
target_link_libraries(myapplication GLESv3 android log)

# libnajvm.so: mini-JVM própria em C++ (minijvm/, sem JRE) + caminho opcional com JRE (JLI_Launch). Sem GL; processo :jar.
add_library(najvm SHARED jvm_run.cpp android_host.cpp minijvm/minijvm.cpp)
target_compile_options(najvm PRIVATE -O2 -Wall)
# android_host.cpp: tela do jogo (EGL do sistema + SurfaceView); o OpenGL do Minecraft vem do libgl4es_114.so (jniLibs)
target_link_libraries(najvm dl android log z EGL)
