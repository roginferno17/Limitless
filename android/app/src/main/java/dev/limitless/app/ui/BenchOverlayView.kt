package dev.limitless.app.ui

import android.content.Context
import android.graphics.Canvas
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.graphics.Shader
import android.os.Handler
import android.os.Looper
import android.view.MotionEvent
import android.view.View
import dev.limitless.app.core.AppState
import dev.limitless.app.core.PcTelemetryStore
import java.util.ArrayDeque
import java.util.Locale

/**
 * Live dual-screen benchmark board layered over the Secondary Display video.
 * Shows the laptop host pipeline (capture/encode/send/bitrate/in-flight) and the tablet decoder
 * (presented/decode/e2e/drops/queue) side by side at the same time, plus overlaid FPS history lines.
 * Toggled by tapping the bottom-left HUD pill or via Island > BENCH.
 */
class BenchOverlayView(context: Context) : View(context) {
    private val hostHist = ArrayDeque<Float>()
    private val tabHist = ArrayDeque<Float>()
    private var lastSampleMs = 0L
    private val handler = Handler(Looper.getMainLooper())
    private val ticker = object : Runnable {
        override fun run() {
            if (visibility == VISIBLE) {
                sample()
                invalidate()
            }
            handler.postDelayed(this, 250)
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

    private fun hostLive(): Boolean = PcTelemetryStore.latest?.streamLive == true

    private fun sample() {
        val pc = PcTelemetryStore.latest
        val now = System.currentTimeMillis()
        if (pc?.streamLive != true) {
            if (hostHist.isNotEmpty()) hostHist.clear()
            if (tabHist.isNotEmpty()) tabHist.clear()
            lastSampleMs = now
            return
        }
        if (now - lastSampleMs < 400) return
        lastSampleMs = now
        hostHist.addLast((pc.sendFps ?: 0.0).toFloat())
        if (hostHist.size > 150) hostHist.removeFirst()
        val tf = AppState.stats.fpsPresented.toDouble()
        tabHist.addLast(if (tf > 0.5) tf.toFloat() else 0f)
        if (tabHist.size > 150) tabHist.removeFirst()
    }

    /** Taps on the benchmark board are consumed so they never fall through as PC mouse clicks. */
    override fun onTouchEvent(event: MotionEvent): Boolean {
        if (visibility != VISIBLE || width == 0) return false
        val u = width / 2560f
        return event.x >= 30f * u && event.x <= 1210f * u && event.y >= 30f * u && event.y <= 550f * u
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        if (width == 0) return
        val u = width / 2560f
        val panel = RectF(30f * u, 30f * u, 1210f * u, 550f * u)
        Art.gradientPanel(canvas, panel, 30f * u, u)

        val left = 70f * u
        val right = 1170f * u
        val top = 70f * u
        val pc = PcTelemetryStore.latest
        val st = AppState.stats
        val live = pc?.streamLive == true
        val tabFps = st.fpsPresented.toDouble().takeIf { live && it > 0.5 }
        val hostSent = pc?.sendFps?.takeIf { live }

        // header
        Art.mark(canvas, left, top + 2f * u, 20f * u, Palette.ON_GRADIENT, 2.5f * u)
        val bw = Art.text(canvas, "BENCHMARK", left + 32f * u, top + 24f * u, 24f * u, Palette.ON_GRADIENT, Fonts.semi, spacing = 0.04f)
        val divX = left + 32f * u + bw + 22f * u
        Art.vr(canvas, divX, top + 4f * u, top + 28f * u, 0x40FFFFFF, 1.4f * u)
        Art.text(canvas, "DUAL SCREEN", divX + 16f * u, top + 24f * u, 15f * u, Palette.ON_GRADIENT_DIM, Fonts.monoMedium, spacing = 0.14f)
        val status = if (live) "BOTH SCREENS LIVE" else "STANDBY"
        val sw = Art.measure(status, 15f * u, Fonts.monoMedium, 0.12f)
        Art.dot(canvas, right - sw - 18f * u, top + 18f * u, 4.5f * u, if (live) Palette.PINK else Palette.ON_GRADIENT_FAINT)
        Art.text(canvas, status, right, top + 24f * u, 15f * u, if (live) Palette.ON_GRADIENT_DIM else Palette.ON_GRADIENT_FAINT, Fonts.monoMedium, Paint.Align.RIGHT, 0.12f)
        Art.hr(canvas, left, right, top + 58f * u, 0x33FFFFFF, 1.2f * u)

        val ct = top + 82f * u
        val midX = (left + right) / 2f
        Art.vr(canvas, midX, ct + 2f * u, ct + 256f * u, 0x26FFFFFF, 1.2f * u)

        fun fpsStr(v: Double?): String = if (v != null) String.format(Locale.US, "%.1f", v) else "N/A"
        fun cell(v: String?): String = v ?: "N/A"

        val hCapture = if (live) pc?.captureFps?.let { String.format(Locale.US, "%.1f fps", it) } else null
        val hEncode = if (live) pc?.encodeFps?.let { String.format(Locale.US, "%.1f fps", it) } else null
        val hBitrate = if (live) pc?.bitrateMbps?.let { String.format(Locale.US, "%.1f Mbps", it) } else null
        val hInFlight = if (live) pc?.inFlight?.toString() else null

        val tDecode = if (tabFps != null && st.decodeAvgUs > 0) String.format(Locale.US, "%.1f ms", st.decodeAvgUs / 1000.0) else null
        val tE2e = if (tabFps != null && st.e2eAvgUs > 0) String.format(Locale.US, "%.1f ms", st.e2eAvgUs / 1000.0) else null
        val tDrops = if (tabFps != null) st.dropped.toString() else null
        val tQueue = if (tabFps != null) st.queueDepth.toString() else null

        drawColumn(
            canvas, left, midX - 24f * u, ct, u,
            "LAPTOP SCREEN", "HOST SEND", fpsStr(hostSent), hostSent != null, true,
            arrayOf("CAPTURE", "ENCODE", "BITRATE", "IN-FLIGHT"),
            arrayOf(cell(hCapture), cell(hEncode), cell(hBitrate), cell(hInFlight))
        )
        drawColumn(
            canvas, midX + 24f * u, right, ct, u,
            "TABLET SCREEN", "PRESENTED", fpsStr(tabFps), tabFps != null, false,
            arrayOf("DECODE", "E2E LATENCY", "DROPS", "QUEUE"),
            arrayOf(cell(tDecode), cell(tE2e), cell(tDrops), cell(tQueue))
        )

        // dual FPS history strip
        val stripLineY = ct + 270f * u
        Art.hr(canvas, left, right, stripLineY, 0x26FFFFFF, 1.2f * u)
        val legendCy = stripLineY + 12f * u
        run {
            val tw = Art.measure("TABLET", 14f * u, Fonts.mono, 0.08f)
            Art.textC(canvas, "TABLET", right - tw, legendCy, 14f * u, Palette.ON_GRADIENT_DIM, Fonts.mono, spacing = 0.08f)
            canvas.drawLine(right - tw - 26f * u, legendCy, right - tw - 10f * u, legendCy, linePaint(Palette.PINK, 2f * u))
            val lx = right - tw - 36f * u
            val hw = Art.measure("HOST", 14f * u, Fonts.mono, 0.08f)
            Art.textC(canvas, "HOST", lx - hw, legendCy, 14f * u, Palette.ON_GRADIENT_DIM, Fonts.mono, spacing = 0.08f)
            canvas.drawLine(lx - hw - 26f * u, legendCy, lx - hw - 10f * u, legendCy, linePaint(Palette.ON_GRADIENT, 2f * u))
        }
        val chart = RectF(left, stripLineY + 30f * u, right, 524f * u)
        drawChart(canvas, chart, u)
    }

    private fun linePaint(color: Int, width: Float): Paint {
        val p = Paint(Paint.ANTI_ALIAS_FLAG)
        p.color = color
        p.strokeWidth = width
        p.style = Paint.Style.STROKE
        p.strokeCap = Paint.Cap.ROUND
        p.strokeJoin = Paint.Join.ROUND
        return p
    }

    private fun drawColumn(
        c: Canvas, x0: Float, x1: Float, ct: Float, u: Float,
        title: String, unit: String, big: String, bigLive: Boolean, accentDot: Boolean,
        labels: Array<String>, values: Array<String>
    ) {
        Art.dot(c, x0 + 5f * u, ct + 10f * u, 4.2f * u, if (bigLive) (if (accentDot) Palette.PINK else Palette.ON_GRADIENT) else Palette.ON_GRADIENT_FAINT)
        Art.text(c, title, x0 + 16f * u, ct + 16f * u, 17f * u, if (bigLive) Palette.ON_GRADIENT else Palette.ON_GRADIENT_DIM, Fonts.monoMedium, spacing = 0.14f)
        Art.text(c, unit, x1, ct + 16f * u, 14f * u, Palette.ON_GRADIENT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.1f)

        val bigSize = 84f * u
        val bw = Art.text(c, big, x0 - 2f * u, ct + 102f * u, bigSize, if (bigLive) Palette.ON_GRADIENT else Palette.ON_GRADIENT_FAINT, Fonts.semi, spacing = -0.03f)
        if (bigLive) Art.text(c, "FPS", x0 - 2f * u + bw + 12f * u, ct + 102f * u, 24f * u, Palette.ON_GRADIENT_DIM, Fonts.monoMedium, spacing = 0.1f)

        val cellW = (x1 - x0 - 18f * u) / 2f
        for (k in 0 until 4) {
            val col = k % 2
            val row = k / 2
            val cx = x0 + col * (cellW + 18f * u)
            val ly = ct + 140f * u + row * 76f * u
            Art.text(c, labels[k], cx, ly, 14f * u, Palette.ON_GRADIENT_FAINT, Fonts.mono, spacing = 0.14f)
            val isNa = values[k] == "N/A"
            Art.text(c, values[k], cx, ly + 38f * u, 31f * u, if (isNa) Palette.ON_GRADIENT_FAINT else Palette.ON_GRADIENT, Fonts.medium, spacing = -0.01f)
        }
    }

    private fun drawChart(c: Canvas, r: RectF, u: Float) {
        if (hostHist.size < 2) {
            Art.text(c, "FPS HISTORY / BOTH SCREENS", r.centerX(), r.centerY() + 6f * u, 15f * u, Palette.ON_GRADIENT_FAINT, Fonts.mono, Paint.Align.CENTER, 0.16f)
            return
        }
        var mn = Float.MAX_VALUE
        var mx = -Float.MAX_VALUE
        for (v in hostHist) { if (v < mn) mn = v; if (v > mx) mx = v }
        for (v in tabHist) { if (v > 0.5f) { if (v < mn) mn = v; if (v > mx) mx = v } }
        if (mx - mn < 8f) {
            val c0 = (mx + mn) / 2f
            mn = c0 - 4.5f
            mx = c0 + 4.5f
        } else {
            val pad = (mx - mn) * 0.14f
            mn -= pad
            mx += pad
        }
        Art.hr(c, r.left, r.right, r.bottom, 0x26FFFFFF, 1.0f * u)
        val n = hostHist.size

        fun build(hist: ArrayDeque<Float>, fill: Boolean): Path? {
            if (hist.size < 2) return null
            val hn = hist.size
            val p = Path()
            var started = false
            var firstX = 0f
            var lastX = 0f
            var i = 0
            for (v in hist) {
                val x = r.left + r.width() * i / (n - 1).coerceAtLeast(1)
                val y = r.bottom - (v - mn) / (mx - mn) * r.height()
                if (v > 0.5f) {
                    if (!started) {
                        p.moveTo(x, y)
                        firstX = x
                        started = true
                    } else {
                        p.lineTo(x, y)
                    }
                    lastX = x
                }
                i++
            }
            if (!started) return null
            if (fill) {
                val f = Path(p)
                f.lineTo(lastX, r.bottom)
                f.lineTo(firstX, r.bottom)
                f.close()
                return f
            }
            return p
        }

        val hostArea = build(hostHist, true)
        if (hostArea != null) {
            Art.fill.shader = LinearGradient(
                0f, r.top, 0f, r.bottom,
                intArrayOf(0x4DFFFFFF, 0x05FFFFFF), floatArrayOf(0f, 1f), Shader.TileMode.CLAMP
            )
            Art.fill.alpha = 255
            c.drawPath(hostArea, Art.fill)
            Art.fill.shader = null
        }
        val tabLine = build(tabHist, false)
        if (tabLine != null) {
            Art.stroke.pathEffect = null
            Art.stroke.color = Palette.PINK
            Art.stroke.strokeWidth = 2.2f * u
            c.drawPath(tabLine, Art.stroke)
        }
        val hostLine = build(hostHist, false)
        if (hostLine != null) {
            Art.stroke.color = Palette.ON_GRADIENT
            Art.stroke.strokeWidth = 2.8f * u
            c.drawPath(hostLine, Art.stroke)
        }
        // end dots
        fun endPoint(hist: ArrayDeque<Float>): Pair<Float, Float>? {
            if (hist.isEmpty() || hist.last() <= 0.5f) return null
            val x = r.right
            val y = r.bottom - (hist.last() - mn) / (mx - mn) * r.height()
            return x to y
        }
        endPoint(hostHist)?.let { (x, y) ->
            Art.dot(c, x, y, 5.5f * u, Palette.ON_GRADIENT)
            Art.fill.shader = null
            Art.fill.color = Palette.BURGUNDY
            Art.fill.alpha = 255
            c.drawCircle(x, y, 2f * u, Art.fill)
        }
        endPoint(tabHist)?.let { (x, y) ->
            Art.dot(c, x, y, 5f * u, Palette.PINK)
            Art.fill.color = Palette.BURGUNDY
            Art.fill.alpha = 255
            c.drawCircle(x, y, 2f * u, Art.fill)
        }
    }
}
