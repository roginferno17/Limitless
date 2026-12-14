package dev.limitless.app.ui

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapShader
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RadialGradient
import android.graphics.RectF
import android.graphics.Shader
import android.graphics.Typeface

/** Bundled Geist / Geist Mono faces (assets/fonts). */
object Fonts {
    lateinit var regular: Typeface
    lateinit var medium: Typeface
    lateinit var semi: Typeface
    lateinit var bold: Typeface
    lateinit var mono: Typeface
    lateinit var monoMedium: Typeface

    fun init(ctx: Context) {
        if (::regular.isInitialized) return
        val a = ctx.applicationContext.assets
        regular = Typeface.createFromAsset(a, "fonts/Geist-Regular.ttf")
        medium = Typeface.createFromAsset(a, "fonts/Geist-Medium.ttf")
        semi = Typeface.createFromAsset(a, "fonts/Geist-SemiBold.ttf")
        bold = Typeface.createFromAsset(a, "fonts/Geist-Bold.ttf")
        mono = Typeface.createFromAsset(a, "fonts/GeistMono-Regular.ttf")
        monoMedium = Typeface.createFromAsset(a, "fonts/GeistMono-Medium.ttf")
    }
}

/** Limitless "Obsidian Instrument" palette: warm ink, paper white, one signal orange. */
object Palette {
    const val BG = 0xFF070708.toInt()
    const val SHELL = 0xFF111112.toInt()
    const val CORE = 0xFF0B0B0C.toInt()
    const val CORE_HOVER = 0xFF161618.toInt()
    const val TEXT = 0xFFF2EFE9.toInt()
    const val TEXT_DIM = 0xFF8E8B84.toInt()
    const val TEXT_FAINT = 0xFF56544E.toInt()
    const val LINE = 0xFF1D1D1F.toInt()
    const val LINE_SOFT = 0xFF161618.toInt()
    const val ACCENT = 0xFFFF4D1F.toInt()
    const val ERROR = 0xFFFF6B5A.toInt()
    const val OK = 0xFFC9E2A4.toInt()
}

/** Shared drawing primitives for the native Canvas UI. UI thread only. */
object Art {
    val tp = Paint(Paint.ANTI_ALIAS_FLAG)
    val fill = Paint(Paint.ANTI_ALIAS_FLAG)
    val stroke = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeCap = Paint.Cap.ROUND
        strokeJoin = Paint.Join.ROUND
    }

    private var noiseShader: BitmapShader? = null

    private fun ensureNoise() {
        if (noiseShader != null) return
        val n = 128
        val px = IntArray(n * n)
        var s = 0x9E3779B9.toInt()
        for (i in px.indices) {
            s = s * 1664525 + 1013904223
            val v = (s ushr 24) and 0xFF
            val a = if (v > 148) (v - 148) * 2 else 0
            px[i] = Color.argb(a, 255, 248, 238)
        }
        val bmp = Bitmap.createBitmap(px, n, n, Bitmap.Config.ARGB_8888)
        noiseShader = BitmapShader(bmp, Shader.TileMode.REPEAT, Shader.TileMode.REPEAT)
    }

    /** Near-black canvas with a faint warm signal glow top-left and analog grain. */
    fun background(c: Canvas, w: Float, h: Float, glowCx: Float = w * 0.14f, glowCy: Float = -h * 0.08f, glowR: Float = w * 0.52f) {
        c.drawColor(Palette.BG)
        fill.shader = RadialGradient(
            glowCx, glowCy, glowR,
            intArrayOf(0x12FF4D1F, 0x00FF4D1F),
            floatArrayOf(0f, 1f), Shader.TileMode.CLAMP
        )
        c.drawRect(0f, 0f, w, h, fill)
        fill.shader = null
        ensureNoise()
        fill.shader = noiseShader
        fill.alpha = 18
        c.drawRect(0f, 0f, w, h, fill)
        fill.alpha = 255
        fill.shader = null
    }

    /** Micro/body type gets a slight optical boost so labels stay legible on the 11-inch panel. */
    private fun sz(size: Float): Float = if (size < 26f) size * 1.16f else size

    fun text(
        c: Canvas, str: String, x: Float, y: Float, size: Float, color: Int,
        face: Typeface = Fonts.regular, align: Paint.Align = Paint.Align.LEFT, spacing: Float = 0f
    ): Float {
        tp.color = color
        tp.textSize = sz(size)
        tp.typeface = face
        tp.textAlign = align
        tp.letterSpacing = spacing
        c.drawText(str, x, y, tp)
        return tp.measureText(str)
    }

    fun measure(str: String, size: Float, face: Typeface, spacing: Float = 0f): Float {
        tp.textSize = sz(size)
        tp.typeface = face
        tp.letterSpacing = spacing
        return tp.measureText(str)
    }

    fun fit(s: String, size: Float, face: Typeface, spacing: Float, maxW: Float): String {
        if (measure(s, size, face, spacing) <= maxW) return s
        var n = s.length
        while (n > 1) {
            n--
            val t = s.substring(0, n).trimEnd() + "..."
            if (measure(t, size, face, spacing) <= maxW) return t
        }
        return "..."
    }

    /** Machined double-bezel panel: lighter outer shell, recessed core, top inner highlight. */
    fun panel(c: Canvas, r: RectF, rad: Float, u: Float = 1f, shell: Int = Palette.SHELL, core: Int = Palette.CORE) {
        fill.shader = null
        fill.alpha = 255
        fill.color = shell
        c.drawRoundRect(r, rad, rad, fill)
        stroke.color = Palette.LINE
        stroke.strokeWidth = 1.2f * u
        c.drawRoundRect(r, rad, rad, stroke)
        val inset = 5f * u
        val rr = RectF(r.left + inset, r.top + inset, r.right - inset, r.bottom - inset)
        val ir = rad - inset
        fill.color = core
        c.drawRoundRect(rr, ir, ir, fill)
        c.save()
        val clip = Path()
        clip.addRoundRect(rr, ir, ir, Path.Direction.CW)
        c.clipPath(clip)
        stroke.color = 0x18FFFFFF
        stroke.strokeWidth = 1.2f * u
        c.drawLine(rr.left + 30f * u, rr.top + 1.1f * u, rr.right - 30f * u, rr.top + 1.1f * u, stroke)
        c.restore()
    }

    fun hr(c: Canvas, x0: Float, x1: Float, y: Float, color: Int = Palette.LINE, w: Float = 1.2f) {
        stroke.color = color
        stroke.strokeWidth = w
        c.drawLine(x0, y, x1, y, stroke)
    }

    fun vr(c: Canvas, x: Float, y0: Float, y1: Float, color: Int = Palette.LINE, w: Float = 1.2f) {
        stroke.color = color
        stroke.strokeWidth = w
        c.drawLine(x, y0, x, y1, stroke)
    }

    /** Expand-bracket brand mark: two opposing L corners. */
    fun mark(c: Canvas, x: Float, y: Float, size: Float, color: Int = Palette.ACCENT, sw: Float = 2.4f) {
        stroke.color = color
        stroke.strokeWidth = sw
        val a = size * 0.42f
        val p = Path()
        p.moveTo(x + a, y)
        p.lineTo(x, y)
        p.lineTo(x, y + a)
        p.moveTo(x + size - a, y + size)
        p.lineTo(x + size, y + size)
        p.lineTo(x + size, y + size - a)
        c.drawPath(p, stroke)
    }

    fun dot(c: Canvas, x: Float, y: Float, r: Float, color: Int) {
        fill.color = color
        c.drawCircle(x, y, r, fill)
    }

    fun mix(a: Int, b: Int, t: Float): Int {
        val k = t.coerceIn(0f, 1f)
        return Color.argb(
            (Color.alpha(a) + (Color.alpha(b) - Color.alpha(a)) * k).toInt(),
            (Color.red(a) + (Color.red(b) - Color.red(a)) * k).toInt(),
            (Color.green(a) + (Color.green(b) - Color.green(a)) * k).toInt(),
            (Color.blue(a) + (Color.blue(b) - Color.blue(a)) * k).toInt()
        )
    }

    /** Draws text vertically centered on cy using the font's own metrics. */
    fun textC(
        c: Canvas, str: String, x: Float, cy: Float, size: Float, color: Int,
        face: Typeface = Fonts.regular, align: Paint.Align = Paint.Align.LEFT, spacing: Float = 0f
    ): Float {
        tp.textSize = sz(size)
        tp.typeface = face
        val fm = tp.fontMetrics
        return text(c, str, x, cy - (fm.ascent + fm.descent) / 2f, size, color, face, align, spacing)
    }
}
