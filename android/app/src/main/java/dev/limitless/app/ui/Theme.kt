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
 * Limitless "Obsidian / Burgundy" palette: near-black obsidian surfaces, deep burgundy washes,
 * signature crimson #EE0039 -> #54091B accents and clean white typography.
 */
object Palette {
    const val BG = 0xFF090708.toInt()
    const val BG_BOTTOM = 0xFF120C0F.toInt()
    const val SHELL = 0xFF1E1519.toInt()
    const val CORE = 0xFF130F11.toInt()
    const val CORE_HOVER = 0xFF281A21.toInt()
    const val TEXT = 0xFFF5EFF1.toInt()
    const val TEXT_DIM = 0xFFB3A6AB.toInt()
    const val TEXT_FAINT = 0xFF7C6F75.toInt()
    const val LINE = 0xFF3B2B32.toInt()
    const val LINE_SOFT = 0xFF281D23.toInt()
    const val ACCENT = 0xFFEE0039.toInt()
    const val ACCENT_BRIGHT = 0xFFFF3B66.toInt()
    const val ACCENT_HOVER = 0xFFFF4D73.toInt()
    const val ACCENT_DARK = 0xFFB3002B.toInt()
    const val BURGUNDY = 0xFF54091B.toInt()
    const val BURGUNDY_DEEP = 0xFF2A0A12.toInt()
    const val BURGUNDY_BRIGHT = 0xFF7C0F29.toInt()
    const val PINK = 0xFFFFB1C4.toInt()
    const val ON_GRADIENT = 0xFFFFFFFF.toInt()
    const val ON_GRADIENT_DIM = 0xCCFFFFFF.toInt()
    const val ON_GRADIENT_FAINT = 0x88FFFFFF.toInt()
    const val ERROR = 0xFFFF7B86.toInt()
    const val OK = 0xFF5AD69D.toInt()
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
            val a = if (v > 158) (v - 158) * 2 else 0
            px[i] = Color.argb(a, 255, 255, 255)
        }
        val bmp = Bitmap.createBitmap(px, n, n, Bitmap.Config.ARGB_8888)
        noiseShader = BitmapShader(bmp, Shader.TileMode.REPEAT, Shader.TileMode.REPEAT)
    }

    /**
     * Obsidian backdrop: near-black vertical gradient, a restrained burgundy glow bleeding from the
     * upper-left/right, soft vignette and subtle analog grain.
     */
    fun background(c: Canvas, w: Float, h: Float, @Suppress("UNUSED_PARAMETER") glowCx: Float = 0f,
                   @Suppress("UNUSED_PARAMETER") glowCy: Float = 0f, @Suppress("UNUSED_PARAMETER") glowR: Float = 0f) {
        c.drawColor(Palette.BG)
        fill.shader = LinearGradient(
            0f, 0f, 0f, h,
            intArrayOf(Palette.BG, 0xFF0E090C.toInt(), Palette.BG_BOTTOM),
            floatArrayOf(0f, 0.55f, 1f), Shader.TileMode.CLAMP
        )
        fill.alpha = 255
        c.drawRect(0f, 0f, w, h, fill)
        fill.shader = RadialGradient(
            w * 0.16f, -h * 0.08f, w * 0.72f,
            intArrayOf(0x6654091B.toInt(), 0x2254091B, 0x0054091B),
            floatArrayOf(0f, 0.55f, 1f), Shader.TileMode.CLAMP
        )
        fill.alpha = 255
        c.drawRect(0f, 0f, w, h * 0.75f, fill)
        fill.shader = RadialGradient(
            w * 0.88f, h * 0.42f, w * 0.55f,
            intArrayOf(0x2EEE0039, 0x10B3002B, 0x00000000),
            floatArrayOf(0f, 0.45f, 1f), Shader.TileMode.CLAMP
        )
        fill.alpha = 255
        c.drawRect(0f, 0f, w, h, fill)
        fill.shader = RadialGradient(
            w * 0.5f, h * 0.55f, w * 0.72f,
            intArrayOf(0x00000000, 0x00000000, 0x66000000),
            floatArrayOf(0f, 0.62f, 1f), Shader.TileMode.CLAMP
        )
        fill.alpha = 255
        c.drawRect(0f, 0f, w, h, fill)
        fill.shader = null
        ensureNoise()
        fill.shader = noiseShader
        fill.alpha = 8
        c.drawRect(0f, 0f, w, h, fill)
        fill.alpha = 255
        fill.shader = null
    }

    /** Micro/body type gets a slight optical boost so labels stay legible on the 11-inch panel. */
    private fun sz(size: Float): Float = if (size < 26f) size * 1.14f else size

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
        if (maxW <= 1f) return ""
        if (measure(s, size, face, spacing) <= maxW) return s
        var n = s.length
        while (n > 1) {
            n--
            val t = s.substring(0, n).trimEnd() + "..."
            if (measure(t, size, face, spacing) <= maxW) return t
        }
        return "..."
    }

    /**
     * Obsidian instrument panel: layered rounded card with black drop shadow, subtle burgundy rim,
     * hairline border and soft top highlight. `shell`/`core` let callers tint pressed/active states.
     */
    fun panel(c: Canvas, r: RectF, rad: Float, u: Float = 1f, shell: Int = Palette.SHELL, core: Int = Palette.CORE) {
        fill.shader = null
        fill.alpha = 255
        fill.color = 0x99000000.toInt()
        c.drawRoundRect(RectF(r.left - 2f * u, r.top + 9f * u, r.right + 2f * u, r.bottom + 15f * u), rad + 2f * u, rad + 2f * u, fill)
        fill.color = 0x55000000.toInt()
        c.drawRoundRect(RectF(r.left, r.top + 5f * u, r.right, r.bottom + 9f * u), rad, rad, fill)
        fill.color = shell
        c.drawRoundRect(r, rad, rad, fill)
        stroke.color = Palette.LINE
        stroke.strokeWidth = 1.3f * u
        stroke.pathEffect = null
        c.drawRoundRect(r, rad, rad, stroke)
        val inset = 1.6f * u
        val rr = RectF(r.left + inset, r.top + inset, r.right - inset, r.bottom - inset)
        val ir = (rad - inset).coerceAtLeast(1f)
        fill.color = core
        c.drawRoundRect(rr, ir, ir, fill)
        // subtle top edge highlight + inner burgundy glow on the upper-left
        c.save()
        val clip = Path()
        clip.addRoundRect(rr, ir, ir, Path.Direction.CW)
        c.clipPath(clip)
        fill.shader = LinearGradient(
            rr.left, rr.top, rr.right, rr.bottom,
            intArrayOf(0x14FFFFFF, 0x05FFFFFF, 0x0054091B),
            floatArrayOf(0f, 0.35f, 1f), Shader.TileMode.CLAMP
        )
        fill.alpha = 255
        c.drawRect(rr, fill)
        fill.shader = RadialGradient(
            rr.left, rr.top, rr.width() * 0.6f,
            intArrayOf(0x22EE0039, 0x00EE0039), floatArrayOf(0f, 1f), Shader.TileMode.CLAMP
        )
        fill.alpha = 255
        c.drawRect(rr, fill)
        fill.shader = null
        stroke.color = 0x18FFFFFF
        stroke.strokeWidth = 1.0f * u
        c.drawLine(rr.left + 26f * u, rr.top + 1.0f * u, rr.right - 26f * u, rr.top + 1.0f * u, stroke)
        c.restore()
        stroke.pathEffect = null
    }

    /** Signature gradient card: #EE0039 bleeding diagonally into deep #54091B/black with soft glow. */
    fun gradientPanel(c: Canvas, r: RectF, rad: Float, u: Float = 1f) {
        fill.shader = null
        fill.alpha = 255
        fill.color = 0xAA000000.toInt()
        c.drawRoundRect(RectF(r.left - 2f * u, r.top + 11f * u, r.right + 2f * u, r.bottom + 17f * u), rad + 2f * u, rad + 2f * u, fill)
        fill.shader = LinearGradient(
            r.left, r.top, r.right, r.bottom,
            intArrayOf(Palette.ACCENT, 0xFF9E0027.toInt(), Palette.BURGUNDY, 0xFF230A11.toInt()),
            floatArrayOf(0f, 0.36f, 0.74f, 1f), Shader.TileMode.CLAMP
        )
        fill.alpha = 255
        c.drawRoundRect(r, rad, rad, fill)
        fill.shader = null
        c.save()
        val clip = Path()
        clip.addRoundRect(r, rad, rad, Path.Direction.CW)
        c.clipPath(clip)
        fill.shader = RadialGradient(
            r.left + r.width() * 0.16f, r.top, r.width() * 0.82f,
            intArrayOf(0x4DFF7A92, 0x14EE0039, 0x00000000), floatArrayOf(0f, 0.5f, 1f), Shader.TileMode.CLAMP
        )
        fill.alpha = 255
        c.drawRect(r, fill)
        fill.shader = null
        c.restore()
        stroke.pathEffect = null
        stroke.color = 0x40FFFFFF
        stroke.strokeWidth = 1.4f * u
        c.drawRoundRect(RectF(r.left + 1f * u, r.top + 1f * u, r.right - 1f * u, r.bottom - 1f * u), (rad - 1f * u).coerceAtLeast(1f), (rad - 1f * u).coerceAtLeast(1f), stroke)
    }

    /** Reference pill: rounded capsule with strong crimson -> burgundy gradient. */
    fun gradientPill(c: Canvas, r: RectF, u: Float = 1f) {
        val rad = r.height() / 2f
        fill.shader = null
        fill.alpha = 255
        fill.color = 0x88000000.toInt()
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

    /** Dark inner surface (for cards nested inside panels). */
    fun inset(c: Canvas, r: RectF, rad: Float, u: Float = 1f, color: Int = 0xFF1A1216.toInt(), border: Int = 0xFF2B1F25.toInt()) {
        fill.shader = null
        fill.alpha = 255
        fill.color = color
        c.drawRoundRect(r, rad, rad, fill)
        stroke.pathEffect = null
        stroke.color = border
        stroke.strokeWidth = 1.1f * u
        c.drawRoundRect(r, rad, rad, stroke)
    }

    /**
     * Custom dark slider: recessed track, crimson gradient fill and a crisp white knob with soft halo.
     * `track` is the full hit track; frac is 0..1. Returns the knob center x.
     */
    fun slider(c: Canvas, track: RectF, frac: Float, u: Float, active: Boolean = true, dim: Boolean = false): Float {
        val f = frac.coerceIn(0f, 1f)
        val h = track.height()
        val cy = track.centerY()
        val rad = h / 2f
        fill.shader = null
        fill.alpha = 255
        fill.color = if (dim) 0xFF241A1F.toInt() else 0xFF2B1E24.toInt()
        c.drawRoundRect(track, rad, rad, fill)
        val knobR = (h * 0.42f + 7f * u).coerceAtLeast(9f * u)
        val kx = track.left + knobR * 0.2f + (track.width() - knobR * 0.4f) * f
        val fillR = RectF(track.left, track.top, maxOf(track.left + h, kx), track.bottom)
        if (f > 0.001f) {
            if (active && !dim) {
                fill.shader = LinearGradient(
                    track.left, cy, track.right, cy,
                    intArrayOf(Palette.ACCENT, Palette.ACCENT_BRIGHT, Palette.BURGUNDY_BRIGHT),
                    floatArrayOf(0f, 0.45f, 1f), Shader.TileMode.CLAMP
                )
                fill.alpha = 255
                c.drawRoundRect(fillR, rad, rad, fill)
                fill.shader = null
            } else {
                fill.color = if (dim) 0xFF4A3A41.toInt() else 0xFFB0002C.toInt()
                c.drawRoundRect(fillR, rad, rad, fill)
            }
        }
        // knob halo + white knob
        fill.color = 0x33FFFFFF
        c.drawCircle(kx, cy, knobR + 4f * u, fill)
        fill.color = 0x66000000
        c.drawCircle(kx, cy + 2.0f * u, knobR, fill)
        fill.color = if (dim) 0xFF9C8F94.toInt() else Palette.TEXT
        c.drawCircle(kx, cy, knobR, fill)
        stroke.color = 0x24FFFFFF
        stroke.strokeWidth = 1.0f * u
        c.drawCircle(kx, cy, track.height() * 0.5f, stroke)
        return kx
    }

    /** Small iOS-style switch used in Deck rows. */
    fun switch(c: Canvas, r: RectF, on: Boolean, u: Float, enabled: Boolean = true) {
        val rad = r.height() / 2f
        fill.shader = null
        fill.alpha = 255
        if (on) {
            fill.shader = LinearGradient(
                r.left, r.top, r.right, r.bottom,
                intArrayOf(Palette.ACCENT, Palette.BURGUNDY), floatArrayOf(0f, 1f), Shader.TileMode.CLAMP
            )
            c.drawRoundRect(r, rad, rad, fill)
            fill.shader = null
        } else {
            fill.color = 0xFF251B20.toInt()
            c.drawRoundRect(r, rad, rad, fill)
            stroke.pathEffect = null
            stroke.color = Palette.LINE
            stroke.strokeWidth = 1.1f * u
            c.drawRoundRect(r, rad, rad, stroke)
        }
        val kr = rad - 3.5f * u
        val cx = if (on) r.right - rad else r.left + rad
        fill.color = if (!enabled) 0xFF9A8D92.toInt() else Palette.TEXT
        c.drawCircle(cx, r.centerY(), kr, fill)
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
