package com.mynative.na

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import org.json.JSONObject
import java.io.Closeable
import java.io.File
import java.util.zip.ZipFile

/**
 * Acesso aos assets de qualquer client.jar, escondendo as diferenças entre versões:
 *  - até 1.12: textures/blocks/, idioma em lang/en_US.lang
 *  - 1.13+:    textures/block/,  idioma em lang/en_us.json
 * Caminhos de imagem são relativos a assets/minecraft/textures/ e sem ".png".
 */
class JarAssets(file: File) : Closeable {
    private val zip = ZipFile(file)

    /** "blocks" (versões antigas) ou "block" (1.13+). */
    val blockDir: String =
        if (zip.getEntry("assets/minecraft/textures/block/stone.png") != null) "block" else "blocks"

    /** Nome da versão (version.json existe a partir da 1.14); null se for um jar antigo. */
    val version: String? = try {
        zip.getEntry("version.json")?.let { e ->
            JSONObject(zip.getInputStream(e).bufferedReader().readText()).optString("name").ifEmpty { null }
        }
    } catch (e: Exception) { null }

    /** Qualquer .jar/.zip legível serve (o ZipFile já abriu sem erro). */
    fun looksValid(): Boolean = true

    /** true se o jar traz texturas de bloco do Minecraft; senão o motor usa texturas geradas. */
    fun hasMinecraftTextures(): Boolean =
        zip.getEntry("assets/minecraft/textures/$blockDir/stone.png") != null

    fun bitmap(texturePath: String): Bitmap? = try {
        val entry = zip.getEntry("assets/minecraft/textures/$texturePath.png")
        if (entry == null) null else {
            val opts = BitmapFactory.Options().apply {
                inScaled = false
                inPreferredConfig = Bitmap.Config.ARGB_8888
            }
            zip.getInputStream(entry).use { BitmapFactory.decodeStream(it, null, opts) }
        }
    } catch (e: Exception) { null }

    /** Primeira textura de bloco que existir entre os nomes dados (nomes antigos e novos). */
    fun block(vararg names: String): Bitmap? {
        for (n in names) bitmap("$blockDir/$n")?.let { return it }
        return null
    }

    /** Linhas de um texto do jar (caminho relativo a assets/minecraft/), ex.: texts/splashes.txt. */
    fun textLines(path: String): List<String> = try {
        val entry = zip.getEntry("assets/minecraft/$path")
        if (entry == null) emptyList()
        else zip.getInputStream(entry).bufferedReader().use { it.readLines() }
    } catch (e: Exception) { emptyList() }

    /** Textos do jogo (en_US). Vazio se o jar não trouxer o idioma. */
    fun lang(): Map<String, String> {
        val out = HashMap<String, String>()
        try {
            zip.getEntry("assets/minecraft/lang/en_us.json")?.let { e ->
                val o = JSONObject(zip.getInputStream(e).bufferedReader().readText())
                for (k in o.keys()) out[k] = o.optString(k)
                return out
            }
            zip.getEntry("assets/minecraft/lang/en_US.lang")?.let { e ->
                zip.getInputStream(e).bufferedReader().forEachLine { line ->
                    val i = line.indexOf('=')
                    if (i > 0 && !line.startsWith("#")) out[line.substring(0, i)] = line.substring(i + 1)
                }
            }
        } catch (e: Exception) { }
        return out
    }

    override fun close() = zip.close()
}
