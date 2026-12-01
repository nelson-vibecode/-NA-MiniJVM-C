package com.mynative.na

import android.annotation.SuppressLint
import android.app.AlertDialog
import android.graphics.Bitmap
import android.opengl.GLSurfaceView
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.text.InputType
import android.view.Gravity
import android.view.MotionEvent
import android.view.View
import android.view.ViewGroup
import android.widget.Button
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AppCompatActivity
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import java.io.File
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.opengles.GL10
import kotlin.math.abs
import kotlin.random.Random

/**
 * Telas:
 *   MENU -> escolher client.jar, listar mundos salvos, criar novo mundo
 *   GAME -> GLSurfaceView + controles + botão de pause
 *
 * O motor (render, física, colisão, raycast) vive todo em C++.
 * Aqui só ficam a UI e a persistência de arquivos.
 */
class MainActivity : AppCompatActivity() {

    private var surface: GLSurfaceView? = null
    private var blockButton: Button? = null
    private var paused = false
    private var currentWorld: File? = null

    private val blockNames = listOf("Relva", "Terra", "Pedra", "Areia", "Tronco", "Folhas", "Tábuas", "Pedregulho")

    // Estado dos toques
    private var movePid = -1
    private var moveOX = 0f
    private var moveOY = 0f
    private var lookPid = -1
    private var lookLX = 0f
    private var lookLY = 0f
    private var lookDownT = 0L
    private var lookMoved = 0f

    private var theme: McTheme? = null

    // Telas por cima do jogo (pausa, opções, morte) e verificação de morte
    private var gameRoot: FrameLayout? = null
    private var overlay: View? = null
    private var deathShown = false
    private val ui = Handler(Looper.getMainLooper())
    private val deathCheck = object : Runnable {
        override fun run() {
            if (surface == null) return
            if (!deathShown && NativeLib.nativeGetStatus()[4] == 1) showDeath()
            ui.postDelayed(this, 250)
        }
    }

    private val pickJar = registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) {
            if (JarStore.import(this, uri)) {
                theme = null   // recarrega o visual com o jar novo
                if (!JarStore.hasTextures(JarStore.file(this)))
                    Toast.makeText(this, "Jar sem texturas do Minecraft: usando texturas geradas", Toast.LENGTH_LONG).show()
            } else Toast.makeText(this, "Esse ficheiro nao e um .jar valido", Toast.LENGTH_LONG).show()
        }
        showMenu()
    }

    // ---- Carregar o Minecraft de uma pasta .minecraft (somente leitura; nada é copiado) ----
    private var mcWaitAccess = false

    private val pickMcDir = registerForActivityResult(ActivityResultContracts.OpenDocumentTree()) { tree ->
        if (tree != null) onMcTree(tree)
    }

    private fun onMcTree(tree: android.net.Uri) {
        val path = McFolder.treeUriToPath(tree)
        if (path == null) {
            Toast.makeText(this, "Escolha uma pasta do armazenamento interno ou do cartão SD", Toast.LENGTH_LONG).show()
            return
        }
        McFolder.save(this, path, null)
        if (!McFolder.hasAccess(this)) { askMcAccess(); return }
        chooseMcVersion()
    }

    private fun askMcAccess() {
        AlertDialog.Builder(this)
            .setTitle("Permissão para ler a pasta")
            .setMessage("O jogo lê a pasta .minecraft direto, sem copiar. Para isso o Android precisa deixar este app ler arquivos. Toque em Permitir e ligue a opção para o app.")
            .setPositiveButton("Permitir") { _, _ ->
                mcWaitAccess = true
                if (android.os.Build.VERSION.SDK_INT >= 30) startActivity(McFolder.accessIntent(this))
                else requestPermissions(arrayOf(android.Manifest.permission.READ_EXTERNAL_STORAGE), 77)
            }
            .setNegativeButton("Cancelar", null)
            .show()
    }

    private fun chooseMcVersion() {
        val path = McFolder.path(this) ?: return
        val vers = McFolder.versions(path)
        if (vers.isEmpty()) {
            Toast.makeText(this, "Nenhuma versão em $path/versions (a pasta está certa?)", Toast.LENGTH_LONG).show()
            return
        }
        AlertDialog.Builder(this)
            .setTitle("Versão do Minecraft")
            .setItems(vers.toTypedArray()) { _, i ->
                McFolder.save(this, path, vers[i])
                Toast.makeText(this, McFolder.summary(path, vers[i]), Toast.LENGTH_LONG).show()
                showMenu()
            }
            .setNegativeButton("Cancelar", null)
            .show()
    }

    private fun showMcMenu() {
        val cur = McFolder.path(this)
        val ver = McFolder.version(this)
        val status = if (cur == null) "Nenhuma pasta escolhida."
            else "Pasta: $cur\nVersão: ${ver ?: "(não escolhida)"}\nAcesso: ${if (McFolder.hasAccess(this)) "permitido" else "FALTA PERMISSÃO"}"
        AlertDialog.Builder(this)
            .setTitle("Carregar Minecraft")
            .setMessage(status + "\n\nO app só LÊ essa pasta (versions, libraries, assets). Nada é copiado; o jogo escreve só na pasta privada do app.")
            .setPositiveButton("Escolher pasta") { _, _ -> pickMcDir.launch(null) }
            .setNeutralButton("Versão") { _, _ ->
                if (cur == null) pickMcDir.launch(null)
                else if (!McFolder.hasAccess(this)) askMcAccess()
                else chooseMcVersion()
            }
            .setNegativeButton("Deixar de usar") { _, _ ->
                McFolder.clear(this)
                Toast.makeText(this, "Voltou a usar o client.jar do app", Toast.LENGTH_SHORT).show()
                showMenu()
            }
            .show()
    }

    /** Importa uma PASTA inteira: copia todos os .jar (inclusive de subpastas) para filesDir/libs. */
    private val pickLibsDir = registerForActivityResult(ActivityResultContracts.OpenDocumentTree()) { tree ->
        if (tree != null) {
            Toast.makeText(this, "Importando libs...", Toast.LENGTH_SHORT).show()
            Thread {
                val n = try { importJarsFromTree(tree) } catch (e: Exception) { -1 }
                val total = JvmRunner.libsDir(this).listFiles { f -> f.name.endsWith(".jar") }?.size ?: 0
                runOnUiThread {
                    Toast.makeText(this, if (n < 0) "Falha ao ler a pasta" else "$n importadas ($total libs no total)", Toast.LENGTH_LONG).show()
                }
            }.start()
        }
    }

    private fun importJarsFromTree(tree: android.net.Uri): Int {
        val dir = JvmRunner.libsDir(this)
        // jars padrão do LWJGL (nome com pontos, ex. lwjgl-2.9.1.jar) são ignorados: vale o LWJGL alterado do NAL
        val stockLwjgl = Regex("lwjgl(_util)?-2\\.9\\.\\d+\\.jar")
        var count = 0
        fun walk(docId: String, depth: Int) {
            if (depth > 10) return
            val kids = android.provider.DocumentsContract.buildChildDocumentsUriUsingTree(tree, docId)
            val cols = arrayOf(
                android.provider.DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                android.provider.DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                android.provider.DocumentsContract.Document.COLUMN_MIME_TYPE)
            contentResolver.query(kids, cols, null, null, null)?.use { c ->
                while (c.moveToNext()) {
                    val id = c.getString(0); val name = c.getString(1) ?: continue; val mime = c.getString(2)
                    if (mime == android.provider.DocumentsContract.Document.MIME_TYPE_DIR) walk(id, depth + 1)
                    else if (name.endsWith(".jar") && !stockLwjgl.matches(name)) {
                        val uri = android.provider.DocumentsContract.buildDocumentUriUsingTree(tree, id)
                        contentResolver.openInputStream(uri)?.use { inp ->
                            File(dir, name.replace('/', '_')).outputStream().use { out -> inp.copyTo(out) }
                            count++
                        }
                    }
                }
            }
        }
        walk(android.provider.DocumentsContract.getTreeDocumentId(tree), 0)
        return count
    }

    /** Importa vários .jar (Guava, Gson, log4j, LWJGL...) para filesDir/libs: o classpath da mini-JVM. */
    /** Exporta o lwjgl.jar que o app USA (files/libs, área privada) para um lugar que você alcança (ex.: Downloads). */
    private val exportLwjgl = registerForActivityResult(ActivityResultContracts.CreateDocument("application/java-archive")) { uri ->
        if (uri != null) {
            val src = File(JvmRunner.libsDir(this), "lwjgl.jar")
            val ok = try {
                contentResolver.openOutputStream(uri)?.use { out -> src.inputStream().use { it.copyTo(out) } }
                true
            } catch (e: Exception) { false }
            Toast.makeText(this, if (ok) "Exportado (${src.length()} bytes)" else "Falha ao exportar", Toast.LENGTH_LONG).show()
        }
    }

    private val pickLibs = registerForActivityResult(ActivityResultContracts.OpenMultipleDocuments()) { uris ->
        var ok = 0
        val dir = JvmRunner.libsDir(this)
        for (uri in uris) {
            val name = contentResolver.query(uri, null, null, null, null)?.use { c ->
                val i = c.getColumnIndex(android.provider.OpenableColumns.DISPLAY_NAME)
                if (i >= 0 && c.moveToFirst()) c.getString(i) else null
            } ?: "lib${ok}.jar"
            try {
                contentResolver.openInputStream(uri)?.use { inp ->
                    File(dir, name.replace('/', '_')).outputStream().use { out -> inp.copyTo(out) }
                    ok++
                }
            } catch (_: Exception) { }
        }
        val total = dir.listFiles { f -> f.name.endsWith(".jar") }?.size ?: 0
        Toast.makeText(this, "$ok importadas ($total libs no total)", Toast.LENGTH_LONG).show()
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        Settings.load(this)

        WindowCompat.setDecorFitsSystemWindows(window, false)
        WindowInsetsControllerCompat(window, window.decorView).apply {
            hide(WindowInsetsCompat.Type.systemBars())
            systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        }

        showMenu()
    }

    // -----------------------------------------------------------------------
    // MENU
    // -----------------------------------------------------------------------
    private fun worldDir() = File(filesDir, "worlds").apply { mkdirs() }

    private fun showPlainMenu() {
        paused = true
        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(24), dp(56), dp(24), dp(24))
            setBackgroundColor(0xFF14161A.toInt())
        }

        root.addView(TextView(this).apply {
            text = "VOXEL"
            textSize = 32f
            setTextColor(0xFFFFFFFF.toInt())
            gravity = Gravity.CENTER
        })

        val jarOk = JarStore.isValid(JarStore.file(this))
        root.addView(Button(this).apply {
            text = if (jarOk) "Jar: OK (trocar)" else "Escolher jar"
            setOnClickListener { pickJar.launch(arrayOf("*/*")) }
        }, lp(24))

        root.addView(Button(this).apply {
            text = if (McFolder.ready(this@MainActivity)) "Minecraft: ${McFolder.version(this@MainActivity)} (trocar)" else "Carregar Minecraft (.minecraft)"
            setOnClickListener { showMcMenu() }
        }, lp(12))

        root.addView(Button(this).apply {
            text = "Executar jar (JVM)"
            isEnabled = jarOk || McFolder.ready(this@MainActivity)
            setOnClickListener { startActivity(android.content.Intent(this@MainActivity, JarRunActivity::class.java)) }
        }, lp(12))

        root.addView(Button(this).apply {
            text = "Ver último log da JVM"
            setOnClickListener {
                startActivity(android.content.Intent(this@MainActivity, JarRunActivity::class.java)
                    .putExtra("view_only", true))
            }
        }, lp(12))

        root.addView(Button(this).apply {
            text = "Novo mundo"
            isEnabled = jarOk
            setOnClickListener { askWorldName() }
        }, lp(12))

        root.addView(TextView(this).apply {
            text = "Mundos salvos"
            textSize = 16f
            setTextColor(0xFF8A929C.toInt())
        }, lp(28))

        val list = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }
        val worlds = worldDir().listFiles { f -> f.extension == "world" }
            ?.sortedByDescending { it.lastModified() } ?: emptyList()

        if (worlds.isEmpty()) {
            list.addView(TextView(this).apply {
                text = "Nenhum mundo salvo ainda."
                setTextColor(0xFF6A727C.toInt())
            }, lp(8))
        } else {
            for (w in worlds) {
                list.addView(Button(this).apply {
                    text = w.nameWithoutExtension
                    setOnClickListener { startGame(w) }
                    setOnLongClickListener { confirmDelete(w); true }
                }, lp(8))
            }
        }

        root.addView(ScrollView(this).apply { addView(list) },
            LinearLayout.LayoutParams(-1, 0, 1f).also { it.topMargin = dp(8) })

        setContentView(root)
    }

    // Menu principal com o visual do jogo; sem client.jar válido cai no menu simples.
    private fun showMenu() {
        val th = theme ?: McTheme.load(this).also { theme = it }
        if (th == null) { showPlainMenu(); return }
        paused = true
        val s = th.scale

        val root = FrameLayout(this)
        root.clipChildren = false
        root.addView(PanoramaView(this, th), FrameLayout.LayoutParams(-1, -1))

        val col = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER_HORIZONTAL
            clipChildren = false
        }
        val logoBox = FrameLayout(this)
        logoBox.clipChildren = false
        logoBox.addView(LogoView(this, th), FrameLayout.LayoutParams(-2, -2))
        th.splash?.let { logoBox.addView(SplashView(this, th, it), FrameLayout.LayoutParams(-1, -1)) }
        col.addView(logoBox, LinearLayout.LayoutParams(-2, -2).apply { bottomMargin = 14 * s })

        fun add(label: String, enabled: Boolean = true, onClick: () -> Unit) {
            col.addView(McButton(this, th, label).apply {
                isEnabled = enabled
                setOnClickListener { onClick() }
            }, LinearLayout.LayoutParams(-2, -2).apply { topMargin = 4 * s })
        }
        add(th.t("menu.singleplayer", "Singleplayer")) { showWorlds() }
        add("Importar libs (.jar)") {   // (era o Multiplayer desativado)
            AlertDialog.Builder(this)
                .setTitle("Importar libs")
                .setItems(arrayOf("Escolher uma pasta (todos os .jar dentro)", "Escolher arquivos (segure para marcar vários)",
                                  "Exportar o lwjgl.jar do app (para análise)")) { _, i ->
                    when (i) {
                        0 -> pickLibsDir.launch(null)
                        1 -> pickLibs.launch(arrayOf("*/*"))
                        else -> if (File(JvmRunner.libsDir(this), "lwjgl.jar").isFile) exportLwjgl.launch("lwjgl-do-app.jar")
                                else Toast.makeText(this, "Não há lwjgl.jar em files/libs", Toast.LENGTH_LONG).show()
                    }
                }
                .setNegativeButton("Cancelar", null)
                .show()
        }
        add(if (McFolder.ready(this)) "Minecraft: ${McFolder.version(this)}" else "Carregar Minecraft (.minecraft)") { showMcMenu() }
        add(th.t("menu.options", "Options...")) { showOptions(false) }
        add("Trocar jar") { pickJar.launch(arrayOf("*/*")) }
        add("Executar jar (JVM)", JarStore.isValid(JarStore.file(this)) || McFolder.ready(this)) {
            startActivity(android.content.Intent(this, JarRunActivity::class.java))
        }
        add("Testar mini-JVM (Hello)") {
            startActivity(android.content.Intent(this, JarRunActivity::class.java)
                .putExtra("hello", true))
        }
        add(th.t("menu.quit", "Quit Game")) { finish() }

        root.addView(col, FrameLayout.LayoutParams(-2, -2, Gravity.CENTER))
        root.addView(McText(this, th, "Voxel (C++)"),
            FrameLayout.LayoutParams(-2, -2, Gravity.BOTTOM or Gravity.START).apply {
                setMargins(dp(20), 0, 0, dp(10))
            })
        setContentView(root)
    }

    // -----------------------------------------------------------------------
    // OPÇÕES
    // -----------------------------------------------------------------------
    private fun optionsPanel(th: McTheme, onDone: () -> Unit): LinearLayout {
        val s = th.scale
        val col = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER_HORIZONTAL
        }
        col.addView(McText(this, th, th.t("options.title", "Options")),
            LinearLayout.LayoutParams(-2, -2).apply { bottomMargin = 10 * s })

        fun slider(label: String, min: Int, max: Int, value: Int,
                   fmt: (Int) -> String, onChange: (Int) -> Unit) {
            col.addView(McSlider(this, th, label, min, max, value, fmt, onChange),
                LinearLayout.LayoutParams(-2, -2).apply { topMargin = 4 * s })
        }
        slider(th.t("options.renderDistance", "Render Distance"),
            Settings.MIN_RENDER, Settings.MAX_RENDER, Settings.renderDist, { "$it chunks" }) {
            Settings.renderDist = it; Settings.push()
        }
        slider(th.t("options.fov", "FOV"), 30, 110, Settings.fov, { "$it" }) {
            Settings.fov = it; Settings.push()
        }
        slider(th.t("options.sensitivity", "Sensitivity"), 0, 100, Settings.sens, { "$it%" }) {
            Settings.sens = it; Settings.push()
        }

        col.addView(McButton(this, th, th.t("gui.done", "Done")).apply {
            setOnClickListener { Settings.save(this@MainActivity); onDone() }
        }, LinearLayout.LayoutParams(-2, -2).apply { topMargin = 12 * s })
        return col
    }

    /** inGame = true: abre por cima do jogo (volta ao menu de pausa); false: tela cheia a partir do menu. */
    private fun showOptions(inGame: Boolean) {
        val th = theme ?: McTheme.load(this).also { theme = it } ?: return
        val panel = optionsPanel(th) { if (inGame) showPause() else showMenu() }
        if (inGame) {
            val root = gameRoot ?: return
            removeOverlay()
            val ov = FrameLayout(this).apply { isClickable = true }
            ov.addView(View(this).apply { setBackgroundColor(0xB0000000.toInt()) }, FrameLayout.LayoutParams(-1, -1))
            ov.addView(panel, FrameLayout.LayoutParams(-2, -2, Gravity.CENTER))
            root.addView(ov, FrameLayout.LayoutParams(-1, -1))
            overlay = ov
        } else {
            val root = FrameLayout(this)
            root.addView(DirtView(this, th), FrameLayout.LayoutParams(-1, -1))
            root.addView(panel, FrameLayout.LayoutParams(-2, -2, Gravity.CENTER))
            setContentView(root)
        }
    }

    private fun removeOverlay() {
        overlay?.let { (it.parent as? ViewGroup)?.removeView(it) }
        overlay = null
    }

    // Lista de mundos no visual do jogo. Toque = jogar, segurar = apagar.
    private fun showWorlds() {
        val th = theme ?: run { showMenu(); return }
        paused = true
        val s = th.scale

        val root = FrameLayout(this)
        root.addView(DirtView(this, th), FrameLayout.LayoutParams(-1, -1))

        val col = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER_HORIZONTAL
            setPadding(0, 8 * s, 0, 8 * s)
        }
        col.addView(McText(this, th, th.t("selectWorld.title", "Select World")),
            LinearLayout.LayoutParams(-2, -2).apply { bottomMargin = 8 * s })

        val list = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER_HORIZONTAL
        }
        val worlds = worldDir().listFiles { f -> f.extension == "world" }
            ?.sortedByDescending { it.lastModified() } ?: emptyList()
        if (worlds.isEmpty()) {
            list.addView(McText(this, th, "Nenhum mundo ainda", 0xA0A0A0))
        }
        for (w in worlds) {
            list.addView(McButton(this, th, w.nameWithoutExtension).apply {
                setOnClickListener { startGame(w) }
                onLongPress = { confirmDelete(w) }
            }, LinearLayout.LayoutParams(-2, -2).apply { topMargin = 4 * s })
        }
        col.addView(ScrollView(this).apply { addView(list) }, LinearLayout.LayoutParams(-2, 0, 1f))

        col.addView(McButton(this, th, th.t("selectWorld.create", "Create New World")).apply {
            setOnClickListener { askWorldName() }
        }, LinearLayout.LayoutParams(-2, -2).apply { topMargin = 8 * s })
        col.addView(McButton(this, th, th.t("gui.cancel", "Cancel")).apply {
            setOnClickListener { showMenu() }
        }, LinearLayout.LayoutParams(-2, -2).apply { topMargin = 4 * s })

        root.addView(col, FrameLayout.LayoutParams(-2, -1, Gravity.CENTER_HORIZONTAL))
        setContentView(root)
    }

    private fun askWorldName() {
        val input = EditText(this).apply {
            hint = "Nome do mundo"
            inputType = InputType.TYPE_CLASS_TEXT
            setText("Mundo ${worldDir().listFiles()?.size?.plus(1) ?: 1}")
        }
        AlertDialog.Builder(this)
            .setTitle("Novo mundo")
            .setView(input)
            .setPositiveButton("Criar") { _, _ ->
                val safe = input.text.toString().trim()
                    .ifEmpty { "Mundo" }
                    .replace(Regex("[^\\p{L}\\p{N} _-]"), "_")
                val file = File(worldDir(), "$safe.world")

                if (NativeLib.nativeNewWorld(Random.nextInt())) {
                    playerFile(file).delete()   // mundo novo não herda o jogador de um antigo
                    NativeLib.nativeSaveWorld(file.absolutePath)
                    startGame(file)
                } else {
                    Toast.makeText(this, "Falha ao criar o mundo", Toast.LENGTH_SHORT).show()
                }
            }
            .setNegativeButton("Cancelar", null)
            .show()
    }

    private fun confirmDelete(f: File) {
        AlertDialog.Builder(this)
            .setTitle("Apagar mundo?")
            .setMessage(f.nameWithoutExtension)
            .setPositiveButton("Apagar") { _, _ -> f.delete(); playerFile(f).delete(); if (theme != null) showWorlds() else showPlainMenu() }
            .setNegativeButton("Cancelar", null)
            .show()
    }

    // -----------------------------------------------------------------------
    // JOGO
    // -----------------------------------------------------------------------
    private fun startGame(worldFile: File) {
        if (!JarStore.isValid(JarStore.file(this))) {
            Toast.makeText(this, "Escolha um jar primeiro", Toast.LENGTH_LONG).show()
            showMenu()
            return
        }
        if (!NativeLib.nativeLoadWorld(worldFile.absolutePath)) {
            Toast.makeText(this, "Nao foi possivel carregar o mundo", Toast.LENGTH_LONG).show()
            showMenu()
            return
        }

        loadPlayer(worldFile)
        Settings.push()
        currentWorld = worldFile
        paused = false
        deathShown = false

        // Atlas montado uma vez (usado pelo OpenGL e pelos ícones 2D da hotbar/inventário)
        val atlasPx = JarAssets(JarStore.file(this)).use { AtlasBuilder.build(it) }
        val icons = Array<Bitmap?>(10) { BlockIcons.make(atlasPx, it) }

        val gl = GLSurfaceView(this).apply {
            setEGLContextClientVersion(3)
            setEGLConfigChooser(8, 8, 8, 8, 24, 0)
            preserveEGLContextOnPause = true
            setRenderer(object : GLSurfaceView.Renderer {
                override fun onSurfaceCreated(g: GL10?, c: EGLConfig?) {
                    NativeLib.nativeInit(atlasPx, AtlasBuilder.SIZE)
                }
                override fun onSurfaceChanged(g: GL10?, w: Int, h: Int) = NativeLib.nativeResize(w, h)
                override fun onDrawFrame(g: GL10?) { if (!paused) NativeLib.nativeFrame() }
            })
        }
        surface = gl
        setupTouch(gl)

        val root = FrameLayout(this)
        root.addView(gl, ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT)
        root.addView(FxView(this), FrameLayout.LayoutParams(-1, -1))   // flash de dano / água

        root.addView(TextView(this).apply {
            text = "+"
            textSize = 28f
            setTextColor(0xFFFFFFFF.toInt())
            setShadowLayer(4f, 0f, 0f, 0xFF000000.toInt())
        }, FrameLayout.LayoutParams(-2, -2, Gravity.CENTER))

        root.addView(Button(this).apply {
            text = "II"
            setOnClickListener { showPause() }
        }, FrameLayout.LayoutParams(dp(56), dp(48), Gravity.TOP or Gravity.START).apply {
            setMargins(dp(12), dp(12), 0, 0)
        })

        val hud = theme ?: McTheme.load(this)
        val hs = hudScale(this, hud)
        root.addView(HeartsView(this, hud), FrameLayout.LayoutParams(-2, -2, Gravity.BOTTOM or Gravity.CENTER_HORIZONTAL).apply {
            setMargins(0, 0, 0, dp(4) + 23 * hs)
        })
        val hotbar = HotbarView(this, hud, icons)
        root.addView(hotbar, FrameLayout.LayoutParams(-2, -2, Gravity.BOTTOM or Gravity.CENTER_HORIZONTAL).apply {
            setMargins(0, 0, 0, dp(4))
        })

        root.addView(Button(this).apply {
            text = "E"
            setOnClickListener { openInventory(root, hud, icons, hotbar) }
        }, FrameLayout.LayoutParams(dp(56), dp(48), Gravity.TOP or Gravity.START).apply {
            setMargins(dp(76), dp(12), 0, 0)
        })

        val jump = Button(this).apply {
            text = "Saltar"
            setOnTouchListener { _, e ->
                when (e.actionMasked) {
                    MotionEvent.ACTION_DOWN -> NativeLib.nativeJump(true)
                    MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> NativeLib.nativeJump(false)
                }
                true
            }
        }
        root.addView(jump, FrameLayout.LayoutParams(dp(110), dp(60), Gravity.BOTTOM or Gravity.END).apply {
            setMargins(0, 0, dp(24), dp(24))
        })

        root.addView(Button(this).apply {
            text = "Colocar"
            setOnClickListener { NativeLib.nativePlace() }
        }, FrameLayout.LayoutParams(dp(110), dp(60), Gravity.BOTTOM or Gravity.END).apply {
            setMargins(0, 0, dp(24), dp(96))
        })

        // Agachar e Correr (liga/desliga)
        fun toggle(label: String, bottomDp: Int, onChange: (Boolean) -> Unit) {
            var on = false
            val b = Button(this)
            b.text = "$label: OFF"
            b.setOnClickListener {
                on = !on
                b.text = "$label: " + if (on) "ON" else "OFF"
                onChange(on)
            }
            root.addView(b, FrameLayout.LayoutParams(dp(110), dp(60), Gravity.BOTTOM or Gravity.END).apply {
                setMargins(0, 0, dp(24), dp(bottomDp))
            })
        }
        toggle("Agachar", 168) { NativeLib.nativeSneak(it) }
        toggle("Correr", 240) { NativeLib.nativeSprint(it) }
        NativeLib.nativeSneak(false); NativeLib.nativeSprint(false)

        gameRoot = root
        overlay = null
        setContentView(root)
        ui.removeCallbacks(deathCheck)
        ui.postDelayed(deathCheck, 500)
    }

    private fun openInventory(root: FrameLayout, hud: McTheme?, icons: Array<Bitmap?>, hotbar: HotbarView) {
        // Solta os controles para o jogador não continuar andando por baixo
        NativeLib.nativeSetMove(0f, 0f)
        NativeLib.nativeJump(false)
        movePid = -1
        lookPid = -1
        var view: InventoryView? = null
        view = InventoryView(this, hud, icons) {
            view?.let { root.removeView(it) }
            hotbar.invalidate()
        }
        root.addView(view, FrameLayout.LayoutParams(-1, -1))
    }

    private fun updateBlockLabel(id: Int) {
        blockButton?.text = "Bloco: ${blockNames[(id - 1).coerceIn(0, blockNames.size - 1)]}"
    }

    // Menu de pausa no estilo do jogo; sem tema (jar inválido) cai no diálogo simples.
    private fun showPause() {
        paused = true
        val th = theme ?: McTheme.load(this).also { theme = it }
        val root = gameRoot
        if (th == null || root == null) { showPauseDialog(); return }
        removeOverlay()
        val s = th.scale

        val ov = FrameLayout(this).apply { isClickable = true }
        ov.addView(View(this).apply { setBackgroundColor(0xA0000000.toInt()) }, FrameLayout.LayoutParams(-1, -1))
        val col = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER_HORIZONTAL
        }
        col.addView(McText(this, th, th.t("menu.game", "Game menu")),
            LinearLayout.LayoutParams(-2, -2).apply { bottomMargin = 10 * s })
        fun add(label: String, onClick: () -> Unit) {
            col.addView(McButton(this, th, label).apply { setOnClickListener { onClick() } },
                LinearLayout.LayoutParams(-2, -2).apply { topMargin = 4 * s })
        }
        add(th.t("menu.returnToGame", "Back to Game")) { removeOverlay(); paused = false }
        add(th.t("menu.options", "Options...")) { showOptions(true) }
        add(th.t("menu.returnToMenu", "Save and Quit to Title")) { saveAndExit() }
        ov.addView(col, FrameLayout.LayoutParams(-2, -2, Gravity.CENTER))
        root.addView(ov, FrameLayout.LayoutParams(-1, -1))
        overlay = ov
    }

    private fun showPauseDialog() {
        AlertDialog.Builder(this)
            .setTitle("Jogo pausado")
            .setCancelable(false)
            .setPositiveButton("Salvar e sair") { _, _ -> saveAndExit() }
            .setNeutralButton("Sair sem salvar") { _, _ -> exitToMenu() }
            .setNegativeButton("Continuar") { _, _ -> paused = false }
            .show()
    }

    // Tela de morte: "You died!" com Respawn e Title Screen
    private fun showDeath() {
        val root = gameRoot ?: return
        deathShown = true
        paused = true
        NativeLib.nativeSetMove(0f, 0f)
        NativeLib.nativeJump(false)
        movePid = -1
        lookPid = -1
        removeOverlay()

        val th = theme ?: McTheme.load(this).also { theme = it }
        if (th == null) {
            AlertDialog.Builder(this)
                .setTitle("Voce morreu")
                .setCancelable(false)
                .setPositiveButton("Renascer") { _, _ -> respawn() }
                .setNegativeButton("Menu") { _, _ -> saveAndExit() }
                .show()
            return
        }
        val s = th.scale
        val ov = FrameLayout(this).apply { isClickable = true }
        ov.addView(View(this).apply { setBackgroundColor(0x80500000.toInt()) }, FrameLayout.LayoutParams(-1, -1))
        val col = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER_HORIZONTAL
        }
        col.addView(McText(this, th, th.t("deathScreen.title", "You died!"), 0xFFFFFF, 2),
            LinearLayout.LayoutParams(-2, -2).apply { bottomMargin = 16 * s })
        col.addView(McButton(this, th, th.t("deathScreen.respawn", "Respawn")).apply {
            setOnClickListener { respawn() }
        }, LinearLayout.LayoutParams(-2, -2).apply { topMargin = 4 * s })
        col.addView(McButton(this, th, th.t("deathScreen.titleScreen", "Title Screen")).apply {
            setOnClickListener { saveAndExit() }
        }, LinearLayout.LayoutParams(-2, -2).apply { topMargin = 4 * s })
        ov.addView(col, FrameLayout.LayoutParams(-2, -2, Gravity.CENTER))
        root.addView(ov, FrameLayout.LayoutParams(-1, -1))
        overlay = ov
    }

    private fun respawn() {
        NativeLib.nativeRespawn()
        deathShown = false
        removeOverlay()
        paused = false
    }

    // Arquivo do jogador (posição, direção, vida) ao lado do .world
    private fun playerFile(world: File) = File(world.parentFile, world.nameWithoutExtension + ".player")

    private fun savePlayer(world: File) {
        val p = NativeLib.nativePlayerPos()
        val pf = playerFile(world)
        // Morto ou sem dados: apaga, e o jogador nasce no ponto inicial ao carregar
        if (deathShown || p.size < 6 || p[5] <= 0f) { pf.delete(); return }
        pf.writeText(p.joinToString(" "))
    }

    private fun loadPlayer(world: File) {
        val pf = playerFile(world)
        if (!pf.isFile) return
        try {
            val v = pf.readText().trim().split(" ").map { it.toFloat() }
            if (v.size >= 6) {
                NativeLib.nativeSetPlayerPos(v[0], v[1], v[2], v[3], v[4])
                NativeLib.nativeSetHealth(v[5].toInt())
            }
        } catch (e: Exception) { }
    }

    private fun saveAndExit() {
        val f = currentWorld
        val ok = f != null && NativeLib.nativeSaveWorld(f.absolutePath)
        if (f != null) savePlayer(f)
        Toast.makeText(this, if (ok) "Mundo salvo" else "Falha ao salvar", Toast.LENGTH_SHORT).show()
        exitToMenu()
    }

    private fun exitToMenu() {
        paused = true
        ui.removeCallbacks(deathCheck)
        surface?.onPause()
        surface = null
        blockButton = null
        currentWorld = null
        gameRoot = null
        overlay = null
        deathShown = false
        showMenu()
    }

    private fun dp(v: Int) = (v * resources.displayMetrics.density).toInt()

    private fun lp(marginTop: Int = 0) = LinearLayout.LayoutParams(-1, -2).apply {
        topMargin = dp(marginTop)
    }

    /** Metade esquerda = andar; direita = olhar; toque curto = partir bloco. */
    @SuppressLint("ClickableViewAccessibility")
    private fun setupTouch(v: GLSurfaceView) {
        val radius = dp(70).toFloat()
        v.setOnTouchListener { view, e ->
            if (paused) return@setOnTouchListener false
            when (e.actionMasked) {
                MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> {
                    val i = e.actionIndex
                    val id = e.getPointerId(i)
                    val x = e.getX(i)
                    val y = e.getY(i)
                    if (x < view.width / 2f) {
                        if (movePid == -1) { movePid = id; moveOX = x; moveOY = y }
                    } else if (lookPid == -1) {
                        lookPid = id; lookLX = x; lookLY = y; lookDownT = e.eventTime; lookMoved = 0f
                    }
                }
                MotionEvent.ACTION_MOVE -> for (i in 0 until e.pointerCount) {
                    val id = e.getPointerId(i)
                    val x = e.getX(i)
                    val y = e.getY(i)
                    if (id == movePid) {
                        var dx = ((x - moveOX) / radius).coerceIn(-1f, 1f)
                        var dy = (-(y - moveOY) / radius).coerceIn(-1f, 1f)
                        if (abs(dx) < 0.15f) dx = 0f
                        if (abs(dy) < 0.15f) dy = 0f
                        NativeLib.nativeSetMove(dx, dy)
                    } else if (id == lookPid) {
                        NativeLib.nativeLook(x - lookLX, y - lookLY)
                        lookMoved += abs(x - lookLX) + abs(y - lookLY)
                        lookLX = x
                        lookLY = y
                    }
                }
                MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP, MotionEvent.ACTION_CANCEL -> {
                    val cancel = e.actionMasked == MotionEvent.ACTION_CANCEL
                    val id = if (cancel) -2 else e.getPointerId(e.actionIndex)
                    if (cancel || id == movePid) { movePid = -1; NativeLib.nativeSetMove(0f, 0f) }
                    if (cancel || id == lookPid) {
                        if (!cancel && lookPid != -1 && e.eventTime - lookDownT < 250 && lookMoved < dp(12))
                            NativeLib.nativeBreak()
                        lookPid = -1
                    }
                }
            }
            true
        }
    }

    override fun onResume() {
        super.onResume()
        surface?.onResume()
        // voltou da tela de permissão: se agora pode ler a pasta .minecraft, segue para escolher a versão
        if (mcWaitAccess && McFolder.hasAccess(this)) { mcWaitAccess = false; chooseMcVersion(); return }
        showJvmLogPopup()
    }

    /**
     * Popup com o log da JVM: aparece sozinho ao voltar ao menu quando o jvm.log é novo
     * (inclusive se o processo :jar morreu). Texto selecionável + botão Copiar.
     */
    private fun showJvmLogPopup() {
        val log = File(filesDir, "jvm.log")
        if (!log.isFile || log.length() == 0L) return
        val prefs = getSharedPreferences("na_jvm", MODE_PRIVATE)
        if (log.lastModified() <= prefs.getLong("log_seen", 0L)) return
        prefs.edit().putLong("log_seen", log.lastModified()).apply()

        val text = log.readText().let { if (it.length > 20000) "...\n" + it.takeLast(20000) else it }
        val tv = TextView(this).apply {
            this.text = text
            typeface = android.graphics.Typeface.MONOSPACE
            textSize = 11f
            setTextColor(0xFFE6E6E6.toInt())
            setTextIsSelectable(true)
            setPadding(dp(16), dp(12), dp(16), dp(12))
        }
        val box = ScrollView(this).apply {
            setBackgroundColor(0xFF14161A.toInt())
            addView(tv)
        }
        val dlg = AlertDialog.Builder(this)
            .setTitle("Log da JVM")
            .setView(box)
            .setPositiveButton("Copiar", null)   // sobrescrito abaixo para não fechar o popup
            .setNegativeButton("Fechar", null)
            .create()
        dlg.setOnShowListener {
            dlg.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener {
                val cm = getSystemService(CLIPBOARD_SERVICE) as android.content.ClipboardManager
                cm.setPrimaryClip(android.content.ClipData.newPlainText("jvm.log", text))
                Toast.makeText(this, "Log copiado", Toast.LENGTH_SHORT).show()
            }
            box.post { box.fullScroll(View.FOCUS_DOWN) }
        }
        dlg.show()
    }
    override fun onPause() { super.onPause(); surface?.onPause() }
}
