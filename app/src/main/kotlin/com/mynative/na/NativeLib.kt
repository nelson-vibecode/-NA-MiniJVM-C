package com.mynative.na

/** Ponte JNI para o motor C++ (libmyapplication.so). */
object NativeLib {
    init { System.loadLibrary("myapplication") }

    external fun nativeInit(atlas: IntArray, size: Int)
    external fun nativeResize(w: Int, h: Int)
    external fun nativeFrame()
    external fun nativeSetMove(x: Float, y: Float)
    external fun nativeLook(dx: Float, dy: Float)
    external fun nativeJump(down: Boolean)
    external fun nativeSneak(on: Boolean)
    external fun nativeSprint(on: Boolean)
    external fun nativeSetBlock(id: Int)
    external fun nativeBreak()
    external fun nativePlace()
    external fun nativeCycleBlock(): Int
    external fun nativeSelected(): Int

    // --- Inventário / hotbar (0..8 = hotbar, 9..35 = principal; 0 = vazio) --------
    external fun nativeSelectSlot(i: Int)
    external fun nativeGetSlot(): Int
    external fun nativeGetItem(i: Int): Int
    external fun nativeSetItem(i: Int, id: Int)

    // --- Persistência ------------------------------------------------------
    /** Cria um mundo novo com a seed dada (menu > Novo mundo). */
    external fun nativeNewWorld(seed: Int): Boolean

    /** Grava os chunks carregados no arquivo. */
    external fun nativeSaveWorld(path: String): Boolean

    /** Carrega um mundo salvo, substituindo o estado atual. */
    external fun nativeLoadWorld(path: String): Boolean

    /** [x, y, z, yaw, pitch, vida] do jogador. */
    external fun nativePlayerPos(): FloatArray

    external fun nativeSetPlayerPos(x: Float, y: Float, z: Float, yaw: Float, pitch: Float)

    // --- Vida, água e opções ---------------------------------------------------------
    /** Vida em meios-corações (1..20). Chamar depois de nativeSetPlayerPos. */
    external fun nativeSetHealth(hp: Int)

    /** Distância de visão (chunks), campo de visão (graus) e multiplicador de sensibilidade. */
    external fun nativeSetSettings(renderDist: Int, fov: Float, sens: Float)

    /** [vida, ar (0..300), flash de dano (0..10), debaixo de água (0/1), morto (0/1)]. */
    external fun nativeGetStatus(): IntArray

    /** Pede para renascer (vida cheia, ponto inicial) na próxima moldura. */
    external fun nativeRespawn()
}
