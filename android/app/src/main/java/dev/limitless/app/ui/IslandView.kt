package dev.limitless.app.ui

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.Shader
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.view.Choreographer
import android.view.MotionEvent
import android.view.View
import dev.limitless.app.core.AppState
import dev.limitless.app.core.PcTelemetryStore
import java.util.Locale
import kotlin.math.min
import kotlin.math.pow

/**
 * Limitless Island - invisible until the Windows cursor hovers in the top-center activation zone
 * (or the user taps the zone / triggers a hotkey). A liquid-glass pill morphs into the command panel.
 * Rendered natively on Android above everything else (never part of the video stream).
 */
class IslandView(context: Context) : View(context) {
    interface Listener {
        fun onIslandMode(mode: Int)
        fun onIslandQuick(action: String)
        fun onIslandExpanded(rectInView: RectF)
        fun onIslandCollapsed()
    }

    var listener: Listener? = null
    var modeProvider: () -> Int = { 0 }

    var hoverMs = 250
    var dismissMs = 400
    var animMs = 220
    var pinned = false
    private var zoneCenterPermille = 500
    private var zoneWidthPermille = 340
    private var zoneHeightPx = 64 // host value is in stream pixels (stream height 1200)

    private enum class St { HIDDEN, ARMED, EXPANDED, COLLAPSING }
    private var state = St.HIDDEN
    private var expand = 0f
    private var animFrom = 0f
    private var animTo = 0f
    private var animStartMs = 0L
    private var animating = false
    private var dismissPending = false
    private var touchMode = false
    private var hoverHit: Hit? = null
    private var suppressHoverUntilExit = false

    private val handler = Handler(Looper.getMainLooper())
    private val hoverRunnable = Runnable { if (state == St.ARMED) { touchMode = false; expandNow() } }
    private val autoCollapse = Runnable { if (state == St.EXPANDED && touchMode) collapseNow() }
    private val dismissRunnable = Runnable {
        dismissPending = false
        if (state == St.EXPANDED && !pinned) collapseNow()
    }

    private class Hit(val kind: Int, val value: String, val rect: RectF)

    private val hits = ArrayList<Hit>()
    private var downHit: Hit? = null

    private val modeTabs = arrayOf("DISPLAY", "SIX EYES", "DECK", "HYBRID")
    private class Quick(val label: String, val icon: Int, val action: String, val danger: Boolean = false)
    private val quicks = listOf(
        Quick("VOL -", Icons.VOL_DOWN, "vol_down"),
        Quick("VOL +", Icons.VOL_UP, "vol_up"),
        Quick("MIC MUTE", Icons.MUTE, "mic_mute"),
        Quick("DISPLAY LOCK", Icons.CURSOR_LOCK, "display_lock"),
        Quick("TABLET AUDIO", Icons.TABLET_AUDIO, "audio_to_tablet"),
        Quick("CAMERA", Icons.CAMERA, "camera_override"),
        Quick("COMBINED SHOT", Icons.COMBINED_SHOT, "screenshot_combined"),
        Quick("BENCH", Icons.GAUGE, "bench_toggle"),
        Quick("DISCONNECT", Icons.CLOSE, "disconnect", true)
    )

    private val bgPaint = Paint(Paint.ANTI_ALIAS_FLAG)
    private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.STROKE; strokeWidth = 1.5f }
    private val innerHiPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.STROKE; strokeWidth = 1.2f }
    private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG)

    fun panelFinal(): RectF {
        val w = width.toFloat()
        val pw = w * 0.60f // room for 9 quick actions without label collisions
        val ph = 316f
        val left = (w - pw) / 2f
        return RectF(left, 22f, left + pw, 22f + ph)
    }

    private fun zoneRect(): RectF {
        val w = width.toFloat()
        val h = height.toFloat()
        val zw = w * zoneWidthPermille / 1000f
        val cx = w * zoneCenterPermille / 1000f
        val zh = zoneHeightPx * (h / 1200f)
        return RectF(cx - zw / 2f, 0f, cx + zw / 2f, zh)
    }

    private fun buildHits() {
        hits.clear()
        if (width == 0) return
        val p = panelFinal()
        val mx = 44f
        val inner = p.width() - 2 * mx
        val colW = inner / 4f
        for (i in 0 until 4) {
            val l = p.left + mx + i * colW
            hits.add(Hit(0, i.toString(), RectF(l, p.top + 94f, l + colW, p.top + 176f)))
        }
        val cw = inner / quicks.size
        for (i in quicks.indices) {
            val l = p.left + mx + i * cw
            hits.add(Hit(1, i.toString(), RectF(l, p.top + 190f, l + cw, p.top + 300f)))
        }
    }

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        super.onSizeChanged(w, h, oldw, oldh)
        buildHits()
    }

    fun isOpen(): Boolean = state == St.EXPANDED

    fun forceToggle() {
        if (state == St.EXPANDED) collapseNow() else expandNow()
    }

    /** Host right-click "peek": vanish immediately and stay gone until the cursor leaves the Island
     * territory (activation zone + panel area), so the underlying button/tab can be clicked without the
     * hover-expand re-opening the Island underneath the pointer. */
    fun dismissByHostRightClick() {
        if (state != St.EXPANDED) return
        suppressHoverUntilExit = true
        collapseNow()
    }

    fun expandNow() {
        handler.removeCallbacks(hoverRunnable)
        handler.removeCallbacks(dismissRunnable)
        dismissPending = false
        suppressHoverUntilExit = false
        if (state == St.EXPANDED) return
        state = St.EXPANDED
        hoverHit = null
        startAnim(1f)
        listener?.onIslandExpanded(RectF(panelFinal()))
        invalidate()
    }

    fun collapseNow() {
        if (state == St.HIDDEN) return
        handler.removeCallbacks(hoverRunnable)
        handler.removeCallbacks(dismissRunnable)
        dismissPending = false
        state = St.COLLAPSING
        touchMode = false
        hoverHit = null
        handler.removeCallbacks(autoCollapse)
        downHit = null
        startAnim(0f)
        listener?.onIslandCollapsed()
        invalidate()
    }

    private fun startAnim(to: Float) {
        animFrom = expand
        animTo = to
        animStartMs = SystemClock.uptimeMillis()
        animating = true
        Choreographer.getInstance().postFrameCallback(frameCb)
    }

    private val frameCb: Choreographer.FrameCallback = Choreographer.FrameCallback { tNs ->
        if (!animating) return@FrameCallback
        val t = ((tNs / 1_000_000L - animStartMs).toFloat() / animMs.coerceAtLeast(60)).coerceIn(0f, 1f)
        val growing = animTo > animFrom
        val e = if (growing) {
            // easeOutBack: slight liquid overshoot when opening
            val c1 = 0.85f
            val x = t - 1f
            1f + (c1 + 1f) * x * x * x + c1 * x * x
        } else {
            t * t * (3f - 2f * t)
        }
        expand = animFrom + (animTo - animFrom) * e
        if (t < 1f) {
            Choreographer.getInstance().postFrameCallback(frameCb)
        } else {
            animating = false
            expand = animTo
            if (animTo == 0f) state = St.HIDDEN
        }
        invalidate()
    }

    /** Called with cursor coordinates in view (screen) pixels. */
    fun onHostCursor(x: Float, y: Float, visible: Boolean) {
        if (width == 0) return
        val inZone = visible && zoneRect().contains(x, y)
        val inPanel = visible && panelFinal().contains(x, y)
        if (suppressHoverUntilExit && (!inZone && !inPanel)) {
            suppressHoverUntilExit = false
        }
        when (state) {
            St.HIDDEN -> {
                if (hoverHit != null) { hoverHit = null; invalidate() }
                if (inZone && !suppressHoverUntilExit) {
                    state = St.ARMED
                    handler.removeCallbacks(hoverRunnable)
                    handler.postDelayed(hoverRunnable, hoverMs.toLong())
                }
            }
            St.ARMED -> {
                if (!inZone || suppressHoverUntilExit) {
                    state = St.HIDDEN
                    handler.removeCallbacks(hoverRunnable)
                }
            }
            St.EXPANDED -> {
                // Hover/panel state is derived from cursor coordinates so the pointer stays usable on
                // the panel (host also keeps the cursor visible now; the tablet draws it above the Island).
                val over = inZone || inPanel
                val h = if (inPanel) hitTest(x, y) else null
                if (h !== hoverHit) { hoverHit = h; invalidate() }
                if (over) {
                    dismissPending = false
                    handler.removeCallbacks(dismissRunnable)
                } else if (!pinned && !touchMode && !dismissPending) {
                    dismissPending = true
                    handler.postDelayed(dismissRunnable, dismissMs.toLong())
                }
            }
            St.COLLAPSING -> {
                if (hoverHit != null) { hoverHit = null; invalidate() }
            }
        }
    }

    fun configure(centerPermille: Int, widthPermille: Int, heightPx: Int, h: Int, d: Int, a: Int) {
        if (centerPermille in 150..850) zoneCenterPermille = centerPermille
        if (widthPermille in 50..1000) zoneWidthPermille = widthPermille
        if (heightPx in 8..400) zoneHeightPx = heightPx
        if (h in 30..3000) hoverMs = h
        if (d in 30..5000) dismissMs = d
        if (a in 60..1500) animMs = a
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        val x = event.x
        val y = event.y
        if (state == St.HIDDEN || state == St.COLLAPSING) {
            if (event.actionMasked == MotionEvent.ACTION_DOWN && zoneRect().contains(x, y)) {
                if (state == St.COLLAPSING) {
                    handler.removeCallbacks(dismissRunnable)
                    dismissPending = false
                    state = St.HIDDEN
                }
                touchMode = true
                expandNow()
                handler.removeCallbacks(autoCollapse)
                handler.postDelayed(autoCollapse, 9000)
                return true
            }
            return false
        }
        if (touchMode && event.actionMasked == MotionEvent.ACTION_DOWN) {
            handler.removeCallbacks(autoCollapse)
            handler.postDelayed(autoCollapse, 9000)
        }
        return when (event.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                pointerDown(x, y)
                true
            }
            MotionEvent.ACTION_MOVE -> true
            MotionEvent.ACTION_UP -> {
                pointerUp(x, y)
                true
            }
            MotionEvent.ACTION_CANCEL -> {
                downHit = null
                invalidate()
                true
            }
            else -> true
        }
    }

    /** Pointer in view pixels. Also used for host-forwarded clicks while mouse is over the Island. */
    fun pointerDown(x: Float, y: Float) {
        if (state != St.EXPANDED) return
        if (!panelFinal().contains(x, y)) {
            collapseNow()
            return
        }
        downHit = hitTest(x, y)
        invalidate()
    }

    fun pointerUp(x: Float, y: Float) {
        if (state != St.EXPANDED) return
        val d = downHit
        downHit = null
        val h = hitTest(x, y)
        if (h != null && h === d) activate(h)
        invalidate()
    }

    private fun hitTest(x: Float, y: Float): Hit? = hits.firstOrNull { it.rect.contains(x, y) }

    private fun activate(h: Hit) {
        if (h.kind == 0) {
            listener?.onIslandMode(h.value.toInt())
        } else {
            quicks.getOrNull(h.value.toInt())?.let { listener?.onIslandQuick(it.action) }
        }
        // Do not force-collapse after a button press. In cursor mode the panel stays open while the
        // cursor remains on it and collapses via the normal dismiss timer once the cursor leaves; in
        // touch mode it stays open until the outside tap / 9 s idle auto-collapse path.
    }

    // ------------------------------------------------------------------ rendering
    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        if (width == 0) return
        val t = expand
        if (t <= 0.001f) return
        val w = width.toFloat()
        val p = panelFinal()
        val pillW = 276f
        val pillH = 46f
        val top = p.top
        val curW = pillW + (p.width() - pillW) * t
        val curH = pillH + (p.height() - pillH) * t
        val left = (w - curW) / 2f
        val radius = min(curH / 2f, 23f + 23f * t.coerceIn(0f, 1f))
        val bgAlpha = (255 * min(1f, t * 2.2f)).toInt()

        bgPaint.shader = LinearGradient(
            left, top, left + curW, top + curH,
            intArrayOf(Color.argb(bgAlpha, 238, 0, 57), Color.argb(bgAlpha, 170, 0, 42), Color.argb(bgAlpha, 84, 9, 27)),
            floatArrayOf(0f, 0.5f, 1f), Shader.TileMode.CLAMP
        )
        canvas.drawRoundRect(left, top, left + curW, top + curH, radius, radius, bgPaint)
        borderPaint.color = Color.argb((115 * min(1f, t * 2f)).toInt(), 255, 255, 255)
        canvas.drawRoundRect(left + 0.8f, top + 0.8f, left + curW - 0.8f, top + curH - 0.8f, radius, radius, borderPaint)
        innerHiPaint.color = Color.argb((64 * t).toInt(), 255, 255, 255)
        canvas.drawRoundRect(left + 4.5f, top + 4.5f, left + curW - 4.5f, top + curH - 4.5f, (radius - 4f).coerceAtLeast(2f), (radius - 4f).coerceAtLeast(2f), innerHiPaint)

        // collapsed pill identity
        val pillA = (1f - t / 0.42f).coerceIn(0f, 1f)
        if (pillA > 0.01f) {
            canvas.save()
            canvas.scale(1f, 1f)
            val cx = w / 2f
            val cy = top + pillH / 2f
            val markCol = withAlpha(Palette.ON_GRADIENT, pillA)
            val txtCol = withAlpha(Palette.ON_GRADIENT, pillA)
            Art.mark(canvas, cx - 86f, cy - 9f, 18f, markCol, 2.4f)
            Art.textC(canvas, "LIMITLESS", cx - 58f, cy, 17f, txtCol, Fonts.semi, spacing = 0.1f)
            Art.dot(canvas, cx + 98f, cy, 3.5f, withAlpha(Palette.PINK, pillA * 0.95f))
            canvas.restore()
        }

        // expanded panel content
        val ca = ((t - 0.52f) / 0.42f).coerceIn(0f, 1f)
        if (ca <= 0.01f) return
        canvas.save()
        canvas.clipRect(p)
        canvas.saveLayerAlpha(p, (ca * 255).toInt())
        drawPanelContent(canvas, p)
        canvas.restore()
        canvas.restore()
    }

    private fun withAlpha(color: Int, a: Float): Int {
        val aa = (Color.alpha(color) * a.coerceIn(0f, 1f)).toInt()
        return (color and 0x00FFFFFF) or (aa shl 24)
    }

    private fun drawPanelContent(c: Canvas, p: RectF) {
        val mx = 44f
        val left = p.left + mx
        val right = p.right - mx
        val inner = right - left
        val mode = modeProvider()

        // header
        Art.mark(c, left, p.top + 32f, 22f, Palette.ON_GRADIENT, 2.6f)
        Art.text(c, "LIMITLESS", left + 34f, p.top + 58f, 26f, Palette.ON_GRADIENT, Fonts.semi, spacing = 0.05f)
        val status = statusLine()
        val sw = Art.measure(status, 17f, Fonts.mono, 0.08f)
        val live = AppState.controlConnected
        Art.dot(c, right - sw - 18f, p.top + 49f, 4.5f, if (live) Palette.PINK else Palette.ON_GRADIENT_FAINT)
        Art.text(c, status, right, p.top + 56f, 17f, Palette.ON_GRADIENT_DIM, Fonts.mono, Paint.Align.RIGHT, 0.08f)
        Art.hr(c, left, right, p.top + 88f, 0x33FFFFFF, 1.2f)

        // mode rail
        val colW = inner / 4f
        for (i in 0 until 4) {
            val x = left + i * colW
            val selected = i == mode
            val pressed = downHit?.let { it.kind == 0 && it.value == i.toString() } == true
            val hot = hoverHit?.let { it.kind == 0 && it.value == i.toString() } == true
            val col = if (selected || pressed || hot) Palette.ON_GRADIENT else Palette.ON_GRADIENT_DIM
            Art.text(c, String.format(Locale.US, "%02d", i + 1), x, p.top + 140f, 14f, if (selected) Palette.PINK else if (hot || pressed) Palette.ON_GRADIENT else Palette.ON_GRADIENT_FAINT, Fonts.monoMedium, spacing = 0.06f)
            val lw = Art.text(c, modeTabs[i], x + 36f, p.top + 140f, 19f, col, if (selected) Fonts.monoMedium else Fonts.mono, spacing = 0.1f)
            if (selected) {
                Art.stroke.pathEffect = null
                Art.stroke.color = Palette.ON_GRADIENT
                Art.stroke.strokeWidth = 2.6f
                c.drawLine(x, p.top + 162f, x + min(colW - 24f, 36f + lw), p.top + 162f, Art.stroke)
            }
        }
        Art.hr(c, left, right, p.top + 178f, 0x33FFFFFF, 1.2f)

        // quick actions
        val cw = inner / quicks.size
        val cy = p.top + 230f
        for (i in quicks.indices) {
            val q = quicks[i]
            val cx = left + i * cw + cw / 2f
            val pressed = downHit?.let { it.kind == 1 && it.value == i.toString() } == true
            val hot = hoverHit?.let { it.kind == 1 && it.value == i.toString() } == true
            val persistentActive = (q.action == "audio_to_tablet" && AppState.audioToTablet) ||
                (q.action == "camera_override" && AppState.cameraOverride)
            val active = pressed || hot || persistentActive
            val r = 25f
            fillPaint.color = if (active) 0xF2FFFFFF.toInt() else 0x38FFFFFF
            c.drawCircle(cx, cy, r, fillPaint)
            borderPaint.color = if (active) Palette.ON_GRADIENT else 0x66FFFFFF
            borderPaint.strokeWidth = 1.5f
            c.drawCircle(cx, cy, r, borderPaint)
            if (persistentActive) {
                Art.stroke.pathEffect = null
                Art.stroke.color = Palette.PINK
                Art.stroke.strokeWidth = 2.0f
                c.drawCircle(cx, cy, r + 4f, Art.stroke)
            }
            val iconCol = if (active) (if (q.danger) Palette.ACCENT else Palette.BURGUNDY) else Palette.ON_GRADIENT
            Icons.draw(c, q.icon, cx, cy, 22f, iconCol, 2.1f)
            Art.text(c, q.label, cx, cy + 54f, 14f, if (active) Palette.ON_GRADIENT else Palette.ON_GRADIENT_DIM, Fonts.mono, Paint.Align.CENTER, 0.1f)
        }
    }

    private fun statusLine(): String {
        val pc = PcTelemetryStore.latest
        val st = AppState.stats
        val fps = pc?.sendFps ?: st.fpsPresented.toDouble().takeIf { it > 0.5 }
        val lat = pc?.streamLatencyMs ?: (st.e2eAvgUs / 1000.0).takeIf { it > 0.05 }
        val bat = AppState.tabletBatteryPct
        val parts = ArrayList<String>()
        if (AppState.mode == 0) {
            parts.add(if (AppState.controlConnected || fps != null) "LIVE" else "STANDBY")
            if (fps != null) parts.add(String.format(Locale.US, "%.1f FPS", fps))
            if (lat != null) parts.add(String.format(Locale.US, "%.1f MS", lat))
        } else {
            parts.add(if (AppState.controlConnected) "LINKED" else "OFFLINE")
        }
        if (bat >= 0) parts.add("$bat%" + if (AppState.tabletCharging) " CHG" else "")
        return parts.joinToString("   ")
    }
}
