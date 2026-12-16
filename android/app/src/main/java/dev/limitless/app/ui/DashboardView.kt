package dev.limitless.app.ui

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.DashPathEffect
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RadialGradient
import android.graphics.RectF
import android.graphics.Shader
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.view.Choreographer
import android.view.MotionEvent
import android.view.View
import dev.limitless.app.core.AppState
import dev.limitless.app.core.MixerApp
import dev.limitless.app.core.PcTelemetry
import dev.limitless.app.core.PcTelemetryStore
import java.util.ArrayDeque
import java.util.Locale
import kotlin.math.abs
import kotlin.math.min
import kotlin.math.roundToInt

/**
 * Native Android UI for Performance (mode 1) and the Control Deck (mode 2).
 * Rendered with hardware-accelerated Canvas using bundled Geist / Geist Mono; nothing is streamed.
 * Visual language: obsidian black, burgundy washes, signature crimson accents and clean white
 * instruments. The Control Deck follows the modular rail / hero / side cards / mixer layout.
 */
class DashboardView(context: Context) : View(context) {
    interface Listener {
        fun onModeTab(mode: Int)
        fun onDeck(label: String, op: String, argsJson: String)
        fun onDeckBrightness(pct: Int)
    }

    var mode: Int = 1
        set(value) {
            field = value
            hits.clear()
            downHit = null
            endDragInternal(false)
            pressGoal.clear()
            invalidate()
        }
    var listener: Listener? = null

    // ------------------------------------------------------------------ interaction state
    private class Hit(
        val kind: Int, val key: String, val rect: RectF, val pid: Int = -1,
        val op: String = "", val args: String = "{}", val label: String = "",
        val mode: Int = -1
    )

    private val hits = ArrayList<Hit>()
    private var downHit: Hit? = null
    private var pendingAppPid = -1
    private var downX = 0f
    private var dragKind = 0 // 1 master, 2 brightness, 3 app
    private var dragPid = -1
    private var dragVal = 0
    private var lastRpcMs = 0L
    private var lastBrightMs = 0L
    private var lastSentMaster = -1
    private var lastSentMasterMs = 0L
    private var lastSentAppPid = -1
    private var lastSentAppVal = -1
    private var lastSentAppMs = 0L
    private var appOverridePid = -1
    private var appOverrideVal = 0
    private var appOverrideUntil = 0L

    // Control Deck palette + geometry captured while drawing
    private val deckCream = 0xFFF2E9EC.toInt()
    private val deckCreamDeep = 0xFFE4D7DC.toInt()
    private val deckInk = 0xFF171013.toInt()
    private val deckInkDim = 0xFF6F6067.toInt()
    private val deckFrameCore = 0xFF0F0B0E.toInt()
    private val masterTrack = RectF()
    private val brightTrack = RectF()
    private val appTracks = HashMap<Int, RectF>()

    // smooth press feedback (Choreographer only while pressed)
    private val press = HashMap<String, Float>()
    private val pressGoal = HashMap<String, Float>()
    private val choreo = Choreographer.getInstance()
    private var animating = false
    private var lastFrameNs = 0L
    private val frameCb: Choreographer.FrameCallback = object : Choreographer.FrameCallback {
        override fun doFrame(frameTimeNanos: Long) {
            val dt = if (lastFrameNs == 0L) 16f else ((frameTimeNanos - lastFrameNs) / 1_000_000f).coerceIn(4f, 40f)
            lastFrameNs = frameTimeNanos
            var active = false
            for (k in pressGoal.keys.toList()) {
                val g = pressGoal[k] ?: 0f
                val v = press.getOrPut(k) { 0f }
                val nv = v + (g - v) * (dt / 58f).coerceAtMost(1f)
                val done = abs(nv - g) < 0.008f
                press[k] = if (done) g else nv
                if (!done) active = true
            }
            if (active) {
                choreo.postFrameCallback(frameCb)
            } else {
                animating = false
                lastFrameNs = 0L
            }
            invalidate()
        }
    }

    private fun pOf(key: String): Float = press[key] ?: 0f

    private fun startAnim() {
        if (!animating) {
            animating = true
            lastFrameNs = 0L
            choreo.postFrameCallback(frameCb)
        }
    }

    private fun clearGoals() {
        for (k in pressGoal.keys) pressGoal[k] = 0f
    }

    // previews shown in local 2560-wide coordinates
    private val streamHist = ArrayDeque<Float>()
    private val gameHist = ArrayDeque<Float>()
    private var lastSampleMs = 0L
    private var lastBatteryReadMs = 0L

    var lastResult: String = ""
        private set
    private var lastResultOk: Boolean = true
    private var lastResultAt: Long = 0L

    private val handler = Handler(Looper.getMainLooper())
    private val ticker = object : Runnable {
        override fun run() {
            if (visibility == VISIBLE) invalidate()
            handler.postDelayed(this, 250)
        }
    }

    init {
        Fonts.init(context)
    }

    fun setDeckResult(ok: Boolean, msg: String) {
        lastResultOk = ok
        lastResult = msg
        lastResultAt = SystemClock.uptimeMillis()
        invalidate()
    }

    override fun onAttachedToWindow() {
        super.onAttachedToWindow()
        handler.post(ticker)
    }

    override fun onDetachedFromWindow() {
        handler.removeCallbacks(ticker)
        super.onDetachedFromWindow()
    }

    private fun refreshLocalBattery() {
        val now = System.currentTimeMillis()
        if (now - lastBatteryReadMs < 1000) return
        lastBatteryReadMs = now
        try {
            val intent = context.registerReceiver(null, android.content.IntentFilter(android.content.Intent.ACTION_BATTERY_CHANGED))
            if (intent != null) {
                val level = intent.getIntExtra(android.os.BatteryManager.EXTRA_LEVEL, -1)
                val scale = intent.getIntExtra(android.os.BatteryManager.EXTRA_SCALE, 100)
                val status = intent.getIntExtra(android.os.BatteryManager.EXTRA_STATUS, -1)
                if (level >= 0 && scale > 0) AppState.tabletBatteryPct = level * 100 / scale
                AppState.tabletCharging = status == android.os.BatteryManager.BATTERY_STATUS_CHARGING || status == android.os.BatteryManager.BATTERY_STATUS_FULL
            }
        } catch (_: Throwable) {
        }
    }

    private fun sampleHistory(pc: PcTelemetry?) {
        val now = System.currentTimeMillis()
        if (now - lastSampleMs < 400) return
        lastSampleMs = now
        if (pc == null) {
            streamHist.clear()
            gameHist.clear()
            return
        }
        if (!pc.streamLive) {
            streamHist.clear()
        } else {
            val stream = pc.sendFps
            if (stream != null && stream > 1.0) {
                streamHist.addLast(stream.toFloat())
                while (streamHist.size > 150) streamHist.removeFirst()
            }
        }
        val game = pc.gameFps
        if (game == null) {
            gameHist.clear()
        } else {
            gameHist.addLast(game.toFloat())
            while (gameHist.size > 150) gameHist.removeFirst()
        }
    }

    // ------------------------------------------------------------------ shared chrome
    private fun drawHeader(c: Canvas, u: Float) {
        val w = width.toFloat()
        val m = 76f * u
        val base = 74f * u
        Art.mark(c, m, base - 26f * u, 26f * u, Palette.TEXT, 2.8f * u)
        val bw = Art.text(c, "LIMITLESS", m + 42f * u, base, 30f * u, Palette.TEXT, Fonts.semi, spacing = 0.05f)
        val divX = m + 42f * u + bw + 30f * u
        Art.vr(c, divX, base - 24f * u, base + 2f * u, 0x33FFFFFF, 1.5f * u)
        val idx = if (mode == 1) "01" else "02"
        val ttl = if (mode == 1) "PERFORMANCE" else "CONTROL DECK"
        Art.text(c, idx, divX + 24f * u, base, 18f * u, Palette.PINK, Fonts.monoMedium, spacing = 0.08f)
        Art.text(c, ttl, divX + 62f * u, base, 18f * u, Palette.TEXT_DIM, Fonts.mono, spacing = 0.16f)

        val labels = arrayOf("DISPLAY", "PERFORMANCE", "DECK")
        val tw = 196f * u
        val x0 = w - m - 3f * tw
        for (i in 0 until 3) {
            val left = x0 + i * tw
            val r = RectF(left, 16f * u, left + tw, 104f * u)
            hits.add(Hit(K_TAB, "tab$i", r, mode = i))
            val selected = i == mode
            val p = pOf("tab$i")
            val cx = left + tw / 2f
            val col = if (selected) Palette.TEXT else Art.mix(Palette.TEXT_DIM, Palette.TEXT, p)
            if (p > 0.01f && !selected) {
                Art.inset(c, RectF(left + 14f * u, 24f * u, left + tw - 14f * u, 96f * u), 36f * u, u, 0xFF1D1418.toInt(), Palette.LINE_SOFT)
            }
            Art.textC(c, labels[i], cx, 60f * u, 16.5f * u, col, if (selected) Fonts.monoMedium else Fonts.mono, Paint.Align.CENTER, 0.12f)
            if (selected) {
                paintFill.shader = null
                paintFill.alpha = 255
                paintFill.color = Palette.ACCENT_BRIGHT
                c.drawRoundRect(RectF(cx - 26f * u, 88f * u, cx + 26f * u, 92f * u), 2f * u, 2f * u, paintFill)
            }
        }
        Art.hr(c, m, w - m, 124f * u, 0x1FFFFFFF, 1.2f * u)
    }

    private fun drawFooter(c: Canvas, u: Float) {
        val w = width.toFloat()
        val h = height.toFloat()
        val m = 76f * u
        Art.hr(c, m, w - m, h - 84f * u, 0x1FFFFFFF, 1.2f * u)
        val base = h - 38f * u
        val pc = PcTelemetryStore.latest
        val fps = pc?.sendFps
        val lat = pc?.streamLatencyMs
        val live = AppState.controlConnected
        val cy = base - 6f * u
        Art.dot(c, m + 5f * u, cy, 4.5f * u, if (live) Palette.ACCENT_BRIGHT else Palette.TEXT_FAINT)
        var x = m + 22f * u
        x += Art.text(c, if (live) "LINK ACTIVE" else "LINK STANDBY", x, base, 16f * u, Palette.TEXT_DIM, Fonts.mono, spacing = 0.1f) + 28f * u
        if (fps != null) x += Art.text(c, String.format(Locale.US, "%.1f FPS", fps), x, base, 16f * u, Palette.TEXT_DIM, Fonts.mono, spacing = 0.06f) + 24f * u
        if (lat != null) x += Art.text(c, String.format(Locale.US, "%.1f MS", lat), x, base, 16f * u, Palette.TEXT_DIM, Fonts.mono, spacing = 0.06f) + 24f * u
        val fresh = lastResult.isNotEmpty() && SystemClock.uptimeMillis() - lastResultAt < 6000
        if (fresh) {
            val msg = Art.fit(lastResult.uppercase(Locale.US), 14f * u, Fonts.mono, 0.08f, w * 0.48f)
            Art.text(c, msg, w - m, base, 14f * u, if (lastResultOk) Palette.TEXT_DIM else Palette.ERROR, Fonts.mono, Paint.Align.RIGHT, 0.08f)
        } else {
            Art.text(c, "EXPAND BEYOND THE LIMITS.", w - m, base, 14f * u, Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.2f)
        }
    }

    // ------------------------------------------------------------------ drawing helpers
    private val paintFill = Paint(Paint.ANTI_ALIAS_FLAG)

    private fun drawChart(c: Canvas, r: RectF, hist: ArrayDeque<Float>, u: Float, target: Double? = null, onGradient: Boolean = false) {
        val gridCol = if (onGradient) 0x22FFFFFF else Palette.LINE_SOFT
        val faintCol = if (onGradient) Palette.ON_GRADIENT_FAINT else Palette.TEXT_FAINT
        val lineCol = if (onGradient) Palette.ON_GRADIENT else Palette.ACCENT_BRIGHT
        for (i in 0..3) {
            val y = r.top + r.height() * i / 3f
            Art.hr(c, r.left, r.right, y, gridCol, 1f * u)
        }
        if (hist.size < 2) {
            Art.textC(c, "AWAITING TELEMETRY", r.centerX(), r.centerY(), 14f * u, faintCol, Fonts.mono, Paint.Align.CENTER, 0.18f)
            return
        }
        var mn = Float.MAX_VALUE
        var mx = -Float.MAX_VALUE
        for (v in hist) {
            if (v < mn) mn = v
            if (v > mx) mx = v
        }
        val span = mx - mn
        if (span < 8f) {
            val c0 = (mx + mn) / 2f
            mn = c0 - 4.5f
            mx = c0 + 4.5f
        } else {
            val pad = span * 0.16f
            mn -= pad
            mx += pad
        }
        fun yOf(v: Float): Float = r.bottom - ((v - mn) / (mx - mn)) * r.height()
        val n = hist.size
        fun xOf(i: Int): Float = r.left + r.width() * i / (n - 1).coerceAtLeast(1)
        val line = Path()
        var i = 0
        var firstX = 0f
        var lastX = 0f
        var lastY = 0f
        for (v in hist) {
            val x = xOf(i)
            val y = yOf(v)
            if (i == 0) {
                line.moveTo(x, y)
                firstX = x
            } else line.lineTo(x, y)
            lastX = x
            lastY = y
            i++
        }
        val area = Path(line)
        area.lineTo(lastX, r.bottom)
        area.lineTo(firstX, r.bottom)
        area.close()
        Art.fill.shader = LinearGradient(
            0f, r.top, 0f, r.bottom,
            if (onGradient) intArrayOf(0x4DFFFFFF, 0x05FFFFFF) else intArrayOf(0x44FF2D5A, 0x05EE0039),
            floatArrayOf(0f, 1f), Shader.TileMode.CLAMP
        )
        Art.fill.alpha = 255
        c.drawPath(area, Art.fill)
        Art.fill.shader = null
        if (target != null && target >= mn && target <= mx) {
            val ty = yOf(target.toFloat())
            Art.stroke.color = if (onGradient) 0x70FFFFFF else 0x66FFFFFF
            Art.stroke.strokeWidth = 1.2f * u
            Art.stroke.pathEffect = DashPathEffect(floatArrayOf(7f * u, 9f * u), 0f)
            c.drawLine(r.left, ty, r.right, ty, Art.stroke)
            Art.stroke.pathEffect = null
            Art.text(c, "TARGET", r.right, ty - 8f * u, 12.5f * u, faintCol, Fonts.mono, Paint.Align.RIGHT, 0.1f)
        }
        Art.stroke.pathEffect = null
        Art.stroke.color = lineCol
        Art.stroke.strokeWidth = 3.0f * u
        c.drawPath(line, Art.stroke)
        Art.dot(c, lastX, lastY, 5.2f * u, lineCol)
        Art.dot(c, lastX, lastY, 2.1f * u, if (onGradient) Palette.BURGUNDY else Palette.CORE)
    }

    private fun drawBar(c: Canvas, r: RectF, frac: Float?, u: Float, activeColor: Int = Palette.ACCENT_BRIGHT) {
        Art.fill.shader = null
        Art.fill.alpha = 255
        Art.fill.color = 0xFF2A1D23.toInt()
        c.drawRoundRect(r, r.height() / 2f, r.height() / 2f, Art.fill)
        if (frac != null) {
            val f = frac.coerceIn(0f, 1f)
            val w = r.width() * f
            if (w > 2f * u) {
                Art.fill.shader = LinearGradient(r.left, 0f, r.right, 0f, intArrayOf(Palette.ACCENT, Palette.ACCENT_BRIGHT), floatArrayOf(0f, 1f), Shader.TileMode.CLAMP)
                Art.fill.alpha = 255
                c.drawRoundRect(RectF(r.left, r.top, r.left + w, r.bottom), r.height() / 2f, r.height() / 2f, Art.fill)
                Art.fill.shader = null
            }
        }
    }

    private fun drawAppIcon(c: Canvas, cx: Float, cy: Float, size: Float, app: MixerApp, u: Float) {
        val half = size / 2f
        val dst = RectF(cx - half, cy - half, cx + half, cy + half)
        val bmp: Bitmap? = AppIcons.bitmapFor(app.icon)
        Art.fill.shader = null
        Art.fill.alpha = 255
        Art.fill.color = 0xFF281C22.toInt()
        c.drawRoundRect(dst, 12f * u, 12f * u, Art.fill)
        if (bmp != null) {
            c.save()
            val path = Path()
            path.addRoundRect(dst, 12f * u, 12f * u, Path.Direction.CW)
            c.clipPath(path)
            val ip = Paint(Paint.ANTI_ALIAS_FLAG or Paint.FILTER_BITMAP_FLAG)
            c.drawBitmap(bmp, null, dst, ip)
            c.restore()
        } else {
            val ch = (app.name.firstOrNull() ?: '?').uppercaseChar().toString()
            Art.textC(c, ch, cx, cy, size * 0.48f, Palette.TEXT, Fonts.semi, Paint.Align.CENTER)
        }
        Art.stroke.pathEffect = null
        Art.stroke.color = 0x24FFFFFF
        Art.stroke.strokeWidth = 1.0f * u
        c.drawRoundRect(dst, 12f * u, 12f * u, Art.stroke)
    }

    // ------------------------------------------------------------------ PERFORMANCE
    private fun drawPerformance(c: Canvas, u: Float) {
        val w = width.toFloat()
        val h = height.toFloat()
        val m = 76f * u
        val top = 154f * u
        val pc = PcTelemetryStore.latest
        sampleHistory(pc)
        val gap = 22f * u
        val innerW = w - 2f * m
        val rightW = 880f * u
        val leftW = innerW - gap - rightW
        val rightX = m + leftW + gap
        val heroH = 540f * u
        val heroR = RectF(m, top, m + leftW, top + heroH)
        drawPerfHero(c, heroR, u, pc)
        val gpuR = RectF(rightX, top, w - m, top + 258f * u)
        drawPerfGpu(c, gpuR, u, pc)
        val sysR = RectF(rightX, top + 258f * u + gap, w - m, top + heroH)
        drawPerfSystem(c, sysR, u, pc)

        val pipeR = RectF(m, top + heroH + gap, w - m, top + heroH + gap + 244f * u)
        drawPerfPipeline(c, pipeR, u, pc)

        val bottomY = pipeR.bottom + gap
        val bottomH = (h - 122f * u) - bottomY
        val colW = (innerW - 2f * gap) / 3f
        drawPerfLink(c, RectF(m, bottomY, m + colW, bottomY + bottomH), u, pc)
        drawPerfActive(c, RectF(m + colW + gap, bottomY, m + 2f * colW + gap, bottomY + bottomH), u, pc)
        drawPerfTablet(c, RectF(m + 2f * (colW + gap), bottomY, w - m, bottomY + bottomH), u, pc)
    }

    private fun drawPerfHero(c: Canvas, r: RectF, u: Float, pc: PcTelemetry?) {
        Art.gradientPanel(c, r, 38f * u, u)
        val pad = 44f * u
        val x = r.left + pad
        val right = r.right - pad
        val top = r.top + pad
        val on = Palette.ON_GRADIENT
        val onDim = Palette.ON_GRADIENT_DIM
        val onFaint = Palette.ON_GRADIENT_FAINT
        val game = pc?.gameFps
        val streamFps = pc?.sendFps
        val streamActive = pc?.streamLive == true && streamFps != null
        val isGame = game != null || !streamActive
        val valD = if (game != null) game else if (streamActive) streamFps else null
        val label = if (game != null) "GAME FPS" else if (streamActive) "STREAM FPS" else "GAME FPS"
        val targetFps = pc?.targetFps ?: AppState.hostRefreshHz
        Art.dot(c, x + 6f * u, top + 11f * u, 4.8f * u, if (valD != null) Palette.PINK else onFaint)
        Art.text(c, label, x + 24f * u, top + 19f * u, 19f * u, onDim, Fonts.monoMedium, spacing = 0.16f)
        val rightTxt = pc?.encoder?.let { String.format(Locale.US, "%s  /  TARGET %d", it.uppercase(Locale.US), targetFps) }
            ?: String.format(Locale.US, "TARGET %d FPS", targetFps)
        Art.text(c, rightTxt, right, top + 19f * u, 14.5f * u, onFaint, Fonts.mono, Paint.Align.RIGHT, 0.1f)

        val numStr = when {
            valD == null -> "N/A"
            isGame -> String.format(Locale.US, "%.0f", valD)
            else -> String.format(Locale.US, "%.1f", valD)
        }
        val numBase = r.top + 236f * u
        val nw = Art.text(c, numStr, x - 6f * u, numBase, if (valD != null) 188f * u else 132f * u, if (valD != null) on else onFaint, Fonts.semi, spacing = -0.035f)
        if (valD != null) Art.text(c, "FPS", x - 6f * u + nw + 16f * u, numBase, 30f * u, onDim, Fonts.monoMedium, spacing = 0.12f)

        val lineY = r.top + 278f * u
        Art.hr(c, x, right, lineY, 0x33FFFFFF, 1.2f * u)
        val cells: List<Pair<String, String>> = if (isGame) listOf(
            "TARGET" to "$targetFps FPS",
            "AVERAGE" to (pc?.avgFps?.let { String.format(Locale.US, "%.1f", it) } ?: "N/A"),
            "1% LOW" to (pc?.low1Fps?.let { String.format(Locale.US, "%.1f", it) } ?: "N/A")
        ) else listOf(
            "CAPTURE" to (pc?.captureFps?.let { String.format(Locale.US, "%.1f", it) } ?: "N/A"),
            "ENCODE" to (pc?.encodeFps?.let { String.format(Locale.US, "%.1f", it) } ?: "N/A"),
            "DROPS" to (pc?.streamDrops?.toString() ?: "N/A")
        )
        val colW = (right - x) / 3f
        for ((i, cell) in cells.withIndex()) {
            val cx = x + i * colW
            if (i > 0) Art.vr(c, cx - 24f * u, lineY + 20f * u, lineY + 74f * u, 0x26FFFFFF, 1.2f * u)
            Art.text(c, cell.first, cx, lineY + 36f * u, 14f * u, onFaint, Fonts.mono, spacing = 0.14f)
            Art.text(c, cell.second, cx, lineY + 72f * u, 28f * u, if (cell.second == "N/A") onFaint else on, Fonts.medium)
        }
        val chart = RectF(x, lineY + 104f * u, right, r.bottom - 36f * u)
        val hist = if (game != null) gameHist else if (streamActive) streamHist else gameHist
        if (hist.isNotEmpty()) {
            drawChart(c, chart, hist, u, target = if (game != null) targetFps.toDouble() else null, onGradient = true)
        } else {
            drawChart(c, chart, ArrayDeque(), u, onGradient = true)
        }
    }

    private fun drawPerfGpu(c: Canvas, r: RectF, u: Float, pc: PcTelemetry?) {
        Art.panel(c, r, 34f * u, u)
        val x = r.left + 40f * u
        val right = r.right - 40f * u
        val top = r.top + 34f * u
        Art.text(c, "GPU", x, top + 12f * u, 16f * u, Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.16f)
        val gpu = pc?.gpu
        val name = (gpu?.name ?: "NVIDIA GPU").uppercase(Locale.US)
        Art.text(c, Art.fit(name, 13.5f * u, Fonts.mono, 0.08f, (right - x) * 0.58f), right, top + 12f * u, 13.5f * u, Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.08f)
        val util = gpu?.util
        val base = r.top + 164f * u
        val uStr = util?.toString() ?: "N/A"
        val nw = Art.text(c, uStr, x - 4f * u, base, if (util != null) 116f * u else 78f * u, if (util != null) Palette.TEXT else Palette.TEXT_FAINT, Fonts.semi, spacing = -0.03f)
        if (util != null) Art.text(c, "%", x - 4f * u + nw + 8f * u, base, 28f * u, Palette.TEXT_DIM, Fonts.monoMedium)
        Art.text(c, "UTILIZATION", x, base + 30f * u, 13.5f * u, Palette.TEXT_FAINT, Fonts.mono, spacing = 0.14f)

        val gx = r.left + r.width() * 0.47f
        val gw = (right - gx) / 2f
        val cells = listOf(
            "TEMP" to (gpu?.tempC?.let { "$it\u00B0C" } ?: "N/A"),
            "POWER" to (gpu?.powerW?.let { String.format(Locale.US, "%.0f W", it) } ?: "N/A"),
            "VRAM" to (if (gpu?.memUsedMb != null && gpu?.memTotalMb != null) String.format(Locale.US, "%.1f / %.1f GB", gpu.memUsedMb / 1024.0, gpu.memTotalMb / 1024.0) else "N/A"),
            "CLOCK" to (gpu?.clockMhz?.let { "$it MHz" } ?: "N/A")
        )
        for ((i, cell) in cells.withIndex()) {
            val cx = gx + (i % 2) * gw
            val cy = r.top + (if (i < 2) 96f * u else 178f * u)
            Art.text(c, cell.first, cx, cy, 13f * u, Palette.TEXT_FAINT, Fonts.mono, spacing = 0.12f)
            Art.text(c, cell.second, cx, cy + 34f * u, if (cell.second.length > 10) 24f * u else 28f * u, if (cell.second == "N/A") Palette.TEXT_FAINT else Palette.TEXT, Fonts.medium)
        }
        drawBar(c, RectF(x, r.bottom - 34f * u, right, r.bottom - 28f * u), util?.let { it / 100f }, u)
    }

    private fun drawPerfSystem(c: Canvas, r: RectF, u: Float, pc: PcTelemetry?) {
        Art.panel(c, r, 34f * u, u)
        val x = r.left + 40f * u
        val right = r.right - 40f * u
        val top = r.top + 34f * u
        Art.text(c, "SYSTEM", x, top + 12f * u, 16f * u, Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.16f)
        Art.text(c, "CPU / MEMORY / POWER", right, top + 12f * u, 13.5f * u, Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.1f)
        val cpu = pc?.cpuUtil
        val cpuStr = cpu?.let { String.format(Locale.US, "%.0f%%", it) } ?: "N/A"
        Art.text(c, "CPU", x, r.top + 84f * u, 13f * u, Palette.TEXT_FAINT, Fonts.mono, spacing = 0.14f)
        Art.text(c, cpuStr, x - 4f * u, r.top + 148f * u, if (cpu != null) 76f * u else 54f * u, if (cpu != null) Palette.TEXT else Palette.TEXT_FAINT, Fonts.semi, spacing = -0.02f)
        val cpuSub = "TEMP " + (pc?.cpuTempC?.let { "$it\u00B0C" } ?: "N/A") + "   CLOCK " + (pc?.cpuClockMhz?.let { String.format(Locale.US, "%.1f GHZ", it / 1000.0) } ?: "N/A")
        Art.text(c, cpuSub, x, r.bottom - 34f * u, 13f * u, Palette.TEXT_DIM, Fonts.mono, spacing = 0.06f)

        val rx = r.left + r.width() * 0.50f
        val ramStr = if (pc?.ramUsedMb != null && pc?.ramTotalMb != null) String.format(Locale.US, "%.1f / %.1f GB", pc.ramUsedMb / 1024.0, pc.ramTotalMb / 1024.0) else "N/A"
        val ramFrac = if (pc?.ramUsedMb != null && pc?.ramTotalMb != null && pc.ramTotalMb > 0) pc.ramUsedMb.toFloat() / pc.ramTotalMb else null
        Art.text(c, "MEMORY", rx, r.top + 84f * u, 13f * u, Palette.TEXT_FAINT, Fonts.mono, spacing = 0.14f)
        Art.text(c, ramStr, rx, r.top + 124f * u, 27f * u, if (ramStr == "N/A") Palette.TEXT_FAINT else Palette.TEXT, Fonts.medium)
        drawBar(c, RectF(rx, r.top + 142f * u, right, r.top + 148f * u), ramFrac, u)
        val lapBat = pc?.laptopBattery?.let { "$it%" } ?: "N/A"
        val lapAc = when (pc?.laptopAc) { true -> "AC"; false -> "BAT"; null -> "N/A" }
        val tabBat = if (AppState.tabletBatteryPct >= 0) "${AppState.tabletBatteryPct}%" + if (AppState.tabletCharging) " CHG" else "" else "N/A"
        Art.text(c, "LAPTOP", rx, r.top + 182f * u, 13f * u, Palette.TEXT_FAINT, Fonts.mono, spacing = 0.12f)
        Art.text(c, "$lapBat  $lapAc", rx, r.top + 208f * u, 20f * u, if (lapBat == "N/A") Palette.TEXT_FAINT else Palette.TEXT, Fonts.medium)
        Art.text(c, "TABLET", rx + (right - rx) * 0.56f, r.top + 182f * u, 13f * u, Palette.TEXT_FAINT, Fonts.mono, spacing = 0.12f)
        Art.text(c, tabBat, rx + (right - rx) * 0.56f, r.top + 208f * u, 20f * u, if (tabBat == "N/A") Palette.TEXT_FAINT else Palette.TEXT, Fonts.medium)
    }

    private fun drawPerfPipeline(c: Canvas, r: RectF, u: Float, pc: PcTelemetry?) {
        Art.panel(c, r, 34f * u, u)
        val x = r.left + 40f * u
        val right = r.right - 40f * u
        val top = r.top + 34f * u
        Art.text(c, "STREAM PIPELINE", x, top + 12f * u, 16f * u, Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.16f)
        val targetFps = (pc?.targetFps ?: AppState.hostRefreshHz).coerceAtLeast(1)
        val rightTxt = String.format(Locale.US, "IN-FLIGHT %s  /  TARGET %d FPS  /  %s",
            pc?.inFlight?.toString() ?: "-", targetFps, (pc?.encoder ?: "N/A").uppercase(Locale.US))
        Art.text(c, rightTxt, right, top + 12f * u, 13.5f * u, Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.08f)
        val present = if (pc?.streamLive == true) AppState.stats.fpsPresented.toDouble().takeIf { it > 0.5 } else null
        val stages = listOf(
            "CAPTURE" to pc?.captureFps,
            "ENCODE" to pc?.encodeFps,
            "SEND" to pc?.sendFps,
            "PRESENT" to present
        )
        val step = (right - x) / 4f
        for ((i, s) in stages.withIndex()) {
            val cx = x + i * step
            if (i > 0) Art.vr(c, cx - 16f * u, top + 48f * u, r.bottom - 34f * u, Palette.LINE_SOFT, 1.2f * u)
            Art.text(c, String.format(Locale.US, "%02d", i + 1), cx, top + 58f * u, 13f * u, Palette.TEXT_FAINT, Fonts.mono, spacing = 0.1f)
            val v = s.second
            Art.text(c, v?.let { String.format(Locale.US, "%.1f", it) } ?: "N/A", cx - 2f * u, top + 122f * u, if (v != null) 50f * u else 36f * u, if (v != null) Palette.TEXT else Palette.TEXT_FAINT, Fonts.semi, spacing = -0.02f)
            Art.text(c, s.first, cx, top + 152f * u, 14f * u, Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.14f)
            val bx1 = cx + step - 38f * u
            drawBar(c, RectF(cx, r.bottom - 38f * u, bx1, r.bottom - 32f * u), v?.let { (it / targetFps).toFloat().coerceIn(0f, 1f) }, u)
        }
    }

    private fun drawPerfLink(c: Canvas, r: RectF, u: Float, pc: PcTelemetry?) {
        Art.panel(c, r, 32f * u, u)
        val x = r.left + 38f * u
        val right = r.right - 38f * u
        val top = r.top + 36f * u
        Art.text(c, "LINK", x, top + 14f * u, 16f * u, Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.16f)
        Art.text(c, "ADB TUNNEL", right, top + 14f * u, 13f * u, Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.1f)
        val cells = listOf(
            "LATENCY" to (pc?.streamLatencyMs?.let { String.format(Locale.US, "%.1f ms", it) } ?: "N/A"),
            "BITRATE" to (pc?.bitrateMbps?.let { String.format(Locale.US, "%.1f Mbps", it) } ?: "N/A"),
            "PING" to (pc?.pingMs?.let { String.format(Locale.US, "%.0f ms", it) } ?: "N/A"),
            "DROPS" to (pc?.streamDrops?.toString() ?: "N/A"),
            "IN-FLIGHT" to (pc?.inFlight?.toString() ?: "N/A"),
            "PRESET" to (pc?.presetMbps?.let { String.format(Locale.US, "%.0f Mbps", it) } ?: "N/A")
        )
        val cw = (right - x) / 2f
        val rowH = (r.bottom - top - 58f * u) / 3f
        for ((i, cell) in cells.withIndex()) {
            val cx = x + (i % 2) * (cw + 16f * u)
            val cy = top + 62f * u + (i / 2) * rowH
            if (i % 2 == 1) Art.vr(c, cx - 22f * u, cy - 8f * u, cy + rowH - 30f * u, Palette.LINE_SOFT, 1.2f * u)
            if (i >= 2) Art.hr(c, x, right, cy - 20f * u, Palette.LINE_SOFT, 1.2f * u)
            Art.text(c, cell.first, cx, cy + 18f * u, 13f * u, Palette.TEXT_FAINT, Fonts.mono, spacing = 0.14f)
            Art.text(c, cell.second, cx, cy + 56f * u, 30f * u, if (cell.second == "N/A") Palette.TEXT_FAINT else Palette.TEXT, Fonts.medium, spacing = -0.01f)
        }
    }

    private fun drawPerfActive(c: Canvas, r: RectF, u: Float, pc: PcTelemetry?) {
        Art.panel(c, r, 32f * u, u)
        val x = r.left + 38f * u
        val right = r.right - 38f * u
        val top = r.top + 36f * u
        Art.text(c, "ACTIVE WINDOW", x, top + 14f * u, 16f * u, Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.16f)
        val app = pc?.activeApp
        Art.text(c, Art.fit(app ?: "N/A", 38f * u, Fonts.medium, -0.01f, right - x), x - 2f * u, top + 92f * u, 38f * u, if (app != null) Palette.TEXT else Palette.TEXT_FAINT, Fonts.medium, spacing = -0.01f)
        Art.text(c, "FOREGROUND ON PC", x, top + 126f * u, 13f * u, Palette.TEXT_FAINT, Fonts.mono, spacing = 0.12f)
        val rows = listOf(
            "MODE" to (if (mode == 2) "CONTROL DECK" else "PERFORMANCE"),
            "ENCODER" to ((pc?.encoder ?: "N/A").uppercase(Locale.US)),
            "POWER SYNC" to ((pc?.syncMode ?: "N/A").uppercase(Locale.US) + " / " + (pc?.targetFps?.let { "$it FPS" } ?: "N/A")),
            "TELEPORT KEY" to AppState.teleportKey.uppercase(Locale.US)
        )
        val startY = top + 186f * u
        val rowH = (r.bottom - startY - 26f * u) / rows.size
        for ((i, row) in rows.withIndex()) {
            val y = startY + i * rowH
            if (i > 0) Art.hr(c, x, right, y - 16f * u, Palette.LINE_SOFT, 1.2f * u)
            Art.text(c, row.first, x, y + 10f * u, 13f * u, Palette.TEXT_FAINT, Fonts.mono, spacing = 0.14f)
            Art.text(c, Art.fit(row.second, 20f * u, Fonts.mono, 0.03f, (right - x) * 0.6f), right, y + 10f * u, 20f * u, if (row.second == "N/A") Palette.TEXT_FAINT else Palette.TEXT, Fonts.mono, Paint.Align.RIGHT, 0.03f)
        }
    }

    private fun drawPerfTablet(c: Canvas, r: RectF, u: Float, pc: PcTelemetry?) {
        Art.panel(c, r, 32f * u, u)
        val x = r.left + 38f * u
        val right = r.right - 38f * u
        val top = r.top + 36f * u
        Art.text(c, "TABLET", x, top + 14f * u, 16f * u, Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.16f)
        Art.text(c, "PANEL", right, top + 14f * u, 13f * u, Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.1f)
        val pct = AppState.tabletBatteryPct
        val pctStr = if (pct >= 0) "$pct%" else "N/A"
        Art.text(c, pctStr, x - 3f * u, top + 118f * u, 68f * u, if (pct >= 0) Palette.TEXT else Palette.TEXT_FAINT, Fonts.semi, spacing = -0.02f)
        val status = if (pct < 0) "N/A" else if (AppState.tabletCharging) "CHARGING" else "ON BATTERY"
        Art.text(c, status, right, top + 66f * u, 17f * u, if (AppState.tabletCharging) Palette.PINK else Palette.TEXT_DIM, Fonts.monoMedium, Paint.Align.RIGHT, 0.1f)
        val temp = if (AppState.tabletTempC > 0f) String.format(Locale.US, "%.1f\u00B0C", AppState.tabletTempC) else "N/A"
        Art.text(c, "TEMP $temp", right, top + 96f * u, 14f * u, Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.08f)
        val curUa = AppState.tabletCurrentUa
        val curStr = if (curUa != 0) String.format(Locale.US, "%.2f A", abs(curUa) / 1_000_000.0) else "N/A"
        val rows = listOf(
            "BRIGHTNESS" to "${AppState.tabletBrightness}%",
            "CHARGE CURRENT" to curStr,
            "REFRESH / STREAM" to String.format(Locale.US, "%d HZ / %dx%d", AppState.refreshHz.roundToInt(), AppState.streamWidth, AppState.streamHeight),
            "PRESENTED" to (if (pc?.streamLive == true || mode == 0) AppState.stats.fpsPresented.takeIf { it > 0.5f }?.let { String.format(Locale.US, "%.1f FPS", it) } ?: "N/A" else "N/A")
        )
        val startY = top + 180f * u
        val rowH = (r.bottom - startY - 28f * u) / rows.size
        for ((i, row) in rows.withIndex()) {
            val y = startY + i * rowH
            if (i > 0) Art.hr(c, x, right, y - 16f * u, Palette.LINE_SOFT, 1.2f * u)
            Art.text(c, row.first, x, y + 10f * u, 13f * u, Palette.TEXT_FAINT, Fonts.mono, spacing = 0.14f)
            Art.text(c, Art.fit(row.second, 19f * u, Fonts.mono, 0.03f, (right - x) * 0.58f), right, y + 10f * u, 19f * u, if (row.second == "N/A") Palette.TEXT_FAINT else Palette.TEXT, Fonts.mono, Paint.Align.RIGHT, 0.03f)
        }
    }

    // ------------------------------------------------------------------ CONTROL DECK
    private data class RailTool(val key: String, val label: String, val icon: Int, val op: String, val args: String, val active: Boolean)

    private fun railTools(): List<RailTool> = listOf(
        RailTool("shot", "SHOT", Icons.SHOT, "screenshot", "{}", false),
        RailTool("both", "BOTH", Icons.COMBINED_SHOT, "screenshot_combined", "{}", false),
        RailTool("lock", "LOCK", Icons.CURSOR_LOCK, "display_lock", "{}", AppState.displayLockActive),
        RailTool("move", "MOVE", Icons.TELEPORT, "window_teleport", "{}", false),
        RailTool("full", "FULL", Icons.IMMERSIVE, "immersive", "{}", AppState.immersive)
    )

    /**
     * Control Deck layout mapped directly from the reference wireframe
     * (64b7d277f909aa5b5084805d0926f82f.jpg): outer casing, spark + vertical rail, large hero
     * with left notch button and bottom-left teleport pill, inset bottom-right mixer cutout,
     * right stacked cards (master audio / display / light tablet card) and bottom media fan panel.
     */
    private inner class DeckGeo(val u: Float) {
        private val ox = 362f * u
        private val oy = 184f * u
        private val sx = (1836f / 508f) * u
        private val sy = (1266f / 350f) * u
        fun mx(x: Float): Float = ox + (x - 112f) * sx
        fun my(y: Float): Float = oy + (y - 150f) * sy
        fun rect(l: Float, t: Float, r: Float, b: Float): RectF = RectF(mx(l), my(t), mx(r), my(b))

        val frame = RectF(314f * u, 136f * u, 2246f * u, 1498f * u)
        val sparkCx = mx(140.5f)
        val sparkCy = my(171.5f)
        val rail = rect(121f, 201f, 160f, 497f)
        val hero = rect(171f, 151f, 496f, 497f)
        val notchCx = mx(181f)
        val notchCy = my(327f)
        val mixer = rect(331f, 397f, 496f, 497f)
        val teleport = rect(184f, 462f, 307f, 489f)
        val linkPill = rect(507f, 151f, 620f, 180f)
        val card1 = rect(507f, 189f, 620f, 330f)
        val card2 = rect(507f, 240f, 620f, 365f)
        val card3 = rect(507f, 290f, 620f, 377f)
        val mediaPanel = rect(507f, 388f, 620f, 497f)
    }

    private fun drawDeck(c: Canvas, u: Float) {
        val pc = PcTelemetryStore.latest
        sampleHistory(pc)
        appTracks.clear()
        val g = DeckGeo(u)

        // Outer casing (wireframe rounded frame)
        Art.panel(c, g.frame, 66f * u, u, 0xFF1E1418.toInt(), deckFrameCore)
        c.save()
        val fclip = Path()
        fclip.addRoundRect(g.frame, 66f * u, 66f * u, Path.Direction.CW)
        c.clipPath(fclip)
        Art.fill.shader = RadialGradient(
            g.frame.left + g.frame.width() * 0.80f, g.frame.top, g.frame.width() * 0.55f,
            intArrayOf(0x2C54091B.toInt(), 0x00000000), floatArrayOf(0f, 1f), Shader.TileMode.CLAMP
        )
        Art.fill.alpha = 255
        c.drawRect(g.frame, Art.fill)
        Art.fill.shader = null
        c.restore()

        drawDeckHero(c, g, u, pc)
        drawDeckRail(c, g, u)
        drawDeckMixer(c, g, u)
        drawDeckRight(c, g, u, pc)
    }

    private fun drawPhotoGlyph(c: Canvas, cx: Float, cy: Float, size: Float, color: Int) {
        Art.fill.shader = null
        Art.fill.alpha = 255
        Art.fill.color = color
        val s = size
        c.drawCircle(cx - s * 0.20f, cy - s * 0.30f, s * 0.115f, Art.fill)
        val p = Path()
        val l = cx - s * 0.44f
        val r = cx + s * 0.44f
        val b = cy + s * 0.32f
        p.moveTo(l, b - s * 0.11f)
        p.quadTo(l, b, l + s * 0.12f, b)
        p.lineTo(r - s * 0.12f, b)
        p.quadTo(r, b, r, b - s * 0.11f)
        p.lineTo(r, cy - s * 0.04f)
        p.lineTo(cx + s * 0.16f, cy - s * 0.31f)
        p.quadTo(cx + s * 0.11f, cy - s * 0.39f, cx + s * 0.05f, cy - s * 0.31f)
        p.lineTo(cx - s * 0.06f, cy - s * 0.15f)
        p.lineTo(cx - s * 0.15f, cy - s * 0.06f)
        p.quadTo(cx - s * 0.21f, cy - s * 0.03f, cx - s * 0.25f, cy + s * 0.03f)
        p.close()
        c.drawPath(p, Art.fill)
    }

    private fun drawDeckHero(c: Canvas, g: DeckGeo, u: Float, pc: PcTelemetry?) {
        val hero = g.hero
        Art.gradientPanel(c, hero, 82f * u, u)
        val clip = Path()
        clip.addRoundRect(hero, 82f * u, 82f * u, Path.Direction.CW)
        c.save()
        c.clipPath(clip)
        // watermark mark in the upper right
        Art.mark(c, hero.right - 330f * u, hero.top + 66f * u, 250f * u, 0x16FFFFFF, 8f * u)
        // dark moat carving the mixer cutout out of the hero's bottom-right
        val moat = RectF(g.mixer.left - 44f * u, g.mixer.top - 44f * u, hero.right + 60f * u, hero.bottom + 60f * u)
        Art.fill.shader = null
        Art.fill.alpha = 255
        Art.fill.color = deckFrameCore
        c.drawRoundRect(moat, 72f * u, 72f * u, Art.fill)
        // concave circular notch on the hero's left edge
        c.drawCircle(g.notchCx, g.notchCy, 80f * u, Art.fill)
        c.restore()

        val live = AppState.controlConnected
        val tx = hero.left + 48f * u
        val tr = hero.right - 48f * u
        val top = hero.top + 56f * u
        Art.dot(c, tx + 5f * u, top - 5f * u, 4.5f * u, if (live) Palette.PINK else Palette.ON_GRADIENT_FAINT)
        Art.text(c, "ACTIVE WINDOW  /  PC", tx + 22f * u, top, 15f * u, Palette.ON_GRADIENT_DIM, Fonts.monoMedium, spacing = 0.16f)
        val fps = pc?.sendFps
        val lat = pc?.streamLatencyMs
        val liveStream = pc?.streamLive == true && fps != null
        val status = when {
            !live -> "STANDBY"
            liveStream -> String.format(Locale.US, "LIVE  %.1f FPS  /  %.1f MS", fps, lat ?: 0.0)
            else -> "LINKED"
        }
        val sw = Art.measure(status, 13.5f * u, Fonts.monoMedium, 0.1f)
        Art.text(c, status, tr, top, 13.5f * u, if (live) Palette.ON_GRADIENT else Palette.ON_GRADIENT_FAINT, Fonts.monoMedium, Paint.Align.RIGHT, 0.1f)
        Art.dot(c, tr - sw - 16f * u, top - 5f * u, 4.2f * u, if (live) Palette.PINK else Palette.ON_GRADIENT_FAINT)

        // Center: reference picture placeholder + active window title
        val iconCy = g.my(263f)
        drawPhotoGlyph(c, hero.centerX(), iconCy, 132f * u, 0xCCFFFFFF.toInt())
        val app = pc?.activeApp
        val appTxt = app ?: "NO ACTIVE WINDOW"
        Art.textC(
            c, Art.fit(appTxt, 54f * u, Fonts.semi, -0.02f, hero.width() - 260f * u),
            hero.centerX(), iconCy + 132f * u, 54f * u,
            if (app != null) Palette.ON_GRADIENT else Palette.ON_GRADIENT_FAINT,
            Fonts.semi, Paint.Align.CENTER, -0.02f
        )
        Art.textC(
            c, "FOCUSED FOREGROUND APP  \u00B7  READY TO TELEPORT",
            hero.centerX(), iconCy + 184f * u, 14f * u, Palette.ON_GRADIENT_DIM,
            Fonts.mono, Paint.Align.CENTER, 0.12f
        )

        // Bottom-left white teleport pill (reference capsule with dark icon disc)
        val tp = g.teleport
        hits.add(Hit(K_BTN, "teleport", RectF(tp), op = "window_teleport", args = "{}", label = "Window Teleport"))
        val tpr = pOf("teleport")
        c.save()
        val tsc = 1f - 0.025f * tpr
        c.scale(tsc, tsc, tp.centerX(), tp.centerY())
        val trd = tp.height() / 2f
        Art.fill.shader = null
        Art.fill.alpha = 255
        Art.fill.color = 0x66000000
        c.drawRoundRect(RectF(tp.left + 1f * u, tp.top + 6f * u, tp.right - 1f * u, tp.bottom + 6f * u), trd, trd, Art.fill)
        Art.fill.color = if (tpr > 0.05f) deckCreamDeep else deckCream
        c.drawRoundRect(tp, trd, trd, Art.fill)
        val discR = tp.height() * 0.33f
        val discX = tp.left + tp.height() * 0.5f
        Art.fill.color = deckInk
        c.drawCircle(discX, tp.centerY(), discR, Art.fill)
        Icons.draw(c, Icons.SPARK, discX, tp.centerY(), discR * 1.2f, deckCream, 1.8f * u)
        val textX = tp.left + tp.height() * 0.96f
        Art.textC(c, "WINDOW TELEPORT", textX, tp.centerY() - 10f * u, 20f * u, deckInk, Fonts.semi, spacing = 0.02f)
        Art.textC(c, AppState.teleportKey.uppercase(Locale.US), textX, tp.centerY() + 15f * u, 12f * u, deckInkDim, Fonts.monoMedium, spacing = 0.1f)
        c.restore()

        // Notch circular button (camera override)
        val np = pOf("rail:cam")
        val nr = 78f * u
        hits.add(Hit(K_BTN, "rail:cam", RectF(g.notchCx - nr, g.notchCy - nr, g.notchCx + nr, g.notchCy + nr),
            op = "camera_override", args = "{}", label = "Camera override"))
        val br = 58f * u
        val camOn = AppState.cameraOverride
        c.save()
        val nsc = 1f - 0.05f * np
        c.scale(nsc, nsc, g.notchCx, g.notchCy)
        if (camOn) {
            Art.fill.shader = LinearGradient(g.notchCx - br, g.notchCy - br, g.notchCx + br, g.notchCy + br,
                intArrayOf(Palette.ACCENT, Palette.ACCENT_DARK, Palette.BURGUNDY),
                floatArrayOf(0f, 0.55f, 1f), Shader.TileMode.CLAMP)
            Art.fill.alpha = 255
            c.drawCircle(g.notchCx, g.notchCy, br, Art.fill)
            Art.fill.shader = null
            Art.stroke.pathEffect = null
            Art.stroke.color = 0x66FFFFFF
            Art.stroke.strokeWidth = 1.4f * u
            c.drawCircle(g.notchCx, g.notchCy, br, Art.stroke)
        } else {
            Art.fill.shader = null
            Art.fill.alpha = 255
            Art.fill.color = deckCream
            c.drawCircle(g.notchCx, g.notchCy, br, Art.fill)
            Art.stroke.pathEffect = null
            Art.stroke.color = 0x26000000
            Art.stroke.strokeWidth = 1.2f * u
            c.drawCircle(g.notchCx, g.notchCy, br, Art.stroke)
        }
        Icons.draw(c, Icons.CAMERA, g.notchCx, g.notchCy, 34f * u, if (camOn) Palette.ON_GRADIENT else deckInk, 2.1f * u)
        c.restore()
    }

    private fun drawDeckRail(c: Canvas, g: DeckGeo, u: Float) {
        // top spark brand disc
        Art.fill.shader = null
        Art.fill.alpha = 255
        Art.fill.color = 0x88000000.toInt()
        c.drawCircle(g.sparkCx, g.sparkCy + 4f * u, 68f * u, Art.fill)
        Art.fill.color = deckCream
        c.drawCircle(g.sparkCx, g.sparkCy, 66f * u, Art.fill)
        Icons.draw(c, Icons.SPARK, g.sparkCx, g.sparkCy, 52f * u, Palette.BURGUNDY, 2.2f * u)

        // vertical rail capsule
        val rail = g.rail
        val cx = rail.centerX()
        Art.inset(c, rail, rail.width() / 2f, u, 0xFF1A1317.toInt(), Palette.LINE)

        val tools = railTools()
        val ys = floatArrayOf(231f, 260f, 289f, 318f, 347f)
        for ((i, tool) in tools.withIndex()) {
            val cy = g.my(ys[i])
            val key = "rail:${tool.key}"
            val p = pOf(key)
            val hr = RectF(rail.left - 4f * u, cy - 46f * u, rail.right + 4f * u, cy + 50f * u)
            hits.add(Hit(K_BTN, key, hr, op = tool.op, args = tool.args, label = tool.key))
            drawRailTile(c, cx, cy, 24f * u, tool.icon, tool.label, tool.active, p, u)
        }

        // lower speaker tile
        val spY = g.my(445f)
        val spKey = "rail:spkr"
        val spP = pOf(spKey)
        hits.add(Hit(K_BTN, spKey, RectF(rail.left - 4f * u, spY - 46f * u, rail.right + 4f * u, spY + 50f * u),
            op = "audio_to_tablet", args = "{}", label = "Speaker override"))
        drawRailTile(c, cx, spY, 24f * u, Icons.SPEAKER, "SPKR", AppState.audioToTablet, spP, u)

        // bottom circular display-mode button
        val botCy = g.my(480f)
        val br = 54f * u
        val bp = pOf("rail:display")
        val brect = RectF(cx - br - 8f * u, botCy - br - 6f * u, cx + br + 8f * u, min(rail.bottom, botCy + br + 4f * u))
        hits.add(Hit(K_TAB, "rail:display", brect, mode = 0))
        c.save()
        val bsc = 1f - 0.06f * bp
        c.scale(bsc, bsc, cx, botCy)
        Art.fill.shader = null
        Art.fill.alpha = 255
        Art.fill.color = if (bp > 0.05f) deckCreamDeep else deckCream
        c.drawCircle(cx, botCy, br, Art.fill)
        Art.stroke.pathEffect = null
        Art.stroke.color = 0x26000000
        Art.stroke.strokeWidth = 1.2f * u
        c.drawCircle(cx, botCy, br, Art.stroke)
        Icons.draw(c, Icons.MONITOR, cx, botCy - 9f * u, 27f * u, deckInk, 2.0f * u)
        Art.textC(c, "DISPLAY", cx, botCy + 21f * u, 9.5f * u, deckInkDim, Fonts.monoMedium, Paint.Align.CENTER, 0.08f)
        c.restore()
    }

    private fun drawRailTile(c: Canvas, cx: Float, cy: Float, half: Float, icon: Int, label: String, active: Boolean, p: Float, u: Float) {
        c.save()
        val k = 0.94f + 0.06f * p
        c.scale(k, k, cx, cy)
        val box = RectF(cx - half, cy - half, cx + half, cy + half)
        if (active) {
            Art.fill.shader = LinearGradient(box.left, box.top, box.right, box.bottom,
                intArrayOf(Palette.ACCENT, Palette.ACCENT_DARK, Palette.BURGUNDY),
                floatArrayOf(0f, 0.55f, 1f), Shader.TileMode.CLAMP)
            Art.fill.alpha = 255
            c.drawRoundRect(box, 13f * u, 13f * u, Art.fill)
            Art.fill.shader = null
            Art.stroke.color = 0x66FFFFFF
        } else {
            Art.fill.shader = null
            Art.fill.alpha = 255
            Art.fill.color = if (p > 0.05f) 0xFF3A2831.toInt() else 0xFF241922.toInt()
            c.drawRoundRect(box, 13f * u, 13f * u, Art.fill)
            Art.stroke.color = if (p > 0.05f) 0x44FFFFFF else Palette.LINE_SOFT
        }
        Art.stroke.pathEffect = null
        Art.stroke.strokeWidth = 1.2f * u
        c.drawRoundRect(box, 13f * u, 13f * u, Art.stroke)
        Icons.draw(c, icon, cx, cy, 25f * u, if (active) Palette.ON_GRADIENT else if (p > 0.05f) Palette.TEXT else Palette.TEXT_DIM, 2.0f * u)
        c.restore()
        Art.textC(c, label, cx, cy + 40f * u, 10.5f * u, if (active || p > 0.05f) Palette.TEXT else Palette.TEXT_FAINT, Fonts.monoMedium, Paint.Align.CENTER, 0.08f)
    }

    private fun drawDeckMixer(c: Canvas, g: DeckGeo, u: Float) {
        val r = g.mixer
        Art.panel(c, r, 52f * u, u, 0xFF1F171B.toInt(), 0xFF151014.toInt())
        val apps = PcTelemetryStore.latest?.mixer ?: emptyList()

        // white header label pill
        val hp = RectF(r.left + 30f * u, r.top + 30f * u, r.left + 244f * u, r.top + 76f * u)
        Art.fill.shader = null
        Art.fill.alpha = 255
        Art.fill.color = deckCream
        c.drawRoundRect(hp, hp.height() / 2f, hp.height() / 2f, Art.fill)
        Art.textC(c, "APP AUDIO MIXER", hp.centerX(), hp.centerY(), 13f * u, deckInk, Fonts.monoMedium, Paint.Align.CENTER, 0.1f)
        val note = when {
            apps.isEmpty() -> "NO AUDIO"
            apps.size > 9 -> "PER-APP  \u00B7  +${apps.size - 9} MORE"
            else -> "PER-APP  \u00B7  WINDOWS SESSIONS"
        }
        Art.textC(c, note, r.right - 28f * u, hp.centerY(), 11f * u, Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.1f)

        val left = r.left + 30f * u
        val right = r.right - 28f * u
        val gTop = r.top + 94f * u
        val gBottom = r.bottom - 42f * u
        val gapX = 12f * u
        val gapY = 10f * u
        val cellW = (right - left - gapX * 2f) / 3f
        val cellH = (gBottom - gTop - gapY * 2f) / 3f
        val now = SystemClock.uptimeMillis()
        for (idx in 0 until 9) {
            val col = idx % 3
            val row = idx / 3
            val cell = RectF(left + col * (cellW + gapX), gTop + row * (cellH + gapY),
                left + col * (cellW + gapX) + cellW, gTop + row * (cellH + gapY) + cellH)
            val app = apps.getOrNull(idx)
            if (app == null) {
                Art.stroke.pathEffect = null
                Art.stroke.color = 0x33FFFFFF
                Art.stroke.strokeWidth = 1.1f * u
                c.drawRoundRect(cell, cellH / 2f, cellH / 2f, Art.stroke)
                continue
            }
            val key = "app:${app.pid}"
            val p = pOf(key)
            hits.add(Hit(K_APP_SLIDER, key, RectF(cell), pid = app.pid))
            appTracks[app.pid] = RectF(cell)
            val vol = when {
                dragKind == 3 && dragPid == app.pid -> dragVal
                appOverridePid == app.pid && now < appOverrideUntil -> appOverrideVal
                else -> app.vol
            }
            c.save()
            val sc = 1f - 0.03f * p
            c.scale(sc, sc, cell.centerX(), cell.centerY())
            val rad = cell.height() / 2f
            Art.fill.shader = null
            Art.fill.alpha = 255
            Art.fill.color = if (app.muted) 0xFF1C1419.toInt() else 0xFF1A1216.toInt()
            c.drawRoundRect(cell, rad, rad, Art.fill)
            if (!app.muted && vol > 0) {
                val fw = cell.width() * vol / 100f
                val fillR = RectF(cell.left, cell.top, cell.left + maxOf(fw, cell.height()), cell.bottom)
                c.save()
                val cp = Path()
                cp.addRoundRect(cell, rad, rad, Path.Direction.CW)
                c.clipPath(cp)
                Art.fill.shader = LinearGradient(cell.left, cell.top, cell.right, cell.bottom,
                    intArrayOf(0xFFEE0039.toInt(), 0xFFB3002B.toInt(), 0xFF54091B.toInt()),
                    floatArrayOf(0f, 0.55f, 1f), Shader.TileMode.CLAMP)
                Art.fill.alpha = if (app.active) 255 else 205
                c.drawRect(fillR, Art.fill)
                Art.fill.shader = null
                Art.fill.alpha = 255
                c.restore()
            }
            Art.stroke.pathEffect = null
            Art.stroke.color = if (app.active) 0x66FFFFFF else if (p > 0.05f) 0x44FFFFFF else Palette.LINE_SOFT
            Art.stroke.strokeWidth = 1.1f * u
            c.drawRoundRect(cell, rad, rad, Art.stroke)
            var tx = cell.left + 14f * u
            if (app.active) {
                Art.dot(c, cell.left + 17f * u, cell.centerY(), 3.4f * u, Palette.ON_GRADIENT)
                tx = cell.left + 28f * u
            }
            val nameMax = cell.right - 14f * u - 46f * u - tx
            Art.textC(c, Art.fit(app.name, 15.5f * u, Fonts.medium, 0f, nameMax), tx, cell.centerY(), 15.5f * u,
                if (app.muted) Palette.TEXT_FAINT else Palette.TEXT, Fonts.medium)
            Art.textC(c, "$vol%", cell.right - 14f * u, cell.centerY(), 12.5f * u,
                if (app.muted) Palette.TEXT_FAINT else Palette.TEXT, Fonts.monoMedium, Paint.Align.RIGHT)
            c.restore()
        }
        if (apps.isEmpty()) {
            val cx = left + (right - left) / 2f
            val cy = gTop + (gBottom - gTop) / 2f
            val cr = RectF(cx - 150f * u, cy - 24f * u, cx + 150f * u, cy + 24f * u)
            Art.fill.shader = null
            Art.fill.alpha = 255
            Art.fill.color = 0xF0151014.toInt()
            c.drawRoundRect(cr, cr.height() / 2f, cr.height() / 2f, Art.fill)
            Art.stroke.pathEffect = null
            Art.stroke.color = Palette.LINE_SOFT
            Art.stroke.strokeWidth = 1.1f * u
            c.drawRoundRect(cr, cr.height() / 2f, cr.height() / 2f, Art.stroke)
            Art.textC(c, "NO ACTIVE AUDIO APPS", cx, cy, 12.5f * u, Palette.TEXT_FAINT, Fonts.monoMedium, Paint.Align.CENTER, 0.1f)
        }
        // subtle bottom marker dashes (reference detail)
        val by = r.bottom - 21f * u
        var bx = r.left + 34f * u
        Art.fill.shader = null
        Art.fill.alpha = 255
        Art.fill.color = 0xAAFFFFFF.toInt()
        c.drawRoundRect(RectF(bx, by, bx + 26f * u, by + 3f * u), 1.5f * u, 1.5f * u, Art.fill)
        bx += 34f * u
        Art.fill.color = 0x33FFFFFF
        for (i in 0 until 4) {
            c.drawRoundRect(RectF(bx, by, bx + 13f * u, by + 3f * u), 1.5f * u, 1.5f * u, Art.fill)
            bx += 20f * u
        }
    }

    private fun drawDeckRight(c: Canvas, g: DeckGeo, u: Float, pc: PcTelemetry?) {
        drawDeckLinkPill(c, g.linkPill, u)
        drawDeckMaster(c, g, u)
        drawDeckDisplay(c, g, u)
        drawDeckTablet(c, g, u)
        drawDeckMedia(c, g, u, pc)
    }

    private fun drawDeckKnob(c: Canvas, card: RectF, top: Float, h: Float, u: Float, lit: Boolean) {
        val k = RectF(card.left + 18f * u, top, card.left + 56f * u, top + h)
        Art.fill.shader = null
        Art.fill.alpha = 255
        Art.fill.color = if (lit) Palette.BURGUNDY else 0xFF231A20.toInt()
        c.drawRoundRect(k, k.width() / 2f, k.width() / 2f, Art.fill)
        Art.stroke.pathEffect = null
        Art.stroke.color = if (lit) Palette.ACCENT_BRIGHT else Palette.LINE
        Art.stroke.strokeWidth = 1.2f * u
        c.drawRoundRect(k, k.width() / 2f, k.width() / 2f, Art.stroke)
    }

    private fun drawDeckLinkPill(c: Canvas, r: RectF, u: Float) {
        Art.inset(c, r, r.height() / 2f, u, 0xFF171114.toInt(), Palette.LINE_SOFT)
        val cy = r.centerY()
        Art.mark(c, r.left + 26f * u, cy - 10f * u, 20f * u, Palette.ACCENT_BRIGHT, 2.2f * u)
        Art.textC(c, "CONTROL DECK", r.left + 58f * u, cy, 14f * u, Palette.TEXT, Fonts.monoMedium, spacing = 0.12f)
        val live = AppState.controlConnected
        val status = if (live) "PC LINK LIVE" else "STANDBY"
        Art.textC(c, status, r.right - 28f * u, cy, 12f * u, if (live) Palette.TEXT_DIM else Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.1f)
        val sw = Art.measure(status, 12f * u, Fonts.mono, 0.1f)
        Art.dot(c, r.right - 28f * u - sw - 14f * u, cy, 4f * u, if (live) Palette.ACCENT_BRIGHT else Palette.TEXT_FAINT)
    }

    private fun drawDeckMaster(c: Canvas, g: DeckGeo, u: Float) {
        val card = g.card1
        Art.panel(c, card, 52f * u, u, 0xFF20181C.toInt(), 0xFF1A1418.toInt())
        val known = AppState.masterKnown || dragKind == 1
        val vol = if (dragKind == 1) dragVal else AppState.masterVolume
        val muted = AppState.masterMuted
        drawDeckKnob(c, card, card.top + 54f * u, 78f * u, u, muted)
        val x = card.left + 80f * u
        val right = card.right - 28f * u
        val top = card.top
        Art.text(c, "MASTER AUDIO", x, top + 38f * u, 13.5f * u, Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.14f)
        Art.text(c, "WINDOWS ENDPOINT", right, top + 38f * u, 10.5f * u, Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.08f)
        Art.text(c, if (known) "$vol%" else "--%", x - 2f * u, top + 112f * u, 54f * u,
            if (muted) Palette.TEXT_DIM else Palette.TEXT, Fonts.semi, spacing = -0.02f)
        val mcx = right - 30f * u
        val mcy = top + 94f * u
        val mr = 28f * u
        val mrect = RectF(mcx - mr - 8f * u, mcy - mr - 8f * u, mcx + mr + 8f * u, mcy + mr + 8f * u)
        hits.add(Hit(K_MASTER_MUTE, "mute_master", mrect))
        val mh = pOf("mute_master") > 0.05f
        if (muted) {
            Art.fill.shader = LinearGradient(mcx - mr, mcy - mr, mcx + mr, mcy + mr,
                intArrayOf(Palette.ACCENT, Palette.ACCENT_DARK, Palette.BURGUNDY),
                floatArrayOf(0f, 0.55f, 1f), Shader.TileMode.CLAMP)
            Art.fill.alpha = 255
            c.drawCircle(mcx, mcy, mr, Art.fill)
            Art.fill.shader = null
        } else {
            Art.fill.shader = null
            Art.fill.alpha = 255
            Art.fill.color = if (mh) 0xFF3A2831.toInt() else 0xFF231A20.toInt()
            c.drawCircle(mcx, mcy, mr, Art.fill)
            Art.stroke.pathEffect = null
            Art.stroke.color = Palette.LINE
            Art.stroke.strokeWidth = 1.2f * u
            c.drawCircle(mcx, mcy, mr, Art.stroke)
        }
        Icons.draw(c, if (muted) Icons.MUTE else Icons.VOLUME, mcx, mcy, 25f * u, Palette.TEXT, 2.0f * u)
        val track = RectF(x, top + 138f * u, right, top + 152f * u)
        masterTrack.set(track)
        hits.add(Hit(K_MASTER_SLIDER, "master", RectF(x - 12f * u, top + 116f * u, right + 12f * u, top + 174f * u)))
        Art.slider(c, track, if (known) vol / 100f else 0f, u, active = true, dim = muted)
    }

    private fun drawDeckDisplay(c: Canvas, g: DeckGeo, u: Float) {
        val card = g.card2
        Art.panel(c, card, 52f * u, u, 0xFF20181C.toInt(), 0xFF1A1418.toInt())
        val lockOn = AppState.displayLockActive
        val immOn = AppState.immersive
        drawDeckKnob(c, card, card.top + 42f * u, 72f * u, u, lockOn || immOn)
        val x = card.left + 80f * u
        val right = card.right - 28f * u
        val top = card.top
        Art.text(c, "DISPLAY", x, top + 36f * u, 13.5f * u, Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.14f)
        Art.text(c, "PC CONTROLS", right, top + 36f * u, 10.5f * u, Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.08f)

        val gap = 12f * u
        val bw = (right - x - gap) / 2f
        val bt = top + 56f * u
        val bb = top + 160f * u
        val lockR = RectF(x, bt, x + bw, bb)
        val immR = RectF(x + bw + gap, bt, right, bb)
        hits.add(Hit(K_BTN, "lock", RectF(lockR), op = "display_lock", args = "{}", label = "Display lock"))
        hits.add(Hit(K_BTN, "imm", RectF(immR), op = "immersive", args = "{}", label = "Immersive mode"))
        drawDeckToggle(c, lockR, u, Icons.CURSOR_LOCK, "LOCK", lockOn, pOf("lock"))
        drawDeckToggle(c, immR, u, Icons.IMMERSIVE, "IMMERSIVE", immOn, pOf("imm"))
    }

    private fun drawDeckToggle(c: Canvas, r: RectF, u: Float, icon: Int, label: String, on: Boolean, p: Float) {
        Art.fill.shader = null
        Art.fill.alpha = 255
        Art.fill.color = if (on) 0xFF3A0D1B.toInt() else 0xFF1A1216.toInt()
        c.drawRoundRect(r, 22f * u, 22f * u, Art.fill)
        Art.stroke.pathEffect = null
        Art.stroke.color = if (on) 0x55FF2D5A else Palette.LINE_SOFT
        Art.stroke.strokeWidth = 1.1f * u
        c.drawRoundRect(r, 22f * u, 22f * u, Art.stroke)
        val rowCy = r.top + 30f * u
        Icons.draw(c, icon, r.left + 24f * u, rowCy, 21f * u, if (on) Palette.PINK else Palette.TEXT_DIM, 2.0f * u)
        Art.textC(c, label, r.left + 42f * u, rowCy, 11.5f * u, if (on) Palette.TEXT else Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.06f)
        val sw = RectF(r.centerX() - 23f * u, r.bottom - 36f * u, r.centerX() + 23f * u, r.bottom - 14f * u)
        c.save()
        c.scale(1f - 0.05f * p, 1f - 0.05f * p, sw.centerX(), sw.centerY())
        Art.switch(c, sw, on, u)
        c.restore()
    }

    private fun drawDeckTablet(c: Canvas, g: DeckGeo, u: Float) {
        val card = g.card3
        val rad = 52f * u
        Art.fill.shader = null
        Art.fill.alpha = 255
        Art.fill.color = 0x66000000
        c.drawRoundRect(RectF(card.left - 2f * u, card.top + 10f * u, card.right + 2f * u, card.bottom + 16f * u), rad, rad, Art.fill)
        Art.fill.shader = LinearGradient(card.left, card.top, card.right, card.bottom,
            intArrayOf(0xFFF8F1F3.toInt(), deckCream, deckCreamDeep),
            floatArrayOf(0f, 0.55f, 1f), Shader.TileMode.CLAMP)
        Art.fill.alpha = 255
        c.drawRoundRect(card, rad, rad, Art.fill)
        Art.fill.shader = null

        // dark knob outline on the light card
        val knob = RectF(card.left + 18f * u, card.top + 66f * u, card.left + 56f * u, card.top + 162f * u)
        Art.stroke.pathEffect = null
        Art.stroke.color = 0x33171013
        Art.stroke.strokeWidth = 1.4f * u
        c.drawRoundRect(knob, knob.width() / 2f, knob.width() / 2f, Art.stroke)

        val x = card.left + 80f * u
        val right = card.right - 28f * u
        val top = card.top
        Art.text(c, "TABLET", x, top + 38f * u, 13.5f * u, deckInkDim, Fonts.monoMedium, spacing = 0.14f)
        Art.text(c, "PANEL", right, top + 38f * u, 10.5f * u, deckInkDim, Fonts.mono, Paint.Align.RIGHT, 0.08f)

        val bright = if (dragKind == 2) dragVal else AppState.tabletBrightness
        Art.text(c, "$bright%", x - 2f * u, top + 104f * u, 46f * u, deckInk, Fonts.semi, spacing = -0.02f)
        val pct = AppState.tabletBatteryPct
        Art.text(c, if (pct >= 0) "$pct%" else "N/A", right, top + 84f * u, 26f * u, if (pct >= 0) deckInk else deckInkDim, Fonts.semi, Paint.Align.RIGHT, -0.01f)
        val batSub = if (pct < 0) "BATTERY  N/A" else if (AppState.tabletCharging) "BATTERY  CHARGING" else "BATTERY  ON BATTERY"
        Art.text(c, batSub, right, top + 104f * u, 10.5f * u, if (AppState.tabletCharging) Palette.BURGUNDY else deckInkDim, Fonts.mono, Paint.Align.RIGHT, 0.06f)

        val track = RectF(x, top + 128f * u, right, top + 142f * u)
        brightTrack.set(track)
        hits.add(Hit(K_BRIGHT_SLIDER, "brightness", RectF(x - 14f * u, top + 104f * u, right + 14f * u, top + 166f * u)))
        Art.slider(c, track, bright / 100f, u, active = true, dim = false)

        Art.hr(c, x, right, top + 166f * u, 0x22171013, 1.1f * u)
        val temp = if (AppState.tabletTempC > 0f) String.format(Locale.US, "%.1f\u00B0C", AppState.tabletTempC) else "N/A"
        val curUa = AppState.tabletCurrentUa
        val curStr = if (curUa != 0) String.format(Locale.US, "%.2f A", abs(curUa) / 1_000_000.0) else "N/A"
        val rows = listOf(
            "TEMPERATURE" to temp,
            "CURRENT" to curStr,
            "REFRESH" to String.format(Locale.US, "%d HZ", AppState.refreshHz.roundToInt()),
            "STREAM" to String.format(Locale.US, "%d x %d", AppState.streamWidth, AppState.streamHeight)
        )
        val startY = top + 196f * u
        val step = 28.5f * u
        for ((i, row) in rows.withIndex()) {
            val y = startY + i * step
            if (i > 0) Art.hr(c, x, right, y - 17f * u, 0x1A171013, 1.0f * u)
            Art.text(c, row.first, x, y, 10.5f * u, deckInkDim, Fonts.mono, spacing = 0.1f)
            Art.text(c, row.second, right, y, 13.5f * u, if (row.second == "N/A") deckInkDim else deckInk, Fonts.monoMedium, Paint.Align.RIGHT, 0.02f)
        }
    }

    private fun drawDeckMedia(c: Canvas, g: DeckGeo, u: Float, @Suppress("UNUSED_PARAMETER") pc: PcTelemetry?) {
        val r = g.mediaPanel
        Art.panel(c, r, 50f * u, u, 0xFF20181C.toInt(), 0xFF1A1418.toInt())
        // white header pill
        val hp = RectF(r.left + 28f * u, r.top + 32f * u, r.left + 204f * u, r.top + 78f * u)
        Art.fill.shader = null
        Art.fill.alpha = 255
        Art.fill.color = deckCream
        c.drawRoundRect(hp, hp.height() / 2f, hp.height() / 2f, Art.fill)
        Art.textC(c, "MEDIA", hp.centerX(), hp.centerY(), 13f * u, deckInk, Fonts.monoMedium, Paint.Align.CENTER, 0.14f)

        // top-right circle button = screenshot (reference circular lens)
        val scx = r.right - 52f * u
        val scy = r.top + 58f * u
        val sr = 32f * u
        val shotKey = "deck:shot"
        val shotR = RectF(scx - sr - 10f * u, scy - sr - 10f * u, scx + sr + 10f * u, scy + sr + 10f * u)
        hits.add(Hit(K_BTN, shotKey, shotR, op = "screenshot", args = "{}", label = "Screenshot"))
        val sp = pOf(shotKey)
        c.save()
        val ssc = 1f - 0.06f * sp
        c.scale(ssc, ssc, scx, scy)
        Art.fill.shader = null
        Art.fill.alpha = 255
        Art.fill.color = if (sp > 0.05f) 0xFF33242C.toInt() else 0xFF181216.toInt()
        c.drawCircle(scx, scy, sr, Art.fill)
        Art.stroke.pathEffect = null
        Art.stroke.color = if (sp > 0.05f) Palette.PINK else Palette.LINE
        Art.stroke.strokeWidth = 1.4f * u
        c.drawCircle(scx, scy, sr, Art.stroke)
        Icons.draw(c, Icons.SHOT, scx, scy, 23f * u, if (sp > 0.05f) Palette.TEXT else Palette.TEXT_DIM, 1.9f * u)
        c.restore()

        // fanned media cards clipped to the panel
        c.save()
        val clip = Path()
        clip.addRoundRect(r, 50f * u, 50f * u, Path.Direction.CW)
        c.clipPath(clip)
        drawRotatedCard(c, RectF(r.left + 8f * u, r.top + 150f * u, r.left + 162f * u, r.bottom + 12f * u), -18f, 0xFF3B2530.toInt(), u)
        drawRotatedCard(c, RectF(r.left + 68f * u, r.top + 134f * u, r.left + 240f * u, r.bottom + 12f * u), -10f, 0xFF6E4A58.toInt(), u)
        drawRotatedCard(c, RectF(r.left + 160f * u, r.top + 118f * u, r.right + 10f * u, r.bottom + 8f * u), -4f, deckCream, u)
        c.restore()

        // media controls on the exposed card faces (unrotated for crisp icons/text)
        val nextCx = r.left + 55f * u
        val prevCx = r.left + 150f * u
        val playCx = r.left + 300f * u
        val cy = r.bottom - 132f * u
        hits.add(Hit(K_BTN, "media:next", RectF(r.left + 8f * u, r.top + 118f * u, r.left + 102f * u, r.bottom - 6f * u),
            op = "media", args = "{\"key\":\"next\"}", label = "Next"))
        hits.add(Hit(K_BTN, "media:prev", RectF(r.left + 102f * u, r.top + 118f * u, r.left + 208f * u, r.bottom - 6f * u),
            op = "media", args = "{\"key\":\"prev\"}", label = "Previous"))
        hits.add(Hit(K_BTN, "media:playpause", RectF(r.left + 208f * u, r.top + 118f * u, r.right - 8f * u, r.bottom - 6f * u),
            op = "media", args = "{\"key\":\"playpause\"}", label = "Play / Pause"))

        drawMediaFace(c, nextCx, cy, 21f * u, Icons.NEXT, "NEXT", Palette.TEXT_DIM, pOf("media:next"), u)
        drawMediaFace(c, prevCx, cy, 21f * u, Icons.PREV, "PREV", Palette.TEXT, pOf("media:prev"), u)
        drawMediaFace(c, playCx, cy, 30f * u, Icons.PAUSE, "PLAY/PAUSE", deckInk, pOf("media:playpause"), u)
    }

    private fun drawRotatedCard(c: Canvas, rect: RectF, angle: Float, color: Int, u: Float) {
        c.save()
        c.rotate(angle, rect.centerX(), rect.centerY())
        Art.fill.shader = null
        Art.fill.alpha = 255
        Art.fill.color = 0x33000000
        c.drawRoundRect(RectF(rect.left, rect.top + 6f * u, rect.right, rect.bottom + 6f * u), 26f * u, 26f * u, Art.fill)
        Art.fill.color = color
        c.drawRoundRect(rect, 26f * u, 26f * u, Art.fill)
        Art.stroke.pathEffect = null
        Art.stroke.color = 0x22000000
        Art.stroke.strokeWidth = 1.0f * u
        c.drawRoundRect(rect, 26f * u, 26f * u, Art.stroke)
        c.restore()
    }

    private fun drawMediaFace(c: Canvas, cx: Float, cy: Float, iconSize: Float, icon: Int, label: String, color: Int, p: Float, u: Float) {
        c.save()
        val sc = 1f - 0.07f * p
        c.scale(sc, sc, cx, cy)
        Icons.draw(c, icon, cx, cy, iconSize, color, 2.1f * u)
        c.restore()
        Art.textC(c, label, cx, cy + 36f * u, 9.5f * u, color, Fonts.monoMedium, Paint.Align.CENTER, 0.1f)
    }

    // ------------------------------------------------------------------ entry points / input
    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        if (width == 0) return
        refreshLocalBattery()
        hits.clear()
        val u = width / 2560f
        Art.background(canvas, width.toFloat(), height.toFloat())
        when (mode) {
            1 -> drawPerformance(canvas, u)
            2 -> drawDeck(canvas, u)
        }
        drawHeader(canvas, u)
        drawFooter(canvas, u)
    }

    private fun hitAt(x: Float, y: Float): Hit? {
        for (i in hits.indices.reversed()) if (hits[i].rect.contains(x, y)) return hits[i]
        return null
    }

    private fun sameHit(a: Hit?, b: Hit?): Boolean {
        if (a == null || b == null) return a === b
        return a.kind == b.kind && a.key == b.key
    }

    /** Host mouse clicks/drags forwarded from the PC in native modes (Performance / Deck). */
    fun remoteTouch(action: Int, x: Float, y: Float) {
        val now = SystemClock.uptimeMillis()
        val act = when (action) {
            0 -> MotionEvent.ACTION_DOWN
            1 -> MotionEvent.ACTION_MOVE
            2 -> MotionEvent.ACTION_UP
            else -> MotionEvent.ACTION_CANCEL
        }
        val ev = MotionEvent.obtain(now, now, act, x, y, 0)
        try {
            onTouchEvent(ev)
        } finally {
            ev.recycle()
        }
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        val x = event.x
        val y = event.y
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                clearGoals()
                pendingAppPid = -1
                downX = x
                val h = hitAt(x, y)
                downHit = h
                if (h != null) {
                    pressGoal[h.key] = 1f
                    when (h.kind) {
                        K_MASTER_SLIDER -> beginDrag(1, -1, AppState.masterVolume, x)
                        K_BRIGHT_SLIDER -> beginDrag(2, -1, AppState.tabletBrightness, x)
                        K_APP_SLIDER -> pendingAppPid = h.pid // tap = mute, horizontal drag = volume
                    }
                }
                startAnim()
                invalidate()
                return true
            }
            MotionEvent.ACTION_MOVE -> {
                if (dragKind != 0) {
                    updateDrag(x, false)
                    invalidate()
                    return true
                }
                if (pendingAppPid >= 0 && abs(x - downX) > 16f * (width / 2560f)) {
                    val pid = pendingAppPid
                    pendingAppPid = -1
                    val app = (PcTelemetryStore.latest?.mixer ?: emptyList()).firstOrNull { it.pid == pid }
                    if (app != null) beginDrag(3, app.pid, app.vol, x)
                    invalidate()
                    return true
                }
                val d = downHit ?: return true
                val h = hitAt(x, y)
                val same = sameHit(h, d)
                pressGoal[d.key] = if (same) 1f else 0f
                startAnim()
                invalidate()
                return true
            }
            MotionEvent.ACTION_UP -> {
                if (dragKind != 0) {
                    updateDrag(x, false)
                    endDragInternal(true)
                    downHit = null
                    pendingAppPid = -1
                    clearGoals()
                    startAnim()
                    invalidate()
                    return true
                }
                val d = downHit
                downHit = null
                clearGoals()
                val h = hitAt(x, y)
                if (pendingAppPid >= 0) {
                    if (d != null && d.kind == K_APP_SLIDER && sameHit(h, d)) toggleAppMute(d.pid)
                    pendingAppPid = -1
                } else if (d != null && sameHit(h, d)) {
                    fire(h!!)
                }
                startAnim()
                invalidate()
                return true
            }
            MotionEvent.ACTION_CANCEL -> {
                downHit = null
                pendingAppPid = -1
                endDragInternal(false)
                clearGoals()
                startAnim()
                invalidate()
                return true
            }
        }
        return true
    }

    private fun toggleAppMute(pid: Int) {
        val app = (PcTelemetryStore.latest?.mixer ?: emptyList()).firstOrNull { it.pid == pid } ?: return
        val next = !app.muted
        PcTelemetryStore.patchMixer(app.pid, muted = next)
        listener?.onDeck("App mute", "set_app_mute", "{\"pid\":${app.pid},\"muted\":$next}")
    }

    private fun beginDrag(kind: Int, pid: Int, initial: Int, x: Float) {
        dragKind = kind
        dragPid = pid
        dragVal = initial
        updateDrag(x, true)
    }

    private fun sliderValue(track: RectF, x: Float): Int {
        if (track.width() <= 1f) return 0
        return (((x - track.left) / track.width()).coerceIn(0f, 1f) * 100f).roundToInt().coerceIn(0, 100)
    }

    private fun updateDrag(x: Float, force: Boolean) {
        val now = SystemClock.uptimeMillis()
        when (dragKind) {
            1 -> {
                val v = sliderValue(masterTrack, x)
                if (v != dragVal) {
                    dragVal = v
                    AppState.masterVolume = v
                    invalidate()
                }
                sendMaster(v, force)
            }
            2 -> {
                val v = sliderValue(brightTrack, x).coerceIn(5, 100)
                if (v != dragVal) {
                    dragVal = v
                    AppState.tabletBrightness = v
                    invalidate()
                }
                if (force || now - lastBrightMs >= 30) {
                    lastBrightMs = now
                    listener?.onDeckBrightness(v)
                }
            }
            3 -> {
                val track = appTracks[dragPid] ?: return
                val v = sliderValue(track, x)
                if (v != dragVal) {
                    dragVal = v
                    invalidate()
                }
                sendApp(dragPid, v, force)
            }
        }
    }

    private fun sendMaster(v: Int, force: Boolean) {
        val now = SystemClock.uptimeMillis()
        if (!force && now - lastRpcMs < 45) return
        if (v == lastSentMaster && now - lastSentMasterMs < 350) return
        lastRpcMs = now
        lastSentMaster = v
        lastSentMasterMs = now
        listener?.onDeck("Master volume", "set_volume", "{\"level\":$v}")
    }

    private fun sendApp(pid: Int, v: Int, force: Boolean) {
        val now = SystemClock.uptimeMillis()
        if (!force && now - lastRpcMs < 45) return
        if (pid == lastSentAppPid && v == lastSentAppVal && now - lastSentAppMs < 350) return
        lastRpcMs = now
        lastSentAppPid = pid
        lastSentAppVal = v
        lastSentAppMs = now
        listener?.onDeck("App volume", "set_app_volume", "{\"pid\":$pid,\"level\":$v}")
    }

    private fun endDragInternal(sendFinal: Boolean) {
        if (dragKind == 0) return
        if (sendFinal) {
            when (dragKind) {
                1 -> sendMaster(dragVal, true)
                2 -> listener?.onDeckBrightness(dragVal)
                3 -> if (dragPid >= 0) {
                    PcTelemetryStore.patchMixer(dragPid, vol = dragVal)
                    appOverridePid = dragPid
                    appOverrideVal = dragVal
                    appOverrideUntil = SystemClock.uptimeMillis() + 1600
                    sendApp(dragPid, dragVal, true)
                }
            }
        }
        dragKind = 0
        dragPid = -1
    }

    private fun fire(h: Hit) {
        when (h.kind) {
            K_TAB -> listener?.onModeTab(h.mode)
            K_BTN -> listener?.onDeck(h.label.ifEmpty { h.op }, h.op, h.args)
            K_MASTER_MUTE -> {
                val next = !AppState.masterMuted
                AppState.masterMuted = next
                listener?.onDeck("Master mute", "set_mute", "{\"muted\":$next}")
            }
        }
    }

    companion object {
        private const val K_TAB = 0
        private const val K_BTN = 1
        private const val K_MASTER_SLIDER = 2
        private const val K_BRIGHT_SLIDER = 3
        private const val K_APP_SLIDER = 4
        private const val K_MASTER_MUTE = 5
    }
}
