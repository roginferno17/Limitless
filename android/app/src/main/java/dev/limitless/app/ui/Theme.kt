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

/** Bundled Geist / Geist Mono / Instrument Serif faces (assets/fonts). */
object Fonts {
    lateinit var regular: Typeface
    lateinit var medium: Typeface
    lateinit var semi: Typeface
    lateinit var mono: Typeface
    lateinit var monoMedium: Typeface
    lateinit var serif: Typeface

    fun init(ctx: Context) {
        if (::regular.isInitialized) return
        val a = ctx.applicationContext.assets
        regular = Typeface.createFromAsset(a, "fonts/Geist-Regular.ttf")
        medium = Typeface.createFromAsset(a, "fonts/Geist-Medium.ttf")
        semi = Typeface.createFromAsset(a, "fonts/Geist-SemiBold.ttf")
        mono = Typeface.createFromAsset(a, "fonts/GeistMono-Regular.ttf")
        monoMedium = Typeface.createFromAsset(a, "fonts/GeistMono-Medium.ttf")
        serif = try {
            Typeface.createFromAsset(a, "fonts/InstrumentSerif-Regular.ttf")
        } catch (_: Throwable) {
            Typeface.SERIF
        }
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
    const val TEXT = 0xFFF5EFF1.toInt()
    const val TEXT_DIM = 0xFFB3A6AB.toInt()
    const val TEXT_FAINT = 0xFF7C6F75.toInt()
    const val LINE = 0xFF3B2B32.toInt()
    const val LINE_SOFT = 0xFF281D23.toInt()
    const val ACCENT = 0xFFEE0039.toInt()
    const val ACCENT_BRIGHT = 0xFFFF3B66.toInt()
    const val ACCENT_DARK = 0xFFB3002B.toInt()
    const val BURGUNDY = 0xFF54091B.toInt()
    const val PINK = 0xFFFFB1C4.toInt()
    const val ON_GRADIENT = 0xFFFFFFFF.toInt()
    const val ON_GRADIENT_DIM = 0xCCFFFFFF.toInt()
    const val ON_GRADIENT_FAINT = 0x88FFFFFF.toInt()
    const val ERROR = 0xFFFF7B86.toInt()
}

/** Shared drawing primitives for the native Canvas UI. UI thread only. */
object Art {
    val tp = Paint(Paint.ANTI_ALIAS_FLAG)
    val fill = Paint(Paint.ANTI_ALIAS_FLAG)
    private val scratch = RectF()
    val stroke = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeCap = Paint.Cap.ROUND
        strokeJoin = Paint.Join.ROUND
    }

    private val markPath = Path().apply {
        // Normalized 100x100 box; drawn scaled/translated by mark() so no Path alloc per frame.
        val cx = 50f; val cy = 50f; val rx = 46f; val ry = 31f
        moveTo(cx, cy)
        cubicTo(cx + rx * 0.26f, cy - ry * 1.35f, cx + rx, cy - ry * 1.12f, cx + rx, cy)
        cubicTo(cx + rx, cy + ry * 1.12f, cx + rx * 0.26f, cy + ry * 1.35f, cx, cy)
        cubicTo(cx - rx * 0.26f, cy + ry * 1.35f, cx - rx, cy + ry * 1.12f, cx - rx, cy)
        cubicTo(cx - rx, cy - ry * 1.12f, cx - rx * 0.26f, cy - ry * 1.35f, cx, cy)
    }

    private var noiseShader: BitmapShader? = null
    private var bgW = -1f
    private var bgH = -1f
    private var bgBase: LinearGradient? = null
    private var bgGlowTopLeft: RadialGradient? = null
    private var bgGlowRight: RadialGradient? = null
    private var bgVignette: RadialGradient? = null

    private fun ensureBackground(w: Float, h: Float) {
        if (bgW == w && bgH == h && bgBase != null) return
        bgW = w
        bgH = h
        bgBase = LinearGradient(
            0f, 0f, 0f, h,
            intArrayOf(Palette.BG, 0xFF0E090C.toInt(), Palette.BG_BOTTOM),
            floatArrayOf(0f, 0.55f, 1f), Shader.TileMode.CLAMP
        )
        bgGlowTopLeft = RadialGradient(
            w * 0.16f, -h * 0.08f, w * 0.72f,
            intArrayOf(0x6654091B.toInt(), 0x2254091B, 0x0054091B),
            floatArrayOf(0f, 0.55f, 1f), Shader.TileMode.CLAMP
        )
        bgGlowRight = RadialGradient(
            w * 0.88f, h * 0.42f, w * 0.55f,
            intArrayOf(0x2EEE0039, 0x10B3002B, 0x00000000),
            floatArrayOf(0f, 0.45f, 1f), Shader.TileMode.CLAMP
        )
        bgVignette = RadialGradient(
            w * 0.5f, h * 0.55f, w * 0.72f,
            intArrayOf(0x00000000, 0x00000000, 0x66000000),
            floatArrayOf(0f, 0.62f, 1f), Shader.TileMode.CLAMP
        )
    }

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
    fun background(c: Canvas, w: Float, h: Float) {
        ensureBackground(w, h)
        c.drawColor(Palette.BG)
        fill.alpha = 255
        fill.shader = bgBase
        c.drawRect(0f, 0f, w, h, fill)
        fill.shader = bgGlowTopLeft
        c.drawRect(0f, 0f, w, h * 0.75f, fill)
        fill.shader = bgGlowRight
        c.drawRect(0f, 0f, w, h, fill)
        fill.shader = bgVignette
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
    ) {
        tp.color = color
        tp.textSize = sz(size)
        tp.typeface = face
        tp.textAlign = align
        tp.letterSpacing = spacing
        c.drawText(str, x, y, tp)
    }

    /** Draws text and returns its measured advance (only for callers laying out following text). */
    fun textW(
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

    private val fitCap = 32
    private val fitStr = arrayOfNulls<String>(fitCap)
    private val fitSize = FloatArray(fitCap)
    private val fitFace = arrayOfNulls<Typeface>(fitCap)
    private val fitSpacing = FloatArray(fitCap)
    private val fitMaxW = FloatArray(fitCap)
    private val fitRes = arrayOfNulls<String>(fitCap)
    private var fitNext = 0

    fun fit(s: String, size: Float, face: Typeface, spacing: Float, maxW: Float): String {
        if (maxW <= 1f) return ""
        for (i in 0 until fitCap) {
            if (fitStr[i] == s && fitFace[i] === face && fitSize[i] == size &&
                fitSpacing[i] == spacing && fitMaxW[i] == maxW) {
                return fitRes[i]!!
            }
        }
        var res = s
        if (measure(s, size, face, spacing) > maxW) {
            var found = false
            var n = s.length
            while (n > 1) {
                n--
                val t = s.substring(0, n).trimEnd() + "..."
                if (measure(t, size, face, spacing) <= maxW) { res = t; found = true; break }
            }
            if (!found) res = "..."
        }
        fitStr[fitNext] = s
        fitSize[fitNext] = size
        fitFace[fitNext] = face
        fitSpacing[fitNext] = spacing
        fitMaxW[fitNext] = maxW
        fitRes[fitNext] = res
        fitNext = (fitNext + 1) % fitCap
        return res
    }

    /**
     * Obsidian instrument panel: layered rounded card with black drop shadow, subtle burgundy rim,
     * hairline border and soft top highlight. `shell`/`core` let callers tint pressed/active states.
     */
    fun panel(
        c: Canvas, r: RectF, rad: Float, u: Float = 1f, shell: Int = Palette.SHELL, core: Int = Palette.CORE,
        coreShader: Shader? = null
    ) {
        fill.shader = null
        fill.alpha = 255
        fill.color = 0x88000000.toInt()
        scratch.set(r.left - 2f * u, r.top + 8f * u, r.right + 2f * u, r.bottom + 14f * u)
        c.drawRoundRect(scratch, rad + 2f * u, rad + 2f * u, fill)
        fill.color = shell
        c.drawRoundRect(r, rad, rad, fill)
        val inset = 1.6f * u
        scratch.set(r.left + inset, r.top + inset, r.right - inset, r.bottom - inset)
        val ir = (rad - inset).coerceAtLeast(1f)
        // One gradient core (top sheen -> core -> darker base) replaces clipped overlay passes.
        // Callers with fixed geometry cache the shader; dynamic callers still get the fallback.
        fill.shader = coreShader ?: LinearGradient(r.left, r.top, r.right, r.bottom,
            intArrayOf(
                mix(core, 0xFFFFFFFF.toInt(), 0.07f),
                core,
                mix(core, 0xFF000000.toInt(), 0.24f)
            ),
            floatArrayOf(0f, 0.46f, 1f), Shader.TileMode.CLAMP)
        fill.alpha = 255
        c.drawRoundRect(scratch, ir, ir, fill)
        fill.shader = null
        stroke.pathEffect = null
        stroke.color = Palette.LINE
        stroke.strokeWidth = 1.25f * u
        c.drawRoundRect(r, rad, rad, stroke)
        stroke.color = 0x18FFFFFF
        stroke.strokeWidth = 1.0f * u
        c.drawLine(r.left + 26f * u, r.top + 1.5f * u, r.right - 26f * u, r.top + 1.5f * u, stroke)
    }

    /** Signature gradient card: #EE0039 bleeding diagonally into deep #54091B/black. */
    fun gradientPanel(c: Canvas, r: RectF, rad: Float, u: Float = 1f, panelShader: Shader? = null) {
        fill.shader = null
        fill.alpha = 255
        fill.color = 0x88000000.toInt()
        scratch.set(r.left - 2f * u, r.top + 9f * u, r.right + 2f * u, r.bottom + 15f * u)
        c.drawRoundRect(scratch, rad + 2f * u, rad + 2f * u, fill)
        fill.shader = panelShader ?: LinearGradient(
            r.left, r.top, r.right, r.bottom,
            intArrayOf(Palette.ACCENT_BRIGHT, Palette.ACCENT, Palette.BURGUNDY, 0xFF230A11.toInt()),
            floatArrayOf(0f, 0.32f, 0.74f, 1f), Shader.TileMode.CLAMP
        )
        fill.alpha = 255
        c.drawRoundRect(r, rad, rad, fill)
        fill.shader = null
        stroke.pathEffect = null
        stroke.color = 0x40FFFFFF
        stroke.strokeWidth = 1.35f * u
        c.drawRoundRect(r, rad, rad, stroke)
        stroke.color = 0x2EFFFFFF
        stroke.strokeWidth = 1.0f * u
        c.drawLine(r.left + rad, r.top + 2f * u, r.right - rad, r.top + 2f * u, stroke)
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
     * iPhone Control Center style slider: thick glass capsule track, white filled capsule (no
     * separate knob), soft glow/gloss, and an adaptive icon inside the left end. Used for master
     * volume / brightness / app volume sliders across Deck and Island.
     */
    fun slider(
        c: Canvas, track: RectF, frac: Float, u: Float,
        active: Boolean = true, dim: Boolean = false,
        icon: Int = 0, pressed: Boolean = false, lightCard: Boolean = false,
        trackShader: Shader? = null, fillShader: Shader? = null
    ): Float {
        val f = frac.coerceIn(0f, 1f)
        val h = track.height()
        val rad = h / 2f
        val cy = track.centerY()
        // soft drop shadow under the glass capsule
        fill.shader = null
        fill.alpha = 255
        fill.color = 0x55000000
        scratch.set(track.left, track.top + 2.0f * u, track.right, track.bottom + 3.0f * u)
        c.drawRoundRect(scratch, rad, rad, fill)
        // dark capsule track (single vertical gradient, rounded rect directly)
        fill.shader = trackShader ?: LinearGradient(
            0f, track.top, 0f, track.bottom,
            intArrayOf(if (lightCard) 0xFF221C1F.toInt() else 0xFF211B1E.toInt(),
                if (lightCard) 0xFF3A3134.toInt() else 0xFF3B3236.toInt()),
            floatArrayOf(0f, 1f), Shader.TileMode.CLAMP
        )
        fill.alpha = if (dim) 199 else 255
        c.drawRoundRect(track, rad, rad, fill)
        fill.shader = null
        fill.alpha = 255
        // white filled capsule: grows from left with rounded cap; no clipPath/gloss layers
        val fillW = if (f > 0.002f) maxOf(h, track.width() * f).coerceAtMost(track.width()) else 0f
        if (fillW > 0f) {
            val fr = track.left + fillW
            fill.color = if (dim) 0x2EFFFFFF else if (pressed) 0x4AFFFFFF else 0x30FFFFFF
            scratch.set(track.left - 1.5f * u, track.top - 1f * u, fr + 1.5f * u, track.bottom + 1f * u)
            c.drawRoundRect(scratch, rad + 1f * u, rad + 1f * u, fill)
            fill.shader = fillShader ?: LinearGradient(
                0f, track.top, 0f, track.bottom,
                intArrayOf(0xFFFFFFFF.toInt(), 0xFFF7F6F8.toInt(), 0xFFE3E2E6.toInt()),
                floatArrayOf(0f, 0.52f, 1f), Shader.TileMode.CLAMP
            )
            fill.alpha = if (dim) 153 else 255
            scratch.set(track.left, track.top, fr, track.bottom)
            c.drawRoundRect(scratch, rad, rad, fill)
            fill.shader = null
            fill.alpha = 255
        }
        // hairline rim
        stroke.pathEffect = null
        stroke.color = if (lightCard) 0x3DFFFFFF else 0x36FFFFFF
        stroke.strokeWidth = 1.1f * u
        c.drawRoundRect(track, rad, rad, stroke)
        // icon inside left end; turns dark ink when covered by the white fill (like iOS Control Center)
        if (icon != 0) {
            val isz = (h * 0.46f).coerceIn(10f * u, 24f * u)
            val icx = track.left + h * 0.56f
            val covered = fillW > icx - track.left - isz * 0.55f
            val col = when {
                covered && dim -> 0x991A1518.toInt()
                covered -> 0xFF1A1518.toInt()
                dim -> 0x66FFFFFF
                else -> 0xCCFFFFFF.toInt()
            }
            Icons.draw(c, icon, icx, cy, isz, col, (1.9f * u).coerceAtLeast(1f))
        }
        return track.left + track.width() * f
    }

    /** Small iOS-style switch used in Deck rows. */
    fun switch(c: Canvas, r: RectF, on: Boolean, u: Float, enabled: Boolean = true, onShader: Shader? = null) {
        val rad = r.height() / 2f
        fill.shader = null
        fill.alpha = 255
        if (on) {
            fill.shader = onShader ?: LinearGradient(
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

    /** Textured-Infinity brand mark: a hand-drawn brush-ring infinity loop. */
    fun mark(c: Canvas, x: Float, y: Float, size: Float, color: Int = Palette.ACCENT, sw: Float = 2.4f) {
        val s = size / 100f
        if (s <= 0f) return
        stroke.pathEffect = null
        stroke.color = color
        stroke.strokeWidth = sw / s
        c.save()
        c.translate(x, y)
        c.scale(s, s)
        c.drawPath(markPath, stroke)
        c.restore()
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

    /** Draws text vertically centered on cy using the paint's own metrics (no FontMetrics alloc). */
    fun textC(
        c: Canvas, str: String, x: Float, cy: Float, size: Float, color: Int,
        face: Typeface = Fonts.regular, align: Paint.Align = Paint.Align.LEFT, spacing: Float = 0f
    ) {
        val sz = sz(size)
        tp.color = color
        tp.textSize = sz
        tp.typeface = face
        tp.textAlign = align
        tp.letterSpacing = spacing
        val baseY = cy - (tp.ascent() + tp.descent()) * 0.5f
        c.drawText(str, x, baseY, tp)
    }
}
