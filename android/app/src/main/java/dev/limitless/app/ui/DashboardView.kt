package dev.limitless.app.ui

import android.content.Context
import android.graphics.Bitmap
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
    private val pctText = Array(101) { "$it%" }
    private val fxValText = Array(101) { "${it / 10}.${it % 10}" }
    private val railToolsStatic = arrayOf(
        RailTool("shot", "SHOT", Icons.SHOT, "screenshot", "{}", false),
        RailTool("both", "BOTH", Icons.COMBINED_SHOT, "screenshot_combined", "{}", false),
        RailTool("lock", "LOCK", Icons.CURSOR_LOCK, "display_lock", "{}", true),
        RailTool("full", "FULL", Icons.IMMERSIVE, "immersive", "{}", true)
    )
    private val photoGlyphPath = Path().apply {
        moveTo(-0.44f, 0.21f)
        quadTo(-0.44f, 0.32f, -0.32f, 0.32f)
        lineTo(0.32f, 0.32f)
        quadTo(0.44f, 0.32f, 0.44f, 0.21f)
        lineTo(0.44f, -0.04f)
        lineTo(0.16f, -0.31f)
        quadTo(0.11f, -0.39f, 0.05f, -0.31f)
        lineTo(-0.06f, -0.15f)
        lineTo(-0.15f, -0.06f)
        quadTo(-0.21f, -0.03f, -0.25f, 0.03f)
        close()
    }
    private var hsLive = false
    private var hsStream = false
    private var hsFps = Double.NaN
    private var hsLat = Double.NaN
    private var hsText = "STANDBY"
    private var heroAppInit = false
    private var heroAppSrc: String? = null
    private var heroAppMaxW = -1f
    private var heroAppFit = ""
    private var footFpsSrc = Double.NaN
    private var footFpsStr = ""
    private var footLatSrc = Double.NaN
    private var footLatStr = ""
    private var footResultSrc = ""
    private var footResultAt = -1L
    private var footResultFit = ""
    private var tTempSrc = Float.NaN
    private var tTempStr = "N/A"
    private var tCurSrc = 0
    private var tCurStr = "N/A"
    private var tRefSrc = Float.NaN
    private var tRefStr = "0 HZ"
    private var tSwSrc = -1
    private var tShSrc = -1
    private var tStreamStr = "0 x 0"
    private var mixMoreCount = -1
    private var mixMoreText = ""
    private var bgCache: Bitmap? = null
    private var bgW = 0
    private var bgH = 0
    private var geoCache: DeckGeo? = null
    private var geoCacheU = -1f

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
            for (k in pressGoal.keys) {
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
        bgCache?.recycle()
        bgCache = null
        bgW = 0; bgH = 0
        super.onDetachedFromWindow()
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
        x += Art.textW(c, if (live) "LINK ACTIVE" else "LINK STANDBY", x, base, 16f * u, Palette.TEXT_DIM, Fonts.mono, spacing = 0.1f) + 28f * u
        if (fps != null) {
            if (fps != footFpsSrc) {
                footFpsSrc = fps
                footFpsStr = String.format(Locale.US, "%.1f FPS", fps)
            }
            x += Art.textW(c, footFpsStr, x, base, 16f * u, Palette.TEXT_DIM, Fonts.mono, spacing = 0.06f) + 24f * u
        }
        if (lat != null) {
            if (lat != footLatSrc) {
                footLatSrc = lat
                footLatStr = String.format(Locale.US, "%.1f MS", lat)
            }
            x += Art.textW(c, footLatStr, x, base, 16f * u, Palette.TEXT_DIM, Fonts.mono, spacing = 0.06f) + 24f * u
        }
        val nowUp = SystemClock.uptimeMillis()
        val errFresh = !lastResultOk && lastResult.isNotEmpty() && nowUp - lastResultAt < 6000
        if (errFresh) {
            if (lastResultAt != footResultAt || lastResult != footResultSrc) {
                footResultAt = lastResultAt
                footResultSrc = lastResult
                footResultFit = Art.fit(lastResult.uppercase(Locale.US), 14f * u, Fonts.mono, 0.08f, w * 0.48f)
            }
            Art.text(c, footResultFit, w - m, base, 14f * u, Palette.ERROR, Fonts.mono, Paint.Align.RIGHT, 0.08f)
        } else {
            Art.text(c, "EXPAND BEYOND THE LIMITS.", w - m, base, 14f * u, Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.2f)
        }
    }

    // ------------------------------------------------------------------ CONTROL DECK
    private data class RailTool(val key: String, val label: String, val icon: Int, val op: String, val args: String, val active: Boolean)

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

        private fun panelShaderFor(r: RectF, core: Int): LinearGradient = LinearGradient(
            r.left, r.top, r.right, r.bottom,
            intArrayOf(Art.mix(core, 0xFFFFFFFF.toInt(), 0.07f), core, Art.mix(core, 0xFF000000.toInt(), 0.24f)),
            floatArrayOf(0f, 0.46f, 1f), Shader.TileMode.CLAMP
        )

        private fun trackShaderFor(t: RectF, light: Boolean): LinearGradient = LinearGradient(
            0f, t.top, 0f, t.bottom,
            intArrayOf(if (light) 0xFF221C1F.toInt() else 0xFF211B1E.toInt(),
                if (light) 0xFF3A3134.toInt() else 0xFF3B3236.toInt()),
            floatArrayOf(0f, 1f), Shader.TileMode.CLAMP
        )

        private fun fillShaderFor(t: RectF): LinearGradient = LinearGradient(
            0f, t.top, 0f, t.bottom,
            intArrayOf(0xFFFFFFFF.toInt(), 0xFFF7F6F8.toInt(), 0xFFE3E2E6.toInt()),
            floatArrayOf(0f, 0.52f, 1f), Shader.TileMode.CLAMP
        )

        private fun switchShaderFor(r: RectF): LinearGradient = LinearGradient(
            r.left, r.top, r.right, r.bottom,
            intArrayOf(Palette.ACCENT, Palette.BURGUNDY), floatArrayOf(0f, 1f), Shader.TileMode.CLAMP
        )

        private fun redGrad(r: RectF): LinearGradient = LinearGradient(
            r.left, r.top, r.right, r.bottom,
            intArrayOf(Palette.ACCENT, Palette.ACCENT_DARK, Palette.BURGUNDY),
            floatArrayOf(0f, 0.55f, 1f), Shader.TileMode.CLAMP
        )

        val frame = RectF(314f * u, 88f * u, 2246f * u, 1446f * u)
        val frameShader = panelShaderFor(frame, deckFrameCore)
        val sparkCx = mx(140.5f)
        val sparkCy = my(171.5f)
        val rail = rect(121f, 201f, 160f, 497f)
        private val railTileYs = floatArrayOf(my(232f), my(276f), my(320f), my(364f), my(445f))
        val railTileBoxes = Array(5) { i ->
            val cx = rail.centerX(); val cy = railTileYs[i]
            RectF(cx - 24f * u, cy - 24f * u, cx + 24f * u, cy + 24f * u)
        }
        val railTileShaders = Array(5) { i -> redGrad(railTileBoxes[i]) }
        val railTileHits = Array(5) { i ->
            RectF(rail.left - 4f * u, railTileYs[i] - 46f * u, rail.right + 4f * u, railTileYs[i] + 50f * u)
        }
        val taskHit = RectF(
            rail.centerX() - 62f * u, my(480f) - 60f * u,
            rail.centerX() + 62f * u, min(rail.bottom, my(480f) + 58f * u)
        )
        val hero = rect(171f, 151f, 496f, 497f)
        val heroShader = LinearGradient(
            hero.left, hero.top, hero.right, hero.bottom,
            intArrayOf(Palette.ACCENT_BRIGHT, Palette.ACCENT, Palette.BURGUNDY, 0xFF230A11.toInt()),
            floatArrayOf(0f, 0.32f, 0.74f, 1f), Shader.TileMode.CLAMP
        )
        val notchCx = mx(181f)
        val notchCy = my(327f)
        val cameraHit = RectF(
            notchCx - 78f * u, notchCy - 78f * u, notchCx + 78f * u, notchCy + 78f * u
        )
        val cameraShader = redGrad(
            RectF(notchCx - 58f * u, notchCy - 58f * u, notchCx + 58f * u, notchCy + 58f * u)
        )
        val mixer = rect(331f, 397f, 496f, 497f)
        val streamProfileCard = RectF(hero.left + 46f * u, hero.bottom - 295f * u,
            mixer.left - 66f * u, hero.bottom - 54f * u)
        val streamProfileButtons = Array(3) { index ->
            val gap = 9f * u
            val inset = 24f * u
            val w = (streamProfileCard.width() - 2 * inset - 2 * gap) / 3
            val left = streamProfileCard.left + inset + index * (w + gap)
            RectF(left, streamProfileCard.top + 52f * u, left + w, streamProfileCard.top + 121f * u)
        }
        val mixerShader = panelShaderFor(mixer, 0xFF151014.toInt())
        val moat = RectF(
            mixer.left - 44f * u, mixer.top - 44f * u,
            hero.right + 60f * u, hero.bottom + 60f * u
        )
        val mixerPill = RectF(
            mixer.left + 30f * u, mixer.top + 30f * u,
            mixer.left + 244f * u, mixer.top + 76f * u
        )
        private val mixLeft = mixer.left + 30f * u
        private val mixRight = mixer.right - 28f * u
        private val mixTop = mixer.top + 94f * u
        private val mixBottom = mixer.bottom - 42f * u
        val mixerCells = Array(9) { idx ->
            val cellW = (mixRight - mixLeft - 24f * u) / 3f
            val cellH = (mixBottom - mixTop - 20f * u) / 3f
            val col = idx % 3
            val row = idx / 3
            val l = mixLeft + col * (cellW + 12f * u)
            val t = mixTop + row * (cellH + 10f * u)
            RectF(l, t, l + cellW, t + cellH)
        }
        val mixerShaders = Array(9) { i ->
            val cell = mixerCells[i]
            LinearGradient(
                cell.left, cell.top, cell.right, cell.bottom,
                intArrayOf(0xFFEE0039.toInt(), 0xFFB3002B.toInt(), 0xFF54091B.toInt()),
                floatArrayOf(0f, 0.55f, 1f), Shader.TileMode.CLAMP
            )
        }
        val mixerEmpty = run {
            val cx = mixLeft + (mixRight - mixLeft) / 2f
            val cy = mixTop + (mixBottom - mixTop) / 2f
            RectF(cx - 150f * u, cy - 24f * u, cx + 150f * u, cy + 24f * u)
        }
        val mixerDashes = Array(5) { i ->
            val by = mixer.bottom - 21f * u
            if (i == 0) RectF(mixer.left + 34f * u, by, mixer.left + 60f * u, by + 3f * u)
            else {
                val bx = mixer.left + 68f * u + (i - 1) * 20f * u
                RectF(bx, by, bx + 13f * u, by + 3f * u)
            }
        }
        val linkPill = rect(507f, 151f, 620f, 180f)
        val card1 = rect(507f, 189f, 620f, 330f)
        val card1Shader = panelShaderFor(card1, 0xFF1A1418.toInt())
        val masterMuteCx = card1.right - 28f * u - 30f * u
        val masterMuteCy = card1.top + 94f * u
        val masterMuteHit = RectF(
            masterMuteCx - 36f * u, masterMuteCy - 36f * u,
            masterMuteCx + 36f * u, masterMuteCy + 36f * u
        )
        val masterKnob = RectF(
            card1.left + 18f * u, card1.top + 54f * u,
            card1.left + 56f * u, card1.top + 132f * u
        )
        val masterMuteShader = redGrad(
            RectF(masterMuteCx - 28f * u, masterMuteCy - 28f * u, masterMuteCx + 28f * u, masterMuteCy + 28f * u)
        )
        val masterTrackR = RectF(
            card1.left + 80f * u, card1.top + 128f * u,
            card1.right - 28f * u, card1.top + 164f * u
        )
        val masterTrackShader = trackShaderFor(masterTrackR, false)
        val masterFillShader = fillShaderFor(masterTrackR)
        val masterSliderHit = RectF(
            card1.left + 70f * u, card1.top + 112f * u,
            card1.right - 18f * u, card1.top + 172f * u
        )
        val card2 = rect(507f, 240f, 620f, 365f)
        val card2Shader = panelShaderFor(card2, 0xFF1A1418.toInt())
        private val dispX = card2.left + 80f * u
        private val dispRight = card2.right - 28f * u
        private val dispBw = (dispRight - dispX - 12f * u) / 2f
        private val dispTop = card2.top + 56f * u
        private val dispBottom = card2.top + 160f * u
        val lockRect = RectF(dispX, dispTop, dispX + dispBw, dispBottom)
        val immRect = RectF(dispX + dispBw + 12f * u, dispTop, dispRight, dispBottom)
        val displayKnob = RectF(
            card2.left + 18f * u, card2.top + 42f * u,
            card2.left + 56f * u, card2.top + 114f * u
        )
        val lockSw = RectF(
            lockRect.centerX() - 23f * u, lockRect.bottom - 36f * u,
            lockRect.centerX() + 23f * u, lockRect.bottom - 14f * u
        )
        val immSw = RectF(
            immRect.centerX() - 23f * u, immRect.bottom - 36f * u,
            immRect.centerX() + 23f * u, immRect.bottom - 14f * u
        )
        val lockSwShader = switchShaderFor(lockSw)
        val immSwShader = switchShaderFor(immSw)
        val card3 = rect(507f, 290f, 620f, 377f)
        val card3Shadow = RectF(
            card3.left - 2f * u, card3.top + 10f * u,
            card3.right + 2f * u, card3.bottom + 16f * u
        )
        val card3Shader = LinearGradient(
            card3.left, card3.top, card3.right, card3.bottom,
            intArrayOf(0xFFF8F1F3.toInt(), deckCream, deckCreamDeep),
            floatArrayOf(0f, 0.55f, 1f), Shader.TileMode.CLAMP
        )
        val tabletKnob = RectF(
            card3.left + 18f * u, card3.top + 66f * u,
            card3.left + 56f * u, card3.top + 162f * u
        )
        val brightTrackR = RectF(
            card3.left + 80f * u, card3.top + 122f * u,
            card3.right - 28f * u, card3.top + 158f * u
        )
        val brightTrackShader = trackShaderFor(brightTrackR, true)
        val brightFillShader = fillShaderFor(brightTrackR)
        val brightSliderHit = RectF(
            card3.left + 68f * u, card3.top + 106f * u,
            card3.right - 16f * u, card3.top + 168f * u
        )
        val fxPanel = rect(507f, 388f, 620f, 497f)
        val fxShader = panelShaderFor(fxPanel, 0xFF1A1418.toInt())
        private val fxLeft = fxPanel.left + 22f * u
        private val fxRight = fxPanel.right - 22f * u
        val fxToggleR = RectF(fxRight - 82f * u, fxPanel.top + 15f * u, fxRight, fxPanel.top + 43f * u)
        val fxToggleHit = RectF(
            fxToggleR.left - 6f * u, fxToggleR.top - 4f * u,
            fxToggleR.right + 6f * u, fxToggleR.bottom + 4f * u
        )
        val fxToggleShader = redGrad(fxToggleR)
        val fxProw = RectF(fxLeft, fxPanel.top + 52f * u, fxRight, fxPanel.top + 92f * u)
        val fxPrevHit = RectF(fxProw.left, fxProw.top, fxProw.left + 40f * u, fxProw.bottom)
        val fxNextHit = RectF(fxProw.right - 40f * u, fxProw.top, fxProw.right, fxProw.bottom)
        val fxChevronLeft = Path().apply {
            val cx = fxProw.left + 24f * u
            val cy = fxProw.centerY()
            moveTo(cx + 3.2f * u, cy - 6f * u)
            lineTo(cx - 3.2f * u, cy)
            lineTo(cx + 3.2f * u, cy + 6f * u)
        }
        val fxChevronRight = Path().apply {
            val cx = fxProw.right - 24f * u
            val cy = fxProw.centerY()
            moveTo(cx - 3.2f * u, cy - 6f * u)
            lineTo(cx + 3.2f * u, cy)
            lineTo(cx - 3.2f * u, cy + 6f * u)
        }
        private val fxTop = fxProw.bottom + 9f * u
        private val fxRowH = (fxPanel.bottom - 14f * u - fxTop) / 5f
        val fxSliderHits = Array(5) { i ->
            val y = fxTop + i * fxRowH
            RectF(fxLeft - 4f * u, y, fxRight + 4f * u, y + fxRowH - 4f * u)
        }
        val fxTrackRs = Array(5) { i ->
            val y = fxTop + i * fxRowH
            RectF(fxLeft, y + 21f * u, fxRight, y + 32f * u)
        }
        val fxTrackShaders = Array(5) { i ->
            val t = fxTrackRs[i]
            LinearGradient(
                t.left, t.centerY(), t.right, t.centerY(),
                intArrayOf(Palette.ACCENT, Palette.ACCENT_BRIGHT, Palette.PINK),
                floatArrayOf(0f, 0.55f, 1f), Shader.TileMode.CLAMP
            )
        }
    }

    private fun drawCachedBackground(c: Canvas) {
        val w = width
        val h = height
        if (w <= 0 || h <= 0) return
        var bmp = bgCache
        if (bmp == null || bgW != w || bgH != h) {
            bmp?.recycle()
            bmp = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888)
            Art.background(Canvas(bmp), w.toFloat(), h.toFloat())
            bgCache = bmp
            bgW = w
            bgH = h
        }
        c.drawBitmap(bmp, 0f, 0f, null)
    }

    private fun cachedGeo(u: Float): DeckGeo {
        val uu = width / 2560f
        var g = geoCache
        if (g == null || geoCacheU != uu) {
            g = DeckGeo(uu)
            geoCache = g
            geoCacheU = uu
            masterTrack.set(g.masterTrackR)
            brightTrack.set(g.brightTrackR)
            for (i in 0 until 5) fxTracks[i].set(g.fxTrackRs[i])
        }
        return g
    }

    private fun drawDeck(c: Canvas, u: Float) {
        val pc = PcTelemetryStore.latest
        appTracks.clear()
        val g = cachedGeo(u)

        // Outer casing (cached gradient shader; zero clip paths/radials)
        Art.panel(c, g.frame, 66f * u, u, 0xFF1E1418.toInt(), deckFrameCore, g.frameShader)

        drawDeckHero(c, g, u, pc)
        drawDeckRail(c, g, u)
        drawDeckMixer(c, g, u)
        drawDeckRight(c, g, u, pc)
        if (streamProfileAvailable) drawStreamProfiles(c, g, u)
    }

    private fun drawPhotoGlyph(c: Canvas, cx: Float, cy: Float, size: Float, color: Int) {
        Art.fill.shader = null
        Art.fill.alpha = 255
        Art.fill.color = color
        c.drawCircle(cx - size * 0.20f, cy - size * 0.30f, size * 0.115f, Art.fill)
        c.save()
        c.translate(cx, cy)
        c.scale(size, size)
        c.drawPath(photoGlyphPath, Art.fill)
        c.restore()
    }

    private fun drawDeckHero(c: Canvas, g: DeckGeo, u: Float, pc: PcTelemetry?) {
        val hero = g.hero
        Art.gradientPanel(c, hero, 82f * u, u, g.heroShader)
        // watermark mark in the upper right
        Art.mark(c, hero.right - 330f * u, hero.top + 66f * u, 250f * u, 0x16FFFFFF, 8f * u)
        // dark moat carving the mixer cutout out of the hero's bottom-right
        Art.fill.shader = null
        Art.fill.alpha = 255
        Art.fill.color = deckFrameCore
        c.drawRoundRect(g.moat, 72f * u, 72f * u, Art.fill)
        // concave circular notch on the hero's left edge
        c.drawCircle(g.notchCx, g.notchCy, 80f * u, Art.fill)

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
            !live -> { hsLive = false; hsStream = false; "STANDBY" }
            liveStream -> {
                val f = fps ?: 0.0
                val l = lat ?: 0.0
                if (!hsLive || !hsStream || hsFps != f || hsLat != l) {
                    hsLive = true; hsStream = true; hsFps = f; hsLat = l
                    hsText = String.format(Locale.US, "LIVE  %.1f FPS  /  %.1f MS", f, l)
                }
                hsText
            }
            else -> {
                if (!hsLive || hsStream) { hsLive = true; hsStream = false; hsText = "LINKED" }
                hsText
            }
        }
        val sw = Art.measure(status, 13.5f * u, Fonts.monoMedium, 0.1f)
        Art.text(c, status, tr, top, 13.5f * u, if (live) Palette.ON_GRADIENT else Palette.ON_GRADIENT_FAINT, Fonts.monoMedium, Paint.Align.RIGHT, 0.1f)
        Art.dot(c, tr - sw - 16f * u, top - 5f * u, 4.2f * u, if (live) Palette.PINK else Palette.ON_GRADIENT_FAINT)

        // Center: reference picture placeholder + active window title
        val iconCy = g.my(263f)
        drawPhotoGlyph(c, hero.centerX(), iconCy, 132f * u, 0xCCFFFFFF.toInt())
        val app = pc?.activeApp
        val appMaxW = hero.width() - 260f * u
        if (!heroAppInit || app != heroAppSrc || appMaxW != heroAppMaxW) {
            heroAppInit = true
            heroAppSrc = app
            heroAppMaxW = appMaxW
            heroAppFit = Art.fit(app ?: "NO ACTIVE WINDOW", 54f * u, Fonts.semi, -0.02f, appMaxW)
        }
        Art.textC(
            c, heroAppFit,
            hero.centerX(), iconCy + 144f * u, 54f * u,
            if (app != null) Palette.ON_GRADIENT else Palette.ON_GRADIENT_FAINT,
            Fonts.semi, Paint.Align.CENTER, -0.02f
        )

        // Notch circular button (camera override)
        val np = pOf("rail:cam")
        hits.add(Hit(K_BTN, "rail:cam", g.cameraHit,
            op = "camera_override", args = "{}", label = "Camera override"))
        val br = 58f * u
        val camOn = AppState.cameraOverride
        c.save()
        val nsc = 1f - 0.05f * np
        c.scale(nsc, nsc, g.notchCx, g.notchCy)
        if (camOn) {
            Art.fill.shader = g.cameraShader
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

        for (i in 0 until 4) {
            val tool = railToolsStatic[i]
            val key = "rail:${tool.key}"
            val p = pOf(key)
            hits.add(Hit(K_BTN, key, g.railTileHits[i], op = tool.op, args = tool.args, label = tool.key))
            val active = when (i) {
                2 -> AppState.displayLockActive
                3 -> AppState.immersive
                else -> false
            }
            drawRailTile(c, g.railTileBoxes[i], tool.icon, tool.label, active, p, u, g.railTileShaders[i])
        }

        // lower speaker tile
        val spKey = "rail:spkr"
        val spP = pOf(spKey)
        hits.add(Hit(K_BTN, spKey, g.railTileHits[4],
            op = "audio_to_tablet", args = "{}", label = "Speaker override"))
        drawRailTile(c, g.railTileBoxes[4], Icons.SPEAKER, "SPKR", AppState.audioToTablet, spP, u, g.railTileShaders[4])

        // bottom circular task-manager button (mode switching lives only in the Island)
        val botCy = g.my(480f)
        val br = 54f * u
        val bp = pOf("rail:tasks")
        hits.add(Hit(K_BTN, "rail:tasks", g.taskHit, op = "task_manager", args = "{}", label = "Task manager"))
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

    private fun drawRailTile(
        c: Canvas, box: RectF, icon: Int, label: String, active: Boolean, p: Float, u: Float, activeShader: Shader
    ) {
        val cx = box.centerX()
        val cy = box.centerY()
        c.save()
        val k = 0.94f + 0.06f * p
        c.scale(k, k, cx, cy)
        if (active) {
            Art.fill.shader = activeShader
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
        Art.panel(c, r, 52f * u, u, 0xFF1F171B.toInt(), 0xFF151014.toInt(), g.mixerShader)
        val apps = PcTelemetryStore.latest?.mixer ?: emptyList()

        // white header label pill
        val hp = g.mixerPill
        Art.fill.shader = null
        Art.fill.alpha = 255
        Art.fill.color = deckCream
        c.drawRoundRect(hp, hp.height() / 2f, hp.height() / 2f, Art.fill)
        Art.textC(c, "APP AUDIO MIXER", hp.centerX(), hp.centerY(), 13f * u, deckInk, Fonts.monoMedium, Paint.Align.CENTER, 0.1f)
        val note = when {
            apps.isEmpty() -> "NO AUDIO"
            apps.size > 9 -> {
                val extra = apps.size - 9
                if (extra != mixMoreCount) {
                    mixMoreCount = extra
                    mixMoreText = "PER-APP  \u00B7  +$extra MORE"
                }
                mixMoreText
            }
            else -> "PER-APP  \u00B7  WINDOWS SESSIONS"
        }
        Art.textC(c, note, r.right - 28f * u, hp.centerY(), 11f * u, Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.1f)

        val now = SystemClock.uptimeMillis()
        for (idx in 0 until 9) {
            val cell = g.mixerCells[idx]
            val app = apps.getOrNull(idx)
            if (app == null) {
                Art.stroke.pathEffect = null
                Art.stroke.color = 0x33FFFFFF
                Art.stroke.strokeWidth = 1.1f * u
                c.drawRoundRect(cell, cell.height() / 2f, cell.height() / 2f, Art.stroke)
                continue
            }
            val key = "app:${app.pid}"
            val p = pOf(key)
            hits.add(Hit(K_APP_SLIDER, key, cell, pid = app.pid))
            appTracks[app.pid] = cell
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
                val fw = maxOf(cell.width() * vol / 100f, cell.height()).coerceAtMost(cell.width())
                Art.fill.shader = g.mixerShaders[idx]
                Art.fill.alpha = if (app.active) 255 else 205
                c.drawRoundRect(cell.left, cell.top, cell.left + fw, cell.bottom, rad, rad, Art.fill)
                Art.fill.shader = null
                Art.fill.alpha = 255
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
            Art.textC(c, pctText[vol.coerceIn(0, 100)], cell.right - 14f * u, cell.centerY(), 12.5f * u,
                if (app.muted) Palette.TEXT_FAINT else Palette.TEXT, Fonts.monoMedium, Paint.Align.RIGHT)
            c.restore()
        }
        if (apps.isEmpty()) {
            val cr = g.mixerEmpty
            Art.fill.shader = null
            Art.fill.alpha = 255
            Art.fill.color = 0xF0151014.toInt()
            c.drawRoundRect(cr, cr.height() / 2f, cr.height() / 2f, Art.fill)
            Art.stroke.pathEffect = null
            Art.stroke.color = Palette.LINE_SOFT
            Art.stroke.strokeWidth = 1.1f * u
            c.drawRoundRect(cr, cr.height() / 2f, cr.height() / 2f, Art.stroke)
            Art.textC(c, "NO ACTIVE AUDIO APPS", cr.centerX(), cr.centerY(), 12.5f * u, Palette.TEXT_FAINT, Fonts.monoMedium, Paint.Align.CENTER, 0.1f)
        }
        // subtle bottom marker dashes (reference detail)
        Art.fill.shader = null
        Art.fill.alpha = 255
        for (i in 0 until 5) {
            Art.fill.color = if (i == 0) 0xAAFFFFFF.toInt() else 0x33FFFFFF
            c.drawRoundRect(g.mixerDashes[i], 1.5f * u, 1.5f * u, Art.fill)
        }
    }

    private fun drawDeckRight(c: Canvas, g: DeckGeo, u: Float, pc: PcTelemetry?) {
        drawDeckLinkPill(c, g.linkPill, u)
        drawDeckMaster(c, g, u)
        drawDeckDisplay(c, g, u)
        drawDeckTablet(c, g, u)
        drawDeckSoundFx(c, g, u)
    }

    private fun drawDeckKnob(c: Canvas, k: RectF, u: Float, lit: Boolean) {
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
        Art.panel(c, card, 52f * u, u, 0xFF20181C.toInt(), 0xFF1A1418.toInt(), g.card1Shader)
        val known = AppState.masterKnown || dragKind == 1
        val vol = if (dragKind == 1) dragVal else AppState.masterVolume
        val muted = AppState.masterMuted
        drawDeckKnob(c, g.masterKnob, u, muted)
        val x = card.left + 80f * u
        val top = card.top
        Art.text(c, "MASTER AUDIO", x, top + 38f * u, 13.5f * u, Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.14f)
        Art.text(c, if (known) pctText[vol.coerceIn(0, 100)] else "--%", x - 2f * u, top + 112f * u, 54f * u,
            if (muted) Palette.TEXT_DIM else Palette.TEXT, Fonts.semi, spacing = -0.02f)
        val mcx = g.masterMuteCx
        val mcy = g.masterMuteCy
        val mr = 28f * u
        hits.add(Hit(K_MASTER_MUTE, "mute_master", g.masterMuteHit))
        val mh = pOf("mute_master") > 0.05f
        if (muted) {
            Art.fill.shader = g.masterMuteShader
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
        val track = g.masterTrackR
        hits.add(Hit(K_MASTER_SLIDER, "master", g.masterSliderHit))
        Art.slider(c, track, if (known) vol / 100f else 0f, u, active = true, dim = muted,
            icon = if (muted) Icons.MUTE else Icons.VOLUME,
            pressed = dragKind == 1 || pOf("master") > 0.05f,
            trackShader = g.masterTrackShader, fillShader = g.masterFillShader)
    }

    private val streamProfileNames = arrayOf("Normal", "Fluidity Preferred", "Quality Preferred")
    private val streamProfileValues = arrayOf("normal", "fluidity", "quality")
    private var selectedStreamProfile = 0
    private var streamProfileAvailable = false
    private var streamProfileLite = false
    private var lastStreamDescription = "Last stream  N/A"
    private var lastStreamBitrate = "Measured bitrate  N/A"

    fun clearStreamProfile() {
        updateStreamProfile(0, false, false, 0, 0, 0, 0, 0)
    }

    fun updateStreamProfile(selected: Int, lite: Boolean, available: Boolean, width: Int, height: Int,
                            fps: Int, targetMbps: Int, measuredMbpsX100: Int) {
        selectedStreamProfile = selected
        streamProfileAvailable = available
        streamProfileLite = lite
        lastStreamDescription = if (width > 0 && height > 0 && fps > 0 && targetMbps > 0) {
            "Last  ${width}×${height} · ${fps} fps · ${targetMbps} Mbps target"
        } else "Last stream  N/A"
        lastStreamBitrate = if (measuredMbpsX100 > 0) {
            String.format(Locale.US, "Measured  %.2f Mbps", measuredMbpsX100 / 100.0)
        } else "Measured bitrate  N/A"
        invalidate()
    }

    private fun drawStreamProfiles(c: Canvas, g: DeckGeo, u: Float) {
        val card = g.streamProfileCard
        Art.panel(c, card, 34f * u, u, 0xFF28151C.toInt(), 0xFF1A1418.toInt())
        val left = card.left + 24f * u
        val top = card.top
        Art.text(c, if (streamProfileLite) "AC PROFILE · USB2 LITE ACTIVE" else "STREAM PROFILE",
            left, top + 34f * u, 15.5f * u, Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.08f)
        for (i in streamProfileNames.indices) {
            val r = g.streamProfileButtons[i]
            val name = streamProfileNames[i]
            val key = "stream-profile-$i"
            val selected = selectedStreamProfile == i
            val pressed = pOf(key) > 0.05f
            val fill = if (selected) Palette.BURGUNDY else 0xFF171114.toInt()
            Art.inset(c, r, 16f * u, u, fill, if (pressed || selected) Palette.ACCENT_BRIGHT else Palette.LINE_SOFT)
            Art.textC(c, name, r.centerX(), r.centerY(), 13.5f * u,
                if (selected) Palette.TEXT else Palette.TEXT_DIM, Fonts.semi, Paint.Align.CENTER)
            hits.add(Hit(K_BTN, key, r, op = "stream_profile",
                args = """{"profile":"${streamProfileValues[i]}"}""", label = name))
        }
        Art.text(c, lastStreamDescription, left, top + 153f * u, 14f * u, Palette.TEXT, Fonts.mono)
        Art.text(c, lastStreamBitrate, left, top + 179f * u, 14f * u, Palette.TEXT_DIM, Fonts.mono)
        Art.text(c, if (streamProfileLite) "USB2 Lite  1920×1200 · 60 fps" else "Tap a profile to apply and open Display",
            left, top + 215f * u, 13.5f * u, Palette.TEXT_DIM, Fonts.mono)
    }

    private fun drawDeckDisplay(c: Canvas, g: DeckGeo, u: Float) {
        val card = g.card2
        Art.panel(c, card, 52f * u, u, 0xFF20181C.toInt(), 0xFF1A1418.toInt(), g.card2Shader)
        val lockOn = AppState.displayLockActive
        val immOn = AppState.immersive
        drawDeckKnob(c, g.displayKnob, u, lockOn || immOn)
        val x = card.left + 80f * u
        val top = card.top
        Art.text(c, "DISPLAY", x, top + 36f * u, 13.5f * u, Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.14f)

        val lockR = g.lockRect
        val immR = g.immRect
        hits.add(Hit(K_BTN, "lock", lockR, op = "display_lock", args = "{}", label = "Display lock"))
        hits.add(Hit(K_BTN, "imm", immR, op = "immersive", args = "{}", label = "Immersive mode"))
        drawDeckToggle(c, lockR, u, Icons.CURSOR_LOCK, "LOCK", lockOn, pOf("lock"), g.lockSw, g.lockSwShader)
        drawDeckToggle(c, immR, u, Icons.IMMERSIVE, "IMMERSIVE", immOn, pOf("imm"), g.immSw, g.immSwShader)
    }

    private fun drawDeckToggle(
        c: Canvas, r: RectF, u: Float, icon: Int, label: String, on: Boolean, p: Float,
        sw: RectF, swShader: Shader
    ) {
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
        c.save()
        c.scale(1f - 0.05f * p, 1f - 0.05f * p, sw.centerX(), sw.centerY())
        Art.switch(c, sw, on, u, onShader = swShader)
        c.restore()
    }

    private fun drawDeckTablet(c: Canvas, g: DeckGeo, u: Float) {
        val card = g.card3
        val rad = 52f * u
        Art.fill.shader = null
        Art.fill.alpha = 255
        Art.fill.color = 0x66000000
        c.drawRoundRect(g.card3Shadow, rad, rad, Art.fill)
        Art.fill.shader = g.card3Shader
        Art.fill.alpha = 255
        c.drawRoundRect(card, rad, rad, Art.fill)
        Art.fill.shader = null

        // dark knob outline on the light card
        val knob = g.tabletKnob
        Art.stroke.pathEffect = null
        Art.stroke.color = 0x33171013
        Art.stroke.strokeWidth = 1.4f * u
        c.drawRoundRect(knob, knob.width() / 2f, knob.width() / 2f, Art.stroke)

        val x = card.left + 80f * u
        val right = card.right - 28f * u
        val top = card.top
        Art.text(c, "TABLET", x, top + 38f * u, 13.5f * u, deckInkDim, Fonts.monoMedium, spacing = 0.14f)

        val bright = if (dragKind == 2) dragVal else AppState.tabletBrightness
        Art.text(c, pctText[bright.coerceIn(0, 100)], x - 2f * u, top + 104f * u, 46f * u, deckInk, Fonts.semi, spacing = -0.02f)
        val pct = AppState.tabletBatteryPct
        Art.text(c, if (pct >= 0) pctText[pct.coerceIn(0, 100)] else "N/A", right, top + 84f * u, 26f * u, if (pct >= 0) deckInk else deckInkDim, Fonts.semi, Paint.Align.RIGHT, -0.01f)
        val batSub = if (pct < 0) "BATTERY  N/A" else if (AppState.tabletCharging) "BATTERY  CHARGING" else "BATTERY  ON BATTERY"
        Art.text(c, batSub, right, top + 104f * u, 10.5f * u, if (AppState.tabletCharging) Palette.BURGUNDY else deckInkDim, Fonts.mono, Paint.Align.RIGHT, 0.06f)

        val track = g.brightTrackR
        hits.add(Hit(K_BRIGHT_SLIDER, "brightness", g.brightSliderHit))
        Art.slider(c, track, bright / 100f, u, active = true, dim = false,
            icon = Icons.BRIGHTNESS, pressed = dragKind == 2 || pOf("brightness") > 0.05f, lightCard = true,
            trackShader = g.brightTrackShader, fillShader = g.brightFillShader)

        Art.hr(c, x, right, top + 176f * u, 0x22171013, 1.1f * u)

        val tempSrc = AppState.tabletTempC
        if (tempSrc != tTempSrc) {
            tTempSrc = tempSrc
            tTempStr = if (tempSrc > 0f) String.format(Locale.US, "%.1f\u00B0C", tempSrc) else "N/A"
        }
        val curSrc = AppState.tabletCurrentUa
        if (curSrc != tCurSrc) {
            tCurSrc = curSrc
            tCurStr = if (curSrc != 0) String.format(Locale.US, "%.2f A", abs(curSrc) / 1_000_000.0) else "N/A"
        }
        val refSrc = AppState.refreshHz
        if (refSrc != tRefSrc) {
            tRefSrc = refSrc
            tRefStr = String.format(Locale.US, "%d HZ", refSrc.roundToInt())
        }
        val sw = AppState.streamWidth
        val sh = AppState.streamHeight
        if (sw != tSwSrc || sh != tShSrc) {
            tSwSrc = sw
            tShSrc = sh
            tStreamStr = String.format(Locale.US, "%d x %d", sw, sh)
        }
        val startY = top + 204f * u
        val step = 29f * u
        var y = startY
        Art.text(c, "TEMPERATURE", x, y, 10.5f * u, deckInkDim, Fonts.mono, spacing = 0.1f)
        Art.text(c, tTempStr, right, y, 13.5f * u, if (tTempStr == "N/A") deckInkDim else deckInk, Fonts.monoMedium, Paint.Align.RIGHT, 0.02f)
        y += step
        Art.hr(c, x, right, y - 17f * u, 0x1A171013, 1.0f * u)
        Art.text(c, "CURRENT", x, y, 10.5f * u, deckInkDim, Fonts.mono, spacing = 0.1f)
        Art.text(c, tCurStr, right, y, 13.5f * u, if (tCurStr == "N/A") deckInkDim else deckInk, Fonts.monoMedium, Paint.Align.RIGHT, 0.02f)
        y += step
        Art.hr(c, x, right, y - 17f * u, 0x1A171013, 1.0f * u)
        Art.text(c, "REFRESH", x, y, 10.5f * u, deckInkDim, Fonts.mono, spacing = 0.1f)
        Art.text(c, tRefStr, right, y, 13.5f * u, deckInk, Fonts.monoMedium, Paint.Align.RIGHT, 0.02f)
        y += step
        Art.hr(c, x, right, y - 17f * u, 0x1A171013, 1.0f * u)
        Art.text(c, "STREAM", x, y, 10.5f * u, deckInkDim, Fonts.mono, spacing = 0.1f)
        Art.text(c, tStreamStr, right, y, 13.5f * u, deckInk, Fonts.monoMedium, Paint.Align.RIGHT, 0.02f)
    }

    private fun drawDeckSoundFx(c: Canvas, g: DeckGeo, u: Float) {
        val r = g.fxPanel
        Art.panel(c, r, 46f * u, u, 0xFF20181C.toInt(), 0xFF1A1418.toInt(), g.fxShader)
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
        val tg = g.fxToggleR
        hits.add(Hit(K_FX_TOGGLE, "fx:toggle", g.fxToggleHit))
        val tp = pOf("fx:toggle")
        c.save()
        val tsc = 1f - 0.04f * tp
        c.scale(tsc, tsc, tg.centerX(), tg.centerY())
        if (enabled) {
            Art.fill.shader = g.fxToggleShader
            Art.fill.alpha = 255
            c.drawRoundRect(tg, tg.height() / 2f, tg.height() / 2f, Art.fill)
            Art.fill.shader = null
        } else {
            Art.fill.shader = null
            Art.fill.alpha = 255
            Art.fill.color = 0xFF171114.toInt()
            c.drawRoundRect(tg, tg.height() / 2f, tg.height() / 2f, Art.fill)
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
        val prow = g.fxProw
        Art.inset(c, prow, prow.height() / 2f, u, 0xFF151014.toInt(), Palette.LINE_SOFT)
        val prevKey = "fx:prev"
        val nextKey = "fx:next"
        hits.add(Hit(K_FX_PREV, prevKey, g.fxPrevHit))
        hits.add(Hit(K_FX_NEXT, nextKey, g.fxNextHit))
        val pPrev = pOf(prevKey)
        val pNext = pOf(nextKey)
        Art.stroke.pathEffect = null
        Art.stroke.style = Paint.Style.STROKE
        Art.stroke.strokeWidth = 2.1f * u
        Art.stroke.color = if (pPrev > 0.05f) Palette.TEXT else Palette.TEXT_DIM
        c.drawPath(g.fxChevronLeft, Art.stroke)
        Art.stroke.color = if (pNext > 0.05f) Palette.TEXT else Palette.TEXT_DIM
        c.drawPath(g.fxChevronRight, Art.stroke)
        Art.textC(c, fxProfileNames[profIdx], prow.centerX(), prow.centerY(), 13.4f * u,
            if (enabled) Palette.TEXT else Palette.TEXT_DIM, Fonts.semi, Paint.Align.CENTER, 0.1f)

        // five compact FX sliders (0..10.0)
        for (i in 0 until 5) {
            val key = "fx:$i"
            val p = pOf(key)
            hits.add(Hit(K_FX_SLIDER, key, g.fxSliderHits[i], pid = i))
            val v = vals.getOrElse(i) { 0 }.coerceIn(0, 100)
            val labelCol = if (enabled) (if (p > 0.05f) Palette.TEXT else Palette.TEXT_DIM) else Palette.TEXT_FAINT
            val valCol = if (enabled) Palette.TEXT else Palette.TEXT_FAINT
            val track = g.fxTrackRs[i]
            val textCy = track.top - 11f * u
            Art.textC(c, fxLabels[i], left + 2f * u, textCy, 10.2f * u, labelCol, Fonts.monoMedium, spacing = 0.1f)
            Art.textC(c, fxValText[v], right - 2f * u, textCy, 10.2f * u, valCol,
                Fonts.monoMedium, Paint.Align.RIGHT, 0.04f)
            Art.fill.shader = null
            Art.fill.alpha = 255
            Art.fill.color = 0xFF130E12.toInt()
            c.drawRoundRect(track, track.height() / 2f, track.height() / 2f, Art.fill)
            val frac = v / 100f
            if (frac > 0.002f) {
                val trH = track.height()
                val tw = maxOf(track.width() * frac, trH).coerceAtMost(track.width())
                if (enabled) {
                    Art.fill.shader = g.fxTrackShaders[i]
                    Art.fill.alpha = 255
                } else {
                    Art.fill.shader = null
                    Art.fill.alpha = 255
                    Art.fill.color = 0xFF3A2B33.toInt()
                }
                c.drawRoundRect(track.left, track.top, track.left + tw, track.bottom, trH / 2f, trH / 2f, Art.fill)
                Art.fill.shader = null
                Art.fill.alpha = 255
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
        hits.clear()
        val u = width / 2560f
        drawCachedBackground(canvas)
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
