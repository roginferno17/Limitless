package dev.limitless.app.ui

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.graphics.Typeface
import android.os.Handler
import android.os.Looper
import android.view.View
import dev.limitless.app.core.AppState

/** Native cursor overlay + minimal stream status line (Secondary Display mode). */
class CursorView(context: Context) : View(context) {
    @Volatile var cursorX: Float = -100f
    @Volatile var cursorY: Float = -100f
    @Volatile var cursorVisible: Boolean = false

    private val fill = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Color.WHITE }
    private val stroke = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.BLACK; style = Paint.Style.STROKE; strokeWidth = 3.5f; strokeJoin = Paint.Join.ROUND
    }
    private val hudPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = 0xCC9AA6C4.toInt(); textSize = 24f
        typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL); letterSpacing = 0.06f
    }
    private val cursorPath = Path().apply {
        moveTo(0f, 0f); lineTo(0f, 24f); lineTo(6f, 18.5f); lineTo(10.5f, 28f)
        lineTo(14f, 26.2f); lineTo(9.6f, 17f); lineTo(17f, 17f); close()
    }
    private val handler = Handler(Looper.getMainLooper())
    private val ticker = object : Runnable {
        override fun run() {
            invalidate()
            handler.postDelayed(this, 200)
        }
    }

    override fun onAttachedToWindow() {
        super.onAttachedToWindow()
        handler.post(ticker)
    }

    override fun onDetachedFromWindow() {
        handler.removeCallbacks(ticker)
        super.onDetachedFromWindow()
    }

    fun updateCursor(x: Float, y: Float, visible: Boolean) {
        cursorX = x
        cursorY = y
        cursorVisible = visible
        invalidate()
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        val st = AppState.stats
        // minimal status line bottom-left
        val fps = st.fpsPresented
        val lat = st.e2eAvgUs / 1000.0
        val mbps = st.bitrateKbps / 1000.0
        val text = String.format("%.1f fps  ·  %.1f ms  ·  %.1f Mbps  ·  drop %d", fps, lat, mbps, st.dropped)
        canvas.drawText(text, 40f, height - 34f, hudPaint)
        if (cursorVisible) {
            canvas.save()
            canvas.translate(cursorX, cursorY)
            val s = 1.65f
            canvas.scale(s, s)
            canvas.drawPath(cursorPath, fill)
            canvas.drawPath(cursorPath, stroke)
            canvas.restore()
        }
    }
}
