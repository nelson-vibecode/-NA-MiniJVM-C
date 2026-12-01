package com.mynative.na

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.LightingColorFilter
import android.graphics.Matrix
import android.graphics.Paint
import android.graphics.Rect
import android.view.MotionEvent
import android.view.View
import kotlin.math.max
import kotlin.math.min

/**
 * Ícones 2D dos blocos (cubo isométrico) desenhados a partir do atlas.
 * Os índices dos tiles têm de bater com kTiles em World.cpp. Índice do array = id do bloco.
 */
object BlockIcons {
    private val tops = intArrayOf(0, 0, 2, 3, 4, 6, 7, 8, 9, 10)
    private val sides = intArrayOf(0, 1, 2, 3, 4, 5, 7, 8, 9, 10)
    private const val T = AtlasBuilder.TILE

    private fun tile(atlas: IntArray, index: Int): Bitmap {
        val px = IntArray(T * T)
        val ox = (index % 4) * T
        val oy = (index / 4) * T
        for (y in 0 until T) for (x in 0 until T) px[y * T + x] = atlas[(oy + y) * AtlasBuilder.SIZE + ox + x]
        return Bitmap.createBitmap(px, T, T, Bitmap.Config.ARGB_8888)
    }

    /** null para AIR (id 0) ou id desconhecido. */
    fun make(atlas: IntArray, id: Int): Bitmap? {
        if (id <= 0 || id >= tops.size) return null
        val top = tile(atlas, tops[id])
        val side = tile(atlas, sides[id])
        val out = Bitmap.createBitmap(32, 32, Bitmap.Config.ARGB_8888)
        val c = Canvas(out)
        val paint = Paint().apply { isFilterBitmap = false; isAntiAlias = false }
        val t = T.toFloat()
        val src = floatArrayOf(0f, 0f, t, 0f, 0f, t)

        fun face(bmp: Bitmap, dst: FloatArray, light: Int) {
            val m = Matrix()
            m.setPolyToPoly(src, 0, dst, 0, 3)
            paint.colorFilter = LightingColorFilter(light, 0)
            c.drawBitmap(bmp, m, paint)
        }
        face(top, floatArrayOf(16f, 2f, 29f, 9f, 3f, 9f), 0xFFFFFF)       // topo
        face(side, floatArrayOf(3f, 9f, 16f, 16f, 3f, 23f), 0xCCCCCC)     // lado esquerdo
        face(side, floatArrayOf(16f, 16f, 29f, 9f, 16f, 30f), 0x999999)   // lado direito
        return out
    }
}

/** Escala da barra de itens e dos corações: a mesma, para os dois ficarem alinhados. */
fun hudScale(ctx: Context, theme: McTheme?): Int {
    val sw = ctx.resources.displayMetrics.widthPixels
    return min(theme?.scale ?: 3, max(1, (sw * 0.55f / 182f).toInt())).coerceAtLeast(1)
}

/**
 * Corações (esquerda) e bolhas de ar (direita), acima da hotbar.
 * Usa gui/icons.png do jar; sem ele (jars 1.20.2+), desenha corações de reserva.
 */
class HeartsView(ctx: Context, theme: McTheme?) : View(ctx) {
    private val s = hudScale(ctx, theme)
    private val paint = Paint().apply { isFilterBitmap = false }
    private val fill = Paint()

    // icons.png só serve se o coração cheio estiver onde se espera (x=52, y=0)
    private val sheet: Bitmap? = theme?.icons?.takeIf { b ->
        (b.getPixel(b.width * 56 / 256, b.height * 4 / 256) ushr 24) != 0
    }

    private val heart = arrayOf(
        "..XX.XX..",
        ".XRRXRRX.",
        "XRWRRRRRX",
        "XRRRRRRRX",
        "XRRRRRRRX",
        ".XRRRRRX.",
        "..XRRRX..",
        "...XRX...",
        "....X...."
    )

    override fun onMeasure(widthMeasureSpec: Int, heightMeasureSpec: Int) {
        setMeasuredDimension(182 * s, 10 * s)
    }

    private fun sprite(canvas: Canvas, sh: Bitmap, u: Int, v: Int, dx: Int) {
        val k = sh.width / 256f
        canvas.drawBitmap(sh,
            Rect((u * k).toInt(), (v * k).toInt(), ((u + 9) * k).toInt(), ((v + 9) * k).toInt()),
            Rect(dx, 0, dx + 9 * s, 9 * s), paint)
    }

    // state: 0 = vazio, 1 = meio, 2 = cheio
    private fun drawHeart(canvas: Canvas, dx: Int, state: Int, flash: Boolean) {
        val sh = sheet
        if (sh != null) {
            sprite(canvas, sh, if (flash) 25 else 16, 0, dx)
            if (state == 2) sprite(canvas, sh, 52, 0, dx)
            else if (state == 1) sprite(canvas, sh, 61, 0, dx)
            return
        }
        for (r in 0..8) for (c in 0..8) {
            val ch = heart[r][c]
            if (ch == '.') continue
            val filled = state == 2 || (state == 1 && c <= 4)
            val color = when {
                ch == 'X' -> if (flash) 0xFFFFFFFF.toInt() else 0xFF2A0000.toInt()
                !filled -> 0x66000000
                ch == 'W' -> 0xFFFFA8A8.toInt()
                else -> 0xFFE01414.toInt()
            }
            fill.color = color
            val x = dx + c * s
            val y = r * s
            canvas.drawRect(x.toFloat(), y.toFloat(), (x + s).toFloat(), (y + s).toFloat(), fill)
        }
    }

    private fun drawBubble(canvas: Canvas, dx: Int, popped: Boolean) {
        val sh = sheet
        if (sh != null) {
            sprite(canvas, sh, if (popped) 25 else 16, 18, dx)
            return
        }
        val cx = dx + 4.5f * s
        val cy = 4.5f * s
        fill.style = Paint.Style.FILL
        fill.color = if (popped) 0x44A0C8FF else 0xCCA0C8FF.toInt()
        canvas.drawCircle(cx, cy, 3.5f * s, fill)
        fill.style = Paint.Style.STROKE
        fill.strokeWidth = s.toFloat()
        fill.color = 0xFF2040A0.toInt()
        canvas.drawCircle(cx, cy, 3.5f * s, fill)
        fill.style = Paint.Style.FILL
    }

    override fun onDraw(canvas: Canvas) {
        val st = NativeLib.nativeGetStatus()
        val hp = st[0]
        val air = st[1]
        val flash = st[2] > 6

        for (i in 0..9) {
            val state = if (hp >= i * 2 + 2) 2 else if (hp == i * 2 + 1) 1 else 0
            drawHeart(canvas, i * 8 * s, state, flash)
        }

        // Bolhas: só aparecem debaixo de água (ou enquanto o ar não encheu de novo)
        if (st[3] == 1 || air < 300) {
            val full = Math.ceil((air - 2) * 10.0 / 300.0).toInt().coerceIn(0, 10)
            val total = Math.ceil(air * 10.0 / 300.0).toInt().coerceIn(0, 10)
            for (k in 0 until total) {
                drawBubble(canvas, (173 - k * 8) * s, k >= full)
            }
        }
        postInvalidateOnAnimation()
    }
}

/** Efeitos de ecrã: flash vermelho ao levar dano e tom azul debaixo de água. Não apanha toques. */
class FxView(ctx: Context) : View(ctx) {
    override fun onDraw(canvas: Canvas) {
        val st = NativeLib.nativeGetStatus()
        if (st[3] == 1) canvas.drawColor(Color.argb(60, 20, 60, 190))
        if (st[2] > 0) canvas.drawColor(Color.argb(st[2] * 11, 200, 0, 0))
        postInvalidateOnAnimation()
    }
}

/** Hotbar de 9 espaços (desenhada com gui/widgets.png do jar). Toque = escolher o espaço. */
class HotbarView(
    ctx: Context,
    private val theme: McTheme?,
    private val icons: Array<Bitmap?>
) : View(ctx) {

    private val paint = Paint().apply { isFilterBitmap = false }
    private val fill = Paint()
    private val stroke = Paint().apply { style = Paint.Style.STROKE; color = 0xFFFFFFFF.toInt() }

    private val s: Int = hudScale(ctx, theme)

    // Jars novos (1.20.2+) já não trazem a hotbar em widgets.png: aí usa o desenho de reserva
    private val barOk: Boolean = theme?.widgets?.let {
        (it.getPixel(it.width * 10 / 256, it.height * 10 / 256) ushr 24) != 0
    } ?: false

    override fun onMeasure(widthMeasureSpec: Int, heightMeasureSpec: Int) {
        setMeasuredDimension(184 * s, 24 * s)
    }

    override fun onDraw(canvas: Canvas) {
        val w = theme?.widgets
        val f = if (barOk && w != null) w.width / 256f else 1f
        val slot = NativeLib.nativeGetSlot()

        if (barOk && w != null) {
            canvas.drawBitmap(w, Rect(0, 0, (182 * f).toInt(), (22 * f).toInt()),
                Rect(s, s, s + 182 * s, s + 22 * s), paint)
        } else {
            fill.color = 0xAA000000.toInt()
            canvas.drawRect(s.toFloat(), s.toFloat(), (s + 182 * s).toFloat(), (s + 22 * s).toFloat(), fill)
            stroke.strokeWidth = s.toFloat()
            for (i in 0..8) {
                val x = s + (2 + i * 20) * s
                canvas.drawRect(x.toFloat(), (s + 2 * s).toFloat(), (x + 18 * s).toFloat(), (s + 20 * s).toFloat(), stroke)
            }
        }

        for (i in 0..8) {
            val b = icons.getOrNull(NativeLib.nativeGetItem(i)) ?: continue
            val x = s + (3 + i * 20) * s
            val y = s + 3 * s
            canvas.drawBitmap(b, null, Rect(x, y, x + 16 * s, y + 16 * s), paint)
        }

        val sx = s + (slot * 20 - 1) * s
        if (barOk && w != null) {
            canvas.drawBitmap(w, Rect(0, (22 * f).toInt(), (24 * f).toInt(), (46 * f).toInt()),
                Rect(sx, 0, sx + 24 * s, 24 * s), paint)
        } else {
            stroke.strokeWidth = 2f * s
            canvas.drawRect(sx.toFloat() + s, s.toFloat(), (sx + 24 * s - s).toFloat(), (24 * s - s).toFloat(), stroke)
        }
    }

    override fun onTouchEvent(e: MotionEvent): Boolean {
        if (e.actionMasked == MotionEvent.ACTION_DOWN) {
            val local = e.x / s - 1f
            val i = (local / 20f).toInt()
            if (local >= 0f && i in 0..8) {
                NativeLib.nativeSelectSlot(i)
                invalidate()
            }
        }
        return true
    }
}

/**
 * Inventário de tela cheia: janela gui/container/inventory.png (27 espaços + hotbar)
 * e um painel "Itens" com todos os blocos (infinitos). Toque num espaço troca com o item
 * "na mão do cursor"; tocar fora da janela solta o item, ou fecha se o cursor estiver vazio.
 */
class InventoryView(
    ctx: Context,
    private val theme: McTheme?,
    private val icons: Array<Bitmap?>,
    private val onClose: () -> Unit
) : View(ctx) {

    private val paint = Paint().apply { isFilterBitmap = false }
    private val fill = Paint()
    private val palette = intArrayOf(1, 2, 3, 4, 5, 6, 7, 8, 9)

    private var cursor = 0
    private var cx = 0f
    private var cy = 0f

    private var s = 3
    private var wx = 0; private var wy = 0      // canto da janela
    private var px = 0; private var py = 0      // canto do painel de itens

    private companion object {
        const val GAP = 6
        const val PAL_W = 44
        const val PAL_H = 108
    }

    private fun layout() {
        val byH = ((height * 0.8f) / 166f).toInt()
        val byW = ((width * 0.95f) / (176f + GAP + PAL_W)).toInt()
        s = min(theme?.scale ?: 3, min(byH, byW)).coerceAtLeast(1)
        val total = (176 + GAP + PAL_W) * s
        wx = (width - total) / 2
        wy = (height - 166 * s) / 2
        px = wx + (176 + GAP) * s
        py = wy
    }

    // Canto superior esquerdo (em pixels) da área 16x16 de cada espaço
    private fun slotX(k: Int) = wx + (8 + (if (k < 9) k else (k - 9) % 9) * 18) * s
    private fun slotY(k: Int) = wy + (if (k < 9) 142 else 84 + ((k - 9) / 9) * 18) * s
    private fun palX(i: Int) = px + (4 + (i % 2) * 18) * s
    private fun palY(i: Int) = py + (14 + (i / 2) * 18) * s

    private fun icon(c: Canvas, id: Int, x: Int, y: Int) {
        val b = icons.getOrNull(id) ?: return
        c.drawBitmap(b, null, Rect(x, y, x + 16 * s, y + 16 * s), paint)
    }

    private fun box(c: Canvas, x: Int, y: Int, w: Int, h: Int, color: Int) {
        fill.color = color
        c.drawRect(x.toFloat(), y.toFloat(), (x + w).toFloat(), (y + h).toFloat(), fill)
    }

    // Painel cinza com bordas claras/escuras (reserva e painel de itens)
    private fun panel(c: Canvas, x: Int, y: Int, w: Int, h: Int) {
        box(c, x, y, w, h, 0xFF555555.toInt())
        box(c, x, y, w - s, h - s, 0xFFFFFFFF.toInt())
        box(c, x + s, y + s, w - 2 * s, h - 2 * s, 0xFFC6C6C6.toInt())
    }

    private fun slotBox(c: Canvas, x: Int, y: Int) = box(c, x - s, y - s, 18 * s, 18 * s, 0xFF8B8B8B.toInt())

    override fun onDraw(canvas: Canvas) {
        layout()
        canvas.drawColor(0xA0000000.toInt())

        val inv = theme?.inventory
        if (inv != null) {
            val f = inv.width / 256f
            canvas.drawBitmap(inv, Rect(0, 0, (176 * f).toInt(), (166 * f).toInt()),
                Rect(wx, wy, wx + 176 * s, wy + 166 * s), paint)
        } else {
            panel(canvas, wx, wy, 176 * s, 166 * s)
            for (k in 0 until 36) slotBox(canvas, slotX(k), slotY(k))
        }
        for (k in 0 until 36) icon(canvas, NativeLib.nativeGetItem(k), slotX(k), slotY(k))

        // Painel de itens
        panel(canvas, px, py, PAL_W * s, PAL_H * s)
        theme?.font?.draw(canvas, "Itens", (px + 5 * s).toFloat(), (py + 4 * s).toFloat(), s, 0x404040, false)
        for (i in palette.indices) {
            slotBox(canvas, palX(i), palY(i))
            icon(canvas, palette[i], palX(i), palY(i))
        }

        if (cursor != 0) icon(canvas, cursor, (cx - 8 * s).toInt(), (cy - 8 * s).toInt())
    }

    private fun inside(x: Float, y: Float, rx: Int, ry: Int, w: Int, h: Int) =
        x >= rx && x < rx + w && y >= ry && y < ry + h

    override fun onTouchEvent(e: MotionEvent): Boolean {
        cx = e.x; cy = e.y
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN, MotionEvent.ACTION_MOVE -> invalidate()
            MotionEvent.ACTION_UP -> {
                handleTap(e.x, e.y)
                invalidate()
            }
        }
        return true
    }

    private fun handleTap(x: Float, y: Float) {
        // Espaços do jogador: troca o item do espaço com o do cursor
        for (k in 0 until 36) {
            if (inside(x, y, slotX(k) - s, slotY(k) - s, 18 * s, 18 * s)) {
                val old = NativeLib.nativeGetItem(k)
                NativeLib.nativeSetItem(k, cursor)
                cursor = old
                return
            }
        }
        // Painel de itens: pega um bloco (ou descarta o que está no cursor)
        for (i in palette.indices) {
            if (inside(x, y, palX(i) - s, palY(i) - s, 18 * s, 18 * s)) {
                cursor = if (cursor != 0) 0 else palette[i]
                return
            }
        }
        // Fora de tudo: solta o item; com o cursor vazio, fecha
        val onWindow = inside(x, y, wx, wy, 176 * s, 166 * s) || inside(x, y, px, py, PAL_W * s, PAL_H * s)
        if (!onWindow) {
            if (cursor != 0) cursor = 0 else onClose()
        }
    }
}
