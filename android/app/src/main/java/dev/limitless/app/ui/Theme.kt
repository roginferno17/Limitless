package dev.limitless.app.ui

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapShader
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.LinearGradient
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

/**
 * Limitless "Textured Infinity" palette: bright crimson #EE0039 bleeding into deep burgundy #54091B,
 * clean paper-white surfaces, soft blush shadows, charcoal ink. Mirrors the reference gradient card.
 */
object Palette {
    const val BG = 0xFFFBF8F9.toInt()
    const val BG_BOTTOM = 0xFFF7EEF1.toInt()
    const val SHELL = 0xFFFFF5F7.toInt()
    const val CORE = 0xFFFFFFFF.toInt()
    const val CORE_HOVER = 0xFFFDEBF0.toInt()
    const val TEXT = 0xFF2A2326.toInt()
    const val TEXT_DIM = 0xFF6E5A62.toInt()
    const val TEXT_FAINT = 0xFF9A8A90.toInt()
    const val LINE = 0xFFEADCE0.toInt()
    const val LINE_SOFT = 0xFFF3E8EC.toInt()
    const val ACCENT = 0xFFEE0039.toInt()
    const val ACCENT_HOVER = 0xFFFF2D5A.toInt()
    const val ACCENT_DARK = 0xFFB3002B.toInt()
    const val BURGUNDY = 0xFF54091B.toInt()
    const val PINK = 0xFFFFD6DF.toInt()
    const val ON_GRADIENT = 0xFFFFFFFF.toInt()
    const val ON_GRADIENT_DIM = 0xCCFFFFFF.toInt()
    const val ON_GRADIENT_FAINT = 0x88FFFFFF.toInt()
    const val ERROR = 0xFFB00020.toInt()
    const val OK = 0xFF1E8A5A.toInt()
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
            px[i] = Color.argb(a, 255, 255, 255)
        }
        val bmp = Bitmap.createBitmap(px, n, n, Bitmap.Config.ARGB_8888)
        noiseShader = BitmapShader(bmp, Shader.TileMode.REPEAT, Shader.TileMode.REPEAT)
    }

    /**
     * Reference composition: diagonal burgundy gradient wave filling the upper screen with a soft
     * shadowed edge, clean paper/blush lower area, and subtle analog grain.
     */
    fun background(c: Canvas, w: Float, h: Float, @Suppress("UNUSED_PARAMETER") glowCx: Float = 0f,
                   @Suppress("UNUSED_PARAMETER") glowCy: Float = 0f, @Suppress("UNUSED_PARAMETER") glowR: Float = 0f) {
        c.drawColor(Palette.BG)
        fill.shader = LinearGradient(
            0f, h * 0.40f, 0f, h,
            intArrayOf(0xFFFDFAFA.toInt(), Palette.BG_BOTTOM),
            floatArrayOf(0f, 1f), Shader.TileMode.CLAMP
        )
        fill.alpha = 255
        c.drawRect(0f, 0f, w, h, fill)

        val yL = h * 0.57f
        val yR = h * 0.40f
        // soft diagonal drop shadow under the burgundy wave
        val shadow = Path()
        shadow.moveTo(0f, yL)
        shadow.lineTo(w, yR)
        shadow.lineTo(w, yR + 46f)
        shadow.lineTo(0f, yL + 46f)
        shadow.close()
        fill.shader = LinearGradient(
            0f, yR, 0f, yL + 46f,
            intArrayOf(0x2A54091B, 0x0054091B), floatArrayOf(0f, 1f), Shader.TileMode.CLAMP
        )
        fill.alpha = 255
        c.drawPath(shadow, fill)

        val band = Path()
        band.moveTo(0f, 0f)
        band.lineTo(w, 0f)
        band.lineTo(w, yR)
        band.lineTo(0f, yL)
        band.close()
        fill.shader = LinearGradient(
            0f, 0f, w, yL,
            intArrayOf(Palette.ACCENT, 0xFFB4002C.toInt(), Palette.BURGUNDY),
            floatArrayOf(0f, 0.46f, 1f), Shader.TileMode.CLAMP
        )
        fill.alpha = 255
        c.drawPath(band, fill)

        c.save()
        c.clipPath(band)
        fill.shader = RadialGradient(
            w * 0.18f, h * 0.04f, w * 0.66f,
            intArrayOf(0x40FF4D6A, 0x00EE0039), floatArrayOf(0f, 1f), Shader.TileMode.CLAMP
        )
        fill.alpha = 255
        c.drawRect(0f, 0f, w, yL + 60f, fill)
        c.restore()

        fill.shader = null
        ensureNoise()
        fill.shader = noiseShader
        fill.alpha = 9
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

    /** Clean white/blush rounded card with soft burgundy shadow and hairline border. */
    fun panel(c: Canvas, r: RectF, rad: Float, u: Float = 1f, shell: Int = Palette.SHELL, core: Int = Palette.CORE) {
        fill.shader = null
        fill.alpha = 255
        fill.color = 0x1454091B
        c.drawRoundRect(RectF(r.left + 1f * u, r.top + 9f * u, r.right - 1f * u, r.bottom + 9f * u), rad, rad, fill)
        fill.color = 0x0A54091B
        c.drawRoundRect(RectF(r.left - 4f * u, r.top + 6f * u, r.right + 4f * u, r.bottom + 14f * u), rad + 4f * u, rad + 4f * u, fill)
        fill.color = shell
        c.drawRoundRect(r, rad, rad, fill)
        stroke.color = Palette.LINE
        stroke.strokeWidth = 1.3f * u
        stroke.pathEffect = null
        c.drawRoundRect(r, rad, rad, stroke)
        val inset = 2.5f * u
        val rr = RectF(r.left + inset, r.top + inset, r.right - inset, r.bottom - inset)
        val ir = (rad - inset).coerceAtLeast(1f)
        fill.color = core
        c.drawRoundRect(rr, ir, ir, fill)
        c.save()
        val clip = Path()
        clip.addRoundRect(rr, ir, ir, Path.Direction.CW)
        c.clipPath(clip)
        stroke.color = 0xCCFFFFFF.toInt()
        stroke.strokeWidth = 1.1f * u
        c.drawLine(rr.left + 30f * u, rr.top + 1.1f * u, rr.right - 30f * u, rr.top + 1.1f * u, stroke)
        c.restore()
        stroke.pathEffect = null
    }

    /** Signature reference gradient card: #EE0039 bleeding diagonally into #54091B with rounded corners. */
    fun gradientPanel(c: Canvas, r: RectF, rad: Float, u: Float = 1f) {
        fill.shader = null
        fill.alpha = 255
        fill.color = 0x2454091B
        c.drawRoundRect(RectF(r.left + 2f * u, r.top + 13f * u, r.right - 2f * u, r.bottom + 13f * u), rad, rad, fill)
        fill.color = 0x1254091B
        c.drawRoundRect(RectF(r.left - 5f * u, r.top + 9f * u, r.right + 5f * u, r.bottom + 18f * u), rad + 5f * u, rad + 5f * u, fill)
        fill.shader = LinearGradient(
            r.left, r.top, r.right, r.bottom,
            intArrayOf(Palette.ACCENT, 0xFFB0002C.toInt(), Palette.BURGUNDY),
            floatArrayOf(0f, 0.45f, 1f), Shader.TileMode.CLAMP
        )
        fill.alpha = 255
        c.drawRoundRect(r, rad, rad, fill)
        fill.shader = null
        c.save()
        val clip = Path()
        clip.addRoundRect(r, rad, rad, Path.Direction.CW)
        c.clipPath(clip)
        fill.shader = RadialGradient(
            r.left + r.width() * 0.14f, r.top, r.width() * 0.78f,
            intArrayOf(0x42FF7A92, 0x00EE0039), floatArrayOf(0f, 1f), Shader.TileMode.CLAMP
        )
        fill.alpha = 255
        c.drawRect(r, fill)
        fill.shader = null
        c.restore()
        stroke.pathEffect = null
        stroke.color = 0x3DFFFFFF
        stroke.strokeWidth = 1.4f * u
        c.drawRoundRect(RectF(r.left + 1f * u, r.top + 1f * u, r.right - 1f * u, r.bottom - 1f * u), (rad - 1f * u).coerceAtLeast(1f), (rad - 1f * u).coerceAtLeast(1f), stroke)
    }

    /** Reference pill: rounded capsule with strong crimson→burgundy gradient. */
    fun gradientPill(c: Canvas, r: RectF, u: Float = 1f) {
        val rad = r.height() / 2f
        fill.shader = null
        fill.alpha = 255
        fill.color = 0x1F54091B
        c.drawRoundRect(RectF(r.left + 1f * u, r.top + 5f * u, r.right - 1f * u, r.bottom + 5f * u), rad, rad, fill)
        fill.shader = LinearGradient(
            r.left, r.top, r.right, r.bottom,
            intArrayOf(Palette.ACCENT, Palette.ACCENT_DARK, Palette.BURGUNDY),
            floatArrayOf(0f, 0.55f, 1f), Shader.TileMode.CLAMP
        )
        fill.alpha = 255
        c.drawRoundRect(r, rad, rad, fill)
        fill.shader = null
        fill.alpha = 255
    }

    fun hr(c: Canvas, x0: Float, x1: Float, y: Float, color: Int = Palette.LINE, w: Float = 1.2f) {
        stroke.pathEffect = null
        stroke.color = color
        stroke.strokeWidth = w
        c.drawLine(x0, y, x1, y, stroke)
    }

    fun vr(c: Canvas, x: Float, y0: Float, y1: Float, color: Int = Palette.LINE, w: Float = 1.2f) {
        stroke.pathEffect = null
        stroke.color = color
        stroke.strokeWidth = w
        c.drawLine(x, y0, x, y1, stroke)
    }

    /** Textured-Infinity brand mark: a hand-drawn brush-ring infinity loop. */
    fun mark(c: Canvas, x: Float, y: Float, size: Float, color: Int = Palette.ACCENT, sw: Float = 2.4f) {
        stroke.pathEffect = null
        stroke.color = color
        stroke.strokeWidth = sw
        stroke.strokeCap = Paint.Cap.ROUND
        stroke.strokeJoin = Paint.Join.ROUND
        val cx = x + size * 0.5f
        val cy = y + size * 0.5f
        val rx = size * 0.46f
        val ry = size * 0.31f
        val p = Path()
        p.moveTo(cx, cy)
        p.cubicTo(cx + rx * 0.26f, cy - ry * 1.35f, cx + rx, cy - ry * 1.12f, cx + rx, cy)
        p.cubicTo(cx + rx, cy + ry * 1.12f, cx + rx * 0.26f, cy + ry * 1.35f, cx, cy)
        p.cubicTo(cx - rx * 0.26f, cy + ry * 1.35f, cx - rx, cy + ry * 1.12f, cx - rx, cy)
        p.cubicTo(cx - rx, cy - ry * 1.12f, cx - rx * 0.26f, cy - ry * 1.35f, cx, cy)
        c.drawPath(p, stroke)
    }

    fun dot(c: Canvas, x: Float, y: Float, r: Float, color: Int) {
        fill.shader = null
        fill.alpha = 255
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
