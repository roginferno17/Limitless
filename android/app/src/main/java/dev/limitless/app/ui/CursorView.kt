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

    @Suppress("DEPRECATION")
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
        if (changed && !curRect.isEmpty) invalidateRect(curRect)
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
