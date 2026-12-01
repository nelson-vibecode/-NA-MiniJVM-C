package com.mynative.na

import java.io.File

/** Ponte para libnajvm.so. Só chamar dentro do processo :jar (ver JarRunActivity). */
object JvmRunner {
    init { System.loadLibrary("najvm") }

    /** javaArgs = argumentos do `java` sem o "java". Bloqueia até o programa terminar. */
    @JvmStatic external fun nativeRun(jreHome: String, workDir: String, logFile: String,
                                      javaArgs: Array<String>): Int

    /** Mini-JVM em C++ (sem JRE). mainClass vazio = manifesto (ou net.minecraft.client.main.Main). libsDir = pasta com os .jar do classpath. */
    @JvmStatic external fun nativeRunMini(jarPath: String, workDir: String, logFile: String, mainClass: String, libsDir: String): Int

    /** Host de tela (EGL + gl4es). Chamar ANTES de nativeRunMini. w,h = resolução interna do jogo (tamanho fixo da SurfaceView). */
    @JvmStatic external fun nativeInitHost(libDir: String, w: Int, h: Int)
    /** Surface da SurfaceView (null = destruída). w,h = tamanho em pixels. */
    @JvmStatic external fun nativeSetSurface(surface: android.view.Surface?, w: Int, h: Int)
    /** Entrada: 10/11/12 = dedo desce/anda/sai (a=x, b=y, c=id); 1 = tecla GLFW (a=tecla, b=0/1/2); 2 = caractere (a=codepoint); 5 = rolagem. */
    @JvmStatic external fun nativeInput(type: Int, a: Int, b: Int, c: Int)
    /** Quantos quadros o jogo já apresentou na tela. */
    @JvmStatic external fun nativeFrames(): Long

    /** JRE que o app procura: filesDir/jre (pasta com lib/ e conf/ dentro). */
    fun libsDir(ctx: android.content.Context) = File(ctx.filesDir, "libs").apply { mkdirs() }

    fun jreHome(ctx: android.content.Context) = File(ctx.filesDir, "jre")
}
