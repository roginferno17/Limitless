package dev.limitless.app.ui

import android.content.Context
import android.graphics.Canvas
import android.graphics.RectF
import android.view.View
import kotlin.math.ceil
import kotlin.math.floor

/**
 * Native cursor overlay (drawn in Control Deck and over an expanded Island in Display mode).
 * While the tablet is in normal Display mode the video GL renderer draws the cursor instead so it
 * stays lockstep with the 120 Hz video surface; this View then stays idle and invisible.
 * Vector-rendered HD cursor with Windows-style shape categories sent by the host (arrow, I-beam,
 * hand, crosshair, resize, move, unavailable). Crisp thin outline, no blurry shadow.
 */
class CursorView(context: Context) : View(context) {
    @Volatile var cursorX: Float = -100f
    @Volatile var cursorY: Float = -100f
    @Volatile var cursorVisible: Boolean = false
    @Volatile var cursorShape: Int = 0

    private val glyph = CursorGlyph()
    private val prevRect = RectF()
    private val curRect = RectF()

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        super.onSizeChanged(w, h, oldw, oldh)
        prevRect.setEmpty()
        curRect.setEmpty()
        if (cursorVisible) cursorBounds(cursorX, cursorY, w / 2560f, curRect)
    }

    private fun cursorBounds(x: Float, y: Float, u: Float, out: RectF) {
        out.set(x - 30f * u, y - 28f * u, x + 42f * u, y + 54f * u)
    }

    fun updateCursor(x: Float, y: Float, visible: Boolean, shape: Int) {
        if (width == 0) {
            cursorX = x; cursorY = y; cursorVisible = visible; cursorShape = shape
            return
        }
        val changed = x != cursorX || y != cursorY || visible != cursorVisible || shape != cursorShape
        if (!changed) return
        val u = width / 2560f
        if (cursorVisible) cursorBounds(cursorX, cursorY, u, prevRect) else prevRect.setEmpty()
        cursorX = x
        cursorY = y
        cursorVisible = visible
        cursorShape = shape
        if (visible) cursorBounds(x, y, u, curRect) else curRect.setEmpty()
        // Invalidate one union rect covering both the previous and the new cursor position in a
        // single pass. Two separate partial invalidations could redraw only the new rect and leave
        // stale arrow pixels behind (visible as a second arrow / cursor trail) when the window
        // surface is translucent over the GL video hole.
        var l = Float.POSITIVE_INFINITY
        var t = Float.POSITIVE_INFINITY
        var r = Float.NEGATIVE_INFINITY
        var b = Float.NEGATIVE_INFINITY
        if (!prevRect.isEmpty) {
            if (prevRect.left < l) l = prevRect.left
            if (prevRect.top < t) t = prevRect.top
            if (prevRect.right > r) r = prevRect.right
            if (prevRect.bottom > b) b = prevRect.bottom
        }
        if (!curRect.isEmpty) {
            if (curRect.left < l) l = curRect.left
            if (curRect.top < t) t = curRect.top
            if (curRect.right > r) r = curRect.right
            if (curRect.bottom > b) b = curRect.bottom
        }
        if (l <= r && t <= b) {
            invalidate(
                floor(l - 2f).toInt(), floor(t - 2f).toInt(),
                ceil(r + 2f).toInt(), ceil(b + 2f).toInt()
            )
        }
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        if (width == 0) return
        if (cursorVisible) {
            val u = width / 2560f
            canvas.save()
            canvas.translate(cursorX, cursorY)
            glyph.draw(canvas, cursorShape, 1.55f * u)
            canvas.restore()
        }
    }
}
