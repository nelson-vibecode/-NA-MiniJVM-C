package com.mynative.na

import android.app.Activity
import android.content.ClipData
import android.content.ClipboardManager
import android.graphics.Typeface
import android.os.Bundle
import android.view.Gravity
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.View
import android.widget.FrameLayout
import android.os.Handler
import android.os.Looper
import android.widget.Button
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast
import java.io.File

/**
 * Roda um jar na mini-JVM em C++ (sem JRE), num processo próprio (:jar).
 *  - extra "hello": roda o hello.jar embutido (teste do interpretador);
 *  - senão roda o client.jar guardado (JarStore).
 * O log (System.out/err do Java + mensagens do C++) vai para filesDir/jvm.log, aparece ao vivo
 * na tela (texto selecionável) e tem botão Copiar.
 */
class JarRunActivity : Activity() {
    private lateinit var tv: TextView
    private lateinit var scroll: ScrollView
    private val log by lazy { File(filesDir, "jvm.log") }
    private val ui = Handler(Looper.getMainLooper())
    private var running = false
    private var header = ""
    private lateinit var logPanel: View
    private var surfaceView: SurfaceView? = null
    private var shownLogOnce = false
    private var gameW = 854
    private var gameH = 480

    private val tail = object : Runnable {
        override fun run() {
            show()
            // o primeiro quadro do jogo apareceu: esconde o log (o botão "Log" traz de volta)
            if (!shownLogOnce && JvmRunner.nativeFrames() > 0) { shownLogOnce = true; logPanel.visibility = View.GONE }
            if (running) ui.postDelayed(this, 500)
        }
    }

    private fun show() {
        val text = header + (if (log.isFile) log.readText() else "(sem log ainda)")
        if (tv.text.toString() != text) {
            tv.text = text
            scroll.post { scroll.fullScroll(ScrollView.FOCUS_DOWN) }
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        tv = TextView(this).apply {
            typeface = Typeface.MONOSPACE; textSize = 11f
            setPadding(24, 24, 24, 24)
            setTextIsSelectable(true)
            setTextColor(0xFFE6E6E6.toInt())   // o tema tem fundo preto e texto escuro: fixa a cor
            setBackgroundColor(0xFF14161A.toInt())
        }
        scroll = ScrollView(this).apply { addView(tv) }
        val copy = Button(this).apply {
            text = "Copiar log"
            setOnClickListener {
                val cm = getSystemService(CLIPBOARD_SERVICE) as ClipboardManager
                cm.setPrimaryClip(ClipData.newPlainText("jvm.log", tv.text.toString()))
                Toast.makeText(this@JarRunActivity, "Log copiado", Toast.LENGTH_SHORT).show()
            }
        }
        val close = Button(this).apply { text = "Fechar"; setOnClickListener { finish() } }
        val bar = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            addView(copy, LinearLayout.LayoutParams(0, -2, 1f))
            addView(close, LinearLayout.LayoutParams(0, -2, 1f))
        }
        val panel = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(0xFF14161A.toInt())
            fitsSystemWindows = true
            addView(bar, LinearLayout.LayoutParams(-1, -2))
            addView(scroll, LinearLayout.LayoutParams(-1, 0, 1f))
        }
        logPanel = panel
        val sv = SurfaceView(this)
        surfaceView = sv
        val toggle = Button(this).apply {
            text = "Log"; alpha = 0.6f
            setOnClickListener { logPanel.visibility = if (logPanel.visibility == View.VISIBLE) View.GONE else View.VISIBLE }
        }
        setContentView(FrameLayout(this).apply {
            setBackgroundColor(0xFF000000.toInt())
            addView(sv, FrameLayout.LayoutParams(-1, -1))
            addView(panel, FrameLayout.LayoutParams(-1, -1))
            addView(toggle, FrameLayout.LayoutParams(-2, -2, Gravity.END or Gravity.BOTTOM))
        })

        // "Ver último log": só mostra o jvm.log, não roda nada
        if (intent.getBooleanExtra("view_only", false)) { header = "(último log)\n\n"; show(); return }

        setupScreen(sv)

        val hello = intent.getBooleanExtra("hello", false)
        // Minecraft lido de uma pasta .minecraft (somente leitura): o jar vem de versions/<id>/<id>.jar
        val mcReady = !hello && McFolder.ready(this)
        val jar: File = if (hello) {
            File(filesDir, "hello.jar").also { f ->
                assets.open("hello.jar").use { i -> f.outputStream().use { o -> i.copyTo(o) } }
            }
        } else (if (mcReady) McFolder.versionJar(this) else null) ?: JarStore.file(this)

        header = "Mini-JVM em C++ (sem JRE)\n" +
                 "Jar: $jar (${if (jar.isFile) "${jar.length()} bytes" else "NÃO ENCONTRADO"})\n" +
                 (if (mcReady) "Minecraft (só leitura): ${McFolder.path(this)} versão ${McFolder.version(this)}\n" else "") +
                 "ABI: ${android.os.Build.SUPPORTED_ABIS.joinToString()}\n\n"
        if (!jar.isFile && !mcReady) { tv.text = header; return }

        val libs = JvmRunner.libsDir(this)
        val nLibs = libs.listFiles { f -> f.name.endsWith(".jar") }?.size ?: 0
        header += "Libs: $libs ($nLibs jars)\n\n"
        // o teste Hello roda numa pasta sem mc.cfg, para não usar o Minecraft da pasta .minecraft
        val work = File(filesDir, if (hello) "game_hello" else "game").apply { mkdirs() }
        log.delete()
        running = true
        ui.post(tail)
        // pilha grande (64 MB): o interpretador é recursivo
        Thread(null, {
            val rc = try {
                JvmRunner.nativeRunMini(jar.absolutePath, work.absolutePath, log.absolutePath, "", libs.absolutePath)
            } catch (t: Throwable) { log.appendText("\n[kotlin] $t\n"); -2 }
            runOnUiThread { running = false; header += "== Saiu com código $rc ==\n\n"; logPanel.visibility = View.VISIBLE; show() }
        }, "minijvm", 64L * 1024 * 1024).start()
    }

    /** Tela do jogo: SurfaceView com resolução interna fixa (480 de altura) + toques e teclado entregues à mini-JVM. */
    private fun setupScreen(sv: SurfaceView) {
        val dm = resources.displayMetrics
        val big = maxOf(dm.widthPixels, dm.heightPixels).toFloat(); val small = minOf(dm.widthPixels, dm.heightPixels).toFloat()
        gameH = 480
        gameW = ((gameH * big / small).toInt() + 1) and 1.inv()
        window.addFlags(android.view.WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        @Suppress("DEPRECATION")
        window.decorView.systemUiVisibility = (View.SYSTEM_UI_FLAG_FULLSCREEN or View.SYSTEM_UI_FLAG_HIDE_NAVIGATION or
            View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY or View.SYSTEM_UI_FLAG_LAYOUT_STABLE)
        JvmRunner.nativeInitHost(applicationInfo.nativeLibraryDir, gameW, gameH)
        sv.holder.setFixedSize(gameW, gameH)
        sv.holder.addCallback(object : SurfaceHolder.Callback {
            override fun surfaceCreated(h: SurfaceHolder) {}
            override fun surfaceChanged(h: SurfaceHolder, format: Int, w: Int, hh: Int) { JvmRunner.nativeSetSurface(h.surface, w, hh) }
            override fun surfaceDestroyed(h: SurfaceHolder) { JvmRunner.nativeSetSurface(null, 0, 0) }
        })
        sv.setOnTouchListener { v, e ->
            val sx = gameW / v.width.coerceAtLeast(1).toFloat(); val sy = gameH / v.height.coerceAtLeast(1).toFloat()
            when (e.actionMasked) {
                MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> {
                    val i = e.actionIndex
                    JvmRunner.nativeInput(10, (e.getX(i) * sx).toInt(), (e.getY(i) * sy).toInt(), e.getPointerId(i))
                }
                MotionEvent.ACTION_MOVE -> for (i in 0 until e.pointerCount)
                    JvmRunner.nativeInput(11, (e.getX(i) * sx).toInt(), (e.getY(i) * sy).toInt(), e.getPointerId(i))
                MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> {
                    val i = e.actionIndex
                    JvmRunner.nativeInput(12, (e.getX(i) * sx).toInt(), (e.getY(i) * sy).toInt(), e.getPointerId(i))
                }
                MotionEvent.ACTION_CANCEL -> for (i in 0 until e.pointerCount)
                    JvmRunner.nativeInput(12, 0, 0, e.getPointerId(i))
            }
            true
        }
    }

    /** Android KeyEvent -> tecla GLFW (o que o glfw.inc espera). 0 = sem equivalente. */
    private fun glfwKey(k: Int): Int = when (k) {
        in KeyEvent.KEYCODE_A..KeyEvent.KEYCODE_Z -> 65 + (k - KeyEvent.KEYCODE_A)
        in KeyEvent.KEYCODE_0..KeyEvent.KEYCODE_9 -> 48 + (k - KeyEvent.KEYCODE_0)
        KeyEvent.KEYCODE_SPACE -> 32; KeyEvent.KEYCODE_ENTER -> 257; KeyEvent.KEYCODE_TAB -> 258
        KeyEvent.KEYCODE_DEL -> 259; KeyEvent.KEYCODE_FORWARD_DEL -> 261; KeyEvent.KEYCODE_ESCAPE, KeyEvent.KEYCODE_BACK -> 256
        KeyEvent.KEYCODE_DPAD_RIGHT -> 262; KeyEvent.KEYCODE_DPAD_LEFT -> 263; KeyEvent.KEYCODE_DPAD_DOWN -> 264; KeyEvent.KEYCODE_DPAD_UP -> 265
        KeyEvent.KEYCODE_SHIFT_LEFT -> 340; KeyEvent.KEYCODE_CTRL_LEFT -> 341; KeyEvent.KEYCODE_ALT_LEFT -> 342
        KeyEvent.KEYCODE_COMMA -> 44; KeyEvent.KEYCODE_PERIOD -> 46; KeyEvent.KEYCODE_SLASH -> 47; KeyEvent.KEYCODE_MINUS -> 45
        in KeyEvent.KEYCODE_F1..KeyEvent.KEYCODE_F12 -> 290 + (k - KeyEvent.KEYCODE_F1)
        else -> 0
    }

    override fun dispatchKeyEvent(e: KeyEvent): Boolean {
        if (surfaceView == null || intent.getBooleanExtra("view_only", false)) return super.dispatchKeyEvent(e)
        val g = glfwKey(e.keyCode)
        if (g == 0) return super.dispatchKeyEvent(e)
        if (e.keyCode == KeyEvent.KEYCODE_BACK && logPanel.visibility == View.VISIBLE) return super.dispatchKeyEvent(e)   // log aberto: Voltar fecha a tela
        val st = when (e.action) { KeyEvent.ACTION_DOWN -> if (e.repeatCount > 0) 2 else 1; KeyEvent.ACTION_UP -> 0; else -> return true }
        JvmRunner.nativeInput(1, g, st, 0)
        if (st != 0 && e.keyCode != KeyEvent.KEYCODE_BACK) { val u = e.unicodeChar; if (u > 0 && e.keyCode != KeyEvent.KEYCODE_ENTER && e.keyCode != KeyEvent.KEYCODE_DEL) JvmRunner.nativeInput(2, u, 0, 0) }
        return true
    }

    override fun onDestroy() { ui.removeCallbacks(tail); super.onDestroy() }
}
