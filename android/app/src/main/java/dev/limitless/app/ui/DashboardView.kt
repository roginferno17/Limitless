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
        fun onDeck(label: String, op: String, argsJson: String, destructive: Boolean)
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
        val destructive: Boolean = false, val mode: Int = -1
    )

    private val hits = ArrayList<Hit>()
    private var downHit: Hit? = null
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

    // track geometry captured while drawing the Deck
    private val masterTrack = RectF()
    private val brightTrack = RectF()
    private val appTracks = HashMap<Int, RectF>()
    private val muteMasterRect = RectF()
    private val speakerRowRect = RectF()
    private val lockRowRect = RectF()
    private val immRowRect = RectF()
    private val teleportRect = RectF()
    private val mediaRects = HashMap<String, RectF>()
    private val railRects = HashMap<String, RectF>()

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
        lastResultAt = SystemElapsed()
        invalidate()
    }

    private fun SystemElapsed(): Long = SystemClock.uptimeMillis()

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

    private fun statCell(c: Canvas, x: Float, y: Float, label: String, value: String, u: Float, valueSize: Float = 30f, color: Int = Palette.TEXT) {
        Art.text(c, label, x, y, 14.5f * u, Palette.TEXT_FAINT, Fonts.mono, spacing = 0.14f)
        Art.text(c, value, x, y + valueSize * 1.16f * u, valueSize * u, if (value == "N/A") Palette.TEXT_FAINT else color, Fonts.medium, spacing = -0.01f)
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
        RailTool("full", "FULL", Icons.IMMERSIVE, "immersive", "{}", AppState.immersive),
        RailTool("spkr", "SPKR", Icons.SPEAKER, "audio_to_tablet", "{}", AppState.audioToTablet),
        RailTool("cam", "CAM", Icons.CAMERA, "camera_override", "{}", AppState.cameraOverride)
    )

    private fun drawDeck(c: Canvas, u: Float) {
        val w = width.toFloat()
        val m = 76f * u
        val pc = PcTelemetryStore.latest
        sampleHistory(pc)
        appTracks.clear()
        mediaRects.clear()
        railRects.clear()

        // outer frame
        val frame = RectF(m, 148f * u, w - m, 1488f * u)
        Art.inset(c, frame, 46f * u, u, 0xFF100C0F.toInt(), Palette.LINE)
        c.save()
        val fclip = Path()
        fclip.addRoundRect(frame, 46f * u, 46f * u, Path.Direction.CW)
        c.clipPath(fclip)
        Art.fill.shader = RadialGradient(
            frame.left + frame.width() * 0.82f, frame.top, frame.width() * 0.55f,
            intArrayOf(0x2A54091B.toInt(), 0x00000000), floatArrayOf(0f, 1f), Shader.TileMode.CLAMP
        )
        Art.fill.alpha = 255
        c.drawRect(frame, Art.fill)
        Art.fill.shader = null
        c.restore()

        val pad = 26f * u
        val innerTop = frame.top + pad
        val innerBottom = frame.bottom - pad
        val rail = RectF(frame.left + pad, innerTop, frame.left + pad + 164f * u, innerBottom)
        Art.inset(c, rail, 36f * u, u, 0xFF191217.toInt(), Palette.LINE_SOFT)
        drawDeckRail(c, rail, u)

        val mainL = rail.right + 24f * u
        val mainR = frame.right - pad
        val gap = 22f * u
        val rightW = 780f * u
        val rightX = mainR - rightW
        val centerW = rightX - gap - mainL

        // center hero
        val hero = RectF(mainL, innerTop, mainL + centerW, innerTop + 610f * u)
        drawDeckHero(c, hero, u, pc)

        // center bottom: per-app mixer
        val mixerR = RectF(mainL, hero.bottom + gap, mainL + centerW, innerBottom)
        drawDeckMixer(c, mixerR, u)

        // right column
        val topPill = RectF(rightX, innerTop, mainR, innerTop + 72f * u)
        drawDeckLinkPill(c, topPill, u)
        val masterR = RectF(rightX, topPill.bottom + gap, mainR, topPill.bottom + gap + 330f * u)
        drawDeckMaster(c, masterR, u)
        val displayR = RectF(rightX, masterR.bottom + gap, mainR, masterR.bottom + gap + 330f * u)
        drawDeckDisplay(c, displayR, u)
        val tabletR = RectF(rightX, displayR.bottom + gap, mainR, innerBottom)
        drawDeckTablet(c, tabletR, u)
    }

    private fun drawDeckRail(c: Canvas, rail: RectF, u: Float) {
        val cx = rail.centerX()
        // top brand button (reference light circle + spark)
        val topCy = rail.top + 62f * u
        Art.fill.shader = null
        Art.fill.alpha = 255
        Art.fill.color = 0xFF000000.toInt()
        c.drawCircle(cx, topCy + 4f * u, 42f * u, Art.fill)
        Art.fill.color = Palette.TEXT
        c.drawCircle(cx, topCy, 42f * u, Art.fill)
        Icons.draw(c, Icons.SPARK, cx, topCy, 34f * u, Palette.BURGUNDY, 2.0f * u)
        Art.hr(c, rail.left + 26f * u, rail.right - 26f * u, rail.top + 122f * u, Palette.LINE_SOFT, 1.2f * u)

        val tools = railTools()
        val startY = rail.top + 190f * u
        val step = 140f * u
        for ((i, tool) in tools.withIndex()) {
            val cy = startY + i * step
            val box = RectF(cx - 42f * u, cy - 42f * u, cx + 42f * u, cy + 42f * u)
            val key = "rail:${tool.key}"
            val p = pOf(key)
            railRects[tool.key] = RectF(cx - 64f * u, cy - 56f * u, cx + 64f * u, cy + 68f * u)
            hits.add(Hit(K_BTN, key, railRects[tool.key]!!, op = tool.op, args = tool.args, label = tool.key))
            c.save()
            val sc = 1f - 0.05f * p
            c.scale(sc, sc, cx, cy)
            if (tool.active) {
                Art.fill.shader = LinearGradient(box.left, box.top, box.right, box.bottom,
                    intArrayOf(Palette.ACCENT, Palette.ACCENT_DARK, Palette.BURGUNDY), floatArrayOf(0f, 0.5f, 1f), Shader.TileMode.CLAMP)
                Art.fill.alpha = 255
                c.drawRoundRect(box, 27f * u, 27f * u, Art.fill)
                Art.fill.shader = null
                Art.stroke.color = 0x66FFFFFF
            } else {
                Art.fill.shader = null
                Art.fill.alpha = 255
                Art.fill.color = if (p > 0.05f) 0xFF33222B.toInt() else 0xFF211820.toInt()
                c.drawRoundRect(box, 27f * u, 27f * u, Art.fill)
                Art.stroke.color = if (p > 0.05f) 0x44FFFFFF else Palette.LINE_SOFT
            }
            Art.stroke.pathEffect = null
            Art.stroke.strokeWidth = 1.2f * u
            c.drawRoundRect(box, 27f * u, 27f * u, Art.stroke)
            Icons.draw(c, tool.icon, cx, cy, 36f * u, if (tool.active) Palette.ON_GRADIENT else if (p > 0.05f) Palette.TEXT else Palette.TEXT_DIM, 2.2f * u)
            c.restore()
            Art.textC(c, tool.label, cx, cy + 60f * u, 12.5f * u, if (tool.active) Palette.TEXT else Palette.TEXT_DIM, Fonts.monoMedium, Paint.Align.CENTER, 0.1f)
        }
        // bottom circular display-mode button
        val botCy = rail.bottom - 74f * u
        val bp = pOf("rail:display")
        val brect = RectF(cx - 52f * u, botCy - 52f * u, cx + 52f * u, rail.bottom - 4f * u)
        railRects["display"] = brect
        hits.add(Hit(K_TAB, "rail:display", brect, mode = 0))
        c.save()
        val bsc = 1f - 0.06f * bp
        c.scale(bsc, bsc, cx, botCy)
        Art.fill.shader = null
        Art.fill.alpha = 255
        Art.fill.color = if (bp > 0.05f) 0xFF33222B.toInt() else 0xFF211820.toInt()
        c.drawCircle(cx, botCy, 38f * u, Art.fill)
        Art.stroke.pathEffect = null
        Art.stroke.color = Palette.LINE
        Art.stroke.strokeWidth = 1.2f * u
        c.drawCircle(cx, botCy, 38f * u, Art.stroke)
        Icons.draw(c, Icons.MONITOR, cx, botCy, 32f * u, Palette.TEXT_DIM, 2.1f * u)
        c.restore()
        Art.textC(c, "DISPLAY", cx, rail.bottom - 22f * u, 11.5f * u, Palette.TEXT_FAINT, Fonts.mono, Paint.Align.CENTER, 0.1f)
    }

    private fun drawDeckHero(c: Canvas, r: RectF, u: Float, pc: PcTelemetry?) {
        Art.gradientPanel(c, r, 40f * u, u)
        // watermark infinity ring
        c.save()
        val clip = Path()
        clip.addRoundRect(r, 40f * u, 40f * u, Path.Direction.CW)
        c.clipPath(clip)
        Art.mark(c, r.right - 390f * u, r.top + 96f * u, 320f * u, 0x18FFFFFF, 9f * u)
        Art.fill.shader = RadialGradient(
            r.right - 80f * u, r.top + 60f * u, r.width() * 0.5f,
            intArrayOf(0x22FF7A92, 0x00000000), floatArrayOf(0f, 1f), Shader.TileMode.CLAMP
        )
        Art.fill.alpha = 255
        c.drawRect(r, Art.fill)
        Art.fill.shader = null
        c.restore()

        val x = r.left + 48f * u
        val right = r.right - 48f * u
        val top = r.top + 44f * u
        val live = AppState.controlConnected
        Art.dot(c, x + 5f * u, top + 8f * u, 4.8f * u, if (live) Palette.PINK else Palette.ON_GRADIENT_FAINT)
        Art.text(c, "ACTIVE WINDOW  /  PC", x + 22f * u, top + 15f * u, 16f * u, Palette.ON_GRADIENT_DIM, Fonts.monoMedium, spacing = 0.16f)
        val status = if (live) "LINKED" else "STANDBY"
        val sw = Art.measure(status, 14f * u, Fonts.monoMedium, 0.12f)
        Art.text(c, status, right, top + 15f * u, 14f * u, if (live) Palette.ON_GRADIENT else Palette.ON_GRADIENT_FAINT, Fonts.monoMedium, Paint.Align.RIGHT, 0.12f)
        Art.dot(c, right - sw - 16f * u, top + 10f * u, 4.2f * u, if (live) Palette.PINK else Palette.ON_GRADIENT_FAINT)

        val app = pc?.activeApp
        val appTxt = app ?: "NO ACTIVE WINDOW"
        Art.text(c, Art.fit(appTxt, 62f * u, Fonts.semi, -0.02f, right - x), x - 3f * u, r.top + 186f * u, 62f * u, if (app != null) Palette.ON_GRADIENT else Palette.ON_GRADIENT_FAINT, Fonts.semi, spacing = -0.02f)
        Art.text(c, "FOCUSED FOREGROUND APP  ·  READY TO TELEPORT", x, r.top + 228f * u, 14.5f * u, Palette.ON_GRADIENT_DIM, Fonts.mono, spacing = 0.12f)

        // primary teleport CTA + hotkey hint
        teleportRect.set(x, r.top + 286f * u, x + 438f * u, r.top + 286f * u + 84f * u)
        hits.add(Hit(K_BTN, "teleport", RectF(teleportRect), op = "window_teleport", args = "{}", label = "Window Teleport"))
        val tp = pOf("teleport")
        c.save()
        val tsc = 1f - 0.025f * tp
        c.scale(tsc, tsc, teleportRect.centerX(), teleportRect.centerY())
        Art.fill.shader = null
        Art.fill.alpha = 255
        Art.fill.color = 0x55000000.toInt()
        c.drawRoundRect(RectF(teleportRect.left + 1f * u, teleportRect.top + 6f * u, teleportRect.right - 1f * u, teleportRect.bottom + 6f * u), 42f * u, 42f * u, Art.fill)
        Art.fill.color = if (tp > 0.05f) 0xFFF2E6EA.toInt() else Palette.TEXT
        c.drawRoundRect(teleportRect, 42f * u, 42f * u, Art.fill)
        Icons.draw(c, Icons.TELEPORT, teleportRect.left + 50f * u, teleportRect.centerY(), 32f * u, 0xFF171013.toInt(), 2.3f * u)
        Art.textC(c, "WINDOW TELEPORT", teleportRect.left + 82f * u, teleportRect.centerY(), 21f * u, 0xFF171013.toInt(), Fonts.semi, spacing = 0.02f)
        c.restore()
        // hotkey hint pill right of CTA
        val key = AppState.teleportKey.uppercase(Locale.US)
        val hintR = RectF(teleportRect.right + 22f * u, teleportRect.top + 10f * u, min(right, teleportRect.right + 22f * u + 268f * u), teleportRect.bottom - 10f * u)
        Art.inset(c, hintR, 32f * u, u, 0x33000000, 0x33FFFFFF)
        Icons.draw(c, Icons.SPARK, hintR.left + 26f * u, hintR.centerY(), 18f * u, Palette.PINK, 2f * u)
        Art.textC(c, Art.fit(key, 14f * u, Fonts.monoMedium, 0.08f, hintR.width() - 62f * u), hintR.left + 46f * u, hintR.centerY() - 8f * u, 14f * u, Palette.ON_GRADIENT, Fonts.monoMedium, spacing = 0.08f)
        Art.textC(c, "GLOBAL HOTKEY", hintR.left + 46f * u, hintR.centerY() + 12f * u, 10.5f * u, Palette.ON_GRADIENT_FAINT, Fonts.mono, spacing = 0.1f)

        // bottom transport bar (reference pill)
        val bar = RectF(x, r.bottom - 132f * u, right, r.bottom - 40f * u)
        Art.inset(c, bar, 46f * u, u, 0x55000000, 0x2EFFFFFF)
        val cy = bar.centerY()
        val playCy = cy
        val playCx = bar.left + 48f * u
        mediaRects["playpause"] = RectF(playCx - 38f * u, playCy - 38f * u, playCx + 38f * u, playCy + 38f * u)
        hits.add(Hit(K_BTN, "media:playpause", mediaRects["playpause"]!!, op = "media", args = "{\"key\":\"playpause\"}", label = "Play / Pause"))
        val pp = pOf("media:playpause")
        c.save()
        c.scale(1f - 0.06f * pp, 1f - 0.06f * pp, playCx, playCy)
        Art.fill.shader = null
        Art.fill.alpha = 255
        Art.fill.color = Palette.TEXT
        c.drawCircle(playCx, playCy, 31f * u, Art.fill)
        Icons.draw(c, Icons.PAUSE, playCx, playCy, 26f * u, 0xFF171013.toInt(), 2.4f * u)
        c.restore()
        val prevCx = bar.left + 114f * u
        val nextCx = bar.left + 172f * u
        for ((keyM, cxM, icon) in listOf(Triple("prev", prevCx, Icons.PREV), Triple("next", nextCx, Icons.NEXT))) {
            val rr = RectF(cxM - 28f * u, cy - 28f * u, cxM + 28f * u, cy + 28f * u)
            mediaRects[keyM] = rr
            hits.add(Hit(K_BTN, "media:$keyM", rr, op = "media", args = "{\"key\":\"$keyM\"}", label = keyM))
            val pm = pOf("media:$keyM")
            c.save()
            c.scale(1f - 0.06f * pm, 1f - 0.06f * pm, cxM, cy)
            Art.fill.shader = null
            Art.fill.alpha = 255
            Art.fill.color = if (pm > 0.05f) 0x44FFFFFF else 0x22FFFFFF
            c.drawCircle(cxM, cy, 24f * u, Art.fill)
            Icons.draw(c, icon, cxM, cy, 20f * u, Palette.ON_GRADIENT, 2.0f * u)
            c.restore()
        }
        // stream status + health bar
        val sx = bar.left + 226f * u
        val sr = bar.right - 34f * u
        val fps = pc?.sendFps
        val lat = pc?.streamLatencyMs
        val liveStream = pc?.streamLive == true
        val label = when {
            liveStream && fps != null -> String.format(Locale.US, "STREAM  %.1f FPS  ·  %.1f MS  ·  %s", fps, lat ?: 0.0, pc.encoder ?: "N/A")
            else -> "STREAM IDLE  ·  NO ACTIVE CAPTURE"
        }
        Art.textC(c, label, sx, cy - 14f * u, 12.5f * u, Palette.ON_GRADIENT_DIM, Fonts.mono, spacing = 0.06f)
        val target = (pc?.targetFps ?: AppState.hostRefreshHz).coerceAtLeast(1)
        drawBar(c, RectF(sx, cy + 8f * u, sr, cy + 15f * u), if (liveStream && fps != null) (fps / target).toFloat().coerceIn(0f, 1f) else null, u, Palette.PINK)
    }

    private fun drawDeckMixer(c: Canvas, r: RectF, u: Float) {
        Art.panel(c, r, 36f * u, u)
        val x = r.left + 34f * u
        val right = r.right - 34f * u
        val top = r.top + 32f * u
        Art.text(c, "APP AUDIO MIXER", x, top + 16f * u, 17f * u, Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.16f)
        val apps = PcTelemetryStore.latest?.mixer ?: emptyList()
        val note = if (apps.size > 6) "PER-APP  ·  +${apps.size - 6} MORE" else "PER-APP  ·  WINDOWS SESSIONS"
        Art.text(c, note, right, top + 16f * u, 12.5f * u, Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.1f)
        val gridTop = top + 46f * u
        val gridBottom = r.bottom - 24f * u
        if (apps.isEmpty()) {
            Art.inset(c, RectF(x, gridTop, right, gridBottom), 24f * u, u, 0xFF1A1216.toInt(), Palette.LINE_SOFT)
            Icons.draw(c, Icons.MIXER, r.centerX(), (gridTop + gridBottom) / 2f - 26f * u, 46f * u, Palette.TEXT_FAINT, 2.2f * u)
            Art.textC(c, "NO ACTIVE AUDIO APPS", r.centerX(), (gridTop + gridBottom) / 2f + 26f * u, 19f * u, Palette.TEXT_DIM, Fonts.monoMedium, Paint.Align.CENTER, 0.14f)
            Art.textC(c, "PLAY AUDIO ON THE PC AND ITS SESSION APPEARS HERE", r.centerX(), (gridTop + gridBottom) / 2f + 54f * u, 12f * u, Palette.TEXT_FAINT, Fonts.mono, Paint.Align.CENTER, 0.1f)
            return
        }
        val gapX = 16f * u
        val gapY = 14f * u
        val cellW = (right - x - gapX) / 2f
        val rows = 3
        val cellH = (gridBottom - gridTop - gapY * (rows - 1)) / rows
        val now = SystemClock.uptimeMillis()
        for ((idx, app) in apps.take(6).withIndex()) {
            val col = idx % 2
            val row = idx / 2
            val cell = RectF(x + col * (cellW + gapX), gridTop + row * (cellH + gapY), x + col * (cellW + gapX) + cellW, gridTop + row * (cellH + gapY) + cellH)
            Art.inset(c, cell, 24f * u, u, 0xFF191216.toInt(), Palette.LINE_SOFT)
            drawAppIcon(c, cell.left + 46f * u, cell.top + 46f * u, 44f * u, app, u)
            val nameMax = cell.width() - 86f * u - 144f * u
            Art.textC(c, Art.fit(app.name, 20f * u, Fonts.medium, 0f, nameMax), cell.left + 84f * u, cell.top + 38f * u, 20f * u, Palette.TEXT, Fonts.medium)
            val sub = if (app.active) "ACTIVE SESSION" else "IDLE SESSION"
            Art.textC(c, sub, cell.left + 84f * u, cell.top + 64f * u, 11.5f * u, if (app.active) Palette.PINK else Palette.TEXT_FAINT, Fonts.mono, spacing = 0.1f)
            val vol = when {
                dragKind == 3 && dragPid == app.pid -> dragVal
                appOverridePid == app.pid && now < appOverrideUntil -> appOverrideVal
                else -> app.vol
            }
            Art.textC(c, "$vol%", cell.right - 86f * u, cell.top + 44f * u, 23f * u, if (app.muted) Palette.TEXT_FAINT else Palette.TEXT, Fonts.semi, Paint.Align.RIGHT, -0.01f)
            // mute button
            val mcx = cell.right - 42f * u
            val mcy = cell.top + 44f * u
            val mr = 21f * u
            val mkey = "appmute:${app.pid}"
            val mrect = RectF(mcx - mr - 5f * u, mcy - mr - 5f * u, mcx + mr + 5f * u, mcy + mr + 5f * u)
            hits.add(Hit(K_APP_MUTE, mkey, mrect, pid = app.pid))
            val mh = pOf(mkey) > 0.05f
            if (app.muted) {
                Art.fill.shader = LinearGradient(mcx - mr, mcy - mr, mcx + mr, mcy + mr, intArrayOf(Palette.ACCENT, Palette.BURGUNDY), floatArrayOf(0f, 1f), Shader.TileMode.CLAMP)
                Art.fill.alpha = 255
                c.drawCircle(mcx, mcy, mr, Art.fill)
                Art.fill.shader = null
            } else {
                Art.fill.shader = null
                Art.fill.alpha = 255
                Art.fill.color = if (mh) 0xFF36242C.toInt() else 0xFF251A20.toInt()
                c.drawCircle(mcx, mcy, mr, Art.fill)
                Art.stroke.pathEffect = null
                Art.stroke.color = Palette.LINE_SOFT
                Art.stroke.strokeWidth = 1.1f * u
                c.drawCircle(mcx, mcy, mr, Art.stroke)
            }
            Icons.draw(c, if (app.muted) Icons.MUTE else Icons.VOLUME, mcx, mcy, 22f * u, Palette.TEXT, 2.0f * u)
            // slider
            val track = RectF(cell.left + 42f * u, cell.top + 128f * u, cell.right - 42f * u, cell.top + 140f * u)
            appTracks[app.pid] = track
            val hitRect = RectF(cell.left + 30f * u, cell.top + 104f * u, cell.right - 30f * u, cell.bottom - 8f * u)
            hits.add(Hit(K_APP_SLIDER, "app:${app.pid}", hitRect, pid = app.pid))
            Art.slider(c, track, vol / 100f, u, active = true, dim = app.muted)
        }
    }

    private fun drawDeckLinkPill(c: Canvas, r: RectF, u: Float) {
        Art.inset(c, r, 36f * u, u, 0xFF171114.toInt(), Palette.LINE_SOFT)
        val cy = r.centerY()
        Art.mark(c, r.left + 28f * u, cy - 10f * u, 20f * u, Palette.ACCENT_BRIGHT, 2.2f * u)
        Art.textC(c, "CONTROL DECK", r.left + 58f * u, cy, 14f * u, Palette.TEXT, Fonts.monoMedium, spacing = 0.12f)
        val live = AppState.controlConnected
        val status = if (live) "PC LINK LIVE" else "PC LINK STANDBY"
        Art.textC(c, status, r.right - 30f * u, cy, 12.5f * u, if (live) Palette.TEXT_DIM else Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.1f)
        val sw = Art.measure(status, 12.5f * u, Fonts.mono, 0.1f)
        Art.dot(c, r.right - 30f * u - sw - 14f * u, cy, 4f * u, if (live) Palette.ACCENT_BRIGHT else Palette.TEXT_FAINT)
    }

    private fun drawDeckMaster(c: Canvas, r: RectF, u: Float) {
        Art.panel(c, r, 34f * u, u)
        val x = r.left + 38f * u
        val right = r.right - 38f * u
        val top = r.top + 34f * u
        Art.text(c, "MASTER AUDIO", x, top + 16f * u, 16f * u, Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.16f)
        Art.text(c, "WINDOWS ENDPOINT", right, top + 16f * u, 12f * u, Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.1f)
        val known = AppState.masterKnown || dragKind == 1
        val vol = if (dragKind == 1) dragVal else AppState.masterVolume
        val muted = AppState.masterMuted
        Art.text(c, if (known) "$vol%" else "--%", x - 4f * u, r.top + 156f * u, 84f * u, if (muted) Palette.TEXT_DIM else Palette.TEXT, Fonts.semi, spacing = -0.025f)
        val mcx = r.right - 78f * u
        val mcy = r.top + 122f * u
        val mr = 37f * u
        muteMasterRect.set(mcx - mr - 6f * u, mcy - mr - 6f * u, mcx + mr + 6f * u, mcy + mr + 6f * u)
        hits.add(Hit(K_MASTER_MUTE, "mute_master", RectF(muteMasterRect)))
        val mh = pOf("mute_master") > 0.05f
        if (muted) {
            Art.fill.shader = LinearGradient(mcx - mr, mcy - mr, mcx + mr, mcy + mr, intArrayOf(Palette.ACCENT, Palette.ACCENT_DARK, Palette.BURGUNDY), floatArrayOf(0f, 0.55f, 1f), Shader.TileMode.CLAMP)
            Art.fill.alpha = 255
            c.drawCircle(mcx, mcy, mr, Art.fill)
            Art.fill.shader = null
        } else {
            Art.fill.shader = null
            Art.fill.alpha = 255
            Art.fill.color = if (mh) 0xFF37252D.toInt() else 0xFF211820.toInt()
            c.drawCircle(mcx, mcy, mr, Art.fill)
            Art.stroke.pathEffect = null
            Art.stroke.color = Palette.LINE
            Art.stroke.strokeWidth = 1.2f * u
            c.drawCircle(mcx, mcy, mr, Art.stroke)
        }
        Icons.draw(c, if (muted) Icons.MUTE else Icons.VOLUME, mcx, mcy, 34f * u, Palette.TEXT, 2.2f * u)
        masterTrack.set(x, r.top + 190f * u, right, r.top + 206f * u)
        hits.add(Hit(K_MASTER_SLIDER, "master", RectF(x - 10f * u, r.top + 166f * u, right + 10f * u, r.top + 236f * u)))
        Art.slider(c, masterTrack, if (known) vol / 100f else 0f, u, active = true, dim = muted)

        speakerRowRect.set(x, r.top + 246f * u, right, r.top + 300f * u)
        hits.add(Hit(K_BTN, "speaker", RectF(speakerRowRect), op = "audio_to_tablet", args = "{}", label = "Speaker override"))
        val sp = pOf("speaker")
        Art.inset(c, speakerRowRect, 25f * u, u, if (AppState.audioToTablet) 0xFF3A0D1B.toInt() else 0xFF1A1216.toInt(), if (AppState.audioToTablet) 0x55FF2D5A else Palette.LINE_SOFT)
        Icons.draw(c, Icons.SPEAKER, speakerRowRect.left + 34f * u, speakerRowRect.centerY(), 24f * u, if (AppState.audioToTablet) Palette.PINK else Palette.TEXT_DIM, 2.0f * u)
        Art.textC(c, "SPEAKER OVERRIDE", speakerRowRect.left + 58f * u, speakerRowRect.centerY() - 8f * u, 14f * u, Palette.TEXT, Fonts.monoMedium, spacing = 0.1f)
        Art.textC(c, if (AppState.audioToTablet) "PC AUDIO -> TABLET SPEAKERS" else "TABLET AUDIO ROUTE OFF", speakerRowRect.left + 58f * u, speakerRowRect.centerY() + 12f * u, 10.5f * u, Palette.TEXT_FAINT, Fonts.mono, spacing = 0.08f)
        val sw = RectF(speakerRowRect.right - 88f * u, speakerRowRect.centerY() - 17f * u, speakerRowRect.right - 22f * u, speakerRowRect.centerY() + 17f * u)
        c.save()
        c.scale(1f - 0.04f * sp, 1f - 0.04f * sp, sw.centerX(), sw.centerY())
        Art.switch(c, sw, AppState.audioToTablet, u)
        c.restore()
    }

    private fun drawDeckDisplay(c: Canvas, r: RectF, u: Float) {
        Art.panel(c, r, 34f * u, u)
        val x = r.left + 38f * u
        val right = r.right - 38f * u
        val top = r.top + 34f * u
        Art.text(c, "DISPLAY", x, top + 16f * u, 16f * u, Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.16f)
        Art.text(c, "PC CONTROLS", right, top + 16f * u, 12f * u, Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.1f)

        lockRowRect.set(x, r.top + 76f * u, right, r.top + 182f * u)
        hits.add(Hit(K_BTN, "lock", RectF(lockRowRect), op = "display_lock", args = "{}", label = "Display lock"))
        drawDeckToggleRow(c, lockRowRect, u, Icons.CURSOR_LOCK, "DISPLAY LOCK",
            if (AppState.displayLockActive) "LOCKED TO ${AppState.displayLockTarget.ifEmpty { "TABLET" }.uppercase(Locale.US)}" else "LOCK CURSOR TO TABLET",
            AppState.displayLockActive, pOf("lock"))

        immRowRect.set(x, r.top + 196f * u, right, r.top + 302f * u)
        hits.add(Hit(K_BTN, "imm", RectF(immRowRect), op = "immersive", args = "{}", label = "Immersive mode"))
        drawDeckToggleRow(c, immRowRect, u, Icons.IMMERSIVE, "IMMERSIVE MODE",
            if (AppState.immersive) "SECONDARY TASKBAR HIDDEN" else "HIDE SECONDARY TASKBAR",
            AppState.immersive, pOf("imm"))
    }

    private fun drawDeckToggleRow(c: Canvas, r: RectF, u: Float, icon: Int, title: String, sub: String, on: Boolean, p: Float) {
        Art.inset(c, r, 25f * u, u, if (on) 0xFF3A0D1B.toInt() else 0xFF1A1216.toInt(), if (on) 0x55FF2D5A else Palette.LINE_SOFT)
        val cy = r.centerY()
        Icons.draw(c, icon, r.left + 40f * u, cy, 30f * u, if (on) Palette.PINK else Palette.TEXT_DIM, 2.1f * u)
        Art.textC(c, title, r.left + 72f * u, cy - 12f * u, 17f * u, Palette.TEXT, Fonts.monoMedium, spacing = 0.08f)
        Art.textC(c, Art.fit(sub, 11.5f * u, Fonts.mono, 0.08f, r.width() - 72f * u - 104f * u), r.left + 72f * u, cy + 14f * u, 11.5f * u, if (on) Palette.PINK else Palette.TEXT_FAINT, Fonts.mono, spacing = 0.08f)
        val sw = RectF(r.right - 88f * u, cy - 17f * u, r.right - 22f * u, cy + 17f * u)
        c.save()
        c.scale(1f - 0.04f * p, 1f - 0.04f * p, sw.centerX(), sw.centerY())
        Art.switch(c, sw, on, u)
        c.restore()
    }

    private fun drawDeckTablet(c: Canvas, r: RectF, u: Float) {
        Art.panel(c, r, 34f * u, u)
        val x = r.left + 38f * u
        val right = r.right - 38f * u
        val top = r.top + 34f * u
        Art.text(c, "TABLET", x, top + 16f * u, 16f * u, Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.16f)
        Art.text(c, "PANEL", right, top + 16f * u, 12f * u, Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.1f)

        val bright = if (dragKind == 2) dragVal else AppState.tabletBrightness
        Icons.draw(c, Icons.BRIGHTNESS, x + 14f * u, r.top + 108f * u, 28f * u, Palette.TEXT_DIM, 2.0f * u)
        Art.text(c, "$bright%", x + 38f * u, r.top + 124f * u, 70f * u, Palette.TEXT, Fonts.semi, spacing = -0.02f)
        val pct = AppState.tabletBatteryPct
        Art.text(c, if (pct >= 0) "$pct%" else "N/A", right, r.top + 102f * u, 36f * u, if (pct >= 0) Palette.TEXT else Palette.TEXT_FAINT, Fonts.semi, Paint.Align.RIGHT, -0.01f)
        val batSub = if (pct < 0) "BATTERY" else if (AppState.tabletCharging) "BATTERY  ·  CHARGING" else "BATTERY  ·  ON BATTERY"
        Art.text(c, batSub, right, r.top + 130f * u, 11.5f * u, if (AppState.tabletCharging) Palette.PINK else Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.1f)
        brightTrack.set(x, r.top + 162f * u, right, r.top + 178f * u)
        hits.add(Hit(K_BRIGHT_SLIDER, "brightness", RectF(x - 10f * u, r.top + 140f * u, right + 10f * u, r.top + 208f * u)))
        Art.slider(c, brightTrack, bright / 100f, u, active = true, dim = false)
        Art.hr(c, x, right, r.top + 220f * u, Palette.LINE_SOFT, 1.2f * u)

        val temp = if (AppState.tabletTempC > 0f) String.format(Locale.US, "%.1f\u00B0C", AppState.tabletTempC) else "N/A"
        val curUa = AppState.tabletCurrentUa
        val curStr = if (curUa != 0) String.format(Locale.US, "%.2f A", abs(curUa) / 1_000_000.0) else "N/A"
        val rows = listOf(
            "TEMPERATURE" to temp,
            "CURRENT" to curStr,
            "PANEL" to String.format(Locale.US, "%d HZ", AppState.refreshHz.roundToInt()),
            "STREAM" to String.format(Locale.US, "%d x %d", AppState.streamWidth, AppState.streamHeight)
        )
        val startY = r.top + 250f * u
        val rowH = (r.bottom - startY - 24f * u) / rows.size
        for ((i, row) in rows.withIndex()) {
            val y = startY + i * rowH
            if (i > 0) Art.hr(c, x, right, y - 14f * u, Palette.LINE_SOFT, 1.2f * u)
            Art.text(c, row.first, x, y + 8f * u, 12.5f * u, Palette.TEXT_FAINT, Fonts.mono, spacing = 0.14f)
            Art.text(c, row.second, right, y + 8f * u, 21f * u, if (row.second == "N/A") Palette.TEXT_FAINT else Palette.TEXT, Fonts.medium, Paint.Align.RIGHT)
        }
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

    override fun onTouchEvent(event: MotionEvent): Boolean {
        val x = event.x
        val y = event.y
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                clearGoals()
                val h = hitAt(x, y)
                downHit = h
                if (h != null) {
                    pressGoal[h.key] = 1f
                    when (h.kind) {
                        K_MASTER_SLIDER -> beginDrag(1, -1, AppState.masterVolume, x)
                        K_BRIGHT_SLIDER -> beginDrag(2, -1, AppState.tabletBrightness, x)
                        K_APP_SLIDER -> {
                            val app = (PcTelemetryStore.latest?.mixer ?: emptyList()).firstOrNull { it.pid == h.pid }
                            if (app != null) beginDrag(3, app.pid, app.vol, x)
                        }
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
                    clearGoals()
                    startAnim()
                    invalidate()
                    return true
                }
                val d = downHit
                downHit = null
                clearGoals()
                val h = hitAt(x, y)
                if (d != null && sameHit(h, d)) fire(h!!)
                startAnim()
                invalidate()
                return true
            }
            MotionEvent.ACTION_CANCEL -> {
                downHit = null
                endDragInternal(false)
                clearGoals()
                startAnim()
                invalidate()
                return true
            }
        }
        return true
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
        listener?.onDeck("Master volume", "set_volume", "{\"level\":$v}", false)
    }

    private fun sendApp(pid: Int, v: Int, force: Boolean) {
        val now = SystemClock.uptimeMillis()
        if (!force && now - lastRpcMs < 45) return
        if (pid == lastSentAppPid && v == lastSentAppVal && now - lastSentAppMs < 350) return
        lastRpcMs = now
        lastSentAppPid = pid
        lastSentAppVal = v
        lastSentAppMs = now
        listener?.onDeck("App volume", "set_app_volume", "{\"pid\":$pid,\"level\":$v}", false)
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
            K_BTN -> listener?.onDeck(h.label.ifEmpty { h.op }, h.op, h.args, h.destructive)
            K_MASTER_MUTE -> {
                val next = !AppState.masterMuted
                AppState.masterMuted = next
                listener?.onDeck("Master mute", "set_mute", "{\"muted\":$next}", false)
            }
            K_APP_MUTE -> {
                val app = (PcTelemetryStore.latest?.mixer ?: emptyList()).firstOrNull { it.pid == h.pid } ?: return
                val next = !app.muted
                PcTelemetryStore.patchMixer(app.pid, muted = next)
                listener?.onDeck("App mute", "set_app_mute", "{\"pid\":${app.pid},\"muted\":$next}", false)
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
        private const val K_APP_MUTE = 6
    }
}
