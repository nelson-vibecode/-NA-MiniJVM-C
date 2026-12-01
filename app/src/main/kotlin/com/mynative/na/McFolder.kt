package com.mynative.na

import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
import android.os.Environment
import android.provider.DocumentsContract
import java.io.File

/**
 * Pasta .minecraft escolhida pelo usuário. O app só LÊ essa pasta (versions/, libraries/, assets/):
 * nada é copiado. O estado fica no arquivo files/game/mc.cfg (dir=... / version=...), o mesmo que a
 * mini-JVM em C++ lê. Usar arquivo (e não SharedPreferences) porque a JVM roda em outro processo (:jar).
 */
object McFolder {
    fun cfgFile(ctx: Context) = File(ctx.filesDir, "game/mc.cfg")

    private fun read(ctx: Context): Pair<String?, String?> {
        val f = cfgFile(ctx)
        if (!f.isFile) return Pair(null, null)
        var dir: String? = null
        var ver: String? = null
        for (line in f.readLines()) {
            if (line.startsWith("dir=")) dir = line.substring(4).trim()
            else if (line.startsWith("version=")) ver = line.substring(8).trim()
        }
        return Pair(dir?.takeIf { it.isNotEmpty() }, ver?.takeIf { it.isNotEmpty() })
    }

    fun path(ctx: Context): String? = read(ctx).first
    fun version(ctx: Context): String? = read(ctx).second

    fun save(ctx: Context, path: String, version: String?) {
        val f = cfgFile(ctx)
        f.parentFile?.mkdirs()
        f.writeText("dir=$path\nversion=${version ?: ""}\n")
    }

    fun clear(ctx: Context) { cfgFile(ctx).delete() }

    /** Converte o Uri do seletor de pastas num caminho real (armazenamento interno ou cartão SD). null = não dá. */
    fun treeUriToPath(uri: Uri): String? {
        if (uri.authority != "com.android.externalstorage.documents") return null
        val id = try { DocumentsContract.getTreeDocumentId(uri) } catch (e: Exception) { return null }
        val idx = id.indexOf(':')
        val volume = if (idx >= 0) id.substring(0, idx) else id
        val rel = if (idx >= 0) id.substring(idx + 1) else ""
        val base = if (volume == "primary") Environment.getExternalStorageDirectory().absolutePath else "/storage/$volume"
        return if (rel.isEmpty()) base else "$base/$rel"
    }

    /** A mini-JVM lê a pasta direto pelo caminho; isso exige "acesso a todos os arquivos" (Android 11+) ou leitura (até Android 10). */
    fun hasAccess(ctx: Context): Boolean =
        if (Build.VERSION.SDK_INT >= 30) Environment.isExternalStorageManager()
        else ctx.checkSelfPermission(android.Manifest.permission.READ_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED

    /** Android 11+: tela do sistema onde o usuário liga "Permitir gerenciar todos os arquivos" para o app. */
    fun accessIntent(ctx: Context): Intent =
        Intent(android.provider.Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION, Uri.parse("package:" + ctx.packageName))

    /** Versões instaladas: pastas versions/<id> que têm <id>.json. */
    fun versions(path: String): List<String> =
        File(path, "versions").listFiles { f -> f.isDirectory && File(f, f.name + ".json").isFile }
            ?.map { it.name }?.sorted() ?: emptyList()

    fun versionJar(ctx: Context): File? {
        val p = path(ctx) ?: return null
        val v = version(ctx) ?: return null
        val f = File(p, "versions/$v/$v.jar")
        return if (f.isFile) f else null
    }

    /** Pasta + versão escolhidas, JSON legível e permissão concedida. */
    fun ready(ctx: Context): Boolean {
        val p = path(ctx) ?: return false
        val v = version(ctx) ?: return false
        return hasAccess(ctx) && File(p, "versions/$v/$v.json").isFile
    }

    fun summary(path: String, ver: String): String {
        fun ok(b: Boolean) = if (b) "OK" else "não achei"
        return "$ver: jar ${ok(File(path, "versions/$ver/$ver.jar").isFile)}, " +
               "libraries ${ok(File(path, "libraries").isDirectory)}, " +
               "assets ${ok(File(path, "assets/indexes").isDirectory)}"
    }
}
