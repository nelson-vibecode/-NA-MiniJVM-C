package com.mynative.na

import android.content.Context

/** Opções do jogo (menu Options). Guardadas em SharedPreferences e aplicadas ao motor em C++. */
object Settings {
    const val MIN_RENDER = 2
    const val MAX_RENDER = 10

    var renderDist = 6      // chunks
    var fov = 70            // graus
    var sens = 50           // 0..100 (50 = sensibilidade original)

    private const val PREFS = "voxel_settings"

    fun load(ctx: Context) {
        val p = ctx.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
        renderDist = p.getInt("renderDist", 6).coerceIn(MIN_RENDER, MAX_RENDER)
        fov = p.getInt("fov", 70).coerceIn(30, 110)
        sens = p.getInt("sens", 50).coerceIn(0, 100)
        push()
    }

    fun save(ctx: Context) {
        ctx.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit()
            .putInt("renderDist", renderDist)
            .putInt("fov", fov)
            .putInt("sens", sens)
            .apply()
    }

    /** Envia as opções ao motor. 50% = multiplicador 1,0; 0% = 0,25; 100% = 1,75. */
    fun push() {
        NativeLib.nativeSetSettings(renderDist, fov.toFloat(), 0.25f + 1.5f * sens / 100f)
    }
}
