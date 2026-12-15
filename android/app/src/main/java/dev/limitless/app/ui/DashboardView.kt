package dev.limitless.app.ui

import android.content.Context
import android.graphics.Canvas
import android.graphics.DashPathEffect
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.graphics.Shader
import android.os.Handler
import android.os.Looper
import android.view.Choreographer
import android.view.MotionEvent
import android.view.View
import dev.limitless.app.core.AppState
import dev.limitless.app.core.PcTelemetry
import dev.limitless.app.core.PcTelemetryStore
import java.util.ArrayDeque
import java.util.Locale
import kotlin.math.abs

/**
 * Native Android UI for Six Eyes (mode 1), Control Deck (mode 2) and Hybrid (mode 3).
 * Rendered with hardware-accelerated Canvas using the bundled Geist family; nothing here is streamed.
 * Art direction: "Obsidian Instrument" - warm ink, paper white, one signal orange, machined double-bezel panels.
 */
class DashboardView(context: Context) : View(context) {
    interface Listener {
        fun onModeTab(mode: Int)
        fun onDeck(label: String, op: String, argsJson: String, destructive: Boolean)
    }

    var mode: Int = 1
        set(value) {
            field = value
            downTarget = null
            keyHits.clear()
            circleHits.clear()
            pressGoal.clear()
            invalidate()
        }
    var listener: Listener? = null

    private data class DeckItem(
        val label: String, val sub: String, val op: String, val args: String,
        val icon: Int, val destructive: Boolean = false
    ) {
        val key: String get() = "$op|$label|$args"
    }

    private val launchItems = listOf(
        DeckItem("Task Manager", "ACTIVE PROCESSES", "task_manager", "{}", Icons.TASK),
        DeckItem("Screenshot", "SAVE PNG TO PICTURES", "screenshot", "{}", Icons.SHOT),
        DeckItem("Explorer", "OPEN HOME FOLDER", "open_folder", "{\"path\":\"%USERPROFILE%\"}", Icons.FOLDER),
        DeckItem("YouTube", "OPEN IN BROWSER", "open_url", "{\"url\":\"https://www.youtube.com\"}", Icons.YOUTUBE),
        DeckItem("Spotify", "OPEN WEB PLAYER", "open_url", "{\"url\":\"https://open.spotify.com\"}", Icons.SPOTIFY),
        DeckItem("Discord", "OPEN WEB APP", "open_url", "{\"url\":\"https://discord.com/app\"}", Icons.DISCORD)
    )
    private val mediaItems = listOf(
        DeckItem("Previous", "MEDIA", "media", "{\"key\":\"prev\"}", Icons.PREV),
        DeckItem("Play / Pause", "MEDIA", "media", "{\"key\":\"playpause\"}", Icons.PAUSE),
        DeckItem("Next", "MEDIA", "media", "{\"key\":\"next\"}", Icons.NEXT),
        DeckItem("Volume -", "AUDIO", "volume", "{\"delta\":-2}", Icons.VOL_DOWN),
        DeckItem("Volume +", "AUDIO", "volume", "{\"delta\":2}", Icons.VOL_UP),
        DeckItem("Mute", "MASTER", "mute_toggle", "{}", Icons.MUTE)
    )
    private val systemItems = listOf(
        DeckItem("Display Lock", "LOCK CURSOR TO TABLET", "display_lock", "{}", Icons.CURSOR_LOCK),
        DeckItem("Move Window", "ACTIVE WINDOW TO PRIMARY", "move_window", "{}", Icons.MOVE_WINDOW),
        DeckItem("High Performance", "POWERCFG HIGH", "power_profile", "{\"profile\":\"high\"}", Icons.GAUGE),
        DeckItem("Power Saver", "POWERCFG SAVER", "power_profile", "{\"profile\":\"saver\"}", Icons.LEAF),
        DeckItem("Sleep", "CONFIRM REQUIRED", "sleep", "{}", Icons.MOON, true),
        DeckItem("Shutdown", "CONFIRM REQUIRED", "shutdown", "{}", Icons.POWER, true)
    )
    private val hybridPrimary = listOf(
        DeckItem("Screenshot", "SAVE PNG TO PICTURES", "screenshot", "{}", Icons.SHOT),
        DeckItem("Task Manager", "ACTIVE PROCESSES", "task_manager", "{}", Icons.TASK),
        DeckItem("Explorer", "OPEN HOME FOLDER", "open_folder", "{\"path\":\"%USERPROFILE%\"}", Icons.FOLDER),
        DeckItem("Display Lock", "LOCK CURSOR TO TABLET", "display_lock", "{}", Icons.CURSOR_LOCK)
    )
    private val hybridList = listOf(
        DeckItem("Volume -", "AUDIO", "volume", "{\"delta\":-2}", Icons.VOL_DOWN),
        DeckItem("Volume +", "AUDIO", "volume", "{\"delta\":2}", Icons.VOL_UP),
        DeckItem("Play / Pause", "MEDIA", "media", "{\"key\":\"playpause\"}", Icons.PAUSE),
        DeckItem("Move Window", "ACTIVE WINDOW TO PRIMARY", "move_window", "{}", Icons.MOVE_WINDOW),
        DeckItem("High Performance", "POWERCFG HIGH", "power_profile", "{\"profile\":\"high\"}", Icons.GAUGE)
    )

    private class Target(val kind: Int, val key: String, val index: Int, val item: DeckItem?)
    private class Hit(val rect: RectF, val item: DeckItem)

    private val tabRects = Array(4) { RectF() }
    private val keyHits = ArrayList<Hit>()
    private val circleHits = ArrayList<Pair<RectF, DeckItem>>()
    private var downTarget: Target? = null

    // press feedback (spring-ish smoothing driven by Choreographer while active)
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
                val nv = v + (g - v) * (dt / 52f).coerceAtMost(1f)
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

    private val streamHist = ArrayDeque<Float>()
    private val gameHist = ArrayDeque<Float>()
    private var lastSampleMs = 0L

    var lastResult: String = ""
    private var lastResultOk: Boolean = true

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

    // ------------------------------------------------------------------ history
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

    private var lastBatteryReadMs = 0L

    /** Local battery state is always fresh (even when the host telemetry link is down). */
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

    // ------------------------------------------------------------------ shared chrome
    private fun drawHeader(c: Canvas) {
        val w = width.toFloat()
        val u = w / 2560f
        val m = 76f * u
        val base = 78f * u
        Art.mark(c, m, base - 25f * u, 24f * u, Palette.ON_GRADIENT, 2.8f * u)
        val bw = Art.text(c, "LIMITLESS", m + 40f * u, base, 30f * u, Palette.ON_GRADIENT, Fonts.semi, spacing = 0.04f)
        val divX = m + 40f * u + bw + 30f * u
        Art.vr(c, divX, base - 23f * u, base + 1f * u, 0x40FFFFFF, 1.5f * u)
        val idx = when (mode) { 1 -> "01"; 2 -> "02"; else -> "03" }
        val ttl = when (mode) { 1 -> "SIX EYES"; 2 -> "CONTROL DECK"; else -> "HYBRID" }
        Art.text(c, idx, divX + 26f * u, base, 19f * u, Palette.PINK, Fonts.monoMedium, spacing = 0.08f)
        Art.text(c, ttl, divX + 66f * u, base, 19f * u, Palette.ON_GRADIENT_DIM, Fonts.mono, spacing = 0.14f)

        val labels = arrayOf("DISPLAY", "SIX EYES", "DECK", "HYBRID")
        val tw = 172f * u
        val x0 = w - m - 4f * tw
        for (i in 0 until 4) {
            val left = x0 + i * tw
            tabRects[i].set(left, 24f * u, left + tw, 104f * u)
            val selected = i == mode
            val p = pOf("t$i")
            val cx = left + tw / 2f
            val col = if (selected) Palette.ON_GRADIENT else Art.mix(Palette.ON_GRADIENT_DIM, Palette.ON_GRADIENT, p)
            Art.text(c, labels[i], cx, base, 19f * u, col, if (selected) Fonts.monoMedium else Fonts.mono, Paint.Align.CENTER, 0.12f)
            if (selected) {
                Art.stroke.color = Palette.ON_GRADIENT
                Art.stroke.strokeWidth = 2.6f * u
                c.drawLine(cx - 22f * u, base + 19f * u, cx + 22f * u, base + 19f * u, Art.stroke)
            }
        }
        Art.hr(c, m, w - m, 126f * u, 0x22FFFFFF, 1.2f * u)
    }

    private fun drawFooter(c: Canvas) {
        val w = width.toFloat()
        val h = height.toFloat()
        val u = w / 2560f
        val m = 76f * u
        Art.hr(c, m, w - m, h - 86f * u, Palette.LINE, 1.2f * u)
        val base = h - 40f * u
        val pc = PcTelemetryStore.latest
        val fps = pc?.sendFps
        val lat = pc?.streamLatencyMs
        val live = AppState.controlConnected
        Art.dot(c, m + 5f * u, base - 6f * u, 4.5f * u, if (live) Palette.ACCENT else Palette.TEXT_FAINT)
        var x = m + 22f * u
        x += Art.text(c, if (live) "LINK ACTIVE" else "LINK STANDBY", x, base, 17f * u, Palette.TEXT_DIM, Fonts.mono, spacing = 0.1f) + 28f * u
        if (fps != null) x += Art.text(c, String.format(Locale.US, "%.1f FPS", fps), x, base, 17f * u, Palette.TEXT_DIM, Fonts.mono, spacing = 0.06f) + 24f * u
        if (lat != null) x += Art.text(c, String.format(Locale.US, "%.1f MS", lat), x, base, 17f * u, Palette.TEXT_DIM, Fonts.mono, spacing = 0.06f) + 24f * u
        Art.text(c, "EXPAND BEYOND THE LIMITS.", w - m, base, 15f * u, Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.2f)
    }

    private fun sectionLabel(c: Canvas, x: Float, y: Float, index: String, title: String, u: Float, rightNote: String? = null, rightX: Float = 0f) {
        val w = width.coerceAtLeast(1).toFloat()
        val h = height.coerceAtLeast(1).toFloat()
        val yL = h * 0.57f
        val yR = h * 0.40f
        fun edgeAt(px: Float): Float = yL + (yR - yL) * (px / w)
        val onDark = y < edgeAt(x) - 6f * u
        Art.text(c, index, x, y, 16f * u, if (onDark) Palette.PINK else Palette.ACCENT, Fonts.monoMedium, spacing = 0.1f)
        val iw = Art.measure(index, 16f * u, Fonts.monoMedium, 0.1f)
        Art.text(c, title, x + iw + 16f * u, y, 18f * u, if (onDark) Palette.ON_GRADIENT_DIM else Palette.TEXT_DIM, Fonts.mono, spacing = 0.16f)
        if (rightNote != null) {
            val onDarkRight = y < edgeAt(rightX) - 6f * u
            Art.text(c, rightNote, rightX, y, 15f * u, if (onDarkRight) Palette.ON_GRADIENT_FAINT else Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.1f)
        }
    }

    // ------------------------------------------------------------------ chart
    private fun drawChart(c: Canvas, r: RectF, hist: ArrayDeque<Float>, u: Float, target: Double? = null, onGradient: Boolean = false) {
        val gridCol = if (onGradient) 0x26FFFFFF else Palette.LINE_SOFT
        val faintCol = if (onGradient) Palette.ON_GRADIENT_FAINT else Palette.TEXT_FAINT
        val lineCol = if (onGradient) Palette.ON_GRADIENT else Palette.ACCENT
        for (i in 0..3) {
            val y = r.top + r.height() * i / 3f
            Art.hr(c, r.left, r.right, y, gridCol, 1f * u)
        }
        if (hist.size < 2) {
            Art.text(c, "AWAITING TELEMETRY", r.centerX(), r.centerY() + 6f * u, 16f * u, faintCol, Fonts.mono, Paint.Align.CENTER, 0.18f)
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
            val pad = span * 0.14f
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
            } else {
                line.lineTo(x, y)
            }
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
            if (onGradient) intArrayOf(0x55FFFFFF, 0x00FFFFFF) else intArrayOf(0x40EE0039, 0x05EE0039),
            floatArrayOf(0f, 1f), Shader.TileMode.CLAMP
        )
        Art.fill.alpha = 255
        c.drawPath(area, Art.fill)
        Art.fill.shader = null

        if (target != null && target >= mn && target <= mx) {
            val ty = yOf(target.toFloat())
            Art.stroke.color = if (onGradient) 0x70FFFFFF else 0x6654091B
            Art.stroke.strokeWidth = 1.2f * u
            Art.stroke.pathEffect = DashPathEffect(floatArrayOf(7f * u, 9f * u), 0f)
            c.drawLine(r.left, ty, r.right, ty, Art.stroke)
            Art.stroke.pathEffect = null
            Art.text(c, "TARGET", r.right, ty - 8f * u, 14f * u, faintCol, Fonts.mono, Paint.Align.RIGHT, 0.1f)
        }
        Art.stroke.pathEffect = null
        Art.stroke.color = lineCol
        Art.stroke.strokeWidth = 3.2f * u
        c.drawPath(line, Art.stroke)
        Art.fill.shader = null
        Art.fill.color = lineCol
        Art.fill.alpha = 255
        c.drawCircle(lastX, lastY, 5.5f * u, Art.fill)
        Art.fill.color = if (onGradient) Palette.BURGUNDY else Palette.CORE
        c.drawCircle(lastX, lastY, 2.2f * u, Art.fill)
    }

    // ------------------------------------------------------------------ hero (Six Eyes + Hybrid)
    private fun drawHero(c: Canvas, r: RectF, u: Float, pc: PcTelemetry?, showTargetLine: Boolean) {
        Art.gradientPanel(c, r, 38f * u, u)
        val pad = 50f * u
        val x = r.left + pad
        val right = r.right - pad
        val top = r.top + pad
        val on = Palette.ON_GRADIENT
        val onDim = Palette.ON_GRADIENT_DIM
        val onFaint = Palette.ON_GRADIENT_FAINT
        val lineCol = 0x33FFFFFF
        val softLine = 0x24FFFFFF
        val game = pc?.gameFps
        val streamFps = pc?.sendFps
        val isGame = game != null
        val valD = if (isGame) game else streamFps
        val label = if (isGame) "GAME FPS" else "STREAM FPS"

        Art.dot(c, x + 6f * u, top + 11f * u, 5f * u, if (valD != null) Palette.PINK else onFaint)
        Art.text(c, label, x + 24f * u, top + 19f * u, 20f * u, onDim, Fonts.monoMedium, spacing = 0.16f)
        val targetFps = pc?.targetFps ?: AppState.hostRefreshHz
        val rightTxt = pc?.encoder?.let { String.format(Locale.US, "%s  /  TARGET %d", it.uppercase(Locale.US), targetFps) } ?: String.format(Locale.US, "TARGET %d FPS", targetFps)
        Art.text(c, rightTxt, right, top + 19f * u, 16f * u, onFaint, Fonts.mono, Paint.Align.RIGHT, 0.1f)

        val numBase = top + 250f * u
        val numStr = when {
            valD == null -> "N/A"
            isGame -> String.format(Locale.US, "%.0f", valD)
            else -> String.format(Locale.US, "%.1f", valD)
        }
        val color = if (valD == null) onFaint else on
        val nw = Art.text(c, numStr, x - 8f * u, numBase, 236f * u, color, Fonts.semi, spacing = -0.035f)
        if (valD != null) Art.text(c, "FPS", x - 8f * u + nw + 18f * u, numBase, 32f * u, onDim, Fonts.monoMedium, spacing = 0.12f)

        val lineY = top + 316f * u
        Art.hr(c, x, right, lineY, lineCol, 1.2f * u)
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
            if (i > 0) Art.vr(c, cx - 26f * u, lineY + 22f * u, lineY + 82f * u, softLine, 1.2f * u)
            Art.text(c, cell.first, cx, lineY + 38f * u, 15f * u, onFaint, Fonts.mono, spacing = 0.14f)
            Art.text(c, cell.second, cx, lineY + 78f * u, 30f * u, if (cell.second == "N/A") onFaint else on, Fonts.medium)
        }

        val chart = RectF(x, lineY + 112f * u, right, r.bottom - 44f * u)
        if (isGame || streamFps != null) {
            val hist = if (isGame) gameHist else streamHist
            drawChart(c, chart, hist, u, target = if (isGame && showTargetLine) targetFps.toDouble() else null, onGradient = true)
        } else {
            drawChart(c, chart, ArrayDeque(), u, onGradient = true)
        }
    }

    // ------------------------------------------------------------------ panels
    private fun drawGamePanel(c: Canvas, r: RectF, u: Float, pc: PcTelemetry?) {
        Art.panel(c, r, 32f * u, u)
        val x = r.left + 44f * u
        val right = r.right - 44f * u
        val top = r.top + 44f * u
        Art.text(c, "GAME FPS", x, top + 16f * u, 17f * u, Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.16f)
        Art.text(c, "PRESENTMON", right, top + 16f * u, 14f * u, Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.1f)
        val game = pc?.gameFps
        val valStr = game?.let { String.format(Locale.US, "%.0f", it) } ?: "N/A"
        Art.text(c, valStr, x - 4f * u, top + 154f * u, if (game != null) 128f * u else 92f * u, if (game != null) Palette.TEXT else Palette.TEXT_FAINT, Fonts.semi, spacing = -0.02f)
        val rowY = top + 240f * u
        Art.text(c, "AVERAGE", x, rowY, 14f * u, Palette.TEXT_FAINT, Fonts.mono, spacing = 0.14f)
        Art.text(c, pc?.avgFps?.let { String.format(Locale.US, "%.1f", it) } ?: "\u2014", x, rowY + 40f * u, 34f * u, if (pc?.avgFps != null) Palette.TEXT else Palette.TEXT_FAINT, Fonts.medium)
        Art.text(c, "1% LOW", x + 220f * u, rowY, 14f * u, Palette.TEXT_FAINT, Fonts.mono, spacing = 0.14f)
        Art.text(c, pc?.low1Fps?.let { String.format(Locale.US, "%.1f", it) } ?: "\u2014", x + 220f * u, rowY + 40f * u, 34f * u, if (pc?.low1Fps != null) Palette.TEXT else Palette.TEXT_FAINT, Fonts.medium)
        Art.hr(c, x, right, r.bottom - 78f * u, Palette.LINE_SOFT, 1.2f * u)
        Art.text(c, "PRESENTMON ETW HELPER NOT ACTIVE", x, r.bottom - 38f * u, 14f * u, Palette.TEXT_FAINT, Fonts.mono, spacing = 0.08f)
    }

    private fun drawActivePanel(c: Canvas, r: RectF, u: Float, pc: PcTelemetry?) {
        Art.panel(c, r, 32f * u, u)
        val x = r.left + 44f * u
        val right = r.right - 44f * u
        val top = r.top + 44f * u
        Art.text(c, "ACTIVE WINDOW", x, top + 16f * u, 17f * u, Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.16f)
        val app = pc?.activeApp
        val appStr = Art.fit(app ?: "N/A", 46f * u, Fonts.medium, 0f, right - x)
        Art.text(c, appStr, x - 2f * u, top + 100f * u, 46f * u, if (app != null) Palette.TEXT else Palette.TEXT_FAINT, Fonts.medium, spacing = -0.01f)
        Art.text(c, "FOREGROUND ON PC", x, top + 136f * u, 14f * u, Palette.TEXT_FAINT, Fonts.mono, spacing = 0.12f)
        Art.hr(c, x, right, top + 174f * u, Palette.LINE_SOFT, 1.2f * u)
        val enc = pc?.encoder
        var y = top + 212f * u
        Art.text(c, "ENCODER", x, y, 14f * u, Palette.TEXT_FAINT, Fonts.mono, spacing = 0.14f)
        Art.text(c, Art.fit((enc ?: "N/A").uppercase(Locale.US), 22f * u, Fonts.mono, 0.04f, right - x - 130f * u), right, y, 22f * u, if (enc != null) Palette.TEXT else Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.04f)
        Art.hr(c, x, right, y + 26f * u, Palette.LINE_SOFT, 1.2f * u)
        Art.text(c, "MODE", x, y + 62f * u, 14f * u, Palette.TEXT_FAINT, Fonts.mono, spacing = 0.14f)
        val modeName = when (mode) { 1 -> "SIX EYES"; 2 -> "CONTROL DECK"; 3 -> "HYBRID"; else -> "SECONDARY DISPLAY" }
        Art.text(c, modeName, right, y + 62f * u, 22f * u, Palette.TEXT, Fonts.mono, Paint.Align.RIGHT, 0.04f)
    }

    private fun drawGpuPanel(c: Canvas, r: RectF, u: Float, pc: PcTelemetry?) {
        Art.panel(c, r, 34f * u, u)
        val x = r.left + 48f * u
        val right = r.right - 48f * u
        val top = r.top + 44f * u
        Art.text(c, "GPU", x, top + 16f * u, 17f * u, Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.16f)
        val gpu = pc?.gpu
        val name = (gpu?.name ?: "NVIDIA GPU").uppercase(Locale.US)
        Art.text(c, Art.fit(name, 15f * u, Fonts.mono, 0.08f, (right - x) * 0.58f), right, top + 16f * u, 15f * u, Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.08f)
        val util = gpu?.util
        val uStr = util?.toString() ?: "N/A"
        val base = top + 208f * u
        val nw = Art.text(c, uStr, x - 6f * u, base, if (util != null) 150f * u else 92f * u, if (util != null) Palette.TEXT else Palette.TEXT_FAINT, Fonts.semi, spacing = -0.03f)
        if (util != null) Art.text(c, "%", x - 6f * u + nw + 10f * u, base, 34f * u, Palette.TEXT_DIM, Fonts.monoMedium)
        Art.text(c, "UTILIZATION", x, base + 34f * u, 14f * u, Palette.TEXT_FAINT, Fonts.mono, spacing = 0.14f)

        val cellsX0 = r.left + r.width() * 0.44f
        val cellW = (right - cellsX0) / 3f
        val cells = listOf(
            "TEMPERATURE" to (gpu?.tempC?.let { "$it\u00B0C" } ?: "N/A"),
            "POWER" to (gpu?.powerW?.let { String.format(Locale.US, "%.0f W", it) } ?: "N/A"),
            "VRAM" to (if (gpu?.memUsedMb != null && gpu?.memTotalMb != null) String.format(Locale.US, "%.1f / %.1f GB", gpu.memUsedMb / 1024.0, gpu.memTotalMb / 1024.0) else "N/A")
        )
        for ((i, cell) in cells.withIndex()) {
            val cx = cellsX0 + i * cellW
            if (i > 0) Art.vr(c, cx - 20f * u, top + 100f * u, top + 240f * u, Palette.LINE_SOFT, 1.2f * u)
            Art.text(c, cell.first, cx, top + 124f * u, 14f * u, Palette.TEXT_FAINT, Fonts.mono, spacing = 0.12f)
            Art.text(c, cell.second, cx, top + 184f * u, if (cell.second.length > 9) 34f * u else 42f * u, if (cell.second == "N/A") Palette.TEXT_FAINT else Palette.TEXT, Fonts.medium)
        }

        val my = r.bottom - 58f * u
        Art.fill.color = Palette.LINE_SOFT
        Art.fill.alpha = 255
        c.drawRoundRect(RectF(x, my, right, my + 4f * u), 2f * u, 2f * u, Art.fill)
        if (util != null) {
            val fw = (right - x) * (util.coerceIn(0, 100) / 100f)
            Art.fill.color = Palette.ACCENT
            if (fw > 4f * u) c.drawRoundRect(RectF(x, my, x + fw, my + 4f * u), 2f * u, 2f * u, Art.fill)
        }
        for (i in 1..3) {
            val tx = x + (right - x) * i / 4f
            Art.vr(c, tx, my - 5f * u, my + 9f * u, Palette.LINE, 1.2f * u)
        }
    }

    private fun drawSystemPanel(c: Canvas, r: RectF, u: Float, pc: PcTelemetry?) {
        Art.panel(c, r, 32f * u, u)
        val x = r.left + 44f * u
        val right = r.right - 44f * u
        val top = r.top + 44f * u
        Art.text(c, "SYSTEM", x, top + 16f * u, 17f * u, Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.16f)
        Art.text(c, "CPU / MEMORY", right, top + 16f * u, 14f * u, Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.1f)
        val cpu = pc?.cpuUtil
        val ramStr = if (pc?.ramUsedMb != null && pc?.ramTotalMb != null) String.format(Locale.US, "%.1f / %.1f GB", pc.ramUsedMb / 1024.0, pc.ramTotalMb / 1024.0) else "N/A"
        val ramFrac = if (pc?.ramUsedMb != null && pc?.ramTotalMb != null && pc.ramTotalMb > 0) pc.ramUsedMb.toFloat() / pc.ramTotalMb else null
        val rows: List<Triple<String, String, Float?>> = listOf(
            Triple("CPU UTILIZATION", cpu?.let { String.format(Locale.US, "%.0f%%", it) } ?: "N/A", cpu?.let { (it / 100.0).toFloat().coerceIn(0f, 1f) }),
            Triple("CPU TEMPERATURE", pc?.cpuTempC?.let { "$it\u00B0C" } ?: "N/A", null),
            Triple("MEMORY", ramStr, ramFrac)
        )
        val rowH = 124f * u
        var y = top + 62f * u
        for ((i, row) in rows.withIndex()) {
            if (i > 0) Art.hr(c, x, right, y - 14f * u, Palette.LINE_SOFT, 1.2f * u)
            Art.text(c, row.first, x, y + 22f * u, 14f * u, Palette.TEXT_FAINT, Fonts.mono, spacing = 0.14f)
            Art.text(c, row.second, x, y + 70f * u, 40f * u, if (row.second == "N/A") Palette.TEXT_FAINT else Palette.TEXT, Fonts.medium, spacing = -0.01f)
            val frac = row.third
            if (frac != null) {
                val bx0 = r.left + r.width() * 0.58f
                val bx1 = right
                val by = y + 54f * u
                Art.fill.color = Palette.LINE_SOFT
                Art.fill.alpha = 255
                c.drawRoundRect(RectF(bx0, by, bx1, by + 3f * u), 1.5f * u, 1.5f * u, Art.fill)
                Art.fill.color = Palette.ACCENT
                val fw = (bx1 - bx0) * frac
                if (fw > 3f * u) c.drawRoundRect(RectF(bx0, by, bx0 + fw, by + 3f * u), 1.5f * u, 1.5f * u, Art.fill)
            }
            y += rowH
        }
    }

    private fun drawLinkPanel(c: Canvas, r: RectF, u: Float, pc: PcTelemetry?) {
        Art.panel(c, r, 32f * u, u)
        val x = r.left + 44f * u
        val right = r.right - 44f * u
        val top = r.top + 44f * u
        Art.text(c, "LINK", x, top + 16f * u, 17f * u, Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.16f)
        Art.text(c, "ADB TUNNEL", right, top + 16f * u, 14f * u, Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.1f)
        val lat = pc?.streamLatencyMs
        val bitrate = pc?.bitrateMbps
        val drops = pc?.streamDrops
        val rows = listOf(
            "LATENCY" to (lat?.let { String.format(Locale.US, "%.1f ms", it) } ?: "N/A"),
            "BITRATE" to (bitrate?.let { String.format(Locale.US, "%.1f Mbps", it) } ?: "N/A"),
            "PING" to (pc?.pingMs?.let { String.format(Locale.US, "%.0f ms", it) } ?: "N/A"),
            "DROPPED FRAMES" to (drops?.toString() ?: "N/A")
        )
        val rowH = 94f * u
        var y = top + 66f * u
        for ((i, row) in rows.withIndex()) {
            if (i > 0) Art.hr(c, x, right, y - 26f * u, Palette.LINE_SOFT, 1.2f * u)
            Art.text(c, row.first, x, y + 32f * u, 15f * u, Palette.TEXT_FAINT, Fonts.mono, spacing = 0.12f)
            Art.text(c, row.second, right, y + 34f * u, 36f * u, if (row.second == "N/A") Palette.TEXT_FAINT else Palette.TEXT, Fonts.medium, Paint.Align.RIGHT, -0.01f)
            y += rowH
        }
    }

    private fun drawPipelinePanel(c: Canvas, r: RectF, u: Float, pc: PcTelemetry?) {
        Art.panel(c, r, 32f * u, u)
        val x = r.left + 44f * u
        val right = r.right - 44f * u
        val top = r.top + 44f * u
        Art.text(c, "PIPELINE", x, top + 16f * u, 17f * u, Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.16f)
        val targetFps = (pc?.targetFps ?: AppState.hostRefreshHz).coerceAtLeast(1)
        Art.text(c, String.format(Locale.US, "IN-FLIGHT %s  /  TARGET %d FPS", pc?.inFlight?.toString() ?: "-", targetFps), right, top + 16f * u, 14f * u, Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.08f)
        val present = if (pc?.streamLive == true) AppState.stats.fpsPresented.toDouble().takeIf { it > 0.5 } else null
        val stages = listOf(
            "CAPTURE" to pc?.captureFps,
            "ENCODE" to pc?.encodeFps,
            "SEND" to pc?.sendFps,
            "PRESENT" to present
        )
        val innerW = right - x
        val step = innerW / 4f
        for ((i, s) in stages.withIndex()) {
            val cx = x + i * step
            if (i > 0) Art.vr(c, cx - 12f * u, top + 58f * u, top + 226f * u, Palette.LINE_SOFT, 1.2f * u)
            Art.text(c, String.format(Locale.US, "%02d", i + 1), cx, top + 74f * u, 14f * u, Palette.TEXT_FAINT, Fonts.mono, spacing = 0.1f)
            val v = s.second
            Art.text(c, v?.let { String.format(Locale.US, "%.1f", it) } ?: "N/A", cx - 2f * u, top + 150f * u, 58f * u, if (v != null) Palette.TEXT else Palette.TEXT_FAINT, Fonts.semi, spacing = -0.02f)
            Art.text(c, s.first, cx, top + 192f * u, 15f * u, Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.14f)
            val bx1 = cx + step - 34f * u
            val by = top + 222f * u
            Art.fill.color = Palette.LINE_SOFT
            Art.fill.alpha = 255
            c.drawRoundRect(RectF(cx, by, bx1, by + 3f * u), 1.5f * u, 1.5f * u, Art.fill)
            if (v != null) {
                val f = (v / targetFps.toDouble()).toFloat().coerceIn(0f, 1f)
                val wbar = (bx1 - cx) * f
                if (wbar > 3f * u) {
                    Art.fill.color = Palette.ACCENT
                    c.drawRoundRect(RectF(cx, by, cx + wbar, by + 3f * u), 1.5f * u, 1.5f * u, Art.fill)
                }
            }
        }
    }

    // ------------------------------------------------------------------ Six Eyes
    private fun drawSixEyes(c: Canvas) {
        val w = width.toFloat()
        val u = w / 2560f
        val m = 76f * u
        val top = 168f * u
        val pc = PcTelemetryStore.latest
        sampleHistory(pc)

        val leftX = m
        val leftW = 1000f * u
        drawHero(c, RectF(leftX, top, leftX + leftW, top + 820f * u), u, pc, true)

        val py = top + 820f * u + 30f * u
        val ph = 454f * u
        val half = (leftW - 28f * u) / 2f
        drawGamePanel(c, RectF(leftX, py, leftX + half, py + ph), u, pc)
        drawActivePanel(c, RectF(leftX + half + 28f * u, py, leftX + leftW, py + ph), u, pc)

        val rx = leftX + leftW + 52f * u
        val rr = w - m
        val rw = rr - rx
        drawGpuPanel(c, RectF(rx, top, rr, top + 392f * u), u, pc)
        val row2Y = top + 392f * u + 28f * u
        val row2H = 500f * u
        val sysW = (rw - 28f * u) / 2f
        drawSystemPanel(c, RectF(rx, row2Y, rx + sysW, row2Y + row2H), u, pc)
        drawLinkPanel(c, RectF(rx + sysW + 28f * u, row2Y, rr, row2Y + row2H), u, pc)
        val pipeY = row2Y + row2H + 28f * u
        drawPipelinePanel(c, RectF(rx, pipeY, rr, pipeY + 356f * u), u, pc)
    }

    // ------------------------------------------------------------------ Control Deck
    private fun drawKey(c: Canvas, r: RectF, item: DeckItem, u: Float, index: String) {
        val p = pOf(item.key)
        c.save()
        val s = 1f - 0.018f * p
        c.scale(s, s, r.centerX(), r.centerY())
        Art.panel(
            c, r, 28f * u, u,
            shell = Art.mix(Palette.SHELL, Palette.PINK, p),
            core = Art.mix(Palette.CORE, Palette.CORE_HOVER, p)
        )
        Icons.draw(c, item.icon, r.left + 58f * u, r.top + 62f * u, 46f * u, Art.mix(Palette.TEXT, Palette.ACCENT, p), 2.4f * u)
        Art.text(c, index, r.right - 36f * u, r.top + 52f * u, 14f * u, Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.1f)
        Art.text(c, item.label, r.left + 44f * u, r.bottom - 66f * u, 34f * u, Art.mix(Palette.TEXT, Palette.ACCENT, p * 0.65f), Fonts.medium, spacing = -0.01f)
        Art.text(c, item.sub, r.left + 44f * u, r.bottom - 32f * u, 14f * u, Palette.TEXT_FAINT, Fonts.mono, spacing = 0.1f)
        c.restore()
        keyHits.add(Hit(RectF(r), item))
    }

    private fun drawListRow(c: Canvas, r: RectF, item: DeckItem, u: Float, showDivider: Boolean) {
        val p = pOf(item.key)
        if (showDivider) Art.hr(c, r.left + 20f * u, r.right - 20f * u, r.top, Palette.LINE_SOFT, 1.2f * u)
        if (p > 0.01f) {
            Art.fill.shader = null
            Art.fill.alpha = 255
            Art.fill.color = Art.mix(Palette.CORE, Palette.CORE_HOVER, p)
            c.drawRoundRect(RectF(r.left + 8f * u, r.top + 4f * u, r.right - 8f * u, r.bottom - 4f * u), 18f * u, 18f * u, Art.fill)
        }
        val cy = r.centerY()
        Icons.draw(c, item.icon, r.left + 64f * u, cy, 36f * u, Art.mix(Palette.TEXT_DIM, Palette.ACCENT, p), 2.2f * u)
        Art.textC(c, item.label, r.left + 112f * u, cy - 12f * u, 29f * u, Art.mix(Palette.TEXT, Palette.ACCENT, p * 0.3f), Fonts.medium)
        Art.textC(
            c, item.sub, r.left + 112f * u, cy + 21f * u, 14f * u,
            if (item.destructive) Art.mix(Palette.TEXT_FAINT, Palette.ERROR, 0.55f) else Palette.TEXT_FAINT,
            Fonts.mono, spacing = 0.12f
        )
        val ax = r.right - 54f * u
        Art.stroke.pathEffect = null
        Art.stroke.color = Art.mix(Palette.TEXT_FAINT, Palette.ACCENT, p)
        Art.stroke.strokeWidth = 2.2f * u
        val ap = Path()
        ap.moveTo(ax - 10f * u, cy - 9f * u)
        ap.lineTo(ax + 2f * u, cy)
        ap.lineTo(ax - 10f * u, cy + 9f * u)
        c.drawPath(ap, Art.stroke)
        keyHits.add(Hit(RectF(r), item))
    }

    private fun drawCircleKey(c: Canvas, cx: Float, cy: Float, rad: Float, item: DeckItem, u: Float, primary: Boolean) {
        val p = pOf(item.key)
        val rr = rad * (1f - 0.06f * p)
        if (primary) {
            Art.fill.shader = LinearGradient(
                cx - rr, cy - rr, cx + rr, cy + rr,
                intArrayOf(Palette.ACCENT, Palette.ACCENT_DARK, Palette.BURGUNDY),
                floatArrayOf(0f, 0.5f, 1f), Shader.TileMode.CLAMP
            )
            Art.fill.alpha = 255
            c.drawCircle(cx, cy, rr, Art.fill)
            Art.fill.shader = null
            Icons.draw(c, item.icon, cx, cy, rad * 0.82f, Palette.ON_GRADIENT, 2.6f * u)
        } else {
            Art.fill.shader = null
            Art.fill.alpha = 255
            Art.fill.color = Art.mix(Palette.CORE, Palette.CORE_HOVER, p)
            c.drawCircle(cx, cy, rr, Art.fill)
            Art.stroke.pathEffect = null
            Art.stroke.color = Art.mix(Palette.LINE, Palette.ACCENT, p * 0.8f)
            Art.stroke.strokeWidth = 1.6f * u
            c.drawCircle(cx, cy, rr, Art.stroke)
            Icons.draw(c, item.icon, cx, cy, rad * 0.82f, Art.mix(Palette.TEXT, Palette.ACCENT, p), 2.4f * u)
        }
        val lbl = item.label.uppercase(Locale.US)
        Art.text(c, lbl, cx, cy + rad + 38f * u, 14f * u, if (p > 0.3f) Palette.TEXT else Palette.TEXT_DIM, Fonts.mono, Paint.Align.CENTER, 0.12f)
        circleHits.add(RectF(cx - rad - 14f * u, cy - rad - 14f * u, cx + rad + 14f * u, cy + rad + 26f * u) to item)
    }

    private fun drawMediaConsole(c: Canvas, r: RectF, u: Float) {
        Art.panel(c, r, 32f * u, u)
        val cy = r.centerY() - 10f * u
        Art.text(c, "TRANSPORT", r.left + 48f * u, r.top + 42f * u, 14f * u, Palette.TEXT_FAINT, Fonts.mono, spacing = 0.16f)
        Art.text(c, "AUDIO", r.left + 900f * u, r.top + 42f * u, 14f * u, Palette.TEXT_FAINT, Fonts.mono, spacing = 0.16f)
        Art.vr(c, r.left + 840f * u, r.top + 58f * u, r.bottom - 46f * u, Palette.LINE_SOFT, 1.2f * u)
        drawCircleKey(c, r.left + 190f * u, cy, 38f * u, mediaItems[0], u, false)
        drawCircleKey(c, r.left + 360f * u, cy, 50f * u, mediaItems[1], u, true)
        drawCircleKey(c, r.left + 530f * u, cy, 38f * u, mediaItems[2], u, false)
        for (i in 0..2) drawCircleKey(c, r.left + 1000f * u + i * 170f * u, cy, 38f * u, mediaItems[3 + i], u, false)
    }

    private fun drawResultStrip(c: Canvas, r: RectF, u: Float) {
        Art.panel(c, r, 30f * u, u)
        val cy = r.centerY()
        val has = lastResult.isNotEmpty()
        Art.dot(c, r.left + 54f * u, cy, 6f * u, if (!has) Palette.TEXT_FAINT else if (lastResultOk) Palette.ACCENT else Palette.ERROR)
        val msg = if (has) lastResult.uppercase(Locale.US) else "READY  /  TAP A KEY TO SEND A COMMAND TO THE PC"
        Art.textC(
            c, Art.fit(msg, 19f * u, Fonts.mono, 0.08f, r.width() - 360f * u), r.left + 80f * u, cy, 19f * u,
            if (has) (if (lastResultOk) Palette.TEXT else Palette.ERROR) else Palette.TEXT_DIM, Fonts.mono, spacing = 0.08f
        )
        Art.textC(c, "LAST ACTION", r.right - 48f * u, cy, 14f * u, Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.16f)
    }

    private fun drawHostPanel(c: Canvas, r: RectF, u: Float, pc: PcTelemetry?) {
        Art.panel(c, r, 32f * u, u)
        val x = r.left + 44f * u
        val right = r.right - 44f * u
        val top = r.top + 44f * u
        Art.text(c, "HOST", x, top + 16f * u, 17f * u, Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.16f)
        val live = AppState.controlConnected
        Art.dot(c, right - 92f * u, top + 10f * u, 5f * u, if (live) Palette.ACCENT else Palette.TEXT_FAINT)
        Art.text(c, if (live) "LIVE" else "STANDBY", right, top + 16f * u, 15f * u, if (live) Palette.TEXT else Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.14f)
        val app = pc?.activeApp
        Art.text(c, "ACTIVE WINDOW", x, top + 78f * u, 14f * u, Palette.TEXT_FAINT, Fonts.mono, spacing = 0.14f)
        Art.text(c, Art.fit(app ?: "N/A", 40f * u, Fonts.medium, 0f, right - x), x - 2f * u, top + 128f * u, 40f * u, if (app != null) Palette.TEXT else Palette.TEXT_FAINT, Fonts.medium)
        Art.hr(c, x, right, top + 162f * u, Palette.LINE_SOFT, 1.2f * u)
        val fps = pc?.sendFps
        val lat = pc?.streamLatencyMs
        val rows = listOf(
            "STREAM" to (fps?.let { String.format(Locale.US, "%.1f FPS", it) } ?: "N/A"),
            "LATENCY" to (lat?.let { String.format(Locale.US, "%.1f ms", it) } ?: "N/A"),
            "TABLET" to (if (AppState.tabletBatteryPct >= 0) "${AppState.tabletBatteryPct}%  " + (if (AppState.tabletCharging) "CHARGING" else "BATTERY") else "N/A")
        )
        var y = top + 208f * u
        for ((i, row) in rows.withIndex()) {
            if (i > 0) Art.hr(c, x, right, y - 28f * u, Palette.LINE_SOFT, 1.2f * u)
            Art.text(c, row.first, x, y + 8f * u, 15f * u, Palette.TEXT_FAINT, Fonts.mono, spacing = 0.14f)
            Art.text(c, row.second, right, y + 8f * u, 26f * u, if (row.second == "N/A") Palette.TEXT_FAINT else Palette.TEXT, Fonts.medium, Paint.Align.RIGHT)
            y += 72f * u
        }
        Art.text(c, "ADB CONTROL / 127.0.0.1:44002", x, r.bottom - 34f * u, 13f * u, Palette.TEXT_FAINT, Fonts.mono, spacing = 0.12f)
    }

    private fun drawDeck(c: Canvas) {
        val w = width.toFloat()
        val u = w / 2560f
        val m = 76f * u
        val top = 168f * u
        val pc = PcTelemetryStore.latest
        sampleHistory(pc)

        val lx = m
        val leftR = 1716f * u
        sectionLabel(c, lx, top + 20f * u, "01", "LAUNCH", u, "TAP TO RUN ON PC", leftR)
        val gap = 22f * u
        val cols = 3
        val tw = (leftR - lx - (cols - 1) * gap) / cols
        val th = 330f * u
        val gy = top + 46f * u
        for ((i, item) in launchItems.withIndex()) {
            val col = i % cols
            val row = i / cols
            val r = RectF(lx + col * (tw + gap), gy + row * (th + gap), lx + col * (tw + gap) + tw, gy + row * (th + gap) + th)
            drawKey(c, r, item, u, String.format(Locale.US, "%02d", i + 1))
        }
        val mediaTitleY = gy + 2 * th + gap + 64f * u
        sectionLabel(c, lx, mediaTitleY, "02", "MEDIA & AUDIO", u, "TRANSPORT / VOLUME", leftR)
        val conR = RectF(lx, mediaTitleY + 24f * u, leftR, mediaTitleY + 24f * u + 280f * u)
        drawMediaConsole(c, conR, u)
        drawResultStrip(c, RectF(lx, conR.bottom + 26f * u, leftR, 1472f * u), u)

        val rx = 1760f * u
        val rr = w - m
        sectionLabel(c, rx, top + 20f * u, "03", "SYSTEM", u, "WHITELISTED RPC", rr)
        val listR = RectF(rx, gy, rr, gy + 730f * u)
        Art.panel(c, listR, 32f * u, u)
        val rowPad = 12f * u
        val rowH = (listR.height() - 10f * u - 2 * rowPad) / systemItems.size
        for ((i, item) in systemItems.withIndex()) {
            val y = listR.top + 5f * u + rowPad + i * rowH
            drawListRow(c, RectF(listR.left + 6f * u, y, listR.right - 6f * u, y + rowH), item, u, i > 0)
        }
        drawHostPanel(c, RectF(rx, listR.bottom + 26f * u, rr, 1472f * u), u, pc)
    }

    // ------------------------------------------------------------------ Hybrid
    private fun drawHybridStats(c: Canvas, r: RectF, u: Float, pc: PcTelemetry?) {
        Art.panel(c, r, 32f * u, u)
        val x = r.left + 44f * u
        val right = r.right - 44f * u
        val top = r.top + 44f * u
        Art.text(c, "SYSTEM", x, top + 16f * u, 17f * u, Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.16f)
        Art.text(c, "SIX EYES SNAPSHOT", right, top + 16f * u, 14f * u, Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.1f)
        val gpu = pc?.gpu
        val lat = pc?.streamLatencyMs
        val bitrate = pc?.bitrateMbps
        val cells = listOf(
            "GPU UTIL" to (gpu?.util?.let { "$it%" } ?: "N/A"),
            "GPU TEMP" to (gpu?.tempC?.let { "$it\u00B0C" } ?: "N/A"),
            "CPU UTIL" to (pc?.cpuUtil?.let { String.format(Locale.US, "%.0f%%", it) } ?: "N/A"),
            "LATENCY" to (lat?.let { String.format(Locale.US, "%.1f ms", it) } ?: "N/A"),
            "BITRATE" to (bitrate?.let { String.format(Locale.US, "%.1f Mbps", it) } ?: "N/A"),
            "TABLET" to (if (AppState.tabletBatteryPct >= 0) "${AppState.tabletBatteryPct}%" + (if (AppState.tabletCharging) " CHG" else "") else "N/A")
        )
        val gy = top + 62f * u
        val cw = (right - x) / 3f
        val ch = 144f * u
        for ((i, cell) in cells.withIndex()) {
            val col = i % 3
            val row = i / 3
            val cx = x + col * cw
            val cy = gy + row * (ch + 16f * u)
            if (col > 0) Art.vr(c, cx - 24f * u, cy, cy + ch - 12f * u, Palette.LINE_SOFT, 1.2f * u)
            if (row > 0) Art.hr(c, x, right, cy - 10f * u, Palette.LINE_SOFT, 1.2f * u)
            Art.text(c, cell.first, cx, cy + 32f * u, 14f * u, Palette.TEXT_FAINT, Fonts.mono, spacing = 0.14f)
            Art.text(c, cell.second, cx, cy + 92f * u, if (cell.second.length > 10) 34f * u else 44f * u, if (cell.second == "N/A") Palette.TEXT_FAINT else Palette.TEXT, Fonts.medium, spacing = -0.01f)
        }
    }

    private fun drawHybrid(c: Canvas) {
        val w = width.toFloat()
        val u = w / 2560f
        val m = 76f * u
        val top = 168f * u
        val pc = PcTelemetryStore.latest
        sampleHistory(pc)

        val lx = m
        val leftR = 1064f * u
        drawHero(c, RectF(lx, top, leftR, top + 820f * u), u, pc, true)
        drawHybridStats(c, RectF(lx, top + 820f * u + 30f * u, leftR, 1472f * u), u, pc)

        val rx = 1112f * u
        val rr = w - m
        val rw = rr - rx
        sectionLabel(c, rx, top + 20f * u, "01", "QUICK DECK", u, "NATIVE CONTROLS / ZERO ENCODE", rr)
        val gy = top + 46f * u
        val gap = 22f * u
        val tw = (rw - gap) / 2f
        val th = 256f * u
        for ((i, item) in hybridPrimary.withIndex()) {
            val col = i % 2
            val row = i / 2
            val r = RectF(rx + col * (tw + gap), gy + row * (th + gap), rx + col * (tw + gap) + tw, gy + row * (th + gap) + th)
            drawKey(c, r, item, u, String.format(Locale.US, "%02d", i + 1))
        }
        val listTitleY = gy + 2 * th + gap + 64f * u
        sectionLabel(c, rx, listTitleY, "02", "SYSTEM", u, "TAP TO RUN ON PC", rr)
        val listY = listTitleY + 24f * u
        val stripR = RectF(rx, 1368f * u, rr, 1472f * u)
        val listR = RectF(rx, listY, rr, stripR.top - 24f * u)
        Art.panel(c, listR, 32f * u, u)
        val rowPad = 10f * u
        val rowH = (listR.height() - 10f * u - 2 * rowPad) / hybridList.size
        for ((i, item) in hybridList.withIndex()) {
            val y = listR.top + 5f * u + rowPad + i * rowH
            drawListRow(c, RectF(listR.left + 6f * u, y, listR.right - 6f * u, y + rowH), item, u, i > 0)
        }
        drawResultStrip(c, stripR, u)
    }

    // ------------------------------------------------------------------ entry points
    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        if (width == 0) return
        refreshLocalBattery()
        keyHits.clear()
        circleHits.clear()
        Art.background(canvas, width.toFloat(), height.toFloat())
        when (mode) {
            1 -> drawSixEyes(canvas)
            2 -> drawDeck(canvas)
            3 -> drawHybrid(canvas)
        }
        drawHeader(canvas)
        drawFooter(canvas)
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                clearGoals()
                val t = hit(event.x, event.y)
                downTarget = t
                if (t != null) pressGoal[t.key] = 1f
                startAnim()
                invalidate()
                return true
            }
            MotionEvent.ACTION_MOVE -> {
                val d = downTarget ?: return true
                val t = hit(event.x, event.y)
                val same = t != null && t.kind == d.kind && t.key == d.key
                pressGoal[d.key] = if (same) 1f else 0f
                startAnim()
                invalidate()
                return true
            }
            MotionEvent.ACTION_UP -> {
                val d = downTarget
                downTarget = null
                clearGoals()
                val u = hit(event.x, event.y)
                if (d != null && u != null && d.kind == u.kind && d.key == u.key) fire(u)
                startAnim()
                invalidate()
                return true
            }
            MotionEvent.ACTION_CANCEL -> {
                downTarget = null
                clearGoals()
                startAnim()
                invalidate()
                return true
            }
        }
        return true
    }

    private fun hit(x: Float, y: Float): Target? {
        for (i in tabRects.indices) {
            if (tabRects[i].contains(x, y)) return Target(0, "t$i", i, null)
        }
        for (h in keyHits) {
            if (h.rect.contains(x, y)) return Target(1, h.item.key, 0, h.item)
        }
        for ((r, item) in circleHits) {
            if (r.contains(x, y)) return Target(1, item.key, 0, item)
        }
        return null
    }

    private fun fire(t: Target) {
        if (t.kind == 0) {
            listener?.onModeTab(t.index)
            return
        }
        val item = t.item ?: return
        listener?.onDeck(item.label, item.op, item.args, item.destructive)
    }
}
