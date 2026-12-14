package dev.limitless.app.ui

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.Shader
import android.graphics.Typeface
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.view.Choreographer
import android.view.MotionEvent
import android.view.View
import dev.limitless.app.core.AppState
import dev.limitless.app.core.PcTelemetryStore
import kotlin.math.min

/**
 * Limitless Island — invisible until the Windows cursor hovers in the top-center activation zone
 * (or the user taps the zone / triggers a hotkey). Liquid-glass pill morphs into the expanded panel.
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

    private enum class St { HIDDEN, ARMED, EXPANDED, COLLAPSING }
    private var state = St.HIDDEN
    private var expand = 0f
    private var animFrom = 0f
    private var animTo = 0f
    private var animStartMs = 0L
    private var animating = false
    private var dismissPending = false
    private var touchMode = false

    private val handler = Handler(Looper.getMainLooper())
    private val hoverRunnable = Runnable { if (state == St.ARMED) { touchMode = false; expandNow() } }
    private val autoCollapse = Runnable { if (state == St.EXPANDED && touchMode) collapseNow() }
    private val dismissRunnable = Runnable {
        dismissPending = false
        if (state == St.EXPANDED && !pinned) collapseNow()
    }

    private val bgPaint = Paint(Paint.ANTI_ALIAS_FLAG)
    private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.STROKE; strokeWidth = 2.5f }
    private val highlightPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.STROKE; strokeWidth = 2f; color = 0x22FFFFFF }
    private val titlePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = 0xFFB9C7FF.toInt(); textSize = 34f
        typeface = Typeface.create("sans-serif", Typeface.BOLD); letterSpacing = 0.16f
    }
    private val statusPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = 0xFF93A0BE.toInt(); textSize = 25f
        typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL); textAlign = Paint.Align.RIGHT
    }
    private val tabTextPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        textSize = 28f; typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL); textAlign = Paint.Align.CENTER
    }
    private val chipTextPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        textSize = 25f; typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL); textAlign = Paint.Align.CENTER
    }
    private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG)

    private val modeTabs = arrayOf("Secondary Display", "Six Eyes", "Control Deck", "Hybrid")
    private val chips = arrayOf("Vol -", "Vol +", "Mic Mute", "Cursor Lock", "Disconnect")
    private class Hit(val kind: Int, val value: String, val rect: RectF)
    private var hits = ArrayList<Hit>()
    private var downHit: Hit? = null

    fun panelFinal(): RectF {
        val w = width.toFloat()
        val pw = w * 0.52f
        val ph = 336f
        val left = (w - pw) / 2f
        return RectF(left, 26f, left + pw, 26f + ph)
    }

    private fun zoneRect(): RectF {
        val w = width.toFloat()
        val zw = w * 0.34f
        return RectF((w - zw) / 2f, 0f, (w + zw) / 2f, 150f)
    }

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        super.onSizeChanged(w, h, oldw, oldh)
        hits = ArrayList()
        val p = panelFinal()
        val mx = 44f
        val tabY = p.top + 104f
        val tabH = 66f
        val tw = (p.width() - 2 * mx - 3 * 14f) / 4f
        for (i in 0 until 4) {
            val l = p.left + mx + i * (tw + 14f)
            hits.add(Hit(0, i.toString(), RectF(l, tabY, l + tw, tabY + tabH)))
        }
        val chipY = p.top + 196f
        val chipH = 60f
        val cw = (p.width() - 2 * mx - 4 * 12f) / 5f
        for (i in chips.indices) {
            val l = p.left + mx + i * (cw + 12f)
            hits.add(Hit(1, i.toString(), RectF(l, chipY, l + cw, chipY + chipH)))
        }
    }

    fun isOpen(): Boolean = state == St.EXPANDED

    fun forceToggle() {
        if (state == St.EXPANDED) collapseNow() else expandNow()
    }

    fun expandNow() {
        android.util.Log.i("LimitlessIsland", "expandNow state=$state w=$width")
        handler.removeCallbacks(hoverRunnable)
        handler.removeCallbacks(dismissRunnable)
        dismissPending = false
        if (state == St.EXPANDED) return
        state = St.EXPANDED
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
        val e = 1f - (1f - t) * (1f - t) * (1f - t)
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
        when (state) {
            St.HIDDEN -> if (inZone) {
                state = St.ARMED
                handler.removeCallbacks(hoverRunnable)
                handler.postDelayed(hoverRunnable, hoverMs.toLong())
            }
            St.ARMED -> if (!inZone) {
                state = St.HIDDEN
                handler.removeCallbacks(hoverRunnable)
            }
            St.EXPANDED -> {
                val over = inZone || (visible && panelFinal().contains(x, y))
                if (over) {
                    dismissPending = false
                    handler.removeCallbacks(dismissRunnable)
                } else if (!pinned && !touchMode && !dismissPending) {
                    dismissPending = true
                    handler.postDelayed(dismissRunnable, dismissMs.toLong())
                }
            }
            St.COLLAPSING -> {}
        }
    }

    fun configure(h: Int, d: Int, a: Int) {
        if (h in 30..3000) hoverMs = h
        if (d in 30..5000) dismissMs = d
        if (a in 60..1500) animMs = a
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        val x = event.x
        if (event.actionMasked == MotionEvent.ACTION_DOWN) android.util.Log.i("LimitlessIsland", "touch DOWN at $x,${event.y} state=$state zone=${zoneRect()} w=$width h=$height")
        val y = event.y
        if (state == St.HIDDEN || state == St.COLLAPSING) {
            if (event.actionMasked == MotionEvent.ACTION_DOWN && zoneRect().contains(x, y)) {
                if (state == St.HIDDEN) { touchMode = true; expandNow(); handler.removeCallbacks(autoCollapse); handler.postDelayed(autoCollapse, 9000) }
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
        android.util.Log.i("LimitlessIsland", "activate kind=${h.kind} value=${h.value}")
        if (h.kind == 0) {
            listener?.onIslandMode(h.value.toInt())
        } else {
            when (h.value) {
                "0" -> listener?.onIslandQuick("vol_down")
                "1" -> listener?.onIslandQuick("vol_up")
                "2" -> listener?.onIslandQuick("mic_mute")
                "3" -> listener?.onIslandQuick("cursor_lock")
                "4" -> listener?.onIslandQuick("disconnect")
            }
        }
        collapseNow()
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        if (width == 0) return
        val t = expand
        if (t <= 0.001f) return
        val p = panelFinal()
        val curW = 300f + (p.width() - 300f) * t
        val curH = 44f + (p.height() - 44f) * t
        val left = (width - curW) / 2f
        val top = 26f
        val radius = min(curH / 2f, 58f)
        val bgAlpha = (255 * min(1f, t * 1.6f)).toInt()
        bgPaint.shader = LinearGradient(
            left, top, left + curW * 0.4f, top + curH,
            intArrayOf(Color.argb(bgAlpha, 20, 26, 44), Color.argb(bgAlpha, 9, 11, 20), Color.argb(bgAlpha, 15, 13, 30)),
            floatArrayOf(0f, 0.55f, 1f), Shader.TileMode.CLAMP
        )
        canvas.drawRoundRect(left, top, left + curW, top + curH, radius, radius, bgPaint)
        borderPaint.color = Color.argb((210 * t).toInt(), 92, 116, 220)
        canvas.drawRoundRect(left + 1.25f, top + 1.25f, left + curW - 1.25f, top + curH - 1.25f, radius, radius, borderPaint)
        highlightPaint.alpha = (70 * t).toInt()
        canvas.drawRoundRect(left + 4f, top + 4f, left + curW - 4f, top + curH - 4f, radius - 2f, radius - 2f, highlightPaint)

        val ca = ((t - 0.50f) / 0.50f).coerceIn(0f, 1f)
        if (ca <= 0.01f) return
        canvas.save()
        canvas.clipRect(p)
        canvas.saveLayerAlpha(p, (ca * 255).toInt())
        canvas.drawText("LIMITLESS", p.left + 48f, p.top + 70f, titlePaint)
        canvas.drawText(statusLine(), p.right - 48f, p.top + 68f, statusPaint)
        for (h in hits) {
            val r = RectF(h.rect)
            if (h.kind == 0) {
                val selected = h.value.toInt() == modeProvider()
                val pressed = downHit === h
                fillPaint.color = when {
                    selected -> 0xFF5B7CFF.toInt()
                    pressed -> 0xFF1C2540.toInt()
                    else -> 0xFF121828.toInt()
                }
                canvas.drawRoundRect(r, 33f, 33f, fillPaint)
                if (!selected) {
                    borderPaint.color = 0xFF212C48.toInt()
                    canvas.drawRoundRect(r, 33f, 33f, borderPaint)
                }
                tabTextPaint.color = if (selected) Color.WHITE else 0xFFB7C2DC.toInt()
                val fm = tabTextPaint.fontMetrics
                canvas.drawText(modeTabs[h.value.toInt()], r.centerX(), r.centerY() - (fm.ascent + fm.descent) / 2f, tabTextPaint)
            } else {
                val pressed = downHit === h
                fillPaint.color = if (pressed) 0xFF1C2540.toInt() else 0xFF121828.toInt()
                canvas.drawRoundRect(r, 30f, 30f, fillPaint)
                borderPaint.color = 0xFF1E2946.toInt()
                canvas.drawRoundRect(r, 30f, 30f, borderPaint)
                chipTextPaint.color = 0xFFCAD4EE.toInt()
                val fm = chipTextPaint.fontMetrics
                canvas.drawText(chips[h.value.toInt()], r.centerX(), r.centerY() - (fm.ascent + fm.descent) / 2f, chipTextPaint)
            }
        }
        canvas.restore()
        canvas.restore()
    }

    private fun statusLine(): String {
        val pc = PcTelemetryStore.latest
        val st = AppState.stats
        val fps = pc?.sendFps ?: st.fpsPresented.toDouble()
        val lat = pc?.streamLatencyMs ?: (st.e2eAvgUs / 1000.0)
        val bat = AppState.tabletBatteryPct
        val parts = ArrayList<String>()
        if (AppState.mode == 0 && fps > 1) parts.add(String.format("%.0f FPS", fps))
        if (AppState.mode == 0 && lat > 0) parts.add(String.format("%.1f MS", lat))
        if (bat >= 0) parts.add("$bat%" + if (AppState.tabletCharging) " CHG" else "")
        return parts.joinToString("   ")
    }
}
