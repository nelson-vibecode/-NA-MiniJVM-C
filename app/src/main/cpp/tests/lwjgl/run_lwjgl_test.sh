#!/bin/bash
# Roda as classes REAIS do LWJGL (lwjgl.jar do MojoLauncher, GLFW) na mini-JVM, no PC, com o host sem tela.
# uso: ./run_lwjgl_test.sh /caminho/NA/app/src/main/cpp /caminho/lwjgl.jar /caminho/lwjgl_util.jar
CPP=$1; LW=$2; LU=$3; W=/tmp/minijvm_lwjgl; rm -rf $W; mkdir -p $W/libs $W/out
cp "$LW" $W/libs/lwjgl.jar; cp "$LU" $W/libs/lwjgl_util.jar
g++ -std=c++17 -O2 -I"$CPP" "$CPP/tests/mini_main.cpp" "$CPP/minijvm/minijvm.cpp" -lz -o $W/t || exit 1
java -m jdk.compiler/com.sun.tools.javac.Main -source 8 -target 8 -cp $W/libs/lwjgl.jar -d $W/out "$(dirname "$0")/TestDisplay.java" 2>&1 | grep -v "warning\|JAVA_TOOL\|warn"
python3 - <<PY
import zipfile, glob, os
os.chdir("$W/out")
with zipfile.ZipFile("$W/td.jar", "w", zipfile.ZIP_DEFLATED) as z:
    z.writestr("META-INF/MANIFEST.MF", "Manifest-Version: 1.0\r\nMain-Class: TestDisplay\r\n\r\n")
    for f in glob.glob("*.class"): z.write(f)
PY
NAL_TEST_EVENTS=1 $W/t $W/td.jar "" $W/libs 2>&1 | grep -v "^\[minijvm\] lib"
