package com.mynative.na

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapShader
import android.graphics.Canvas
import android.graphics.LightingColorFilter
import android.graphics.Matrix
import android.graphics.Paint
import android.graphics.PorterDuff
import android.graphics.PorterDuffColorFilter
import android.graphics.Rect
import android.graphics.RectF
import android.graphics.Shader
import android.graphics.Typeface
import android.view.MotionEvent
import android.view.View
import android.view.ViewConfiguration
import java.text.Normalizer

/**
 * Visual do menu do Minecraft, feito só com imagens que vêm do client.jar:
 * panorama, logo, botões (widgets.png), fonte (ascii.png) e textos (lang).
 * Se o jar não trouxer alguma imagem, cada peça tem um desenho de reserva.
 */
class McTheme(
    val widgets: Bitmap?,
    val font: McFont,
    val logo: Bitmap?,
    val panorama: Bitmap?,
    val dirt: Bitmap?,
    private val lang: Map<String, String>,
    val scale: Int,
    val inventory: Bitmap? = null,
    val icons: Bitmap? = null,       // gui/icons.png: corações e bolhas (só até a 1.20.1)
    val splash: String? = null       // frase amarela do menu
) {
    fun t(key: String, fallback: String): String = lang[key]?.takeIf { it.isNotEmpty() } ?: fallback

    companion object {
        /** Carrega o tema do client.jar guardado; null se não houver jar válido. */
        fun load(ctx: Context): McTheme? {
            val f = JarStore.file(ctx)
            if (!JarStore.isValid(f)) return null
            return try {
                JarAssets(f).use { a ->
                    McTheme(
                        widgets = a.bitmap("gui/widgets"),
                        font = McFont(a.bitmap("font/ascii")),
                        logo = a.bitmap("gui/title/minecraft"),
                        panorama = buildPanorama(a),
                        dirt = a.bitmap("gui/options_background"),
                        lang = a.lang(),
                        scale = (ctx.resources.displayMetrics.density + 0.5f).toInt().coerceIn(2, 4),
                        inventory = a.bitmap("gui/container/inventory"),
                        icons = a.bitmap("gui/icons"),
                        splash = a.textLines("texts/splashes.txt")
                            .filter { it.isNotBlank() && it.length < 40 }.randomOrNull()
                    )
                }
            } catch (e: Exception) { null }
        }

        /** Junta as 4 faces laterais do panorama numa faixa larga que rola e fecha em ciclo. */
        private fun buildPanorama(a: JarAssets): Bitmap? {
            val faces = (0..3).map { a.bitmap("gui/title/background/panorama_$it") }
            if (faces.any { it == null }) return null
            val w = faces[0]!!.width
            val h = faces[0]!!.height
            val strip = Bitmap.createBitmap(w * 4, h, Bitmap.Config.ARGB_8888)
            val c = Canvas(strip)
            for ((i, b) in faces.withIndex()) c.drawBitmap(b!!, (i * w).toFloat(), 0f, null)
            return strip
        }
    }
}

/** Fonte bitmap do jogo (ascii.png: grade 16x16, larguras medidas pelos pixels de cada letra). */
class McFont(private val sheet: Bitmap?) {
    private val cell = if (sheet != null) sheet.width / 16 else 8
    private val widths = IntArray(256) { cell / 2 }
    private val paint = Paint().apply { isFilterBitmap = false }
    private val fallbackPaint = Paint().apply { typeface = Typeface.MONOSPACE; isAntiAlias = true }

    init {
        if (sheet != null) {
            val px = IntArray(cell * cell)
            for (c in 0 until 256) {
                sheet.getPixels(px, 0, cell, (c % 16) * cell, (c / 16) * cell, cell, cell)
                var w = 0
                for (col in cell - 1 downTo 0) {
                    var any = false
                    for (row in 0 until cell) if ((px[row * cell + col] ushr 24) > 0) { any = true; break }
                    if (any) { w = col + 1; break }
                }
                widths[c] = if (c == 32) cell / 2 else w
            }
        }
    }

    // A fonte só tem os caracteres do jogo: tira acentos (ã -> a) e troca o que sobrar por '?'
    private fun clean(s: String): String =
        Normalizer.normalize(s, Normalizer.Form.NFD).replace(Regex("\\p{M}+"), "")

    fun width(text: String, scale: Int): Float {
        if (sheet == null) { fallbackPaint.textSize = 8f * scale; return fallbackPaint.measureText(text) }
        val u = scale * 8f / cell
        var w = 0f
        for (ch in clean(text)) w += (widths[if (ch.code < 256) ch.code else 63] + 1) * u
        return if (w > 0f) w - u else 0f
    }

    /** (x, y) é o canto superior esquerdo do texto; a altura é 8 * scale. */
    fun draw(canvas: Canvas, text: String, x: Float, y: Float, scale: Int, color: Int, shadow: Boolean = true) {
        if (shadow) drawRun(canvas, text, x + scale, y + scale, scale, ((color and 0xFCFCFC) shr 2) or (0xFF shl 24))
        drawRun(canvas, text, x, y, scale, color or (0xFF shl 24))
    }

    private fun drawRun(canvas: Canvas, text: String, x: Float, y: Float, scale: Int, color: Int) {
        if (sheet == null) {
            fallbackPaint.textSize = 8f * scale
            fallbackPaint.color = color
            canvas.drawText(text, x, y + 7f * scale, fallbackPaint)
            return
        }
        val u = scale * 8f / cell
        paint.colorFilter = PorterDuffColorFilter(color, PorterDuff.Mode.SRC_IN)
        var cx = x
        for (ch in clean(text)) {
            val c = if (ch.code < 256) ch.code else 63
            val w = widths[c]
            if (w > 0) {
                val sx = (c % 16) * cell
                val sy = (c / 16) * cell
                canvas.drawBitmap(sheet, Rect(sx, sy, sx + w, sy + cell),
                    RectF(cx, y, cx + w * u, y + cell * u), paint)
            }
            cx += (w + 1) * u
        }
    }
}

/** Botão no estilo do jogo: 200x20 "pixels do jogo", ampliado pela escala do tema. */
class McButton(ctx: Context, private val theme: McTheme, var label: String) : View(ctx) {
    private val s = theme.scale
    private val paint = Paint().apply { isFilterBitmap = false }
    private var down = false
    var onLongPress: (() -> Unit)? = null
    private var longFired = false
    private val longRunnable = Runnable {
        if (down) { longFired = true; down = false; invalidate(); onLongPress?.invoke() }
    }

    init { isClickable = true }

    override fun onMeasure(widthMeasureSpec: Int, heightMeasureSpec: Int) {
        setMeasuredDimension(200 * s, 20 * s)
    }

    override fun onDraw(canvas: Canvas) {
        val bw = 200 * s
        val bh = 20 * s
        val sheet = theme.widgets
        if (sheet != null) {
            val k = sheet.width / 256f
            val state = if (!isEnabled) 0 else if (down) 2 else 1   // 46 = desativado, 66 = normal, 86 = em cima
            val sy = ((46 + state * 20) * k).toInt()
            val hh = (20 * k).toInt()
            val hw = (100 * k).toInt()
            canvas.drawBitmap(sheet, Rect(0, sy, hw, sy + hh), Rect(0, 0, bw / 2, bh), paint)
            canvas.drawBitmap(sheet, Rect(hw, sy, hw * 2, sy + hh), Rect(bw / 2, 0, bw, bh), paint)
        } else {
            paint.color = if (!isEnabled) 0xFF404040.toInt() else if (down) 0xFF6F7DBD.toInt() else 0xFF707070.toInt()
            canvas.drawRect(0f, 0f, bw.toFloat(), bh.toFloat(), paint)
        }
        val color = if (!isEnabled) 0xA0A0A0 else if (down) 0xFFFFA0 else 0xE0E0E0
        val tw = theme.font.width(label, s)
        theme.font.draw(canvas, label, (bw - tw) / 2f, (bh - 8 * s) / 2f, s, color)
    }

    override fun onTouchEvent(e: MotionEvent): Boolean {
        if (!isEnabled) return true
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                down = true; longFired = false; invalidate()
                if (onLongPress != null) postDelayed(longRunnable, ViewConfiguration.getLongPressTimeout().toLong())
            }
            MotionEvent.ACTION_MOVE -> {
                val inside = e.x >= 0f && e.x <= width && e.y >= 0f && e.y <= height
                if (inside != down && !longFired) { down = inside; invalidate() }
                if (!inside) removeCallbacks(longRunnable)
            }
            MotionEvent.ACTION_UP -> {
                removeCallbacks(longRunnable)
                val was = down
                down = false; invalidate()
                if (was && !longFired) performClick()
            }
            MotionEvent.ACTION_CANCEL -> { removeCallbacks(longRunnable); down = false; invalidate() }
        }
        return true
    }
}

/** Texto solto no estilo do jogo (títulos). */
class McText(
    ctx: Context,
    private val theme: McTheme,
    private val text: String,
    private val color: Int = 0xFFFFFF,
    private val mult: Int = 1          // 2 = texto em dobro (título "You died!")
) : View(ctx) {
    override fun onMeasure(widthMeasureSpec: Int, heightMeasureSpec: Int) {
        val s = theme.scale * mult
        setMeasuredDimension(theme.font.width(text, s).toInt() + s, 9 * s)
    }
    override fun onDraw(canvas: Canvas) {
        theme.font.draw(canvas, text, 0f, 0f, theme.scale * mult, color)
    }
}

/** Frase amarela que pulsa ao lado do logo (texts/splashes.txt do jar). */
class SplashView(ctx: Context, private val theme: McTheme, private val text: String) : View(ctx) {
    // Sem isto, o View padrão pede a tela inteira e estica a caixa do logo, empurrando os botões para fora
    override fun onMeasure(widthMeasureSpec: Int, heightMeasureSpec: Int) {
        val w = if (MeasureSpec.getMode(widthMeasureSpec) == MeasureSpec.EXACTLY) MeasureSpec.getSize(widthMeasureSpec) else 0
        val h = if (MeasureSpec.getMode(heightMeasureSpec) == MeasureSpec.EXACTLY) MeasureSpec.getSize(heightMeasureSpec) else 0
        setMeasuredDimension(w, h)
    }

    override fun onDraw(canvas: Canvas) {
        val s = theme.scale
        val t = (System.currentTimeMillis() % 1000L) / 1000f
        val pulse = 1.8f - kotlin.math.abs(kotlin.math.sin(t * 2f * Math.PI.toFloat())) * 0.1f
        val tw = theme.font.width(text, 1)
        val k = pulse * 100f / (tw + 32f)
        canvas.save()
        canvas.translate(width * 0.5f + 95f * s, height * 0.85f)
        canvas.rotate(-20f)
        canvas.scale(k * s, k * s)
        theme.font.draw(canvas, text, -tw / 2f, -4f, 1, 0xFFFF00)
        canvas.restore()
        postInvalidateOnAnimation()
    }
}

/** Slider no estilo do jogo (fundo do botão + cursor de 8 px). Arrastar muda o valor. */
class McSlider(
    ctx: Context,
    private val theme: McTheme,
    private val label: String,
    private val min: Int,
    private val max: Int,
    var value: Int,
    private val fmt: (Int) -> String,
    private val onChange: (Int) -> Unit
) : View(ctx) {
    private val s = theme.scale
    private val paint = Paint().apply { isFilterBitmap = false }
    private var dragging = false

    init { isClickable = true }

    override fun onMeasure(widthMeasureSpec: Int, heightMeasureSpec: Int) {
        setMeasuredDimension(200 * s, 20 * s)
    }

    override fun onDraw(canvas: Canvas) {
        val bw = 200 * s
        val bh = 20 * s
        val frac = (value - min).toFloat() / (max - min).coerceAtLeast(1)
        val knobX = (frac * (bw - 8 * s)).toInt()
        val sheet = theme.widgets
        if (sheet != null) {
            val k = sheet.width / 256f
            val hh = (20 * k).toInt()
            val hw = (100 * k).toInt()
            val sy = (46 * k).toInt()
            canvas.drawBitmap(sheet, Rect(0, sy, hw, sy + hh), Rect(0, 0, bw / 2, bh), paint)
            canvas.drawBitmap(sheet, Rect(hw, sy, hw * 2, sy + hh), Rect(bw / 2, 0, bw, bh), paint)
            val ky = ((if (dragging) 86 else 66) * k).toInt()
            val kw = (4 * k).toInt()
            val rx = (196 * k).toInt()
            canvas.drawBitmap(sheet, Rect(0, ky, kw, ky + hh), Rect(knobX, 0, knobX + 4 * s, bh), paint)
            canvas.drawBitmap(sheet, Rect(rx, ky, rx + kw, ky + hh), Rect(knobX + 4 * s, 0, knobX + 8 * s, bh), paint)
        } else {
            paint.color = 0xFF404040.toInt()
            canvas.drawRect(0f, 0f, bw.toFloat(), bh.toFloat(), paint)
            paint.color = if (dragging) 0xFF6F7DBD.toInt() else 0xFF909090.toInt()
            canvas.drawRect(knobX.toFloat(), 0f, (knobX + 8 * s).toFloat(), bh.toFloat(), paint)
        }
        val text = label + ": " + fmt(value)
        val tw = theme.font.width(text, s)
        theme.font.draw(canvas, text, (bw - tw) / 2f, (bh - 8 * s) / 2f, s, if (dragging) 0xFFFFA0 else 0xE0E0E0)
    }

    override fun onTouchEvent(e: MotionEvent): Boolean {
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN, MotionEvent.ACTION_MOVE -> {
                parent?.requestDisallowInterceptTouchEvent(true)
                dragging = true
                val f = ((e.x - 4 * s) / (192f * s)).coerceIn(0f, 1f)
                val v = min + Math.round(f * (max - min))
                if (v != value) { value = v; onChange(v) }
                invalidate()
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> { dragging = false; invalidate() }
        }
        return true
    }
}

/** Logo "MINECRAFT". Nas versões antigas a imagem vem em 2 faixas de 155x44 que se juntam. */
class LogoView(ctx: Context, private val theme: McTheme) : View(ctx) {
    private val paint = Paint().apply { isFilterBitmap = false }

    private fun legacy(b: Bitmap) = b.height >= (89 * b.width / 256f).toInt()

    override fun onMeasure(widthMeasureSpec: Int, heightMeasureSpec: Int) {
        val s = theme.scale
        val b = theme.logo
        when {
            b == null -> setMeasuredDimension(theme.font.width("MINECRAFT", s * 3).toInt() + s, 24 * s)
            legacy(b) -> setMeasuredDimension(310 * s, 44 * s)
            else -> setMeasuredDimension(256 * s, (256f * s * b.height / b.width).toInt())
        }
    }

    override fun onDraw(canvas: Canvas) {
        val s = theme.scale
        val b = theme.logo
        if (b == null) {
            theme.font.draw(canvas, "MINECRAFT", 0f, 0f, s * 3, 0xFFFFFF)
        } else if (legacy(b)) {
            val k = b.width / 256f
            val w = (155 * k).toInt()
            val h = (44 * k).toInt()
            canvas.drawBitmap(b, Rect(0, 0, w, h), Rect(0, 0, 155 * s, 44 * s), paint)
            canvas.drawBitmap(b, Rect(0, (45 * k).toInt(), w, (45 * k).toInt() + h), Rect(155 * s, 0, 310 * s, 44 * s), paint)
        } else {
            canvas.drawBitmap(b, null, RectF(0f, 0f, width.toFloat(), height.toFloat()), paint)
        }
    }
}

/** Fundo do menu principal: panorama do jogo rolando devagar (sem o cubo 3D, só a faixa). */
class PanoramaView(ctx: Context, private val theme: McTheme) : View(ctx) {
    private val paint = Paint().apply { isFilterBitmap = true }
    private val t0 = System.nanoTime()

    override fun onDraw(canvas: Canvas) {
        val pano = theme.panorama
        if (pano == null) { canvas.drawColor(0xFF14161A.toInt()); return }
        val sc = height.toFloat() / pano.height
        val sw = pano.width * sc
        val elapsed = (System.nanoTime() - t0) / 1e9f
        var x = -((elapsed * 10f * theme.scale) % sw)
        while (x < width) {
            canvas.drawBitmap(pano, null, RectF(x, 0f, x + sw, height.toFloat()), paint)
            x += sw
        }
        canvas.drawColor(0x50000000)
        postInvalidateOnAnimation()
    }
}

/** Fundo de terra escurecida (tela de mundos), igual ao das telas de opções do jogo. */
class DirtView(ctx: Context, private val theme: McTheme) : View(ctx) {
    private val paint = Paint().apply { isFilterBitmap = false }

    override fun onDraw(canvas: Canvas) {
        val d = theme.dirt
        if (d == null) { canvas.drawColor(0xFF2A2018.toInt()); return }
        val shader = BitmapShader(d, Shader.TileMode.REPEAT, Shader.TileMode.REPEAT)
        val m = Matrix()
        val k = 32f * theme.scale / d.width    // cada bloco de fundo tem 32 "pixels do jogo"
        m.setScale(k, k)
        shader.setLocalMatrix(m)
        paint.shader = shader
        paint.colorFilter = LightingColorFilter(0xFF404040.toInt(), 0)
        canvas.drawRect(0f, 0f, width.toFloat(), height.toFloat(), paint)
    }
}
