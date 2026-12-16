package dev.limitless.app.ui

import android.graphics.Canvas
import android.graphics.Color
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RadialGradient
import android.graphics.RectF
import android.graphics.Shader

/**
 * Experimental "Violet Glass" Island theme: chunky 3D liquid-glass slabs, circular glowing glass
 * buttons, thick beveled neon rims and icy/pink refracted highlights inspired by the reference
 * violet glassmorphism artwork. [VioletGlassRenderer] instances are cheap and thread-isolated so
 * the UI thread (live shell/overlays) and the background cache renderer can draw concurrently.
 */
object VioletGlass {
    const val TEXT = 0xFFF4EDFF.toInt()
    const val TEXT_DIM = 0xFFC9B8EC.toInt()
    const val TEXT_FAINT = 0xFF9887BC.toInt()
    const val LILAC = 0xFFB79CFF.toInt()
    const val VIOLET = 0xFF8B5CFF.toInt()
    const val PINK = 0xFFFF7AD9.toInt()
    const val MAGENTA = 0xFFE05BFF.toInt()
    const val CYAN = 0xFF9FE4FF.toInt()
    const val ICE = 0xFFF3FAFF.toInt()
    const val ICON_DARK = 0xFF171128.toInt()
    const val INK = 0xFF0D0918.toInt()
    const val INK2 = 0xFF171126.toInt()

    const val ORB_DARK = VioletGlassRenderer.ORB_DARK
    const val ORB_BRIGHT = VioletGlassRenderer.ORB_BRIGHT
    const val ORB_PINK = VioletGlassRenderer.ORB_PINK

    private val ui = VioletGlassRenderer()

    fun orbInk(style: Int): Int = ui.orbInk(style)
    fun panel(c: Canvas, r: RectF, rad: Float, u: Float, a: Float = 1f, hot: Boolean = false, active: Boolean = false) =
        ui.panel(c, r, rad, u, a, hot, active)
    fun orb(c: Canvas, cx: Float, cy: Float, r: Float, u: Float, style: Int = ORB_DARK, hot: Boolean = false) =
        ui.orb(c, cx, cy, r, u, style, hot)
    fun pill(c: Canvas, r: RectF, u: Float, active: Boolean, hot: Boolean) = ui.pill(c, r, u, active, hot)
    fun slider(c: Canvas, track: RectF, frac: Float, u: Float, dim: Boolean = false, icon: Int = 0, pressed: Boolean = false) =
        ui.slider(c, track, frac, u, dim, icon, pressed)
    fun divider(c: Canvas, x0: Float, x1: Float, y: Float, u: Float, a: Float = 1f) = ui.divider(c, x0, x1, y, u, a)
    fun hotTileOverlay(c: Canvas, r: RectF, rad: Float, u: Float, ocx: Float, ocy: Float, orbOuterR: Float) =
        ui.hotTileOverlay(c, r, rad, u, ocx, ocy, orbOuterR)
    fun hotOutline(c: Canvas, r: RectF, rad: Float, u: Float) = ui.hotOutline(c, r, rad, u)
    fun liquidPanel(c: Canvas, cur: RectF, rad: Float, u: Float, a: Float, phase: Float) =
        ui.liquidPanel(c, cur, rad, u, a, phase)
}

class VioletGlassRenderer {
    companion object {
        const val TEXT = 0xFFF4EDFF.toInt()
        const val TEXT_DIM = 0xFFC9B8EC.toInt()
        const val TEXT_FAINT = 0xFF9887BC.toInt()
        const val LILAC = 0xFFB79CFF.toInt()
        const val VIOLET = 0xFF8B5CFF.toInt()
        const val PINK = 0xFFFF7AD9.toInt()
        const val MAGENTA = 0xFFE05BFF.toInt()
        const val CYAN = 0xFF9FE4FF.toInt()
        const val ICE = 0xFFF3FAFF.toInt()
        const val ICON_DARK = 0xFF171128.toInt()
        const val INK = 0xFF0D0918.toInt()
        const val INK2 = 0xFF171126.toInt()
        const val ORB_DARK = 0
        const val ORB_BRIGHT = 1
        const val ORB_PINK = 2
    }

    private val fill = Paint(Paint.ANTI_ALIAS_FLAG or Paint.DITHER_FLAG)
    private val stroke = Paint(Paint.ANTI_ALIAS_FLAG or Paint.DITHER_FLAG).apply {
        style = Paint.Style.STROKE
        strokeCap = Paint.Cap.ROUND
        strokeJoin = Paint.Join.ROUND
    }
    private val clip = Path()
    private val tmp = RectF()
    private val tmp2 = RectF()

    fun alpha(color: Int, a: Float): Int {
        val aa = (Color.alpha(color) * a.coerceIn(0f, 1f)).toInt().coerceIn(0, 255)
        return (color and 0x00FFFFFF) or (aa shl 24)
    }

    fun orbInk(style: Int): Int = if (style == ORB_DARK) TEXT else ICON_DARK

    /** Chunky 3D glass slab: dark violet glass body, beveled glowing rim and top-left glare. */
    fun panel(
        c: Canvas, r: RectF, rad: Float, u: Float, a: Float = 1f,
        hot: Boolean = false, active: Boolean = false
    ) {
        // Colored outer bloom (icy cyan top-left -> violet -> magenta/pink bottom-right)
        fill.shader = LinearGradient(r.left, r.top, r.right, r.bottom,
            intArrayOf(alpha(CYAN, 0.28f * a), alpha(VIOLET, 0.14f * a), alpha(MAGENTA, 0.26f * a), alpha(PINK, 0.30f * a)),
            floatArrayOf(0f, 0.40f, 0.78f, 1f), Shader.TileMode.CLAMP)
        fill.alpha = 255
        tmp.set(r.left - 2.6f * u, r.top - 2.2f * u, r.right + 2.6f * u, r.bottom + 4.2f * u)
        c.drawRoundRect(tmp, rad + 2.6f * u, rad + 2.6f * u, fill)
        fill.shader = null
        // Deep purple drop shadow underneath
        fill.color = alpha(0xFF070414.toInt(), 0.72f * a)
        tmp.set(r.left - 1f * u, r.top + 5.5f * u, r.right + 1f * u, r.bottom + 9.5f * u)
        c.drawRoundRect(tmp, rad, rad, fill)
        // Main dark violet glass body (slightly translucent so the backdrop glass glows through)
        fill.shader = LinearGradient(r.left + 4f * u, r.top, r.right, r.bottom,
            intArrayOf(
                alpha(if (active) 0xFF6549BC.toInt() else 0xFF46337F.toInt(), 0.92f * a),
                alpha(if (active) 0xFF402B7E.toInt() else 0xFF281C50.toInt(), 0.93f * a),
                alpha(0xFF120C26.toInt(), 0.95f * a),
                alpha(0xFF24133A.toInt(), 0.95f * a)
            ),
            floatArrayOf(0f, 0.30f, 0.70f, 1f), Shader.TileMode.CLAMP)
        c.drawRoundRect(r, rad, rad, fill)
        fill.shader = null

        clip.reset()
        clip.addRoundRect(r, rad, rad, Path.Direction.CW)
        c.save()
        c.clipPath(clip)
        // Diagonal frosted sheen across the top-left
        fill.shader = LinearGradient(r.left, r.top, r.left + r.width() * 0.74f, r.top + r.height() * 0.92f,
            intArrayOf(alpha(0xFFFFFFFF.toInt(), 0.34f * a), alpha(0xFFE8DCFF.toInt(), 0.14f * a), 0x00FFFFFF),
            floatArrayOf(0f, 0.32f, 1f), Shader.TileMode.CLAMP)
        c.drawRect(r, fill)
        // Bright corner reflection near top-left
        fill.shader = RadialGradient(r.left + rad * 0.9f, r.top + rad * 0.55f, rad * 1.95f + 12f * u,
            intArrayOf(alpha(0xFFFFFFFF.toInt(), 0.44f * a), alpha(LILAC, 0.15f * a), 0x00FFFFFF),
            floatArrayOf(0f, 0.46f, 1f), Shader.TileMode.CLAMP)
        c.drawRect(r.left, r.top, r.right, r.top + r.height() * 0.56f, fill)
        // Pink/violet refracted glow along the bottom
        fill.shader = LinearGradient(r.left, r.bottom - r.height() * 0.62f, r.right, r.bottom,
            intArrayOf(0x00FFFFFF, alpha(MAGENTA, 0.10f * a), alpha(PINK, 0.27f * a)),
            floatArrayOf(0f, 0.52f, 1f), Shader.TileMode.CLAMP)
        c.drawRect(r, fill)
        // Dark depth toward bottom-right corner
        fill.shader = RadialGradient(r.right - rad * 0.3f, r.bottom + rad * 0.25f, rad * 2.5f + r.width() * 0.34f,
            intArrayOf(alpha(0xFF060311.toInt(), 0.64f * a), 0x00060311),
            floatArrayOf(0f, 1f), Shader.TileMode.CLAMP)
        c.drawRect(r, fill)
        fill.shader = null
        // Inset curved glass glint
        stroke.shader = LinearGradient(r.left + rad * 0.2f, r.top, r.left + r.width() * 0.72f, r.top + r.height() * 0.65f,
            intArrayOf(alpha(ICE, 0.95f * a), alpha(LILAC, 0.32f * a), 0x00FFFFFF),
            floatArrayOf(0f, 0.30f, 1f), Shader.TileMode.CLAMP)
        stroke.strokeWidth = (if (hot) 3.4f else 2.6f) * u
        tmp.set(r.left + 5.6f * u, r.top + 5.6f * u, r.right - 5.6f * u, r.bottom - 5.6f * u)
        c.drawRoundRect(tmp, (rad - 5.6f * u).coerceAtLeast(2f), (rad - 5.6f * u).coerceAtLeast(2f), stroke)
        stroke.shader = null
        c.restore()

        // Thick glass wall: dark refractive band between bright outer and inner rims
        stroke.color = alpha(0xFF0A0616.toInt(), 0.90f * a)
        stroke.strokeWidth = 4.6f * u
        tmp.set(r.left + 2.4f * u, r.top + 2.4f * u, r.right - 2.4f * u, r.bottom - 2.4f * u)
        c.drawRoundRect(tmp, (rad - 2.4f * u).coerceAtLeast(1f), (rad - 2.4f * u).coerceAtLeast(1f), stroke)
        // Outer refractive rim: icy white-cyan -> lilac-violet -> hot pink
        stroke.shader = LinearGradient(r.left, r.top, r.right, r.bottom,
            intArrayOf(alpha(ICE, 0.98f * a), alpha(0xFFD7C5FF.toInt(), 0.90f * a),
                alpha(0xFF8C6DFF.toInt(), 0.62f * a), alpha(PINK, 0.88f * a)),
            floatArrayOf(0f, 0.25f, 0.58f, 1f), Shader.TileMode.CLAMP)
        stroke.strokeWidth = (if (hot) 3.0f else 2.3f) * u
        tmp.set(r.left + 1.15f * u, r.top + 1.15f * u, r.right - 1.15f * u, r.bottom - 1.15f * u)
        c.drawRoundRect(tmp, (rad - 1.15f * u).coerceAtLeast(1f), (rad - 1.15f * u).coerceAtLeast(1f), stroke)
        // Inner colored refraction rim (cyan left -> magenta/pink right) like the reference glass edges
        stroke.shader = LinearGradient(r.left, r.top, r.right, r.top,
            intArrayOf(alpha(CYAN, 0.88f * a), alpha(LILAC, 0.40f * a), alpha(MAGENTA, 0.66f * a), alpha(PINK, 0.88f * a)),
            floatArrayOf(0f, 0.32f, 0.70f, 1f), Shader.TileMode.CLAMP)
        stroke.strokeWidth = 1.55f * u
        tmp.set(r.left + 5.1f * u, r.top + 5.1f * u, r.right - 5.1f * u, r.bottom - 5.1f * u)
        c.drawRoundRect(tmp, (rad - 5.1f * u).coerceAtLeast(2f), (rad - 5.1f * u).coerceAtLeast(2f), stroke)
        // Bright inner catchlight along top-left
        stroke.shader = LinearGradient(r.left, r.top, r.right, r.top,
            intArrayOf(alpha(0xFFFFFFFF.toInt(), 0.94f * a), alpha(0xFFE4D5FF.toInt(), 0.30f * a), 0x00FFFFFF),
            floatArrayOf(0f, 0.34f, 0.68f), Shader.TileMode.CLAMP)
        stroke.strokeWidth = 1.3f * u
        tmp.set(r.left + 6.6f * u, r.top + 6.6f * u, r.right - 6.6f * u, r.bottom - 6.6f * u)
        c.drawRoundRect(tmp, (rad - 6.6f * u).coerceAtLeast(2f), (rad - 6.6f * u).coerceAtLeast(2f), stroke)
        // Bottom luminous pink edge glow
        stroke.shader = LinearGradient(r.left, r.bottom - r.height() * 0.58f, r.right, r.bottom,
            intArrayOf(0x00FFFFFF, alpha(0xFFE77BFF.toInt(), 0.36f * a), alpha(PINK, 0.80f * a)),
            floatArrayOf(0f, 0.50f, 1f), Shader.TileMode.CLAMP)
        stroke.strokeWidth = 1.9f * u
        tmp.set(r.left + 2.2f * u, r.top + 2.2f * u, r.right - 2.2f * u, r.bottom - 2.2f * u)
        c.drawRoundRect(tmp, (rad - 2.2f * u).coerceAtLeast(1f), (rad - 2.2f * u).coerceAtLeast(1f), stroke)
        stroke.shader = null
        topLeftGlint(c, r, rad, u, a, if (hot) 1.15f else 1f)
        if (hot) {
            stroke.color = alpha(0xFFFFFFFF.toInt(), 0.72f * a)
            stroke.strokeWidth = 1.1f * u
            tmp.set(r.left + 0.4f * u, r.top + 0.4f * u, r.right - 0.4f * u, r.bottom - 0.4f * u)
            c.drawRoundRect(tmp, rad, rad, stroke)
        }
    }

    /** Bright arc + streak highlights along the top-left glass bevel, plus a tiny corner glint. */
    private fun topLeftGlint(c: Canvas, r: RectF, rad: Float, u: Float, a: Float, strength: Float = 1f) {
        if (a <= 0.01f || rad < 3f * u) return
        val small = rad < 20f * u
        val inset = if (small) 2.6f * u else 4.0f * u
        val arcR = (rad - inset).coerceAtLeast(2f)
        stroke.shader = LinearGradient(r.left, r.top, r.left + rad * 1.5f, r.top + rad * 1.5f,
            intArrayOf(alpha(ICE, 0.98f * a * strength), alpha(0xFFE7DCFF.toInt(), 0.40f * a * strength), 0x00FFFFFF),
            floatArrayOf(0f, 0.5f, 1f), Shader.TileMode.CLAMP)
        stroke.strokeWidth = (if (small) 2.6f else 3.5f) * u
        tmp.set(r.left + inset, r.top + inset, r.left + inset + arcR * 2f, r.top + inset + arcR * 2f)
        c.drawArc(tmp, 180f, 86f, false, stroke)
        // Top edge taper highlight
        val topLen = (r.width() * (if (small) 0.48f else 0.40f)).coerceAtLeast(rad)
        stroke.shader = LinearGradient(r.left + rad, r.top, r.left + rad + topLen, r.top,
            intArrayOf(alpha(0xFFFFFFFF.toInt(), 0.90f * a * strength), alpha(0xFFE2D4FF.toInt(), 0.26f * a * strength), 0x00FFFFFF),
            floatArrayOf(0f, 0.42f, 1f), Shader.TileMode.CLAMP)
        stroke.strokeWidth = (if (small) 2.0f else 2.7f) * u
        c.drawLine(r.left + rad, r.top + inset, r.left + rad + topLen, r.top + inset, stroke)
        // Left edge taper highlight
        val leftLen = (r.height() * (if (small) 0.46f else 0.36f)).coerceAtLeast(rad * 0.6f)
        stroke.shader = LinearGradient(r.left, r.top + rad, r.left, r.top + rad + leftLen,
            intArrayOf(alpha(0xFFFFFFFF.toInt(), 0.74f * a * strength), alpha(CYAN, 0.26f * a * strength), 0x00FFFFFF),
            floatArrayOf(0f, 0.42f, 1f), Shader.TileMode.CLAMP)
        stroke.strokeWidth = (if (small) 1.8f else 2.3f) * u
        c.drawLine(r.left + inset, r.top + rad, r.left + inset, r.top + rad + leftLen, stroke)
        stroke.shader = null
        // Tiny corner star glint
        sparkle(c, r.left + inset + arcR * 0.28f, r.top + inset + arcR * 0.28f,
            (if (small) 3.2f else 4.9f) * u, ICE, 0.68f * a * strength)
    }

    /** Circular glossy 3D glass orb (reference circular buttons): dark glass or bright lilac/pink. */
    fun orb(c: Canvas, cx: Float, cy: Float, r: Float, u: Float, style: Int = ORB_DARK, hot: Boolean = false) {
        val bright = style != ORB_DARK
        val pink = style == ORB_PINK
        // Outer neon glow halo
        fill.shader = RadialGradient(cx, cy + r * 0.14f, r + 6.0f * u,
            intArrayOf(
                alpha(if (pink) PINK else if (bright) MAGENTA else VIOLET, if (hot) 0.70f else 0.48f),
                0x00000000
            ),
            floatArrayOf(0.58f, 1f), Shader.TileMode.CLAMP)
        fill.alpha = 255
        c.drawCircle(cx, cy, r + 6.0f * u, fill)
        fill.shader = null
        // Outer clear-glass housing ring (lens bezel around the circular button)
        fill.shader = LinearGradient(cx - r - 3.8f * u, cy - r - 3.8f * u, cx + r + 3.8f * u, cy + r + 3.8f * u,
            intArrayOf(alpha(0xFF6653A2.toInt(), 0.82f), alpha(0xFF2C2150.toInt(), 0.88f),
                alpha(0xFF181128.toInt(), 0.92f), alpha(0xFF2D1948.toInt(), 0.88f)),
            floatArrayOf(0f, 0.34f, 0.70f, 1f), Shader.TileMode.CLAMP)
        fill.alpha = 255
        c.drawCircle(cx, cy, r + 3.8f * u, fill)
        fill.shader = null
        stroke.shader = LinearGradient(cx - r - 3f * u, cy - r - 3f * u, cx + r + 3f * u, cy + r + 3f * u,
            intArrayOf(alpha(ICE, 0.94f), alpha(0xFFD2BEFF.toInt(), 0.50f),
                alpha(if (pink) PINK else MAGENTA, if (bright || hot) 0.88f else 0.64f)),
            floatArrayOf(0f, 0.44f, 1f), Shader.TileMode.CLAMP)
        stroke.strokeWidth = (if (hot) 2.0f else 1.5f) * u
        c.drawCircle(cx, cy, r + 3.1f * u, stroke)
        stroke.shader = null
        stroke.color = alpha(ICE, if (bright) 0.76f else 0.56f)
        stroke.strokeWidth = 1.9f * u
        tmp.set(cx - r - 2.2f * u, cy - r - 2.2f * u, cx + r + 2.2f * u, cy + r + 2.2f * u)
        c.drawArc(tmp, -162f, 72f, false, stroke)
        // Dark inner gap ring
        fill.color = alpha(0xFF080512.toInt(), 0.92f)
        c.drawCircle(cx, cy + 0.8f * u, r + 1.45f * u, fill)
        // Glossy disc body
        fill.shader = if (style == ORB_DARK) {
            RadialGradient(cx - r * 0.36f, cy - r * 0.42f, r * 1.9f,
                intArrayOf(0xFF8875C8.toInt(), 0xFF4A3880.toInt(), 0xFF261B48.toInt(), 0xFF100B20.toInt()),
                floatArrayOf(0f, 0.32f, 0.72f, 1f), Shader.TileMode.CLAMP)
        } else {
            RadialGradient(cx - r * 0.38f, cy - r * 0.46f, r * 1.94f,
                intArrayOf(
                    0xFFFFFFFF.toInt(),
                    0xFFF3E8FF.toInt(),
                    0xFFD3BAFF.toInt(),
                    if (pink) 0xFFEE7BFF.toInt() else 0xFFA47CFF.toInt(),
                    if (pink) 0xFF8C3CCB.toInt() else 0xFF5B38C2.toInt()
                ),
                floatArrayOf(0f, 0.22f, 0.48f, 0.77f, 1f), Shader.TileMode.CLAMP)
        }
        fill.alpha = 255
        c.drawCircle(cx, cy, r, fill)
        fill.shader = null

        clip.reset()
        clip.addCircle(cx, cy, r, Path.Direction.CW)
        c.save()
        c.clipPath(clip)
        // Shaded lower-right crescent
        fill.shader = RadialGradient(cx + r * 0.36f, cy + r * 0.48f, r * 1.45f,
            intArrayOf(0x00000000, alpha(if (bright) 0xFF3A1B72.toInt() else 0xFF070410.toInt(), if (bright) 0.36f else 0.74f)),
            floatArrayOf(0.46f, 1f), Shader.TileMode.CLAMP)
        c.drawCircle(cx, cy, r, fill)
        // Bright top-left lens reflection
        fill.shader = RadialGradient(cx - r * 0.34f, cy - r * 0.44f, r * 0.80f,
            intArrayOf(alpha(0xFFFFFFFF.toInt(), if (bright) 0.92f else 0.74f), alpha(0xFFE8DDFF.toInt(), 0.18f), 0x00FFFFFF),
            floatArrayOf(0f, 0.54f, 1f), Shader.TileMode.CLAMP)
        c.drawCircle(cx, cy, r, fill)
        fill.shader = null
        c.restore()

        // Beveled rim gradient
        stroke.shader = LinearGradient(cx - r, cy - r, cx + r, cy + r,
            intArrayOf(
                alpha(ICE, if (bright || hot) 1f else 0.88f),
                alpha(0xFFD6C4FF.toInt(), 0.62f),
                alpha(if (pink) PINK else MAGENTA, if (bright || hot) 0.94f else 0.62f)
            ),
            floatArrayOf(0f, 0.42f, 1f), Shader.TileMode.CLAMP)
        stroke.strokeWidth = (if (hot) 2.6f else 1.9f) * u
        c.drawCircle(cx, cy, r - 0.9f * u, stroke)
        stroke.shader = null
        // Inner dark groove for thick glass lens depth
        stroke.color = alpha(0xFF2A1558.toInt(), if (bright) 0.30f else 0.55f)
        stroke.strokeWidth = 1.6f * u
        c.drawCircle(cx, cy, r - 3.3f * u, stroke)
        // Crisp white specular arc at top-left
        stroke.color = alpha(0xFFFFFFFF.toInt(), if (bright) 1f else 0.90f)
        stroke.strokeWidth = (if (bright) 2.8f else 2.3f) * u
        tmp.set(cx - r * 0.78f, cy - r * 0.78f, cx + r * 0.78f, cy + r * 0.78f)
        c.drawArc(tmp, -170f, 82f, false, stroke)
        // Wide soft icy crescent inside the top-left edge
        stroke.color = alpha(ICE, if (bright) 0.55f else 0.40f)
        stroke.strokeWidth = (if (bright) 4.2f else 3.4f) * u
        tmp.set(cx - r * 0.66f, cy - r * 0.66f, cx + r * 0.66f, cy + r * 0.66f)
        c.drawArc(tmp, -164f, 68f, false, stroke)
        // Bottom refracted violet/pink/cyan glow arc
        stroke.shader = LinearGradient(cx - r, cy + r * 0.38f, cx + r, cy + r,
            intArrayOf(
                alpha(if (pink) PINK else MAGENTA, 0f),
                alpha(if (pink) PINK else MAGENTA, if (bright) 0.95f else 0.70f),
                alpha(CYAN, if (bright) 0.85f else 0.44f)
            ),
            floatArrayOf(0f, 0.48f, 1f), Shader.TileMode.CLAMP)
        stroke.strokeWidth = (if (bright) 2.5f else 1.9f) * u
        tmp.set(cx - r * 0.86f, cy - r * 0.86f, cx + r * 0.86f, cy + r * 0.86f)
        c.drawArc(tmp, 24f, 132f, false, stroke)
        stroke.shader = null
    }

    /** Glossy glass pill button: dark glass slab or bright frosted-lilac active capsule. */
    fun pill(c: Canvas, r: RectF, u: Float, active: Boolean, hot: Boolean) {
        val rad = r.height() / 2f
        if (!active) {
            panel(c, r, rad, u, 1f, hot, false)
            return
        }
        // Outer neon halo
        fill.shader = LinearGradient(r.left, r.top, r.right, r.bottom,
            intArrayOf(alpha(CYAN, 0.50f), alpha(VIOLET, 0.30f), alpha(PINK, 0.55f)),
            floatArrayOf(0f, 0.45f, 1f), Shader.TileMode.CLAMP)
        fill.alpha = 255
        tmp.set(r.left - 1.6f * u, r.top - 1.6f * u, r.right + 1.6f * u, r.bottom + 2.8f * u)
        c.drawRoundRect(tmp, rad + 1.6f * u, rad + 1.6f * u, fill)
        fill.shader = null
        fill.color = alpha(0xFF0B0619.toInt(), 0.72f)
        tmp.set(r.left + 1f * u, r.top + 3f * u, r.right - 1f * u, r.bottom + 5f * u)
        c.drawRoundRect(tmp, rad, rad, fill)
        // Frosted white-lilac glass fill
        fill.shader = LinearGradient(r.left + 3f * u, r.top, r.right, r.bottom,
            intArrayOf(0xFFFFFBFF.toInt(), 0xFFF1E4FF.toInt(), 0xFFD2B5FF.toInt(), 0xFFAC82FF.toInt()),
            floatArrayOf(0f, 0.34f, 0.72f, 1f), Shader.TileMode.CLAMP)
        c.drawRoundRect(r, rad, rad, fill)
        fill.shader = null
        clip.reset()
        clip.addRoundRect(r, rad, rad, Path.Direction.CW)
        c.save()
        c.clipPath(clip)
        fill.shader = LinearGradient(r.left, r.top, r.right, r.top,
            intArrayOf(alpha(0xFFFFFFFF.toInt(), 0.80f), alpha(0xFFFFFFFF.toInt(), 0.10f), 0x00FFFFFF),
            floatArrayOf(0f, 0.42f, 0.75f), Shader.TileMode.CLAMP)
        c.drawRect(r, fill)
        fill.shader = RadialGradient(r.right, r.bottom, r.width() * 0.75f,
            intArrayOf(alpha(0xFF8A4BFF.toInt(), 0.30f), 0x008A4BFF),
            floatArrayOf(0f, 1f), Shader.TileMode.CLAMP)
        c.drawRect(r, fill)
        fill.shader = null
        c.restore()
        // Bevel rim
        stroke.shader = LinearGradient(r.left, r.top, r.right, r.bottom,
            intArrayOf(0xFFFFFFFF.toInt(), alpha(0xFFFFE5FF.toInt(), 0.85f), alpha(PINK, 0.88f)),
            floatArrayOf(0f, 0.45f, 1f), Shader.TileMode.CLAMP)
        stroke.strokeWidth = (if (hot) 2.2f else 1.5f) * u
        tmp.set(r.left + 0.9f * u, r.top + 0.9f * u, r.right - 0.9f * u, r.bottom - 0.9f * u)
        c.drawRoundRect(tmp, (rad - 0.9f * u).coerceAtLeast(1f), (rad - 0.9f * u).coerceAtLeast(1f), stroke)
        stroke.shader = null
    }

    /** Violet glass capsule slider (thick glowing rim, frosted lilac fill, inline glowing icon). */
    fun slider(c: Canvas, track: RectF, frac: Float, u: Float, dim: Boolean = false, icon: Int = 0, pressed: Boolean = false) {
        val f = frac.coerceIn(0f, 1f)
        val h = track.height()
        val rad = h / 2f
        val cy = track.centerY()
        val big = h >= 30f * u
        val bevel = (if (big) 2.2f else 1.4f) * u
        // Outer colored halo
        fill.shader = LinearGradient(track.left, track.top, track.right, track.bottom,
            intArrayOf(alpha(CYAN, 0.26f), alpha(VIOLET, 0.12f), alpha(PINK, 0.36f)),
            floatArrayOf(0f, 0.46f, 1f), Shader.TileMode.CLAMP)
        tmp.set(track.left - 2f * u, track.top - 2f * u, track.right + 2f * u, track.bottom + 3f * u)
        c.drawRoundRect(tmp, rad + 2f * u, rad + 2f * u, fill)
        fill.shader = null
        fill.color = alpha(0xFF070412.toInt(), 0.82f)
        tmp.set(track.left, track.top + 2f * u, track.right, track.bottom + 3f * u)
        c.drawRoundRect(tmp, rad, rad, fill)
        // Dark violet glass capsule
        fill.shader = LinearGradient(track.left + 3f * u, track.top, track.right, track.bottom,
            intArrayOf(0xFF453577.toInt(), 0xFF261C47.toInt(), 0xFF120D24.toInt(), 0xFF27163F.toInt()),
            floatArrayOf(0f, 0.34f, 0.72f, 1f), Shader.TileMode.CLAMP)
        c.drawRoundRect(track, rad, rad, fill)
        fill.shader = null
        // Inner glass sheen/depth clipped to the capsule
        clip.reset()
        clip.addRoundRect(track, rad, rad, Path.Direction.CW)
        c.save()
        c.clipPath(clip)
        fill.shader = LinearGradient(track.left, track.top, track.left + track.width() * 0.62f, track.bottom,
            intArrayOf(alpha(0xFFFFFFFF.toInt(), 0.26f), alpha(0xFFD9C8FF.toInt(), 0.08f), 0x00FFFFFF),
            floatArrayOf(0f, 0.45f, 1f), Shader.TileMode.CLAMP)
        c.drawRect(track, fill)
        fill.shader = LinearGradient(track.left, track.bottom - h * 0.55f, track.right, track.bottom,
            intArrayOf(0x00FFFFFF, alpha(MAGENTA, 0.12f), alpha(PINK, 0.30f)),
            floatArrayOf(0f, 0.55f, 1f), Shader.TileMode.CLAMP)
        c.drawRect(track, fill)
        fill.shader = null
        c.restore()
        // Thick glass wall + beveled rims
        stroke.color = alpha(0xFF090514.toInt(), 0.82f)
        stroke.strokeWidth = (if (big) 2.6f else 1.4f) * u
        tmp.set(track.left + (if (big) 2.5f else 1.4f) * u, track.top + (if (big) 2.5f else 1.4f) * u,
            track.right - (if (big) 2.5f else 1.4f) * u, track.bottom - (if (big) 2.5f else 1.4f) * u)
        c.drawRoundRect(tmp, (rad - (if (big) 2.5f else 1.4f) * u).coerceAtLeast(1f),
            (rad - (if (big) 2.5f else 1.4f) * u).coerceAtLeast(1f), stroke)
        stroke.shader = LinearGradient(track.left, track.top, track.right, track.bottom,
            intArrayOf(alpha(ICE, if (pressed) 1f else 0.96f), alpha(0xFFD8C6FF.toInt(), 0.82f),
                alpha(0xFF8163F0.toInt(), 0.55f), alpha(PINK, 0.90f)),
            floatArrayOf(0f, 0.25f, 0.58f, 1f), Shader.TileMode.CLAMP)
        val rimW = bevel + 0.2f * u
        stroke.strokeWidth = rimW
        tmp.set(track.left + bevel * 0.5f, track.top + bevel * 0.5f, track.right - bevel * 0.5f, track.bottom - bevel * 0.5f)
        c.drawRoundRect(tmp, (rad - bevel * 0.5f).coerceAtLeast(1f), (rad - bevel * 0.5f).coerceAtLeast(1f), stroke)
        // Colored inner refraction rim (cyan left -> pink right)
        stroke.shader = LinearGradient(track.left, track.top, track.right, track.top,
            intArrayOf(alpha(CYAN, 0.72f), alpha(LILAC, 0.30f), alpha(MAGENTA, 0.52f), alpha(PINK, 0.76f)),
            floatArrayOf(0f, 0.32f, 0.70f, 1f), Shader.TileMode.CLAMP)
        stroke.strokeWidth = (if (big) 1.2f else 0.8f) * u
        tmp.set(track.left + (if (big) 4.5f else 2.2f) * u, track.top + (if (big) 4.5f else 2.2f) * u,
            track.right - (if (big) 4.5f else 2.2f) * u, track.bottom - (if (big) 4.5f else 2.2f) * u)
        c.drawRoundRect(tmp, (rad - (if (big) 4.5f else 2.2f) * u).coerceAtLeast(1f),
            (rad - (if (big) 4.5f else 2.2f) * u).coerceAtLeast(1f), stroke)
        stroke.shader = null
        // Inner dark groove + catchlight
        if (big) {
            stroke.color = alpha(0xFF120B27.toInt(), 0.82f)
            stroke.strokeWidth = 1.5f * u
            tmp.set(track.left + 3.4f * u, track.top + 3.4f * u, track.right - 3.4f * u, track.bottom - 3.4f * u)
            c.drawRoundRect(tmp, (rad - 3.4f * u).coerceAtLeast(1f), (rad - 3.4f * u).coerceAtLeast(1f), stroke)
            stroke.shader = LinearGradient(track.left, track.top, track.right, track.top,
                intArrayOf(alpha(0xFFFFFFFF.toInt(), 0.88f), alpha(0xFFE1D2FF.toInt(), 0.22f), 0x00FFFFFF),
                floatArrayOf(0f, 0.34f, 0.68f), Shader.TileMode.CLAMP)
            stroke.strokeWidth = 1.1f * u
            tmp.set(track.left + 5.4f * u, track.top + 5.4f * u, track.right - 5.4f * u, track.bottom - 5.4f * u)
            c.drawRoundRect(tmp, (rad - 5.4f * u).coerceAtLeast(1f), (rad - 5.4f * u).coerceAtLeast(1f), stroke)
            stroke.shader = null
        }
        // Active fill capsule: frosted white-lilac glass with violet/pink glow
        val fillW = if (f > 0.002f) maxOf(h, track.width() * f).coerceAtMost(track.width()) else 0f
        if (fillW > 0f) {
            tmp2.set(track.left, track.top, track.left + fillW, track.bottom)
            fill.shader = LinearGradient(tmp2.left, tmp2.top, tmp2.right, tmp2.bottom,
                intArrayOf(alpha(CYAN, 0.36f), alpha(LILAC, 0.25f), alpha(PINK, 0.58f)),
                floatArrayOf(0f, 0.45f, 1f), Shader.TileMode.CLAMP)
            tmp.set(tmp2.left - 2.0f * u, tmp2.top - 2.0f * u, tmp2.right + 2.0f * u, tmp2.bottom + 2.6f * u)
            c.drawRoundRect(tmp, rad + 2.0f * u, rad + 2.0f * u, fill)
            fill.shader = LinearGradient(tmp2.left + 2f * u, tmp2.top, tmp2.right, tmp2.bottom,
                intArrayOf(
                    alpha(if (dim) 0xFFD9CAF0.toInt() else 0xFFFFFBFF.toInt(), 1f),
                    alpha(if (dim) 0xFFC3ACE6.toInt() else 0xFFF0E2FF.toInt(), 1f),
                    alpha(if (dim) 0xFF9C82CE.toInt() else 0xFFD1B6FF.toInt(), 1f),
                    alpha(if (dim) 0xFF7A60B4.toInt() else 0xFFAA82FF.toInt(), 1f)
                ),
                floatArrayOf(0f, 0.30f, 0.68f, 1f), Shader.TileMode.CLAMP)
            c.drawRoundRect(tmp2, rad, rad, fill)
            fill.shader = null
            clip.reset()
            clip.addRoundRect(tmp2, rad, rad, Path.Direction.CW)
            c.save()
            c.clipPath(clip)
            fill.shader = LinearGradient(tmp2.left, tmp2.top, tmp2.left + tmp2.width() * 0.72f, tmp2.bottom,
                intArrayOf(alpha(0xFFFFFFFF.toInt(), 0.68f), alpha(0xFFFFFFFF.toInt(), 0.10f), 0x00FFFFFF),
                floatArrayOf(0f, 0.46f, 1f), Shader.TileMode.CLAMP)
            c.drawRect(tmp2, fill)
            fill.shader = RadialGradient(tmp2.right, tmp2.bottom, tmp2.width() * 0.55f,
                intArrayOf(alpha(0xFF8647FF.toInt(), 0.34f), 0x008647FF),
                floatArrayOf(0f, 1f), Shader.TileMode.CLAMP)
            c.drawRect(tmp2, fill)
            fill.shader = null
            c.restore()
            // Bright rim on filled capsule
            stroke.shader = LinearGradient(tmp2.left, tmp2.top, tmp2.right, tmp2.bottom,
                intArrayOf(0xFFFFFFFF.toInt(), alpha(0xFFFFE5FF.toInt(), 0.85f), alpha(PINK, 0.82f)),
                floatArrayOf(0f, 0.48f, 1f), Shader.TileMode.CLAMP)
            stroke.strokeWidth = (if (big) 1.7f else 1.1f) * u
            tmp.set(tmp2.left + 0.8f * u, tmp2.top + 0.8f * u, tmp2.right - 0.8f * u, tmp2.bottom - 0.8f * u)
            c.drawRoundRect(tmp, (rad - 0.8f * u).coerceAtLeast(1f), (rad - 0.8f * u).coerceAtLeast(1f), stroke)
            stroke.shader = null
        }
        if (icon != 0) {
            val isz = (h * 0.46f).coerceIn(10f * u, 24f * u)
            val icx = track.left + h * 0.56f
            val covered = fillW > icx - track.left - isz * 0.55f
            if (!covered) {
                fill.shader = RadialGradient(icx, cy, isz * 1.45f,
                    intArrayOf(alpha(PINK, if (dim) 0.30f else 0.56f), alpha(VIOLET, 0.24f), 0x00FFFFFF),
                    floatArrayOf(0f, 0.5f, 1f), Shader.TileMode.CLAMP)
                fill.alpha = 255
                c.drawCircle(icx, cy, isz * 1.45f, fill)
                fill.shader = null
            }
            val ink = when {
                covered && dim -> alpha(ICON_DARK, 0.65f)
                covered -> ICON_DARK
                dim -> alpha(TEXT, 0.65f)
                else -> TEXT
            }
            Icons.draw(c, icon, icx, cy, isz, ink, (if (big) 1.9f else 1.5f) * u)
        }
    }

    /** Gradient hairline divider with luminous lilac/pink ends. */
    fun divider(c: Canvas, x0: Float, x1: Float, y: Float, u: Float, a: Float = 1f) {
        stroke.shader = LinearGradient(x0, y, x1, y,
            intArrayOf(0x00FFFFFF, alpha(LILAC, 0.55f * a), alpha(PINK, 0.46f * a), 0x00FFFFFF),
            floatArrayOf(0f, 0.25f, 0.72f, 1f), Shader.TileMode.CLAMP)
        stroke.strokeWidth = 1.2f * u
        c.drawLine(x0, y, x1, y, stroke)
        stroke.shader = null
    }

    /** Lightweight hover/press overlay for a chunky tile + orb (avoids re-rendering the full glass slab). */
    fun hotTileOverlay(c: Canvas, r: RectF, rad: Float, u: Float, ocx: Float, ocy: Float, orbOuterR: Float) {
        fill.shader = LinearGradient(r.left, r.top, r.right, r.bottom,
            intArrayOf(alpha(CYAN, 0.14f), alpha(0xFFFFFFFF.toInt(), 0.05f), alpha(MAGENTA, 0.10f), alpha(PINK, 0.16f)),
            floatArrayOf(0f, 0.34f, 0.72f, 1f), Shader.TileMode.CLAMP)
        fill.alpha = 255
        c.drawRoundRect(r, rad, rad, fill)
        fill.shader = null
        hotOutline(c, r, rad, u)
        // Bright ring + glow around the circular orb housing
        fill.shader = RadialGradient(ocx, ocy, orbOuterR + 4.5f * u,
            intArrayOf(alpha(ICE, 0.36f), alpha(MAGENTA, 0.16f), 0x00000000),
            floatArrayOf(0.68f, 0.84f, 1f), Shader.TileMode.CLAMP)
        fill.alpha = 255
        c.drawCircle(ocx, ocy, orbOuterR + 4.5f * u, fill)
        fill.shader = null
        stroke.shader = LinearGradient(ocx - orbOuterR, ocy - orbOuterR, ocx + orbOuterR, ocy + orbOuterR,
            intArrayOf(alpha(ICE, 0.98f), alpha(LILAC, 0.55f), alpha(PINK, 0.95f)),
            floatArrayOf(0f, 0.45f, 1f), Shader.TileMode.CLAMP)
        stroke.strokeWidth = 2.0f * u
        c.drawCircle(ocx, ocy, orbOuterR, stroke)
        stroke.shader = null
        stroke.color = alpha(0xFFFFFFFF.toInt(), 0.92f)
        stroke.strokeWidth = 2.2f * u
        tmp.set(ocx - orbOuterR + 1.5f * u, ocy - orbOuterR + 1.5f * u,
            ocx + orbOuterR - 1.5f * u, ocy + orbOuterR - 1.5f * u)
        c.drawArc(tmp, -166f, 78f, false, stroke)
    }

    fun hotOutline(c: Canvas, r: RectF, rad: Float, u: Float) {
        stroke.shader = LinearGradient(r.left, r.top, r.right, r.bottom,
            intArrayOf(alpha(ICE, 0.92f), alpha(LILAC, 0.45f), alpha(PINK, 0.92f)),
            floatArrayOf(0f, 0.5f, 1f), Shader.TileMode.CLAMP)
        stroke.strokeWidth = 2.0f * u
        tmp.set(r.left + 1.4f * u, r.top + 1.4f * u, r.right - 1.4f * u, r.bottom - 1.4f * u)
        c.drawRoundRect(tmp, (rad - 1.4f * u).coerceAtLeast(1f), (rad - 1.4f * u).coerceAtLeast(1f), stroke)
        stroke.shader = LinearGradient(r.left, r.top, r.right, r.bottom,
            intArrayOf(alpha(CYAN, 0.40f), alpha(VIOLET, 0.20f), alpha(PINK, 0.45f)),
            floatArrayOf(0f, 0.5f, 1f), Shader.TileMode.CLAMP)
        stroke.strokeWidth = 4.6f * u
        tmp.set(r.left - 0.4f * u, r.top - 0.4f * u, r.right + 0.4f * u, r.bottom + 0.4f * u)
        c.drawRoundRect(tmp, rad + 0.4f * u, rad + 0.4f * u, stroke)
        stroke.shader = null
    }

    fun sparkle(c: Canvas, cx: Float, cy: Float, r: Float, color: Int, a: Float) {
        if (a <= 0.01f) return
        fill.shader = RadialGradient(cx, cy, r * 2.4f,
            intArrayOf(alpha(color, a * 0.38f), alpha(color, a * 0.12f), 0x00000000),
            floatArrayOf(0f, 0.45f, 1f), Shader.TileMode.CLAMP)
        fill.alpha = 255
        c.drawCircle(cx, cy, r * 2.4f, fill)
        fill.shader = null
        val p = Path()
        p.moveTo(cx, cy - r)
        p.quadTo(cx + r * 0.14f, cy - r * 0.14f, cx + r, cy)
        p.quadTo(cx + r * 0.14f, cy + r * 0.14f, cx, cy + r)
        p.quadTo(cx - r * 0.14f, cy + r * 0.14f, cx - r, cy)
        p.quadTo(cx - r * 0.16f, cy - r * 0.14f, cx, cy - r)
        p.close()
        fill.color = alpha(color, a)
        c.drawPath(p, fill)
    }

    /** Liquid-glass Island shell for the Violet Glass theme (shadow, smoked violet body, caustics, thick rim). */
    fun liquidPanel(c: Canvas, cur: RectF, rad: Float, u: Float, a: Float, phase: Float) {
        // Deep violet layered shadow
        fill.shader = null
        for (i in 0..2) {
            val grow = (i * 1.05f + 0.5f) * u
            fill.alpha = 255
            fill.color = Color.argb(((48 - i * 14) * a).toInt(), 7, 4, 19)
            tmp.set(cur.left - grow, cur.top + (6f + i * 4f) * u, cur.right + grow, cur.bottom + (12f + i * 6f) * u)
            c.drawRoundRect(tmp, rad + grow, rad + grow, fill)
        }
        // Colored outer aura ring
        fill.shader = LinearGradient(cur.left, cur.top, cur.right, cur.bottom,
            intArrayOf(alpha(CYAN, 0.30f * a), alpha(VIOLET, 0.14f * a), alpha(PINK, 0.42f * a)),
            floatArrayOf(0f, 0.46f, 1f), Shader.TileMode.CLAMP)
        fill.alpha = 255
        tmp.set(cur.left - 3.4f * u, cur.top - 2.4f * u, cur.right + 3.4f * u, cur.bottom + 5.0f * u)
        c.drawRoundRect(tmp, rad + 3.4f * u, rad + 3.4f * u, fill)
        fill.shader = null
        // Smoked violet glass body (slightly translucent, deeper tone)
        fill.shader = LinearGradient(cur.left + cur.width() * 0.24f, cur.top, cur.right, cur.bottom,
            intArrayOf(
                Color.argb((230 * a).toInt(), 44, 36, 82),
                Color.argb((222 * a).toInt(), 26, 21, 50),
                Color.argb((230 * a).toInt(), 13, 10, 27),
                Color.argb((232 * a).toInt(), 32, 18, 52)
            ),
            floatArrayOf(0f, 0.32f, 0.68f, 1f), Shader.TileMode.CLAMP)
        c.drawRoundRect(cur, rad, rad, fill)
        fill.shader = null

        clip.reset()
        clip.addRoundRect(cur, rad, rad, Path.Direction.CW)
        c.save()
        c.clipPath(clip)
        val w = cur.width()
        val h = cur.height()
        // Drifting lilac/magenta/ice caustics
        val b1x = cur.left + w * (0.17f + 0.055f * kotlin.math.sin(phase))
        val b1y = cur.top + h * (0.06f + 0.085f * kotlin.math.cos(phase * 1.25f))
        fill.shader = RadialGradient(b1x, b1y, w * 0.46f,
            intArrayOf(Color.argb((92 * a).toInt(), 244, 235, 255), Color.argb((24 * a).toInt(), 190, 162, 255), 0x00FFFFFF),
            floatArrayOf(0f, 0.46f, 1f), Shader.TileMode.CLAMP)
        fill.alpha = 255
        c.drawRect(cur, fill)
        val b2x = cur.right - w * (0.13f + 0.06f * kotlin.math.cos(phase * 0.9f + 0.6f))
        val b2y = cur.bottom - h * (0.02f + 0.12f * kotlin.math.sin(phase * 1.1f + 1.2f))
        fill.shader = RadialGradient(b2x, b2y, w * 0.38f,
            intArrayOf(Color.argb((82 * a).toInt(), 255, 108, 228), Color.argb((24 * a).toInt(), 126, 82, 255), 0x00B14CFF),
            floatArrayOf(0f, 0.44f, 1f), Shader.TileMode.CLAMP)
        c.drawRect(cur, fill)
        val b3x = cur.left + w * (0.64f + 0.08f * kotlin.math.sin(phase * 0.7f + 2f))
        val b3y = cur.top + h * (0.76f + 0.10f * kotlin.math.cos(phase * 0.8f))
        fill.shader = RadialGradient(b3x, b3y, w * 0.30f,
            intArrayOf(Color.argb((44 * a).toInt(), 166, 228, 255), 0x00A6E4FF),
            floatArrayOf(0f, 1f), Shader.TileMode.CLAMP)
        c.drawRect(cur, fill)
        fill.shader = null
        // Broad diagonal glass sheen
        fill.shader = LinearGradient(cur.left, cur.top, cur.left + w * 0.74f, cur.top + h * 0.92f,
            intArrayOf(Color.argb((58 * a).toInt(), 255, 255, 255), Color.argb((16 * a).toInt(), 232, 220, 255), 0x00FFFFFF),
            floatArrayOf(0f, 0.35f, 1f), Shader.TileMode.CLAMP)
        c.drawRect(cur, fill)
        // Delicate lavender botanical motif (fades in as the panel expands)
        botanical(c, cur, u, a, phase)
        // Frosted top sheet
        fill.shader = LinearGradient(cur.left, cur.top, cur.left, cur.bottom,
            intArrayOf(Color.argb((88 * a).toInt(), 255, 255, 255), Color.argb((20 * a).toInt(), 255, 255, 255), 0x00FFFFFF),
            floatArrayOf(0f, 0.30f, 0.64f), Shader.TileMode.CLAMP)
        c.drawRect(cur, fill)
        // Bottom inner violet/pink glow
        fill.shader = LinearGradient(cur.left, cur.bottom - h * 0.5f, cur.right, cur.bottom,
            intArrayOf(0x00FFFFFF, Color.argb((22 * a).toInt(), 232, 123, 255), Color.argb((62 * a).toInt(), 255, 122, 217)),
            floatArrayOf(0f, 0.55f, 1f), Shader.TileMode.CLAMP)
        c.drawRect(cur, fill)
        fill.shader = null
        // Tiny luminous star motifs
        if (w > 320f * u) {
            sparkle(c, cur.left + w * 0.902f, cur.top + h * 0.19f, 5.4f * u, ICE, (0.50f + 0.30f * kotlin.math.sin(phase * 1.3f)) * a)
            sparkle(c, cur.left + w * 0.068f, cur.top + h * 0.73f, 4.2f * u, LILAC, (0.38f + 0.20f * kotlin.math.sin(phase + 1.2f)) * a)
            sparkle(c, cur.left + w * 0.952f, cur.top + h * 0.62f, 3.2f * u, CYAN, (0.34f + 0.22f * kotlin.math.cos(phase * 1.4f)) * a)
        }
        c.restore()

        // Thick refracting glass wall: dark optical band between bright outer/inner rims
        stroke.color = Color.argb((225 * a).toInt(), 9, 5, 20)
        stroke.strokeWidth = 5.0f * u
        tmp.set(cur.left + 2.55f * u, cur.top + 2.55f * u, cur.right - 2.55f * u, cur.bottom - 2.55f * u)
        c.drawRoundRect(tmp, (rad - 2.55f * u).coerceAtLeast(2f), (rad - 2.55f * u).coerceAtLeast(2f), stroke)
        // Outer refractive rim: icy white-cyan -> pale lilac -> violet -> pink
        stroke.shader = LinearGradient(cur.left, cur.top, cur.right, cur.bottom,
            intArrayOf(
                Color.argb((245 * a).toInt(), 244, 251, 255),
                Color.argb((215 * a).toInt(), 214, 196, 255),
                Color.argb((138 * a).toInt(), 134, 102, 242),
                Color.argb((224 * a).toInt(), 255, 122, 217)
            ),
            floatArrayOf(0f, 0.26f, 0.58f, 1f), Shader.TileMode.CLAMP)
        stroke.strokeWidth = 2.6f * u
        tmp.set(cur.left + 1.3f * u, cur.top + 1.3f * u, cur.right - 1.3f * u, cur.bottom - 1.3f * u)
        c.drawRoundRect(tmp, (rad - 1.3f * u).coerceAtLeast(2f), (rad - 1.3f * u).coerceAtLeast(2f), stroke)
        // Inner refracted color rim: cyan left -> lilac -> magenta/pink right
        stroke.shader = LinearGradient(cur.left, cur.top, cur.right, cur.top,
            intArrayOf(
                Color.argb((205 * a).toInt(), 159, 228, 255),
                Color.argb((95 * a).toInt(), 183, 156, 255),
                Color.argb((160 * a).toInt(), 224, 91, 255),
                Color.argb((210 * a).toInt(), 255, 122, 217)
            ),
            floatArrayOf(0f, 0.32f, 0.70f, 1f), Shader.TileMode.CLAMP)
        stroke.strokeWidth = 1.8f * u
        tmp.set(cur.left + 5.4f * u, cur.top + 5.4f * u, cur.right - 5.4f * u, cur.bottom - 5.4f * u)
        c.drawRoundRect(tmp, (rad - 5.4f * u).coerceAtLeast(2f), (rad - 5.4f * u).coerceAtLeast(2f), stroke)
        // Bright inner catchlight along top-left
        stroke.shader = LinearGradient(cur.left, cur.top, cur.right, cur.top,
            intArrayOf(Color.argb((235 * a).toInt(), 255, 255, 255), Color.argb((118 * a).toInt(), 223, 205, 255), 0x00FFFFFF),
            floatArrayOf(0f, 0.30f, 0.64f), Shader.TileMode.CLAMP)
        stroke.strokeWidth = 1.5f * u
        tmp.set(cur.left + 7.2f * u, cur.top + 7.2f * u, cur.right - 7.2f * u, cur.bottom - 7.2f * u)
        c.drawRoundRect(tmp, (rad - 7.2f * u).coerceAtLeast(2f), (rad - 7.2f * u).coerceAtLeast(2f), stroke)
        // Luminous pink/violet glow along the bottom rim
        stroke.shader = LinearGradient(cur.left, cur.bottom - cur.height() * 0.55f, cur.right, cur.bottom,
            intArrayOf(0x00FFFFFF, Color.argb((130 * a).toInt(), 231, 123, 255), Color.argb((215 * a).toInt(), 255, 122, 217)),
            floatArrayOf(0f, 0.50f, 1f), Shader.TileMode.CLAMP)
        stroke.strokeWidth = 2.1f * u
        tmp.set(cur.left + 2.6f * u, cur.top + 2.6f * u, cur.right - 2.6f * u, cur.bottom - 2.6f * u)
        c.drawRoundRect(tmp, (rad - 2.6f * u).coerceAtLeast(2f), (rad - 2.6f * u).coerceAtLeast(2f), stroke)
        stroke.shader = null
        // Crisp outer hairline
        stroke.color = Color.argb((140 * a).toInt(), 255, 255, 255)
        stroke.strokeWidth = 0.85f * u
        tmp.set(cur.left + 0.35f * u, cur.top + 0.35f * u, cur.right - 0.35f * u, cur.bottom - 0.35f * u)
        c.drawRoundRect(tmp, (rad - 0.35f * u).coerceAtLeast(2f), (rad - 0.35f * u).coerceAtLeast(2f), stroke)
        topLeftGlint(c, cur, rad, u, a, 1.15f)
    }

    /** Subtle lavender botanical sprigs + blossoms inside the mixer glass (reference floral motif). */
    fun botanical(c: Canvas, cur: RectF, u: Float, a: Float, phase: Float) {
        val w = cur.width()
        val h = cur.height()
        if (w < 360f * u || h < 350f * u) return
        val vh = ((h - 350f * u) / (80f * u)).coerceIn(0f, 1f)
        val vw = ((w - 340f * u) / (300f * u)).coerceIn(0f, 1f)
        val vis = vh * vw
        if (vis <= 0.01f) return
        val sway = 4f * u * kotlin.math.sin(phase * 0.55f)
        sprig(c, cur.left + w * 0.90f, cur.bottom - 10f * u, 78f * u, u, a * vis * 0.66f, sway, false)
        sprig(c, cur.left + w * 0.115f, cur.bottom - 12f * u, 64f * u, u, a * vis * 0.56f, -sway, true)
        blossom(c, cur.left + w * 0.55f, cur.bottom - 36f * u, 9.0f * u, u, a * vis * 0.40f)
        sparkle(c, cur.left + w * 0.485f, cur.bottom - 20f * u, 3.2f * u, ICE, 0.48f * a * vis)
        sparkle(c, cur.left + w * 0.69f, cur.bottom - 66f * u, 2.8f * u, CYAN, 0.42f * a * vis)
    }

    private fun sprig(c: Canvas, bx: Float, by: Float, len: Float, u: Float, a: Float, sway: Float, mirror: Boolean) {
        if (a <= 0.01f) return
        val dir = if (mirror) -1f else 1f
        val tipX = bx + dir * len * 0.36f + sway
        val tipY = by - len
        val stem = Path()
        stem.moveTo(bx, by)
        stem.cubicTo(bx + dir * len * 0.10f, by - len * 0.34f, tipX - dir * len * 0.16f, by - len * 0.68f, tipX, tipY)
        stroke.shader = LinearGradient(bx, by, tipX, tipY,
            intArrayOf(alpha(LILAC, 0.58f * a), alpha(CYAN, 0.36f * a), alpha(PINK, 0.60f * a)),
            floatArrayOf(0f, 0.55f, 1f), Shader.TileMode.CLAMP)
        stroke.strokeWidth = 1.5f * u
        c.drawPath(stem, stroke)
        stroke.shader = null
        // Leaves along the stem
        leaf(c, bx + dir * len * 0.08f, by - len * 0.27f, len * 0.17f, dir * 38f - 28f, u, a * 0.85f)
        leaf(c, bx + dir * len * 0.17f, by - len * 0.50f, len * 0.15f, -dir * 38f - 24f, u, a * 0.78f)
        leaf(c, bx + dir * len * 0.25f, by - len * 0.72f, len * 0.13f, dir * 34f - 30f, u, a * 0.70f)
        // Blossoms
        blossom(c, tipX, tipY, len * 0.115f, u, a)
        blossom(c, bx + dir * len * 0.16f + sway * 0.35f, by - len * 0.58f, len * 0.085f, u, a * 0.88f)
        blossom(c, bx + dir * len * 0.30f, by - len * 0.86f, len * 0.070f, u, a * 0.72f)
        // Tiny ice/cyan star glint at sprig tip
        sparkle(c, tipX + dir * len * 0.10f, tipY - len * 0.05f, 3.0f * u, ICE, a * 0.75f)
    }

    private fun leaf(c: Canvas, x: Float, y: Float, len: Float, angle: Float, u: Float, a: Float) {
        c.save()
        c.rotate(angle, x, y)
        fill.shader = LinearGradient(x - len * 0.4f, y - len * 0.4f, x + len * 0.4f, y + len * 0.4f,
            intArrayOf(alpha(LILAC, 0.52f * a), alpha(VIOLET, 0.24f * a)), floatArrayOf(0f, 1f), Shader.TileMode.CLAMP)
        fill.alpha = 255
        tmp.set(x - len * 0.42f, y - len * 0.17f, x + len * 0.42f, y + len * 0.17f)
        c.drawOval(tmp, fill)
        fill.shader = null
        stroke.color = alpha(ICE, 0.34f * a)
        stroke.strokeWidth = 0.8f * u
        c.drawLine(x - len * 0.32f, y, x + len * 0.32f, y, stroke)
        c.restore()
    }

    private fun blossom(c: Canvas, cx: Float, cy: Float, r: Float, u: Float, a: Float) {
        if (a <= 0.01f) return
        // Soft glow behind petals
        fill.shader = RadialGradient(cx, cy, r * 2.3f,
            intArrayOf(alpha(PINK, 0.32f * a), alpha(VIOLET, 0.12f * a), 0x00000000),
            floatArrayOf(0f, 0.5f, 1f), Shader.TileMode.CLAMP)
        fill.alpha = 255
        c.drawCircle(cx, cy, r * 2.3f, fill)
        fill.shader = null
        for (i in 0 until 5) {
            c.save()
            c.rotate(i * 72f + 12f, cx, cy)
            fill.color = alpha(if (i % 2 == 0) LILAC else 0xFFD4A6FF.toInt(), 0.62f * a)
            tmp.set(cx - r * 0.36f, cy - r * 1.02f, cx + r * 0.36f, cy - r * 0.10f)
            c.drawOval(tmp, fill)
            fill.color = alpha(ICE, 0.30f * a)
            c.drawCircle(cx, cy - r * 0.72f, r * 0.18f, fill)
            c.restore()
        }
        fill.color = alpha(ICE, 0.85f * a)
        c.drawCircle(cx, cy, r * 0.26f, fill)
    }
}
