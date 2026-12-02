# NA — Standalone C++ Mini-JVM & Native Block Engine for Android

> **Status: Abandonado.** Este projeto foi descontinuado. O desenvolvimento interrompeu quando o client morreu ao tentar carregar chunks em um mundo normal. Entre os principais problemas estavam o aumento contínuo de memória — cerca de 1,58 GB e mais de 440 mil objetos em um dos registros — e a ausência de coletor de lixo e JIT na mini-JVM.

> A lightweight, custom C++ bytecode interpreter, JDK implementation, and native 3D block engine designed to run **Minecraft Java Edition (Java 8)** natively on Android (`arm64-v8a`) **without requiring a traditional JRE**.

> The repository remains available as an experimental archive; there is no active development or support.

---

## 🚀 About the Project

**NA** was a native development and reverse-engineering project focused on running Minecraft Java Edition directly on ARM64 Android devices, bypassing the need for a traditional heavy mobile Java Virtual Machine (JVM).

The system core was architected to interpret bytecode in C++ and integrate it directly with OpenGL compatibility layers and specialized mobile support libraries.

---

## 🛠️ Tech Stack & Credits

This project combines code written from scratch with essential components adapted from reference mobile launchers:

* **Core JVM & Interpreter (C++17):** Custom bytecode interpreter with Java 8-oriented JDK stubs, memory management, and standard API implementations.
* **JDK Implementation:** Custom native layer for APIs required during game bootstrapping.
* **Native 3D Block Engine:** C++ voxel and sandbox world renderer.
* **Gl4es (`libgl4es`):** Adapted from projects such as PojavLauncher and MojoLauncher.
* **LWJGL & Native Bindings:** Input, audio, and graphics integration adapted for ARM64 Android.

---

## 📱 Architecture & Requirements

* **Target Architecture:** `arm64-v8a` (64-bit ARM)
* **Build System:** Gradle, CMake and Android NDK
* **Runtime Dependency:** No external JRE required
* **Status:** Experimental and abandoned

---

## 📦 Project Structure

```text
.
├── app/src/main/kotlin/com/mynative/na/   Android UI and JNI integration
├── app/src/main/cpp/minijvm/             Custom C++ mini-JVM
├── app/src/main/cpp/game/                Native voxel block engine
├── app/src/main/cpp/tests/               Native C++ tests
├── tests-jvm/                            Mini-JVM Java test programs
├── gradle/                               Gradle configuration
└── README.md
```

---

## ⚠️ Known Experimental Limitations

* No garbage collector: Java objects were retained in `Vm::heap`, causing continuous memory growth.
* No JIT compiler: bytecode execution remained interpreter-only.
* Memory pressure and process termination while loading normal-world chunks.
* Partial Java/JDK compatibility.
* OpenAL and LWJGL audio integration remained incomplete.
* LWJGL/GL function coverage was incomplete on gl4es.
* The integrated server, networking, threads, reflection, and world loading were only partially compatible.

---

## ⚙️ Building from Source

The project may no longer build or run correctly. Use the existing Gradle/Android configuration at your own risk:

```bash
./gradlew :app:assembleDebug
```

---

## 📜 Acknowledgments

* PojavLauncher and MojoLauncher teams for graphics and launcher research references.
* Development originally structured via Vibecode.
