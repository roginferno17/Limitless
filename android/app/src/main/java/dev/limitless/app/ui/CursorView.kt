package dev.limitless.app.ui

import android.content.Context
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.os.Handler
import android.os.Looper
import android.view.View
import dev.limitless.app.core.AppState
import java.util.Locale

/** Native cursor overlay + quiet link HUD (Secondary Display mode). */
class CursorView(context: Context) : View(context) {
    @Volatile var cursorX: Float = -100f
    @Volatile var cursorY: Float = -100f
    @Volatile var cursorVisible: Boolean = false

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
    private val handler = Handler(Looper.getMainLooper())
    private val ticker = object : Runnable {
        override fun run() {
            invalidate()
            handler.postDelayed(this, 200)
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

    fun updateCursor(x: Float, y: Float, visible: Boolean) {
        cursorX = x
        cursorY = y
        cursorVisible = visible
        invalidate()
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        if (width == 0) return
        val u = width / 2560f
        val st = AppState.stats
        if (AppState.hudVisible) {
            val live = st.fpsPresented > 0.5f
            val text = if (live) {
                String.format(Locale.US, "%.1f FPS   %.1f MS   %d DROP", st.fpsPresented, st.e2eAvgUs / 1000.0, st.dropped.toInt())
            } else {
                "WAITING FOR STREAM"
            }
            val fs = 17f * u
            val tw = Art.measure(text, fs, Fonts.mono, 0.06f)
            val ph = 42f * u
            val px = 30f * u
            val py = height - 26f * u - ph
            val pw = 50f * u + tw + 26f * u
            pill.color = 0xB809090A.toInt()
            canvas.drawRoundRect(RectF(px, py, px + pw, py + ph), ph / 2f, ph / 2f, pill)
            pillStroke.color = 0x24F2EFE9
            pillStroke.strokeWidth = 1.2f * u
            canvas.drawRoundRect(RectF(px, py, px + pw, py + ph), ph / 2f, ph / 2f, pillStroke)
            Art.dot(canvas, px + 22f * u, py + ph / 2f, 4f * u, if (live) Palette.ACCENT else Palette.TEXT_FAINT)
            Art.textC(canvas, text, px + 38f * u, py + ph / 2f, fs, Palette.TEXT, Fonts.mono, spacing = 0.06f)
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
