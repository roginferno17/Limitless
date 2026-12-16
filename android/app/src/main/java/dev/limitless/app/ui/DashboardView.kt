package dev.limitless.app.ui

import android.content.Context
import android.graphics.Canvas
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
import dev.limitless.app.core.PcTelemetry
import dev.limitless.app.core.PcTelemetryStore
import java.util.Locale
import kotlin.math.abs
import kotlin.math.min
import kotlin.math.roundToInt

/**
 * Native Android UI for the Control Deck (mode 2, the only native mode).
 * Rendered with hardware-accelerated Canvas using bundled Geist / Geist Mono; nothing is streamed.
 * Visual language: obsidian black, burgundy washes, signature crimson accents and clean white
 * instruments. The Control Deck follows the modular reference layout; mode switching happens only
 * through the Limitless Island (no mode header here).
 */
class DashboardView(context: Context) : View(context) {
    interface Listener {
        fun onDeck(label: String, op: String, argsJson: String)
        fun onDeckBrightness(pct: Int)
    }

    var listener: Listener? = null

    // ------------------------------------------------------------------ interaction state
    private class Hit(
        val kind: Int, val key: String, val rect: RectF, val pid: Int = -1,
        val op: String = "", val args: String = "{}", val label: String = ""
    )

    private val hits = ArrayList<Hit>()
    private var downHit: Hit? = null
    private var pendingAppPid = -1
    private var downX = 0f
    private var dragKind = 0 // 1 master, 2 brightness, 3 app, 4 sound fx
    private var dragPid = -1
    private var dragFxIdx = -1
    private var dragVal = 0
    private var lastFxMs = 0L
    private var lastFxIdx = -1
    private var lastFxVal = -1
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
    private val fxTracks = Array(5) { RectF() }
    private val appTracks = HashMap<Int, RectF>()
    private val fxProfileNames = arrayOf("GENERAL", "MUSIC", "VOICE", "STREAMING", "GAMING", "MOVIES", "CLASSIC", "LIGHT", "BASS BOOST")
    private val fxLabels = arrayOf("CLARITY", "AMBIENCE", "SURROUND", "DYNAMIC", "BASS")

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

    private var lastBatteryReadMs = 0L

    var lastResult: String = ""
        private set
    private var lastResultOk: Boolean = true
    private var lastResultAt: Long = 0L

    // Android renderer/RenderThread optimizations: cached shaders, 1 Hz ticker, etc. (Session 49)
    private val handler = Handler(Looper.getMainLooper())
    private val ticker = object : Runnable {
        override fun run() {
            if (visibility == VISIBLE && isAttachedToWindow) {
                invalidate()
                // Telemetry/battery arrive at 1 Hz; repainting at 4 Hz was wasted UI + RenderThread
                // work. Press animations and drags still invalidate immediately through Choreographer/input.
                handler.postDelayed(this, 1000)
            }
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
        handler.removeCallbacks(ticker)
        if (visibility == VISIBLE) {
            invalidate()
            handler.postDelayed(ticker, 1000)
        }
    }

    override fun onVisibilityChanged(changedView: View, visibility: Int) {
        super.onVisibilityChanged(changedView, visibility)
        handler.removeCallbacks(ticker)
        if (visibility == VISIBLE && isAttachedToWindow) {
            invalidate()
            handler.postDelayed(ticker, 1000)
        }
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

    // ------------------------------------------------------------------ CONTROL DECK
    private data class RailTool(val key: String, val label: String, val icon: Int, val op: String, val args: String, val active: Boolean)

    private fun railTools(): List<RailTool> = listOf(
        RailTool("shot", "SHOT", Icons.SHOT, "screenshot", "{}", false),
        RailTool("both", "BOTH", Icons.COMBINED_SHOT, "screenshot_combined", "{}", false),
        RailTool("lock", "LOCK", Icons.CURSOR_LOCK, "display_lock", "{}", AppState.displayLockActive),
        RailTool("full", "FULL", Icons.IMMERSIVE, "immersive", "{}", AppState.immersive)
    )

    /**
     * Control Deck layout mapped directly from the reference wireframe
     * (64b7d277f909aa5b5084805d0926f82f.jpg): outer casing, spark + vertical rail, large hero
     * with left notch button, inset bottom-right mixer cutout,
     * right stacked cards (master audio / display / light tablet card).
     */
    private inner class DeckGeo(val u: Float) {
        private val ox = 362f * u
        private val oy = 136f * u
        private val sx = (1836f / 508f) * u
        private val sy = (1266f / 350f) * u
        fun mx(x: Float): Float = ox + (x - 112f) * sx
        fun my(y: Float): Float = oy + (y - 150f) * sy
        fun rect(l: Float, t: Float, r: Float, b: Float): RectF = RectF(mx(l), my(t), mx(r), my(b))

        val frame = RectF(314f * u, 88f * u, 2246f * u, 1446f * u)
        val sparkCx = mx(140.5f)
        val sparkCy = my(171.5f)
        val rail = rect(121f, 201f, 160f, 497f)
        val hero = rect(171f, 151f, 496f, 497f)
        val notchCx = mx(181f)
        val notchCy = my(327f)
        val mixer = rect(331f, 397f, 496f, 497f)
        val linkPill = rect(507f, 151f, 620f, 180f)
        val card1 = rect(507f, 189f, 620f, 330f)
        val card2 = rect(507f, 240f, 620f, 365f)
        val card3 = rect(507f, 290f, 620f, 377f)
        val fxPanel = rect(507f, 388f, 620f, 497f)
    }

    private fun drawDeck(c: Canvas, u: Float) {
        val pc = PcTelemetryStore.latest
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
            c, "FOCUSED FOREGROUND APP",
            hero.centerX(), iconCy + 184f * u, 14f * u, Palette.ON_GRADIENT_DIM,
            Fonts.mono, Paint.Align.CENTER, 0.12f
        )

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
        val ys = floatArrayOf(232f, 276f, 320f, 364f)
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

        // bottom circular task-manager button (mode switching lives only in the Island)
        val botCy = g.my(480f)
        val br = 54f * u
        val bp = pOf("rail:tasks")
        val brect = RectF(cx - br - 8f * u, botCy - br - 6f * u, cx + br + 8f * u, min(rail.bottom, botCy + br + 4f * u))
        hits.add(Hit(K_BTN, "rail:tasks", brect, op = "task_manager", args = "{}", label = "Task manager"))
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
        Art.textC(c, "TASKS", cx, botCy + 21f * u, 9.5f * u, deckInkDim, Fonts.monoMedium, Paint.Align.CENTER, 0.08f)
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
        drawDeckSoundFx(c, g, u)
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
        val track = RectF(x, top + 128f * u, right, top + 164f * u)
        masterTrack.set(track)
        hits.add(Hit(K_MASTER_SLIDER, "master", RectF(x - 10f * u, top + 112f * u, right + 10f * u, top + 172f * u)))
        Art.slider(c, track, if (known) vol / 100f else 0f, u, active = true, dim = muted,
            icon = if (muted) Icons.MUTE else Icons.VOLUME,
            pressed = dragKind == 1 || pOf("master") > 0.05f)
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

        val track = RectF(x, top + 122f * u, right, top + 158f * u)
        brightTrack.set(track)
        hits.add(Hit(K_BRIGHT_SLIDER, "brightness", RectF(x - 12f * u, top + 106f * u, right + 12f * u, top + 168f * u)))
        Art.slider(c, track, bright / 100f, u, active = true, dim = false,
            icon = Icons.BRIGHTNESS, pressed = dragKind == 2 || pOf("brightness") > 0.05f, lightCard = true)

        Art.hr(c, x, right, top + 176f * u, 0x22171013, 1.1f * u)
        val temp = if (AppState.tabletTempC > 0f) String.format(Locale.US, "%.1f\u00B0C", AppState.tabletTempC) else "N/A"
        val curUa = AppState.tabletCurrentUa
        val curStr = if (curUa != 0) String.format(Locale.US, "%.2f A", abs(curUa) / 1_000_000.0) else "N/A"
        val rows = listOf(
            "TEMPERATURE" to temp,
            "CURRENT" to curStr,
            "REFRESH" to String.format(Locale.US, "%d HZ", AppState.refreshHz.roundToInt()),
            "STREAM" to String.format(Locale.US, "%d x %d", AppState.streamWidth, AppState.streamHeight)
        )
        val startY = top + 204f * u
        val step = 29f * u
        for ((i, row) in rows.withIndex()) {
            val y = startY + i * step
            if (i > 0) Art.hr(c, x, right, y - 17f * u, 0x1A171013, 1.0f * u)
            Art.text(c, row.first, x, y, 10.5f * u, deckInkDim, Fonts.mono, spacing = 0.1f)
            Art.text(c, row.second, right, y, 13.5f * u, if (row.second == "N/A") deckInkDim else deckInk, Fonts.monoMedium, Paint.Align.RIGHT, 0.02f)
        }
    }

    private fun drawDeckSoundFx(c: Canvas, g: DeckGeo, u: Float) {
        val r = g.fxPanel
        Art.panel(c, r, 46f * u, u, 0xFF20181C.toInt(), 0xFF1A1418.toInt())
        val left = r.left + 22f * u
        val right = r.right - 22f * u
        val enabled = AppState.audioFxEnabled
        val profIdx = AppState.audioFxProfile.coerceIn(0, fxProfileNames.size - 1)
        val vals = AppState.audioFxValues

        // header + bypass toggle
        val hy = r.top + 30f * u
        Art.dot(c, r.left + 18f * u, hy, 3.2f * u, if (AppState.audioToTablet) Palette.ACCENT_BRIGHT else Palette.TEXT_FAINT)
        Art.textC(c, "TABLET SOUND FX", r.left + 30f * u, hy, 12.6f * u,
            if (enabled) Palette.TEXT else Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.09f)
        val tg = RectF(right - 82f * u, r.top + 15f * u, right, r.top + 43f * u)
        hits.add(Hit(K_FX_TOGGLE, "fx:toggle",
            RectF(tg.left - 6f * u, tg.top - 4f * u, tg.right + 6f * u, tg.bottom + 4f * u)))
        val tp = pOf("fx:toggle")
        c.save()
        val tsc = 1f - 0.04f * tp
        c.scale(tsc, tsc, tg.centerX(), tg.centerY())
        Art.fill.shader = null
        Art.fill.alpha = 255
        Art.fill.color = if (enabled) 0xFF2B1A21.toInt() else 0xFF171114.toInt()
        c.drawRoundRect(tg, tg.height() / 2f, tg.height() / 2f, Art.fill)
        if (enabled) {
            Art.fill.shader = LinearGradient(tg.left, tg.top, tg.right, tg.bottom,
                intArrayOf(Palette.ACCENT, Palette.ACCENT_DARK, Palette.BURGUNDY),
                floatArrayOf(0f, 0.55f, 1f), Shader.TileMode.CLAMP)
            c.drawRoundRect(tg, tg.height() / 2f, tg.height() / 2f, Art.fill)
            Art.fill.shader = null
        }
        Art.stroke.pathEffect = null
        Art.stroke.style = Paint.Style.STROKE
        Art.stroke.color = if (enabled) 0x66FFFFFF else Palette.LINE_SOFT
        Art.stroke.strokeWidth = 1.2f * u
        c.drawRoundRect(tg, tg.height() / 2f, tg.height() / 2f, Art.stroke)
        Art.textC(c, if (enabled) "ON" else "BYPASS", tg.centerX(), tg.centerY(), 9.4f * u,
            if (enabled) Palette.TEXT else Palette.TEXT_DIM, Fonts.monoMedium, Paint.Align.CENTER, 0.12f)
        c.restore()

        // profile selector with prev/next chevrons
        val prow = RectF(left, r.top + 52f * u, right, r.top + 92f * u)
        Art.inset(c, prow, prow.height() / 2f, u, 0xFF151014.toInt(), Palette.LINE_SOFT)
        val prevKey = "fx:prev"
        val nextKey = "fx:next"
        hits.add(Hit(K_FX_PREV, prevKey, RectF(prow.left, prow.top, prow.left + 40f * u, prow.bottom)))
        hits.add(Hit(K_FX_NEXT, nextKey, RectF(prow.right - 40f * u, prow.top, prow.right, prow.bottom)))
        val pPrev = pOf(prevKey)
        val pNext = pOf(nextKey)
        fun chevron(cx: Float, cy: Float, dir: Float, col: Int) {
            val path = Path()
            path.moveTo(cx - dir * 3.2f * u, cy - 6f * u)
            path.lineTo(cx + dir * 3.2f * u, cy)
            path.lineTo(cx - dir * 3.2f * u, cy + 6f * u)
            Art.stroke.pathEffect = null
            Art.stroke.style = Paint.Style.STROKE
            Art.stroke.strokeCap = Paint.Cap.ROUND
            Art.stroke.strokeJoin = Paint.Join.ROUND
            Art.stroke.color = col
            Art.stroke.strokeWidth = 2.1f * u
            c.drawPath(path, Art.stroke)
        }
        chevron(prow.left + 24f * u, prow.centerY(), -1f, if (pPrev > 0.05f) Palette.TEXT else Palette.TEXT_DIM)
        chevron(prow.right - 24f * u, prow.centerY(), 1f, if (pNext > 0.05f) Palette.TEXT else Palette.TEXT_DIM)
        Art.textC(c, fxProfileNames[profIdx], prow.centerX(), prow.centerY(), 13.4f * u,
            if (enabled) Palette.TEXT else Palette.TEXT_DIM, Fonts.semi, Paint.Align.CENTER, 0.1f)

        // five compact FX sliders (0..10.0)
        val fxTop = prow.bottom + 9f * u
        val rowH = (r.bottom - 14f * u - fxTop) / 5f
        for (i in 0 until 5) {
            val y = fxTop + i * rowH
            val key = "fx:$i"
            val p = pOf(key)
            hits.add(Hit(K_FX_SLIDER, key, RectF(left - 4f * u, y, right + 4f * u, y + rowH - 4f * u), pid = i))
            val v = vals.getOrElse(i) { 0 }.coerceIn(0, 100)
            val labelCol = if (enabled) (if (p > 0.05f) Palette.TEXT else Palette.TEXT_DIM) else Palette.TEXT_FAINT
            val valCol = if (enabled) Palette.TEXT else Palette.TEXT_FAINT
            val textCy = y + 10f * u
            Art.textC(c, fxLabels[i], left + 2f * u, textCy, 10.2f * u, labelCol, Fonts.monoMedium, spacing = 0.1f)
            Art.textC(c, String.format(Locale.US, "%.1f", v / 10f), right - 2f * u, textCy, 10.2f * u, valCol,
                Fonts.monoMedium, Paint.Align.RIGHT, 0.04f)
            val track = RectF(left, y + 21f * u, right, y + 32f * u)
            fxTracks[i].set(track)
            Art.fill.shader = null
            Art.fill.alpha = 255
            Art.fill.color = 0xFF130E12.toInt()
            c.drawRoundRect(track, track.height() / 2f, track.height() / 2f, Art.fill)
            val frac = v / 100f
            if (frac > 0.002f) {
                val fillR = RectF(track.left, track.top, track.left + maxOf(track.width() * frac, track.height()), track.bottom)
                c.save()
                val clip = Path()
                clip.addRoundRect(track, track.height() / 2f, track.height() / 2f, Path.Direction.CW)
                c.clipPath(clip)
                if (enabled) {
                    Art.fill.shader = LinearGradient(track.left, track.centerY(), track.right, track.centerY(),
                        intArrayOf(Palette.ACCENT, Palette.ACCENT_BRIGHT, Palette.PINK),
                        floatArrayOf(0f, 0.55f, 1f), Shader.TileMode.CLAMP)
                } else {
                    Art.fill.shader = null
                    Art.fill.color = 0xFF3A2B33.toInt()
                }
                c.drawRect(fillR, Art.fill)
                Art.fill.shader = null
                c.restore()
            }
            Art.stroke.pathEffect = null
            Art.stroke.style = Paint.Style.STROKE
            Art.stroke.color = if (p > 0.05f) 0x55FFFFFF else Palette.LINE_SOFT
            Art.stroke.strokeWidth = 1.0f * u
            c.drawRoundRect(track, track.height() / 2f, track.height() / 2f, Art.stroke)
            if (frac > 0.002f && enabled) {
                val kx = (track.left + track.width() * frac).coerceIn(track.left + track.height() / 2f, track.right - track.height() / 2f)
                Art.fill.shader = null
                Art.fill.alpha = 255
                Art.fill.color = Palette.TEXT
                c.drawCircle(kx, track.centerY(), (5.0f + 1.0f * p) * u, Art.fill)
            }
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
        drawDeck(canvas, u)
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

    /** Host mouse clicks/drags forwarded from the PC in native Control Deck mode. */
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
                        K_FX_SLIDER -> {
                            dragKind = 4
                            dragFxIdx = h.pid
                            dragVal = AppState.audioFxValues.getOrElse(h.pid) { 0 }
                            updateDrag(x, true)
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
            4 -> {
                if (dragFxIdx !in 0 until 5) return
                val track = fxTracks[dragFxIdx]
                val v = sliderValue(track, x)
                if (v != dragVal) {
                    dragVal = v
                    val copy = AppState.audioFxValues.copyOf()
                    copy[dragFxIdx] = v
                    AppState.audioFxValues = copy
                    invalidate()
                }
                sendFx(dragFxIdx, dragVal, force)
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

    private fun sendFx(idx: Int, v: Int, force: Boolean) {
        if (idx !in 0 until 5) return
        val now = SystemClock.uptimeMillis()
        if (!force && now - lastFxMs < 45) return
        if (idx == lastFxIdx && v == lastFxVal && now - lastFxMs < 350) return
        lastFxMs = now
        lastFxIdx = idx
        lastFxVal = v
        listener?.onDeck("Sound FX", "audio_fx", "{\"effect\":$idx,\"value\":$v}")
    }

    private fun cycleFxProfile(delta: Int) {
        val n = fxProfileNames.size
        val next = ((AppState.audioFxProfile + delta) % n + n) % n
        AppState.audioFxProfile = next
        listener?.onDeck("Sound FX profile", "audio_fx", "{\"profile\":$next}")
        invalidate()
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
                4 -> if (dragFxIdx in 0 until 5) {
                    sendFx(dragFxIdx, AppState.audioFxValues.getOrElse(dragFxIdx) { dragVal }, true)
                }
            }
        }
        dragKind = 0
        dragPid = -1
        dragFxIdx = -1
    }

    private fun fire(h: Hit) {
        when (h.kind) {
            K_BTN -> listener?.onDeck(h.label.ifEmpty { h.op }, h.op, h.args)
            K_MASTER_MUTE -> {
                val next = !AppState.masterMuted
                AppState.masterMuted = next
                listener?.onDeck("Master mute", "set_mute", "{\"muted\":$next}")
            }
            K_FX_TOGGLE -> {
                val next = !AppState.audioFxEnabled
                AppState.audioFxEnabled = next
                listener?.onDeck("Sound FX", "audio_fx", "{\"enabled\":$next}")
            }
            K_FX_PREV -> cycleFxProfile(-1)
            K_FX_NEXT -> cycleFxProfile(1)
        }
    }

    companion object {
        private const val K_BTN = 0
        private const val K_MASTER_SLIDER = 2
        private const val K_BRIGHT_SLIDER = 3
        private const val K_APP_SLIDER = 4
        private const val K_MASTER_MUTE = 5
        private const val K_FX_SLIDER = 6
        private const val K_FX_TOGGLE = 7
        private const val K_FX_PREV = 8
        private const val K_FX_NEXT = 9
    }
}
