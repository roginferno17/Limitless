package dev.limitless.app.ui

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.Typeface
import android.os.Handler
import android.os.Looper
import android.view.View
import dev.limitless.app.core.AppState
import java.util.Locale

/** Phase 1 HUD: native overlay above the decoded SurfaceView showing live stream proof stats. */
class OverlayView(context: Context) : View(context) {
    private val bgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Color.argb(168, 4, 6, 14) }
    private val accentPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Color.rgb(84, 130, 255) }
    private val titlePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.rgb(150, 180, 255)
        textSize = 30f
        typeface = Typeface.create(Typeface.MONOSPACE, Typeface.BOLD)
        letterSpacing = 0.12f
    }
    private val textPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.rgb(232, 236, 248)
        textSize = 30f
        typeface = Typeface.MONOSPACE
    }
    private val dimPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.rgb(140, 150, 175)
        textSize = 24f
        typeface = Typeface.MONOSPACE
    }
    private val rect = RectF()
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

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        if (!AppState.hudVisible) return
        val st = AppState.stats
        val pad = 34f
        val lineH = 40f
        val lines = ArrayList<String>()
        lines.add(String.format(Locale.US, "fps %.1f  presented %.1f  decoded %.1f  drop %d  queue %d", st.fpsPresented, st.fpsPresented, st.fpsDecoded, st.dropped, st.queueDepth))
        lines.add(String.format(Locale.US, "e2e %.1f ms  decode %.1f ms  bitrate %.1f Mbps  seq %d", st.e2eAvgUs / 1000.0, st.decodeAvgUs / 1000.0, st.bitrateKbps / 1000.0, st.lastSeq))
        val err = st.lastError
        if (err != null) lines.add("error: " + err.take(72))
        val w = 1000f
        val h = 52f + lineH * lines.size + 18f
        rect.set(pad, pad, pad + w, pad + h)
        canvas.drawRoundRect(rect, 18f, 18f, bgPaint)
        canvas.drawRoundRect(RectF(pad, pad + 14f, pad + 6f, pad + h - 14f), 3f, 3f, accentPaint)
        var y = pad + 44f
        canvas.drawText("LIMITLESS  ·  " + modeName() + "  ·  " + st.width + "x" + st.height + "@" + AppState.refreshHz.toInt() + "  " + st.codecName, pad + 26f, y, titlePaint)
        y += 8f
        for (l in lines) {
            y += lineH
            canvas.drawText(l, pad + 26f, y, textPaint)
        }
        canvas.drawText("warm surface " + if (st.lowLatency) "low-latency" else "default" + "  clock " + if (AppState.clockValid) "synced" else "pending", pad + 26f, pad + h + 34f, dimPaint)
    }

    private fun modeName(): String = when (AppState.mode) {
        1 -> "SIX EYES"
        2 -> "CONTROL DECK"
        3 -> "HYBRID"
        else -> "SECONDARY DISPLAY"
    }
}
