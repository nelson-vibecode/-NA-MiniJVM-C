# NA — Standalone C++ Mini-JVM & Native Block Engine for Android

> A lightweight, custom C++ bytecode interpreter, JDK implementation, and native 3D block engine designed to run **Minecraft Java Edition (Java 8)** natively on Android (`arm64-v8a`) **without requiring a pre-installed JRE**.

---

## 🚀 About the Project

**NA** is a native development and reverse-engineering project focused on running Minecraft Java Edition directly on ARM64 Android devices, bypassing the need for a traditional heavy mobile Java Virtual Machine (such as mobile OpenJDK). 

The system core is architected to efficiently interpret bytecode in C++, directly integrating with OpenGL graphics compatibility layers and specialized mobile support libraries.

---

## 🛠️ Tech Stack & Credits

This project combines code written from scratch with essential components adapted from reference mobile launchers:

* **Core JVM & Interpreter (C++17):** Built and optimized via AI-assisted engineering (**Claude C++ / Vibecode**). Responsible for bytecode parsing, memory management, and executing standard Java base classes.
* **JDK Implementation:** A custom layer simulating the Java APIs required for game bootstrapping.
* **Native 3D Block Engine:** A custom block engine optimized for voxel/sandbox world rendering in C++.
* **Gl4es (`libgl4es`):** Adapted from projects like **[PojavLauncher](https://github.com/PojavLauncherTeam/PojavLauncher)** and **[Mojo Launcher](https://github.com/MojoLauncher/MojoLauncher)**, providing OpenGL-to-OpenGL ES translation for mobile Android hardware.
* **LWJGL & Native Bindings:** Integration layers adapted from **[PojavLauncher](https://github.com/PojavLauncherTeam/PojavLauncher)** to handle input, audio, and graphics context in an ARM64 environment.

---

## 📱 Architecture & Requirements

* **Target Architecture:** `arm64-v8a` (64-bit ARM)
* **Build System:** CMake & Android NDK
* **Runtime Dependency:** No external JRE required on the Android device.

---

## 📦 Project Structure

```text
.
├── jvm/                # C++ Custom Mini-JVM & Bytecode Interpreter
├── engine/             # Native 3D Block Engine & Render Pipeline
├── third_party/        # Gl4es, LWJGL adaptations (Pojav/Mojo lineage)
├── CMakeLists.txt      # Build configuration for NDK
└── README.md
```

---

## ⚙️ Building from Source

To compile the project locally using AndroidIDE or the NDK via command line:

```bash
mkdir build
cd build
cmake -DCMAKE_TOOLCHAIN_FILE=$ANDROID_NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a \
      -DANDROID_PLATFORM=android-21 ..
make -j4
```

---

## 📋 Pre-Release Usage Guide

Welcome to the pre-release version of **NA**! Follow this step-by-step guide to set up your environment, import dependencies, configure your game files, and run Minecraft Java Edition natively on your Android device.

### 1. Download and Import LWJGL Dependencies (v2.9.4)
Download the essential LWJGL library files required for context mapping and JVM utilities.
* **Recommended Official Download Links:**
  * [Download lwjgl.jar (2.9.4)](https://mvnrepository.com/artifact/org.lwjgl.lwjgl/lwjgl/2.9.4-nightly-20150209)
  * [Download lwjgl_util.jar (2.9.4)](https://mvnrepository.com/artifact/org.lwjgl.lwjgl/lwjgl_util/2.9.4-nightly-20150209)
* Place the downloaded `.jar` files into your project's library directory (`third_party/` or your configured classpath directory).

### 2. Import Minecraft Libraries and Assets
Add your Minecraft Java Edition assets, version JSON files (Java 8 compatible), and the architecture-specific native libraries (`arm64-v8a`).
* Ensure you include the adapted native libraries (`libgl4es` and Pojav native bindings) in the application's native library/assets path.

### 3. Select your `.minecraft` Directory
Configure the directory path where your game data (`versions`, `assets`, `resourcepacks`) is stored on your Android device storage.
* Point the runtime execution directory to your default game root path (e.g., `/storage/emulated/0/games/com.mojang/.minecraft` or your custom environment path).

### 4. Run the JVM
With your dependencies mapped and directory configured, trigger the initialization process.
* Click the **"Executar JVM"** button in your UI or run the initialization script for the C++ executable.

### 5. Play! 👍
* Enjoy testing the native voxel engine and running **Minecraft Java Edition** directly on your Android device in pre-release mode!

---

## 📜 Acknowledgments

* Special thanks to the teams behind **[PojavLauncher](https://github.com/PojavLauncherTeam/PojavLauncher)** and **[Mojo Launcher](https://github.com/MojoLauncher/MojoLauncher)** for the graphics integration bases and libraries (`gl4es`/`LWJGL`) that made Android rendering support viable.
* Main development structured via **Vibecode (Claude C++)**.
