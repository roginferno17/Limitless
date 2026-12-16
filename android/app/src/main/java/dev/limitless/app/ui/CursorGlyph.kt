package dev.limitless.app.ui

import android.graphics.Canvas
import android.graphics.Matrix
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF

/**
 * Vector cursor artwork shared by the native overlay (`CursorView`, used in Control Deck and over
 * the expanded Island) and the GL video renderer (`VideoGlView`, used while the tablet is in
 * Display mode). Each instance owns its own Paints/Paths and must be used from one thread.
 *
 * Coordinates are in a 24-ish unit grid around the hotspot (0,0), scaled by [draw].
 */
class CursorGlyph {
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

    /** Draws [shape] with hotspot at the canvas origin, scaled by [k] canvas units per design unit. */
    fun draw(c: Canvas, shape: Int, k: Float) {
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
}
