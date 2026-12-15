package dev.limitless.app.ui

import android.content.Context
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Path
import android.graphics.Rect
import android.graphics.RectF
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.view.MotionEvent
import android.view.View
import dev.limitless.app.core.AppState
import dev.limitless.app.core.Proto
import java.util.Locale
import kotlin.math.abs
import kotlin.math.ceil
import kotlin.math.floor

/**
 * Native cursor overlay (drawn in every mode) + quiet link HUD (Secondary Display only).
 * Optimized: the HUD string is cached (formatted ~2x/s) and cursor motion invalidates only the small
 * union of the old/new cursor rectangles instead of the whole 2560x1600 overlay every 60 Hz frame.
 */
class CursorView(context: Context) : View(context) {
    @Volatile var cursorX: Float = -100f
    @Volatile var cursorY: Float = -100f
    @Volatile var cursorVisible: Boolean = false
    var onToggleBench: (() -> Unit)? = null

    private val fill = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = 0xFFF7F5F0.toInt() }
    private val stroke = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = 0xFF08080A.toInt(); style = Paint.Style.STROKE; strokeWidth = 3.4f; strokeJoin = Paint.Join.ROUND
    }
    private val shadow = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = 0x40000000; style = Paint.Style.STROKE; strokeWidth = 6.5f; strokeJoin = Paint.Join.ROUND
    }
    private val pill = Paint(Paint.ANTI_ALIAS_FLAG)
    private val pillStroke = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.STROKE }
    private val cursorPath = Path().apply {
        moveTo(0f, 0f); lineTo(0f, 23.5f); lineTo(5.8f, 18.2f); lineTo(10.2f, 27.6f)
        lineTo(13.7f, 25.8f); lineTo(9.4f, 16.8f); lineTo(16.6f, 16.8f); close()
    }

    private val prevRect = RectF()
    private val curRect = RectF()
    private val hudRect = RectF()
    private val clip = Rect()
    private var hudText = ""
    private var hudLive = false
    private var hudW = 0f
    private var hudDirty = true
    private var lastHudMs = 0L

    private val handler = Handler(Looper.getMainLooper())
    private val ticker = object : Runnable {
        override fun run() {
            if (visibility == VISIBLE && refreshHud(false)) invalidateRect(hudRect)
            handler.postDelayed(this, 400)
        }
    }

    init {
        Fonts.init(context)
    }

    override fun onAttachedToWindow() {
        super.onAttachedToWindow()
        handler.post(ticker)
    }

    override fun onDetachedFromWindow() {
        handler.removeCallbacks(ticker)
        super.onDetachedFromWindow()
    }

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        super.onSizeChanged(w, h, oldw, oldh)
        hudDirty = true
        refreshHud(true)
        prevRect.setEmpty()
        curRect.setEmpty()
        if (cursorVisible) cursorBounds(cursorX, cursorY, w / 2560f, curRect)
    }

    /** Recomputes the HUD string; returns true when the rendered HUD needs to be repainted. */
    private fun refreshHud(force: Boolean): Boolean {
        if (width == 0 || AppState.mode != Proto.MODE_SECONDARY) return false
        val now = SystemClock.uptimeMillis()
        if (!force && !hudDirty && now - lastHudMs < 450) return false
        lastHudMs = now
        hudDirty = false
        val st = AppState.stats
        val live = st.fpsPresented > 0.5f
        val text = if (live) {
            String.format(Locale.US, "%.1f FPS   %.1f MS   %d DROP", st.fpsPresented, st.e2eAvgUs / 1000.0, st.dropped.toInt())
        } else {
            "WAITING FOR STREAM"
        }
        val u = width / 2560f
        val oldW = hudW
        val changed = text != hudText || live != hudLive
        hudText = text
        hudLive = live
        hudW = Art.measure(text, 17f * u, Fonts.mono, 0.06f)
        val ph = 42f * u
        val px = 30f * u
        val py = height - 26f * u - ph
        val pw = 50f * u + hudW + 26f * u
        hudRect.set(px - 2f * u, py - 2f * u, px + pw + 2f * u, py + ph + 2f * u)
        if (force || changed) return true
        return abs(hudW - oldW) > 0.5f
    }

    private fun cursorBounds(x: Float, y: Float, u: Float, out: RectF) {
        out.set(x - 8f * u, y - 8f * u, x + 34f * u, y + 52f * u)
    }

    private fun invalidateRect(r: RectF) {
        if (r.isEmpty) return
        invalidate(
            floor(r.left - 2f).toInt(), floor(r.top - 2f).toInt(),
            ceil(r.right + 2f).toInt(), ceil(r.bottom + 2f).toInt()
        )
    }

    fun updateCursor(x: Float, y: Float, visible: Boolean) {
        if (width == 0) {
            cursorX = x; cursorY = y; cursorVisible = visible
            return
        }
        val u = width / 2560f
        if (cursorVisible) cursorBounds(cursorX, cursorY, u, prevRect) else prevRect.setEmpty()
        cursorX = x
        cursorY = y
        cursorVisible = visible
        if (visible) cursorBounds(x, y, u, curRect) else curRect.setEmpty()
        if (!prevRect.isEmpty) invalidateRect(prevRect)
        if (!curRect.isEmpty) invalidateRect(curRect)
    }

    private var hudTouchActive = false

    override fun onTouchEvent(event: MotionEvent): Boolean {
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                if (AppState.mode == Proto.MODE_SECONDARY && AppState.hudVisible && !hudRect.isEmpty && hudRect.contains(event.x, event.y)) {
                    hudTouchActive = true
                    onToggleBench?.invoke()
                    return true
                }
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                if (hudTouchActive) {
                    hudTouchActive = false
                    return true
                }
            }
        }
        return false
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        if (width == 0) return
        val u = width / 2560f
        if (AppState.mode == Proto.MODE_SECONDARY && AppState.hudVisible && !hudRect.isEmpty) {
            canvas.getClipBounds(clip)
            val overlaps = clip.right > hudRect.left && clip.left < hudRect.right && clip.bottom > hudRect.top && clip.top < hudRect.bottom
            if (overlaps) {
                if (hudText.isEmpty()) refreshHud(true)
                val ph = hudRect.height() - 4f * u
                val px = hudRect.left + 2f * u
                val py = hudRect.top + 2f * u
                pill.color = 0xF5FFFFFF.toInt()
                canvas.drawRoundRect(RectF(px, py, px + (hudRect.width() - 4f * u), py + ph), ph / 2f, ph / 2f, pill)
                pillStroke.color = Palette.LINE
                pillStroke.strokeWidth = 1.4f * u
                canvas.drawRoundRect(RectF(px, py, px + (hudRect.width() - 4f * u), py + ph), ph / 2f, ph / 2f, pillStroke)
                Art.dot(canvas, px + 22f * u, py + ph / 2f, 4f * u, if (hudLive) Palette.ACCENT else Palette.TEXT_FAINT)
                Art.textC(canvas, hudText, px + 38f * u, py + ph / 2f, 17f * u, Palette.TEXT, Fonts.mono, spacing = 0.06f)
            }
        }
        if (cursorVisible) {
            canvas.save()
            canvas.translate(cursorX, cursorY)
            val s = 1.55f * u
            canvas.scale(s, s)
            canvas.translate(1.2f, 1.6f)
            canvas.drawPath(cursorPath, shadow)
            canvas.translate(-1.2f, -1.6f)
            canvas.drawPath(cursorPath, fill)
            canvas.drawPath(cursorPath, stroke)
            canvas.restore()
        }
    }
}
