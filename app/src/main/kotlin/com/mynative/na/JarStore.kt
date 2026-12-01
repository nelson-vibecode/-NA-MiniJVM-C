package com.mynative.na

import android.content.Context
import android.net.Uri
import java.io.File

/** Guarda uma cópia do jar escolhido (qualquer .jar/.zip) na pasta privada do app. */
object JarStore {
    fun file(ctx: Context) = File(ctx.filesDir, "client.jar")

    fun isValid(f: File): Boolean = f.isFile && try {
        JarAssets(f).use { it.looksValid() }
    } catch (e: Exception) { false }

    /** true se o jar guardado traz texturas do Minecraft (senão o jogo usa texturas geradas). */
    fun hasTextures(f: File): Boolean = f.isFile && try {
        JarAssets(f).use { it.hasMinecraftTextures() }
    } catch (e: Exception) { false }

    /** Copia o jar escolhido no seletor de ficheiros. Devolve true se for um .jar/.zip legível. */
    fun import(ctx: Context, uri: Uri): Boolean {
        val tmp = File(ctx.filesDir, "client.jar.tmp")
        return try {
            ctx.contentResolver.openInputStream(uri)?.use { input ->
                tmp.outputStream().use { input.copyTo(it) }
            } ?: return false
            if (!isValid(tmp)) { tmp.delete(); return false }
            val dst = file(ctx)
            dst.delete()
            tmp.renameTo(dst)
        } catch (e: Exception) {
            tmp.delete(); false
        }
    }
}
