package com.mynative.na

import android.graphics.Bitmap
import android.graphics.Color

/**
 * Monta o atlas 4x4 (tiles de 16px = 64x64) a partir de um client.jar.
 * Cada tile tem uma lista de nomes: o primeiro é o das versões antigas (até 1.12),
 * o segundo o das novas (1.13+). Tiles em falta são gerados por código.
 * A ordem dos tiles tem de bater com World.cpp.
 */
object AtlasBuilder {
    const val TILE = 16
    const val SIZE = TILE * 4

    // Cores de reserva se o colormap não puder ser lido
    private const val GRASS_FALLBACK = 0x7CBD6B
    private const val LEAF_FALLBACK = 0x48B518

    private enum class Tint { NONE, GRASS, FOLIAGE, WATER }

    /**
     * tintBase: pinta a textura base (relva de cima, folhas).
     * O lado da relva já vem colorido; só o overlay é pintado.
     */
    private class Spec(
        val names: List<String>, val fallback: Int,
        val tint: Tint = Tint.NONE, val tintBase: Boolean = true,
        val overlay: List<String> = emptyList()
    )

    private val tiles = listOf(
        Spec(listOf("grass_top", "grass_block_top"), 0x5DA03A, Tint.GRASS),                    // 0
        Spec(listOf("grass_side", "grass_block_side"), 0x866043, Tint.GRASS, tintBase = false,
            overlay = listOf("grass_side_overlay", "grass_block_side_overlay")),               // 1
        Spec(listOf("dirt"), 0x866043),                                                        // 2
        Spec(listOf("stone"), 0x7F7F7F),                                                       // 3
        Spec(listOf("sand"), 0xDBCF9B),                                                        // 4
        Spec(listOf("log_oak", "oak_log"), 0x6B5230),                                          // 5
        Spec(listOf("log_oak_top", "oak_log_top"), 0x9C7F4E),                                  // 6
        Spec(listOf("leaves_oak", "oak_leaves"), 0x3E8E2A, Tint.FOLIAGE),                      // 7
        Spec(listOf("planks_oak", "oak_planks"), 0xA07F4A),                                    // 8
        Spec(listOf("cobblestone"), 0x757575),                                                 // 9
        Spec(listOf("water_still"), 0x2F43F4, Tint.WATER),                                      // 10
    )

    fun build(jar: JarAssets): IntArray {
        val grass = colormapTint(jar, "grass", GRASS_FALLBACK)
        val foliage = colormapTint(jar, "foliage", LEAF_FALLBACK)
        // Até a 1.12 a textura da água já vem azul; a partir da 1.13 vem cinzenta e o jogo pinta por bioma
        val water = if (jar.blockDir == "block") 0x3F76E4 else 0
        fun rgb(t: Tint) = when (t) {
            Tint.GRASS -> grass; Tint.FOLIAGE -> foliage; Tint.WATER -> water; Tint.NONE -> 0
        }

        val out = IntArray(SIZE * SIZE)
        for ((i, spec) in tiles.withIndex()) {
            val px = loadTile(jar, spec.names) ?: fallback(i, spec.fallback)
            val rgb = rgb(spec.tint)
            if (rgb != 0 && spec.tintBase && px.hasAsset) multiply(px.data, rgb)
            if (spec.overlay.isNotEmpty()) {
                loadTile(jar, spec.overlay)?.let { ov ->
                    if (rgb != 0) multiply(ov.data, rgb)
                    for (k in px.data.indices) if (Color.alpha(ov.data[k]) > 127) px.data[k] = ov.data[k]
                }
            }
            // A água é desenhada pelo motor com transparência própria: a textura fica opaca
            if (i == 10) for (k in px.data.indices) px.data[k] = px.data[k] or (0xFF shl 24)
            val ox = (i % 4) * TILE
            val oy = (i / 4) * TILE
            for (y in 0 until TILE) for (x in 0 until TILE)
                out[(oy + y) * SIZE + ox + x] = px.data[y * TILE + x]
        }
        return out
    }

    private class Tile(val data: IntArray, val hasAsset: Boolean)

    private fun loadTile(jar: JarAssets, names: List<String>): Tile? {
        val bmp = jar.block(*names.toTypedArray()) ?: return null
        // PNGs maiores (resource packs) ou animados (altos): usa o 1º quadrado
        val side = minOf(bmp.width, bmp.height)
        val sq = Bitmap.createBitmap(bmp, 0, 0, side, side)
        val scaled = if (side == TILE) sq else Bitmap.createScaledBitmap(sq, TILE, TILE, false)
        val data = IntArray(TILE * TILE)
        scaled.getPixels(data, 0, TILE, 0, 0, TILE, TILE)
        return Tile(data, true)
    }

    /**
     * Lê a cor do bioma no colormap (256x256). Usa temperatura 0.8 e humidade 0.4 (planície),
     * como o jogo: x = (1 - temp) * 255, y = (1 - temp * humidade) * 255.
     */
    private fun colormapTint(jar: JarAssets, name: String, fallback: Int): Int {
        val bmp = jar.bitmap("colormap/$name") ?: return fallback
        val x = ((1f - 0.8f) * 255f).toInt().coerceIn(0, bmp.width - 1)
        val y = ((1f - 0.8f * 0.4f) * 255f).toInt().coerceIn(0, bmp.height - 1)
        return bmp.getPixel(x, y) and 0xFFFFFF
    }

    private fun multiply(data: IntArray, rgb: Int) {
        val tr = Color.red(rgb); val tg = Color.green(rgb); val tb = Color.blue(rgb)
        for (i in data.indices) {
            val c = data[i]
            data[i] = Color.argb(Color.alpha(c), Color.red(c) * tr / 255,
                Color.green(c) * tg / 255, Color.blue(c) * tb / 255)
        }
    }

    // Textura procedural simples (ruído por pixel) quando não há ficheiro
    private fun fallback(index: Int, base: Int): Tile {
        val d = IntArray(TILE * TILE)
        for (y in 0 until TILE) for (x in 0 until TILE) {
            val h = (x * 73856093) xor (y * 19349663) xor (index * 83492791)
            val n = ((h ushr 8) and 0x1F) - 16
            var r = Color.red(base) + n; var g = Color.green(base) + n; var b = Color.blue(base) + n
            when (index) {
                1 -> if (y < 4) { r = 0x5D + n; g = 0xA0 + n; b = 0x3A + n }          // lado da relva
                5 -> if (x % 4 == 0) { r -= 20; g -= 20; b -= 20 }                    // casca
                8 -> if (y % 4 == 0) { r -= 25; g -= 25; b -= 25 }                    // tábuas
                9 -> if ((x / 4 + y / 4) % 2 == 0) { r -= 18; g -= 18; b -= 18 }      // pedregulho
            }
            d[y * TILE + x] = Color.argb(255, r.coerceIn(0, 255), g.coerceIn(0, 255), b.coerceIn(0, 255))
        }
        return Tile(d, false)
    }
}
