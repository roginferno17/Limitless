package dev.limitless.app.ui

import android.content.Context
import android.graphics.Canvas
import android.graphics.Matrix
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
 * Vector-rendered HD cursor with Windows-style shape categories sent by the host (arrow, I-beam,
 * hand, crosshair, resize, move, busy, unavailable). Crisp thin outline, no blurry shadow.
 */
class CursorView(context: Context) : View(context) {
    @Volatile var cursorX: Float = -100f
    @Volatile var cursorY: Float = -100f
    @Volatile var cursorVisible: Boolean = false
    @Volatile var cursorShape: Int = 0
    var onToggleBench: (() -> Unit)? = null

    private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG or Paint.DITHER_FLAG).apply {
        color = 0xFFFFFFFF.toInt()
        style = Paint.Style.FILL
    }
    private val linePaint = Paint(Paint.ANTI_ALIAS_FLAG or Paint.DITHER_FLAG).apply {
        color = 0xFF15151A.toInt()
        style = Paint.Style.STROKE
        strokeJoin = Paint.Join.ROUND
        strokeCap = Paint.Cap.ROUND
    }
    private val pill = Paint(Paint.ANTI_ALIAS_FLAG)
    private val pillStroke = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.STROKE }

    private val arrowPath = Path().apply {
        moveTo(0f, 0f)
        lineTo(0f, 23.4f)
        lineTo(5.8f, 18.2f)
        lineTo(9.8f, 26.8f)
        lineTo(13.2f, 25.2f)
        lineTo(9.3f, 16.7f)
        lineTo(16.6f, 16.7f)
        close()
    }
    private val doubleArrowPath = Path().apply {
        moveTo(-12f, 0f); lineTo(-7.2f, -4.4f); lineTo(-7.2f, -1.7f)
        lineTo(7.2f, -1.7f); lineTo(7.2f, -4.4f); lineTo(12f, 0f)
        lineTo(7.2f, 4.4f); lineTo(7.2f, 1.7f); lineTo(-7.2f, 1.7f); lineTo(-7.2f, 4.4f)
        close()
    }
    private val upArrowPath = Path().apply {
        moveTo(0f, -13f); lineTo(7.2f, -4.2f); lineTo(2.7f, -4.2f)
        lineTo(2.7f, 12f); lineTo(-2.7f, 12f); lineTo(-2.7f, -4.2f); lineTo(-7.2f, -4.2f)
        close()
    }
    private val handPath = Path().apply {
        val parts = ArrayList<Path>()
        fun rr(l: Float, t: Float, r: Float, b: Float, rad: Float): Path =
            Path().apply { addRoundRect(RectF(l, t, r, b), rad, rad, Path.Direction.CW) }
        parts.add(rr(-1.7f, 0f, 1.7f, 17.0f, 1.7f))       // index finger (tip at hotspot 0,0)
        parts.add(rr(1.8f, 4.0f, 4.9f, 17.5f, 1.5f))        // middle finger
        parts.add(rr(5.0f, 5.0f, 7.9f, 17.5f, 1.4f))        // ring finger
        parts.add(rr(8.0f, 6.5f, 10.8f, 17.5f, 1.4f))       // pinky
        parts.add(rr(-2.5f, 12.0f, 10.8f, 25.0f, 4.5f))     // palm
        val thumb = rr(-5.7f, 15.2f, -0.9f, 24.0f, 2.2f)
        val m = Matrix().apply { setRotate(-34f, -1.5f, 18.2f) }
        thumb.transform(m)
        parts.add(thumb)
        set(parts[0])
        for (i in 1 until parts.size) op(parts[i], Path.Op.UNION)
    }
    private val iBeamPath = Path().apply {
        moveTo(-4.8f, -12.5f); lineTo(4.8f, -12.5f)
        moveTo(-4.8f, 12.5f); lineTo(4.8f, 12.5f)
        moveTo(0f, -12.5f); lineTo(0f, 12.5f)
    }
    private val crossPath = Path().apply {
        moveTo(-11f, 0f); lineTo(11f, 0f)
        moveTo(0f, -11f); lineTo(0f, 11f)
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
        out.set(x - 30f * u, y - 28f * u, x + 42f * u, y + 54f * u)
    }

    private fun invalidateRect(r: RectF) {
        if (r.isEmpty) return
        invalidate(
            floor(r.left - 2f).toInt(), floor(r.top - 2f).toInt(),
            ceil(r.right + 2f).toInt(), ceil(r.bottom + 2f).toInt()
        )
    }

    fun updateCursor(x: Float, y: Float, visible: Boolean, shape: Int) {
        if (width == 0) {
            cursorX = x; cursorY = y; cursorVisible = visible; cursorShape = shape
            return
        }
        val u = width / 2560f
        if (cursorVisible) cursorBounds(cursorX, cursorY, u, prevRect) else prevRect.setEmpty()
        val changed = x != cursorX || y != cursorY || visible != cursorVisible || shape != cursorShape
        cursorX = x
        cursorY = y
        cursorVisible = visible
        cursorShape = shape
        if (visible) cursorBounds(x, y, u, curRect) else curRect.setEmpty()
        if (!prevRect.isEmpty) invalidateRect(prevRect)
        if (!curRect.isEmpty && (changed || curRect != prevRect)) invalidateRect(curRect)
        if (!changed && cursorVisible && curRect == prevRect) invalidateRect(curRect)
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

    private fun drawPathShape(c: Canvas, path: Path, k: Float, outlineGrid: Float) {
        c.save()
        c.scale(k, k)
        fillPaint.style = Paint.Style.FILL
        fillPaint.color = 0xFFFFFFFF.toInt()
        c.drawPath(path, fillPaint)
        linePaint.color = 0xFF15151A.toInt()
        linePaint.style = Paint.Style.STROKE
        linePaint.strokeWidth = outlineGrid
        c.drawPath(path, linePaint)
        c.restore()
    }

    private fun drawLayeredLines(c: Canvas, path: Path, k: Float, darkGrid: Float, whiteGrid: Float) {
        c.save()
        c.scale(k, k)
        linePaint.style = Paint.Style.STROKE
        linePaint.strokeCap = Paint.Cap.ROUND
        linePaint.strokeJoin = Paint.Join.ROUND
        linePaint.color = 0xFF15151A.toInt()
        linePaint.strokeWidth = darkGrid
        c.drawPath(path, linePaint)
        linePaint.color = 0xFFFFFFFF.toInt()
        linePaint.strokeWidth = whiteGrid
        c.drawPath(path, linePaint)
        c.restore()
    }

    private fun drawRotatedDoubleArrow(c: Canvas, k: Float, angle: Float) {
        c.save()
        c.scale(k, k)
        c.rotate(angle)
        fillPaint.style = Paint.Style.FILL
        fillPaint.color = 0xFFFFFFFF.toInt()
        c.drawPath(doubleArrowPath, fillPaint)
        linePaint.color = 0xFF15151A.toInt()
        linePaint.style = Paint.Style.STROKE
        linePaint.strokeWidth = 1.35f
        c.drawPath(doubleArrowPath, linePaint)
        c.restore()
    }

    private fun drawCursorShape(c: Canvas, shape: Int, u: Float) {
        val k = 1.55f * u
        when (shape) {
            1 -> drawLayeredLines(c, iBeamPath, k, 2.7f, 1.15f)
            2 -> drawPathShape(c, handPath, k, 1.35f)
            3 -> drawLayeredLines(c, crossPath, k, 2.5f, 1.05f)
            4 -> drawRotatedDoubleArrow(c, k, 90f)     // vertical resize
            5 -> drawRotatedDoubleArrow(c, k, 0f)      // horizontal resize
            6 -> drawRotatedDoubleArrow(c, k, 45f)     // NWSE resize
            7 -> drawRotatedDoubleArrow(c, k, -45f)    // NESW resize
            8 -> {                                      // move / four-way
                drawRotatedDoubleArrow(c, k, 0f)
                drawRotatedDoubleArrow(c, k, 90f)
            }
            9 -> {                                      // busy ring
                c.save(); c.scale(k, k)
                fillPaint.style = Paint.Style.FILL
                fillPaint.color = 0xFFFFFFFF.toInt()
                c.drawCircle(0f, 0f, 8.4f, fillPaint)
                linePaint.style = Paint.Style.STROKE
                linePaint.strokeWidth = 1.45f
                linePaint.color = 0xFF15151A.toInt()
                c.drawCircle(0f, 0f, 8.4f, linePaint)
                val hand = Path().apply {
                    moveTo(0f, 0f); lineTo(0f, -5.2f)
                    moveTo(0f, 0f); lineTo(3.8f, 1.6f)
                }
                linePaint.strokeWidth = 1.15f
                linePaint.strokeCap = Paint.Cap.ROUND
                c.drawPath(hand, linePaint)
                c.restore()
            }
            11 -> drawPathShape(c, upArrowPath, k, 1.35f)
            12 -> {                                     // unavailable / no
                c.save(); c.scale(k, k)
                fillPaint.style = Paint.Style.FILL
                fillPaint.color = 0xFFFFFFFF.toInt()
                c.drawCircle(0f, 0f, 8.6f, fillPaint)
                linePaint.style = Paint.Style.STROKE
                linePaint.strokeWidth = 1.45f
                linePaint.color = 0xFF15151A.toInt()
                c.drawCircle(0f, 0f, 8.6f, linePaint)
                linePaint.strokeWidth = 2.5f
                c.drawLine(-6f, 6f, 6f, -6f, linePaint)
                c.restore()
            }
            else -> drawPathShape(c, arrowPath, k, 1.35f)
        }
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
            drawCursorShape(canvas, cursorShape, u)
            canvas.restore()
        }
    }
}
