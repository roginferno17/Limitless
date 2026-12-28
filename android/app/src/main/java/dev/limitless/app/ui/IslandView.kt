package dev.limitless.app.ui

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.ColorMatrix
import android.graphics.ColorMatrixColorFilter
import android.graphics.LinearGradient
import android.graphics.Matrix
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RadialGradient
import android.graphics.Rect
import android.graphics.RectF
import android.graphics.Shader
import android.media.AudioManager
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.view.Choreographer
import android.view.MotionEvent
import android.view.View
import dev.limitless.app.core.AppState
import dev.limitless.app.core.MixerApp
import dev.limitless.app.core.PcTelemetryStore
import java.util.Locale
import kotlin.math.abs
import kotlin.math.ceil
import kotlin.math.cos
import kotlin.math.min
import kotlin.math.roundToInt
import kotlin.math.sin

/**
 * Limitless Island - compact liquid-glass command surface that expands from the top-center
 * hover/tap zone. Only DISPLAY and DECK modes are switchable here (the Control Deck has no mode
 * header of its own). Contains a frosted glass mode switcher, master volume (with mute + mixer),
 * tablet brightness, five quick actions and an expandable per-app mixer.
 */
class IslandView(context: Context) : View(context) {
    interface Listener {
        fun onIslandMode(mode: Int)
        fun onIslandAction(label: String, op: String, argsJson: String)
        fun onTabletBrightness(pct: Int)
        fun onIslandExpanded(rectInView: RectF)
        fun onIslandGeometry(rectInView: RectF)
        fun onIslandCollapsed()
    }

    var listener: Listener? = null
    var modeProvider: () -> Int = { 0 }
    private val customPillBmps = arrayOfNulls<Bitmap>(5)
    private val audioMgr = context.getSystemService(Context.AUDIO_SERVICE) as AudioManager
    private val lowSatPaint = Paint(Paint.ANTI_ALIAS_FLAG or Paint.FILTER_BITMAP_FLAG).apply {
        colorFilter = ColorMatrixColorFilter(ColorMatrix().apply { setSaturation(0.14f) })
    }
    private val inactiveBtnPaint = Paint(Paint.ANTI_ALIAS_FLAG or Paint.FILTER_BITMAP_FLAG).apply {
        colorFilter = ColorMatrixColorFilter(ColorMatrix().apply { setSaturation(0.38f) })
    }
    private val pillSrcRect = Rect()
    private val pillTmpRect = RectF()
    private var limitlessDragPill = -1
    private var limitlessDragVal = 0
    private var limitlessDownBtn = -1
    private var limitlessDownHeader = -1
    private var limitlessDownIdle = -1
    private var limitlessHoverKind = 0 // 0=none, 1=header, 2=pill, 3=action, 4=media, 5=seekbar, 6=idleBtn, 7=mixSlider, 8=mixMute
    private var limitlessHoverIdx = -1
    private var limitlessDownMedia = -1
    private var limitlessDraggingSeek = false
    private var limitlessHeroWidthFrac = 0f // 0f = compact idle (919 uu), 1f = full music (1280 uu)
    private var limitlessLastSentPanelW = -1f
    private var limitlessMixerOpen = false
    private var limitlessMixerH = 0f
    private var limitlessMixerVel = 0f
    private var limitlessLastGeoTargetH = -1f
    private var limitlessDragMixerPid = -1
    private var limitlessDragMixerVal = 0
    private var limitlessDownMixerMutePid = -1
    private val mixRowScratch = RectF()
    private val mixTrackScratch = RectF()
    private val mixMuteScratch = RectF()
    private val basePanelScratch = RectF()
    private val ditherHero = DitherMusicHero()
    private val cardLocalScratch = RectF()
    private val heroCardScratch = RectF()
    private val heroClipPath = Path()
    private val orbMatrix = Matrix()
    private val orbShaders = arrayOfNulls<RadialGradient>(3)
    private val orbShaderColors = IntArray(3)
    private val orbAlphas = floatArrayOf(0.92f, 0.85f, 0.80f)
    private var cachedCardBgShader: LinearGradient? = null
    private val cachedCardColors = IntArray(3)
    private val cachedCardRect = RectF()

    fun setSpotifyMedia(
        active: Boolean,
        playbackState: Int,
        artPending: Boolean,
        title: String,
        artist: String,
        posSec: Float,
        durSec: Int
    ) {
        ditherHero.setSpotifyMedia(active, playbackState, artPending, title, artist, posSec, durSec)
        // The mixer button is only there without music; don't strand an open mixer behind the player.
        if (active && limitlessMixerOpen) toggleLimitlessMixer()
        val hwTarget = if (active) 1f else 0f
        if (!isOpen() && expand <= 0.01f) {
            limitlessHeroWidthFrac = hwTarget
            if (!active) ditherHero.onHostCollapsed()
        } else if (abs(hwTarget - limitlessHeroWidthFrac) > 0.01f) {
            startAnim()
        }
        if (isOpen()) postInvalidateOnAnimation()
    }

    fun setSpotifyArt(trackKey: String, thumbBmp: Bitmap?, shaderBmp: Bitmap?) {
        ditherHero.setSpotifyArt(trackKey, thumbBmp, shaderBmp)
        if (isOpen()) postInvalidateOnAnimation()
    }

    fun setSpotifySpectrum(bass: Float, bands: FloatArray) {
        ditherHero.setSpotifySpectrum(bass, bands)
    }

    private fun heroCardRectFromPanel(panel: RectF, out: RectF) {
        val uu = u()
        out.set(
            panel.left + 19f * uu,
            panel.top + 68f * uu,
            panel.right - 442f * uu,
            panel.top + (1207f / 3f) * uu
        )
    }

    private fun mapCardRectToPanel(panel: RectF, cardLocal: RectF, out: RectF) {
        heroCardRectFromPanel(panel, heroCardScratch)
        val sc = (heroCardScratch.height() / DitherMusicHero.CARD_H).coerceAtLeast(0.01f)
        val ox = heroCardScratch.left
        val oy = heroCardScratch.top
        out.set(ox + cardLocal.left * sc, oy + cardLocal.top * sc, ox + cardLocal.right * sc, oy + cardLocal.bottom * sc)
    }

    private fun limitlessMediaBtnRect(cur: RectF, idx: Int, out: RectF) {
        ditherHero.getMediaBtnRectInCard(idx, cardLocalScratch)
        mapCardRectToPanel(cur, cardLocalScratch, out)
    }

    private fun limitlessSeekbarRect(cur: RectF, out: RectF) {
        ditherHero.getSeekbarRectInCard(cardLocalScratch)
        mapCardRectToPanel(cur, cardLocalScratch, out)
    }

    private fun limitlessIdleBtnRect(basePanel: RectF, idx: Int, out: RectF) {
        ditherHero.getIdleBtnRectInCard(idx, cardLocalScratch)
        mapCardRectToPanel(basePanel, cardLocalScratch, out)
    }

    private fun activeLimitlessMixerApps(): List<MixerApp> = mixerApps().take(6)

    private fun limitlessMixerTargetH(): Float {
        if (!limitlessStyle || !limitlessMixerOpen) return 0f
        val n = activeLimitlessMixerApps().size
        val rowsBottom = if (n == 0) 416f + 62f + 20f else 416f + n * 62f + (n - 1) * 10f + 20f
        return (rowsBottom - 429.6f).coerceAtLeast(0f)
    }

    private fun basePanelRectInto(out: RectF): RectF {
        val uu = u()
        val pw = activePanelW() * uu
        val ph = activeBaseH() * uu
        val left = (width.toFloat() - pw) / 2f
        out.set(left, TOP * uu, left + pw, TOP * uu + ph)
        return out
    }

    private fun lMixRowRect(basePanel: RectF, idx: Int, uu: Float, out: RectF) {
        val t = basePanel.top + (416f + idx * 72f) * uu
        out.set(basePanel.left + 19f * uu, t, basePanel.right - 19f * uu, t + 62f * uu)
    }

    private fun lMixTrackRect(row: RectF, uu: Float, out: RectF) {
        out.set(row.left + 250f * uu, row.top + 10f * uu, row.right - 134f * uu, row.bottom - 10f * uu)
    }

    private fun lMixMuteRect(row: RectF, uu: Float, out: RectF) {
        val cx = row.right - 38f * uu
        val cy = row.centerY()
        val r = 20f * uu
        out.set(cx - r, cy - r, cx + r, cy + r)
    }

    private fun seekFracFromX(cur: RectF, x: Float): Float {
        heroCardRectFromPanel(cur, heroCardScratch)
        val sc = (heroCardScratch.height() / DitherMusicHero.CARD_H).coerceAtLeast(0.01f)
        return ditherHero.fracFromCardX((x - heroCardScratch.left) / sc)
    }
    private var headerSlide = -1f // 0f = Display, 1f = Void (initialized on first draw)
    private var lastHeaderSlideMs = 0L
    private val headerPath = Path()
    private val defaultGradColors = intArrayOf(
        0xFF140609.toInt(),
        0xFF72212B.toInt(),
        0xFF962D38.toInt(),
        0xFF421218.toInt()
    )
    private val curGradColors = defaultGradColors.copyOf()
    private val targetGradColors = defaultGradColors.copyOf()
    private val defaultCardColors = intArrayOf(
        0xFF9E3440.toInt(),
        0xFF832834.toInt(),
        0xFF621B24.toInt()
    )
    private val curCardColors = defaultCardColors.copyOf()
    private var gradPhase = 0f
    private var lastGradMs = 0L

    fun setGradientPalette(active: Boolean, colors: IntArray) {
        val src = if (active && colors.size >= 4) colors else defaultGradColors
        for (i in 0..3) targetGradColors[i] = src[i]
        if (!isOpen() && expand <= 0.01f) {
            for (i in 0..3) curGradColors[i] = targetGradColors[i]
        }
        if (lastGradMs == 0L) lastGradMs = SystemClock.uptimeMillis()
        if (isOpen()) postInvalidateOnAnimation()
    }

    private fun lerpColor(a: Int, b: Int, t: Float): Int {
        val ar = (a ushr 16) and 0xFF
        val ag = (a ushr 8) and 0xFF
        val ab = a and 0xFF
        val br = (b ushr 16) and 0xFF
        val bg = (b ushr 8) and 0xFF
        val bb = b and 0xFF
        val r = if (abs(br - ar) <= 2) br else (ar + (br - ar) * t).roundToInt().coerceIn(0, 255)
        val g = if (abs(bg - ag) <= 2) bg else (ag + (bg - ag) * t).roundToInt().coerceIn(0, 255)
        val bl = if (abs(bb - ab) <= 2) bb else (ab + (bb - ab) * t).roundToInt().coerceIn(0, 255)
        return (0xFF shl 24) or (r shl 16) or (g shl 8) or bl
    }

    private fun drawAppleMusicGradient(c: Canvas, cur: RectF, rad: Float, uu: Float, alpha: Float) {
        val now = SystemClock.uptimeMillis()
        val dt = if (lastGradMs == 0L) 0.016f else ((now - lastGradMs).coerceIn(1L, 64L) / 1000f)
        lastGradMs = now
        gradPhase += dt * 0.45f
        val colorT = (dt * 2.8f).coerceIn(0f, 1f)
        for (i in 0..3) {
            if (curGradColors[i] != targetGradColors[i]) {
                curGradColors[i] = lerpColor(curGradColors[i], targetGradColors[i], colorT)
            }
        }

        c.save()
        panelClip.reset()
        panelClip.addRoundRect(cur, rad, rad, Path.Direction.CW)
        c.clipPath(panelClip)

        fillPaint.shader = null
        fillPaint.color = withAlpha(curGradColors[0], alpha)
        c.drawRect(cur, fillPaint)

        val w = cur.width().coerceAtLeast(1f)
        val h = cur.height().coerceAtLeast(1f)
        val cx = cur.centerX()
        val cy = cur.centerY()

        // 3 drifting Apple-Music-style radial color orbs (unit-radius cached shaders + Matrix)
        for (i in 0..2) {
            val cOrb = curGradColors[i + 1]
            if (orbShaders[i] == null || orbShaderColors[i] != cOrb) {
                orbShaderColors[i] = cOrb
                orbShaders[i] = RadialGradient(
                    0f, 0f, 1f,
                    intArrayOf(cOrb, cOrb and 0x00FFFFFF),
                    floatArrayOf(0f, 1f), Shader.TileMode.CLAMP
                )
            }
        }
        drawOrb(c, cur, 0, cx + sin(gradPhase * 0.71f) * w * 0.32f, cy + cos(gradPhase * 0.53f) * h * 0.34f, w * 0.68f, alpha)
        drawOrb(c, cur, 1, cx + cos(gradPhase * 0.59f + 1.8f) * w * 0.34f, cy + sin(gradPhase * 0.67f + 0.9f) * h * 0.36f, w * 0.62f, alpha)
        drawOrb(c, cur, 2, cx + sin(gradPhase * 0.43f + 3.4f) * w * 0.28f, cy + cos(gradPhase * 0.79f + 2.2f) * h * 0.32f, w * 0.58f, alpha)

        fillPaint.alpha = 255
        fillPaint.shader = null
        c.restore()

        borderPaint.shader = null
        borderPaint.color = withAlpha(0x38FFFFFF, alpha)
        borderPaint.strokeWidth = 1.4f * uu
        c.drawRoundRect(cur, rad, rad, borderPaint)
    }
    private fun drawOrb(c: Canvas, bounds: RectF, idx: Int, ox: Float, oy: Float, radius: Float, alpha: Float) {
        val sh = orbShaders[idx] ?: return
        val r = radius.coerceAtLeast(1f)
        orbMatrix.setScale(r, r)
        orbMatrix.postTranslate(ox, oy)
        sh.setLocalMatrix(orbMatrix)
        fillPaint.shader = sh
        fillPaint.alpha = (orbAlphas[idx] * alpha * 255f).roundToInt().coerceIn(0, 255)
        c.drawRect(bounds, fillPaint)
    }

    private var lastVolMs = 0L
    private var lastAppliedVolStep = -1
    @Volatile private var pendingVolStep = -1
    private var volHoldPct = 0
    private var volHoldUntil = 0L
    private val volExec = java.util.concurrent.Executors.newSingleThreadExecutor()

    private fun getTabletVolumePct(): Int {
        if (SystemClock.uptimeMillis() < volHoldUntil) return volHoldPct
        val max = audioMgr.getStreamMaxVolume(AudioManager.STREAM_MUSIC).coerceAtLeast(1)
        val cur = audioMgr.getStreamVolume(AudioManager.STREAM_MUSIC)
        return (cur * 100f / max).roundToInt().coerceIn(0, 100)
    }

    private fun getLimitlessActiveVolumePct(): Int {
        return if (AppState.audioToTablet) getTabletVolumePct() else AppState.masterVolume.coerceIn(0, 100)
    }

    private fun applyLimitlessVolumePct(pct: Int, force: Boolean) {
        val v = pct.coerceIn(0, 100)
        if (AppState.audioToTablet) {
            setTabletVolumePct(v, force)
        } else {
            AppState.masterVolume = v
            sendVolume(v, force)
        }
    }

    private fun setTabletVolumePct(pct: Int, force: Boolean = false) {
        val v = pct.coerceIn(0, 100)
        val max = audioMgr.getStreamMaxVolume(AudioManager.STREAM_MUSIC).coerceAtLeast(1)
        val step = (v * max / 100f).roundToInt().coerceIn(0, max)
        volHoldPct = v
        volHoldUntil = SystemClock.uptimeMillis() + 220L
        val now = SystemClock.uptimeMillis()
        if (step == lastAppliedVolStep && !force) return
        if (!force && now - lastVolMs < 28L) return
        lastVolMs = now
        lastAppliedVolStep = step
        val prevPending = pendingVolStep
        pendingVolStep = step
        if (prevPending == -1 || force) {
            volExec.execute {
                while (true) {
                    val s = pendingVolStep
                    pendingVolStep = -1
                    if (s < 0) break
                    try {
                        audioMgr.setStreamVolume(AudioManager.STREAM_MUSIC, s, 0)
                    } catch (_: Throwable) {
                    }
                }
            }
        }
    }

    private fun limitlessHeaderBtnRect(cur: RectF, idx: Int, out: RectF) {
        val uu = u()
        val xL = 85f / 3f
        val xM = 463f / 3f
        val xR = 838f / 3f
        val skew = 32f / 3f
        val x0 = if (idx == 0) xL else xM
        val x1 = if (idx == 0) (xM + skew) else (xR + skew)
        out.set(
            cur.left + x0 * uu,
            cur.top + (42f / 3f) * uu,
            cur.left + x1 * uu,
            cur.top + (162f / 3f) * uu
        )
    }

    private fun limitlessPillRect(cur: RectF, idx: Int, out: RectF) {
        val uu = u()
        val lOff = (if (idx == 0) 1243f else 1241f) / 3f
        val rOff = 73f / 3f
        val tOff = (if (idx == 0) 212f else 566f) / 3f
        val bOff = (if (idx == 0) 496f else 848f) / 3f
        out.set(
            cur.right - lOff * uu,
            cur.top + tOff * uu,
            cur.right - rOff * uu,
            cur.top + bOff * uu
        )
    }

    private fun limitlessActionBtnRect(cur: RectF, idx: Int, out: RectF) {
        val uu = u()
        val rOff = (3840f - 2598f - idx * 405f) / 3f
        out.set(
            cur.right - rOff * uu,
            cur.top + (921f / 3f) * uu,
            cur.right - (rOff - 119f) * uu,
            cur.top + (1200f / 3f) * uu
        )
    }

    private var customOverlayBmp: Bitmap? = null
    private var overlayX = 0f
    private var overlayY = 0f
    private var overlayW = 0f
    private var overlayH = 0f

    fun setCustomOverlay(bmp: Bitmap?, x: Float, y: Float, w: Float, h: Float) {
        val old = customOverlayBmp
        customOverlayBmp = bmp
        overlayX = x
        overlayY = y
        overlayW = w
        overlayH = h
        if (old != null && old !== bmp && !old.isRecycled) old.recycle()
        invalidate()
    }

    fun setCustomPillBitmap(index: Int, bmp: Bitmap?) {
        if (index !in 0..4) return
        val old = customPillBmps[index]
        customPillBmps[index] = bmp
        if (old != null && old !== bmp && !old.isRecycled) old.recycle()
        invalidate()
    }

    var hoverMs = 250
    var dismissMs = 400
    var animMs = 220
    var pinned = false
    private var zoneCenterPermille = 500
    private var zoneWidthPermille = 340
    private var zoneHeightPx = 64 // host value is in stream pixels (stream height 1200)

    private enum class St { HIDDEN, ARMED, EXPANDED, COLLAPSING }
    private var state = St.HIDDEN

    // design coordinates on the 2560-wide canvas, scaled by u = width / 2560
    private val DESIGN_W = 2560f
    private val PILL_W = 214f
    private val PILL_H = 44f
    private val PANEL_W = 860f
    private val BASE_H = 312f
    private val MIXER_H = 174f
    private val TOP = 20f

    // Spring-driven transition state: expand = pill <-> panel, mixer = base <-> base + mixer.
    private var expand = 0f
    private var expandVel = 0f
    private var expandTarget = 0f
    private var mixer = 0f
    private var mixerVel = 0f
    private var mixerTarget = false
    private var mixerAnimating = false
    private var animating = false
    private var lastFrameNs = 0L
    private var springOmega = 22.5f
    private var springK = 22.5f * 22.5f
    private var springC = 2f * 0.88f * 22.5f

    // Content is rendered once into a bitmap at the start of a transition and reused for every
    // animation frame (the shell stays live) so the 120 Hz morph never re-records all card shaders.
    private var snapBmp: Bitmap? = null
    private var snapCanvas: Canvas? = null
    private var snapW = 0
    private var snapH = 0
    private var snapValid = false
    private var snapIncludesMixer = false
    private var lastContentSig = 0L
    private val contentPaint = Paint(Paint.ANTI_ALIAS_FLAG or Paint.FILTER_BITMAP_FLAG or Paint.DITHER_FLAG)
    private val panelClip = Path()
    private val glassClip = Path()
    private val dstRect = RectF()
    private val scratchRect = RectF()
    private val dirtyRect = RectF()
    private val drawnRect = RectF()
    private val animRect = RectF()
    private var geoCache: Geo? = null
    private var geoCacheW = -1
    private var geoCacheMixer = false
    private var statusCacheText = ""
    private var statusCacheAt = 0L

    private var dismissPending = false
    private var touchMode = false
    private var suppressHoverUntilExit = false
    private var keybindInvocation = false
    private var limitlessStyle = false
    private var visitedWhileOpen = false
    private var lastCursorVisible = false
    private var hoverHit: Hit? = null
    private var downHit: Hit? = null
    private var lastCursorX = -1f
    private var lastCursorY = -1f

    private var dragKind = 0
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

    private var resultText = ""
    private var resultOk = true
    private var resultUntil = 0L

    private val handler = Handler(Looper.getMainLooper())
    private val hoverRunnable = Runnable { if (state == St.ARMED) { touchMode = false; expandNow() } }
    private val autoCollapse = Runnable { if (state == St.EXPANDED && touchMode) collapseNow() }
    private val dismissRunnable = Runnable {
        dismissPending = false
        if (state == St.EXPANDED && !pinned) collapseNow()
    }
    private val idleFrame = Runnable { if (state == St.EXPANDED) redraw() }
    private val ticker = object : Runnable {
        override fun run() {
            if (state == St.EXPANDED) {
                // Slow liquid-glass caustics while expanded; transition frames are driven by Choreographer.
                if (!animating && !limitlessStyle) redraw()
                handler.postDelayed(this, 70)
            }
        }
    }

    private class Hit(val kind: Int, val value: String, val rect: RectF)

    private val hits = ArrayList<Hit>()
    private val bgPaint = Paint(Paint.ANTI_ALIAS_FLAG)
    private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.STROKE }
    private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG)
    private val iconPaint = Paint(Paint.ANTI_ALIAS_FLAG or Paint.FILTER_BITMAP_FLAG)

    private fun u(): Float = if (width > 0) width / DESIGN_W else 1f

    private fun inZoneAt(x: Float, y: Float): Boolean {
        val w = width.toFloat()
        val h = height.toFloat()
        if (w <= 0f) return false
        val zw = w * zoneWidthPermille / 1000f
        val cx = w * zoneCenterPermille / 1000f
        val zh = zoneHeightPx * (h / 1200f)
        return x >= cx - zw / 2f && x <= cx + zw / 2f && y >= 0f && y <= zh
    }

    private fun activePanelW(): Float = if (limitlessStyle) (1280f - 361f * (1f - limitlessHeroWidthFrac)) else PANEL_W
    private fun activeBaseH(): Float = if (limitlessStyle) 429.6f else BASE_H

    private fun inPanelAt(x: Float, y: Float): Boolean {
        val uu = u()
        val pw = activePanelW() * uu
        val addH = if (limitlessStyle) limitlessMixerTargetH() else if (mixerTarget) MIXER_H else 0f
        val ph = (activeBaseH() + addH) * uu
        val left = (width.toFloat() - pw) / 2f
        val top = TOP * uu
        return x >= left && x <= left + pw && y >= top && y <= top + ph
    }

    private fun finalRect(): RectF {
        val uu = u()
        val w = width.toFloat()
        val pw = activePanelW() * uu
        val addH = if (limitlessStyle) limitlessMixerTargetH() else if (mixerTarget) MIXER_H else 0f
        val ph = (activeBaseH() + addH) * uu
        val left = (w - pw) / 2f
        return RectF(left, TOP * uu, left + pw, TOP * uu + ph)
    }

    private fun currentRectInto(out: RectF): RectF {
        val uu = u()
        val w = width.toFloat()
        val pw = activePanelW() * uu
        val pillW = PILL_W * uu
        val pillH = PILL_H * uu
        val top = TOP * uu
        val e = if (limitlessStyle) expand.coerceIn(0f, 1f) else expand.coerceIn(0f, 1.02f)
        val curW = pillW + (pw - pillW) * e
        val curH = if (limitlessStyle) {
            pillH + (activeBaseH() * uu - pillH) * e + limitlessMixerH.coerceAtLeast(0f) * uu * e
        } else {
            val mx = mixer.coerceIn(0f, 1.02f)
            pillH + (activeBaseH() * uu - pillH) * e + MIXER_H * uu * e * mx
        }
        val left = (w - curW) / 2f
        out.set(left, top, left + curW, top + curH)
        return out
    }

    private var geoCacheLimitless = false

    private fun cachedGeo(): Geo {
        val w = width
        var g = geoCache
        if (g == null || geoCacheW != w || geoCacheMixer != mixerTarget || geoCacheLimitless != limitlessStyle) {
            g = Geo()
            geoCache = g
            geoCacheW = w
            geoCacheMixer = mixerTarget
            geoCacheLimitless = limitlessStyle
        }
        return g
    }

    private fun zoneRect(): RectF {
        val w = width.toFloat()
        val h = height.toFloat()
        val zw = w * zoneWidthPermille / 1000f
        val cx = w * zoneCenterPermille / 1000f
        val zh = zoneHeightPx * (h / 1200f)
        return RectF(cx - zw / 2f, 0f, cx + zw / 2f, zh)
    }

    private inner class Geo {
        val u = this@IslandView.u()
        val p = finalRect()
        val pad = 24f * u
        val innerL = p.left + pad
        val innerR = p.right - pad
        val innerW = innerR - innerL
        val headerCy = p.top + 32f * u
        val tabR = RectF(innerL, p.top + 50f * u, innerR, p.top + 90f * u)
        val cardGap = 12f * u
        val cardW = (innerW - cardGap) / 2f
        val cardTop = p.top + 100f * u
        val cardBottom = p.top + 186f * u
        val masterCard = RectF(innerL, cardTop, innerL + cardW, cardBottom)
        val brightCard = RectF(innerR - cardW, cardTop, innerR, cardBottom)
        val masterTrack = RectF(masterCard.left + 18f * u, masterCard.top + 45f * u, masterCard.right - 18f * u, masterCard.top + 79f * u)
        val brightTrack = RectF(brightCard.left + 18f * u, brightCard.top + 45f * u, brightCard.right - 18f * u, brightCard.top + 79f * u)
        val muteCx = masterCard.left + 112f * u
        val muteCy = masterCard.top + 25f * u
        val muteR = 14f * u
        val muteRect = RectF(muteCx - muteR - 6f * u, muteCy - muteR - 6f * u, muteCx + muteR + 6f * u, muteCy + muteR + 6f * u)
        val mixerBtn = RectF(masterCard.left + 134f * u, masterCard.top + 12f * u, masterCard.left + 198f * u, masterCard.top + 38f * u)
        val quickGap = 10f * u
        val quickW = (innerW - 4 * quickGap) / 5f
        val quickTop = p.top + 198f * u
        val quickH = 80f * u
        val dividerY = p.top + 294f * u
        val mixerHeaderCy = p.top + 314f * u
        val gridTop = p.top + 330f * u
        val cellGapX = 12f * u
        val cellGapY = 10f * u
        val cellW = (innerW - cellGapX) / 2f
        val cellH = 62f * u

        fun quickRect(i: Int): RectF {
            val l = innerL + i * (quickW + quickGap)
            return RectF(l, quickTop, l + quickW, quickTop + quickH)
        }

        fun appCellRect(i: Int): RectF {
            val col = i % 2
            val row = i / 2
            val l = innerL + col * (cellW + cellGapX)
            val t = gridTop + row * (cellH + cellGapY)
            return RectF(l, t, l + cellW, t + cellH)
        }

        fun appTrack(cell: RectF): RectF =
            RectF(cell.left + 16f * u, cell.top + 38f * u, cell.right - 16f * u, cell.top + 54f * u)
    }

    private data class Quick(
        val label: String, val sub: String, val icon: Int,
        val labelText: String, val op: String, val args: String, val activeKind: Int
    )

    private fun quickItems(): List<Quick> {
        val lock = AppState.displayLockActive
        val cam = AppState.cameraOverride
        val speaker = AppState.audioToTablet
        val imm = AppState.immersive
        return listOf(
            Quick("LOCK", if (lock) "LOCKED" else "OFF", Icons.CURSOR_LOCK, "Display lock", "display_lock", "{}", if (lock) 1 else 0),
            Quick("SHOT", "SCREEN", Icons.SHOT, "Screenshot", "screenshot", "{}", 0),
            Quick("CAM", if (cam) "ON" else "OFF", Icons.CAMERA, "Camera override", "camera_override", "{}", if (cam) 1 else 0),
            Quick("AUDIO", if (speaker) "TABLET" else "PC", Icons.SPEAKER, "Tablet audio", "audio_to_tablet", "{}", if (speaker) 1 else 0),
            Quick("IMMERSIVE", if (imm) "ON" else "OFF", Icons.IMMERSIVE, "Immersive mode", "immersive", "{}", if (imm) 1 else 0)
        )
    }

    private fun mixerApps(): List<MixerApp> = PcTelemetryStore.latest?.mixer ?: emptyList()

    private fun modeValues(): IntArray = intArrayOf(0, 2)
    private fun modeLabels(): Array<String> = arrayOf("DISPLAY", "DECK")

    // ------------------------------------------------------------------ hit testing
    private fun expandRect(r: RectF, d: Float): RectF = RectF(r.left - d, r.top - d, r.right + d, r.bottom + d)

    private fun rebuildHits() {
        hits.clear()
        if (width == 0) return
        val g = Geo()
        val uu = g.u
        val vals = modeValues()
        val segW = g.tabR.width() / 2f
        for (i in 0..1) {
            hits.add(Hit(H_MODE, vals[i].toString(), RectF(g.tabR.left + i * segW, g.tabR.top, g.tabR.left + (i + 1) * segW, g.tabR.bottom)))
        }
        for (i in 0..4) hits.add(Hit(H_QUICK, i.toString(), g.quickRect(i)))
        hits.add(Hit(H_MUTE_MASTER, "", expandRect(g.muteRect, 0f)))
        hits.add(Hit(H_MIXER_TOGGLE, "", expandRect(g.mixerBtn, 5f * uu)))
        hits.add(Hit(H_MASTER, "", RectF(g.masterCard.left + 12f * uu, g.masterCard.top + 44f * uu, g.masterCard.right - 12f * uu, g.masterCard.top + 82f * uu)))
        hits.add(Hit(H_BRIGHT, "", RectF(g.brightCard.left + 12f * uu, g.brightCard.top + 44f * uu, g.brightCard.right - 12f * uu, g.brightCard.top + 82f * uu)))
        if (mixer > 0.25f) {
            mixerApps().take(4).forEachIndexed { idx, app ->
                val cell = g.appCellRect(idx)
                hits.add(Hit(H_APP_MUTE, app.pid.toString(), RectF(cell.right - 44f * uu, cell.top + 2f * uu, cell.right - 4f * uu, cell.top + 38f * uu)))
                hits.add(Hit(H_APP, app.pid.toString(), RectF(cell.left + 14f * uu, cell.top + 36f * uu, cell.right - 14f * uu, cell.bottom - 2f * uu)))
            }
        }
    }

    private fun hitTest(x: Float, y: Float): Hit? {
        if (hits.isEmpty()) rebuildHits()
        return hits.firstOrNull { it.rect.contains(x, y) }
    }

    private fun sameHit(a: Hit?, b: Hit?): Boolean {
        if (a == null || b == null) return a === b
        return a.kind == b.kind && a.value == b.value
    }

    // ------------------------------------------------------------------ hover / animation control
    fun isOpen(): Boolean = state == St.EXPANDED

    fun isHoveringInteractive(): Boolean {
        if (state != St.EXPANDED) return false
        return if (limitlessStyle) (limitlessHoverKind != 0 || limitlessDragPill >= 0 || limitlessDraggingSeek || limitlessDragMixerPid >= 0) else (hoverHit != null || dragKind != 0)
    }

    private fun updateLimitlessHover(x: Float, y: Float, valid: Boolean): Boolean {
        var nk = 0
        var ni = -1
        if (valid && expand > 0.85f) {
            val basePanel = basePanelRectInto(basePanelScratch)
            for (i in 0..1) {
                limitlessHeaderBtnRect(basePanel, i, pillTmpRect)
                if (pillTmpRect.contains(x, y)) { nk = 1; ni = i; break }
            }
            if (nk == 0) {
                for (i in 0..1) {
                    limitlessPillRect(basePanel, i, pillTmpRect)
                    if (pillTmpRect.contains(x, y)) { nk = 2; ni = i; break }
                }
            }
            if (nk == 0) {
                for (i in 0..2) {
                    limitlessActionBtnRect(basePanel, i, pillTmpRect)
                    if (pillTmpRect.contains(x, y)) { nk = 3; ni = i; break }
                }
            }
            if (nk == 0 && ditherHero.isMediaVisible()) {
                for (i in 0..2) {
                    limitlessMediaBtnRect(basePanel, i, pillTmpRect)
                    if (pillTmpRect.contains(x, y)) { nk = 4; ni = i; break }
                }
            }
            if (nk == 0 && ditherHero.isMediaVisible() && ditherHero.currentDurSec() > 0) {
                limitlessSeekbarRect(basePanel, pillTmpRect)
                if (pillTmpRect.contains(x, y)) { nk = 5; ni = 0 }
            }
            if (nk == 0 && !ditherHero.isMediaVisible()) {
                for (i in 0..2) {
                    limitlessIdleBtnRect(basePanel, i, pillTmpRect)
                    if (pillTmpRect.contains(x, y)) { nk = 6; ni = i; break }
                }
            }
            if (nk == 0 && limitlessMixerOpen && limitlessMixerH > 20f) {
                val uu = u()
                val apps = activeLimitlessMixerApps()
                for ((idx, app) in apps.withIndex()) {
                    lMixRowRect(basePanel, idx, uu, mixRowScratch)
                    if (mixRowScratch.contains(x, y)) {
                        lMixMuteRect(mixRowScratch, uu, mixMuteScratch)
                        if (mixMuteScratch.contains(x, y)) {
                            nk = 8; ni = app.pid; break
                        }
                        lMixTrackRect(mixRowScratch, uu, mixTrackScratch)
                        if (mixTrackScratch.contains(x, y)) {
                            nk = 7; ni = app.pid; break
                        }
                    }
                }
            }
        }
        val changed = (nk != limitlessHoverKind || ni != limitlessHoverIdx)
        limitlessHoverKind = nk
        limitlessHoverIdx = ni
        return changed
    }

    fun forceToggle() {
        if (!keybindInvocation) return
        if (state == St.EXPANDED) collapseNow() else {
            touchMode = false
            expandNow()
            visitedWhileOpen = lastCursorVisible &&
                (inZoneAt(lastCursorX, lastCursorY) || inPanelAt(lastCursorX, lastCursorY))
        }
    }

    /** Host right-click "peek": vanish immediately and stay gone until the cursor leaves the Island. */
    fun dismissByHostRightClick() {
        if (keybindInvocation || state != St.EXPANDED) return
        suppressHoverUntilExit = true
        collapseNow()
    }

    fun expandNow() {
        handler.removeCallbacks(hoverRunnable)
        handler.removeCallbacks(dismissRunnable)
        dismissPending = false
        suppressHoverUntilExit = false
        if (state == St.EXPANDED && expandTarget >= 1f && !animating &&
            abs(mixer - (if (mixerTarget) 1f else 0f)) < 0.01f) return
        state = St.EXPANDED
        hoverHit = null
        mixerAnimating = false
        limitlessLastGeoTargetH = limitlessMixerTargetH()
        if (!limitlessStyle) {
            // Pre-rendered while hovering in ARMED; refresh only if content changed since then.
            val baseSig = contentSignature(false)
            if (!snapValid || baseSig != lastContentSig) captureAnimSnapshot(false)
        }
        expandTarget = 1f
        startAnim()
        listener?.onIslandExpanded(finalRect())
        handler.removeCallbacks(ticker)
        if (!limitlessStyle) handler.postDelayed(ticker, 70)
        redraw()
    }

    fun collapseNow() {
        if (state == St.HIDDEN) return
        handler.removeCallbacks(hoverRunnable)
        handler.removeCallbacks(dismissRunnable)
        handler.removeCallbacks(ticker)
        handler.removeCallbacks(autoCollapse)
        dismissPending = false
        val wasCollapsing = state == St.COLLAPSING
        visitedWhileOpen = false
        if (!limitlessStyle) {
            if (!wasCollapsing) {
                // Reuse the live content cache unless the visible content changed since its last render.
                val includeMixerNow = mixer > 0.5f
                if (!snapValid || contentSignature(includeMixerNow) != lastContentSig) {
                    captureAnimSnapshot(includeMixerNow)
                }
            } else if (!snapValid) {
                captureAnimSnapshot(mixer > 0.5f)
            }
        }
        state = St.COLLAPSING
        mixerAnimating = false
        touchMode = false
        hoverHit = null
        downHit = null
        limitlessDraggingSeek = false
        limitlessDragPill = -1
        limitlessDownBtn = -1
        limitlessDownHeader = -1
        limitlessDownIdle = -1
        limitlessDownMedia = -1
        limitlessDragMixerPid = -1
        limitlessDownMixerMutePid = -1
        limitlessMixerOpen = false
        limitlessLastGeoTargetH = -1f
        limitlessHoverKind = 0
        limitlessHoverIdx = -1
        ditherHero.onPlayPressed(false)
        ditherHero.onSeekCancel()
        ditherHero.onHostCollapsed()
        endDragInternal(false)
        mixerTarget = false
        expandTarget = 0f
        startAnim()
        listener?.onIslandCollapsed()
        redraw()
    }

    private fun startAnim() {
        if (!animating) {
            animating = true
            lastFrameNs = 0L
            Choreographer.getInstance().postFrameCallback(frameCb)
        }
    }

    private val frameCb: Choreographer.FrameCallback = Choreographer.FrameCallback { frameTimeNanos ->
        if (!animating) return@FrameCallback
        val dt = if (lastFrameNs == 0L) 1f / 120f else
            ((frameTimeNanos - lastFrameNs) / 1_000_000_000.0).toFloat().coerceIn(0.001f, 0.032f)
        lastFrameNs = frameTimeNanos
        val mTarget = if (mixerTarget) 1f else 0f
        val lmTarget = if (limitlessStyle) limitlessMixerTargetH() else 0f
        val mk = springK * 1.25f
        val mc = springC * 1.12f
        val steps = ceil(dt / 0.004f).toInt().coerceIn(1, 8)
        val h = dt / steps
        repeat(steps) {
            expandVel += (springK * (expandTarget - expand) - springC * expandVel) * h
            expand += expandVel * h
            mixerVel += (mk * (mTarget - mixer) - mc * mixerVel) * h
            mixer += mixerVel * h
            limitlessMixerVel += (mk * (lmTarget - limitlessMixerH) - mc * limitlessMixerVel) * h
            limitlessMixerH += limitlessMixerVel * h
        }
        if (expand < 0f && expandTarget <= 0f) { expand = 0f; expandVel = 0f }
        if (expand > 1.03f) { expand = 1.03f; if (expandVel > 0f) expandVel = 0f }
        if (mixer < 0f && !mixerTarget) { mixer = 0f; mixerVel = 0f }
        if (mixer > 1.03f) { mixer = 1.03f; if (mixerVel > 0f) mixerVel = 0f }
        if (limitlessMixerH < 0f && lmTarget <= 0f) { limitlessMixerH = 0f; limitlessMixerVel = 0f }
        val eDone = abs(expand - expandTarget) < 0.0008f && abs(expandVel) < 0.012f
        if (eDone) { expand = expandTarget; expandVel = 0f }
        val mDone = abs(mixer - mTarget) < 0.0008f && abs(mixerVel) < 0.012f
        if (mDone) { mixer = mTarget; mixerVel = 0f; mixerAnimating = false }
        val lmDone = abs(limitlessMixerH - lmTarget) < 0.25f && abs(limitlessMixerVel) < 1.5f
        if (lmDone) { limitlessMixerH = lmTarget; limitlessMixerVel = 0f }
        val hwTarget = if (limitlessStyle && ditherHero.isMediaVisible()) 1f else 0f
        val hwDiff = hwTarget - limitlessHeroWidthFrac
        limitlessHeroWidthFrac = if (abs(hwDiff) < 0.002f) hwTarget else (limitlessHeroWidthFrac + hwDiff * (dt * 12f).coerceIn(0f, 1f))
        val hwDone = abs(limitlessHeroWidthFrac - hwTarget) < 0.002f
        if (limitlessStyle && state == St.EXPANDED && (abs(activePanelW() - limitlessLastSentPanelW) > 3f || (hwDone && limitlessLastSentPanelW != activePanelW()))) {
            limitlessLastSentPanelW = activePanelW()
            listener?.onIslandGeometry(finalRect())
        }
        val busy = !eDone || !mDone || !lmDone || !hwDone
        if (!busy) {
            animating = false
            lastFrameNs = 0L
            if (expandTarget <= 0f) {
                state = St.HIDDEN
                limitlessMixerH = 0f
                limitlessMixerVel = 0f
            }
        } else {
            Choreographer.getInstance().postFrameCallback(frameCb)
        }
        redraw()
    }

    private fun smoothstep(edge0: Float, edge1: Float, x: Float): Float {
        if (edge1 <= edge0) return if (x >= edge1) 1f else 0f
        val t = ((x - edge0) / (edge1 - edge0)).coerceIn(0f, 1f)
        return t * t * (3f - 2f * t)
    }

    /** Render the expanded panel's base content once per real data change; transitions reuse the bitmap. */
    private fun captureAnimSnapshot(includeMixer: Boolean) {
        if (width == 0) return
        val uu = u()
        val p = finalRect()
        val fullH = (activeBaseH() + if (!limitlessStyle && includeMixer) MIXER_H else 0f) * uu
        val w = ceil(p.width()).toInt().coerceAtLeast(1)
        val h = ceil(fullH).toInt().coerceAtLeast(1)
        val bmp: Bitmap
        if (snapBmp == null || snapW != w || snapH != h) {
            snapBmp?.recycle()
            bmp = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888)
            snapBmp = bmp
            snapCanvas = Canvas(bmp)
        } else {
            bmp = snapBmp!!
        }
        bmp.eraseColor(Color.TRANSPARENT)
        val cv = snapCanvas ?: Canvas(bmp).also { snapCanvas = it }
        cv.save()
        cv.translate(-p.left, -p.top)
        // Hover/down feedback is drawn as a lightweight live overlay over this canonical cache.
        val savedHover = hoverHit
        val savedDown = downHit
        hoverHit = null
        downHit = null
        drawPanelContent(cv, Geo(), uu, includeMixer)
        hoverHit = savedHover
        downHit = savedDown
        cv.restore()
        snapW = w
        snapH = h
        snapValid = true
        snapIncludesMixer = includeMixer
        lastContentSig = contentSignature(includeMixer)
    }

    /** Cheap hash of everything drawn in the panel so the bitmap is only re-rendered on real changes. */
    private fun contentSignature(includeMixer: Boolean): Long {
        val now = SystemClock.uptimeMillis()
        var h = 17L
        fun mix(v: Long) { h = h * 31 + v }
        fun mixS(s: String?) { mix((s ?: "").hashCode().toLong()) }
        mix(if (limitlessStyle) 1L else 0L)
        mix(modeProvider().toLong())
        mix((if (dragKind == H_MASTER) dragVal else AppState.masterVolume).toLong())
        mix(if (AppState.masterMuted) 1L else 0L)
        mix(if (AppState.masterKnown || dragKind == H_MASTER) 1L else 0L)
        mix((if (dragKind == H_BRIGHT) dragVal else AppState.tabletBrightness).toLong())
        mix(if (AppState.displayLockActive) 1L else 0L)
        mix(if (AppState.cameraOverride) 1L else 0L)
        mix(if (AppState.audioToTablet) 1L else 0L)
        mix(if (AppState.immersive) 1L else 0L)
        mix(if (mixerTarget) 1L else 0L)
        mix(dragKind.toLong())
        mix(dragPid.toLong())
        mix(dragVal.toLong())
        if (includeMixer) {
            val apps = mixerApps().take(4)
            mix(apps.size.toLong())
            for (app in apps) {
                mix(app.pid.toLong())
                mixS(app.name)
                val vol = when {
                    dragKind == H_APP && dragPid == app.pid -> dragVal
                    appOverridePid == app.pid && now < appOverrideUntil -> appOverrideVal
                    else -> app.vol
                }
                mix(vol.toLong())
                mix(if (app.muted) 1L else 0L)
                mix(if (app.active) 1L else 0L)
                mixS(app.icon)
            }
        }
        return h
    }

    private fun drawSnapshotAtOneToOne(c: Canvas, cur: RectF, rad: Float, uu: Float) {
        val bmp = snapBmp ?: return
        if (snapW <= 0 || snapH <= 0) return
        panelClip.reset()
        panelClip.addRoundRect(cur, rad, rad, Path.Direction.CW)
        c.save()
        c.clipPath(panelClip)
        val left = (width.toFloat() - PANEL_W * uu) / 2f
        val top = TOP * uu
        dstRect.set(left, top, left + snapW.toFloat(), top + snapH.toFloat())
        contentPaint.alpha = 255
        c.drawBitmap(bmp, null, dstRect, contentPaint)
        c.restore()
    }

    /** Partial invalidation: only the island bounds (old + new) are damaged during animation. */
    private fun redraw() {
        if (width == 0) { invalidate(); return }
        val uu = u()
        dirtyRect.set(drawnRect)
        if (expand > 0.0005f) {
            currentRectInto(animRect)
            val l = animRect.left - 8f * uu
            val t = animRect.top - 8f * uu
            val r = animRect.right + 8f * uu
            val b = animRect.bottom + 30f * uu
            if (dirtyRect.isEmpty) dirtyRect.set(l, t, r, b) else dirtyRect.union(l, t, r, b)
        }
        if (dirtyRect.isEmpty) {
            invalidate()
            return
        }
        val l = dirtyRect.left.toInt().coerceAtLeast(0)
        val t = dirtyRect.top.toInt().coerceAtLeast(0)
        val r = ceil(dirtyRect.right).toInt().coerceAtMost(width)
        val b = ceil(dirtyRect.bottom).toInt().coerceAtMost(height)
        if (r > l && b > t) invalidate(l, t, r, b) else invalidate()
    }

    /** Called with cursor coordinates in view (screen) pixels. */
    fun onHostCursor(x: Float, y: Float, visible: Boolean) {
        lastCursorX = x
        lastCursorY = y
        lastCursorVisible = visible
        if (width == 0) return
        val inZone = visible && inZoneAt(x, y)
        val inPanel = visible && inPanelAt(x, y)
        if (suppressHoverUntilExit && !inZone && !inPanel) suppressHoverUntilExit = false
        when (state) {
            St.HIDDEN -> {
                if (hoverHit != null || limitlessHoverKind != 0) { hoverHit = null; limitlessHoverKind = 0; limitlessHoverIdx = -1; redraw() }
                if (!keybindInvocation && inZone && !suppressHoverUntilExit) {
                    state = St.ARMED
                    // Warm/refresh the content bitmap while hover dwell counts down so expansion starts jank-free.
                    if (!snapValid || contentSignature(false) != lastContentSig) captureAnimSnapshot(false)
                    handler.removeCallbacks(hoverRunnable)
                    handler.postDelayed(hoverRunnable, hoverMs.toLong())
                }
            }
            St.ARMED -> {
                if (!inZone || suppressHoverUntilExit) {
                    state = St.HIDDEN
                    handler.removeCallbacks(hoverRunnable)
                }
            }
            St.EXPANDED -> {
                if (dragKind != 0) {
                    if (visible) updateDragAt(x, false)
                    return
                }
                val over = inZone || inPanel
                if (over && keybindInvocation) visitedWhileOpen = true
                if (limitlessStyle) {
                    if (limitlessDragPill >= 0 || limitlessDraggingSeek || limitlessDragMixerPid >= 0) {
                        dismissPending = false
                        handler.removeCallbacks(dismissRunnable)
                        if (limitlessDragMixerPid >= 0 && visible) pointerMove(x, y)
                        return
                    }
                    updateLimitlessHover(x, y, inPanel)
                } else {
                    val h = if (inPanel && expand > 0.85f) hitTest(x, y) else null
                    if (!sameHit(h, hoverHit)) {
                        hoverHit = h
                        redraw()
                    }
                }
                if (over) {
                    dismissPending = false
                    handler.removeCallbacks(dismissRunnable)
                } else if (!pinned && !touchMode && !dismissPending && (!keybindInvocation || visitedWhileOpen)) {
                    dismissPending = true
                    handler.postDelayed(dismissRunnable, dismissMs.toLong())
                }
            }
            St.COLLAPSING -> {
                if (hoverHit != null || limitlessHoverKind != 0) { hoverHit = null; limitlessHoverKind = 0; limitlessHoverIdx = -1; redraw() }
            }
        }
    }

    fun configure(centerPermille: Int, widthPermille: Int, heightPx: Int, h: Int, d: Int, a: Int, keybind: Boolean, limitless: Boolean) {
        if (centerPermille in 150..850) zoneCenterPermille = centerPermille
        if (widthPermille in 50..1000) zoneWidthPermille = widthPermille
        if (heightPx in 8..400) zoneHeightPx = heightPx
        if (h in 30..3000) hoverMs = h
        if (d in 30..5000) dismissMs = d
        if (a in 60..1500) animMs = a
        if (keybindInvocation != keybind) {
            keybindInvocation = keybind
            handler.removeCallbacks(hoverRunnable)
            if (state == St.ARMED) state = St.HIDDEN
            if (state == St.EXPANDED) collapseNow()
            suppressHoverUntilExit = false
        }
        if (limitlessStyle != limitless) {
            limitlessStyle = limitless
            mixerTarget = false
            mixer = 0f
            limitlessMixerOpen = false
            limitlessMixerH = 0f
            limitlessMixerVel = 0f
            snapValid = false
            geoCache = null
            redraw()
        }
        springOmega = 22.5f * (220f / animMs.coerceIn(100, 1200).toFloat())
        springK = springOmega * springOmega
        springC = 2f * 0.88f * springOmega
    }

    fun onDeckResult(ok: Boolean, msg: String) {
        resultOk = ok
        resultText = msg
        resultUntil = SystemClock.uptimeMillis() + 3200
        redraw()
    }

    // ------------------------------------------------------------------ touch / pointer / wheel
    override fun onTouchEvent(event: MotionEvent): Boolean {
        val x = event.x
        val y = event.y
        if (state == St.EXPANDED && event.actionMasked == MotionEvent.ACTION_DOWN && !finalRect().contains(x, y)) {
            if (!keybindInvocation) collapseNow()
            return false
        }
        if (state == St.HIDDEN || state == St.COLLAPSING || state == St.ARMED) {
            if (!keybindInvocation && event.actionMasked == MotionEvent.ACTION_DOWN && zoneRect().contains(x, y)) {
                if (state == St.COLLAPSING) {
                    handler.removeCallbacks(dismissRunnable)
                    dismissPending = false
                    state = St.HIDDEN
                }
                touchMode = true
                expandNow()
                handler.removeCallbacks(autoCollapse)
                handler.postDelayed(autoCollapse, 9000)
                return true
            }
            return false
        }
        if (touchMode && event.actionMasked == MotionEvent.ACTION_DOWN) {
            handler.removeCallbacks(autoCollapse)
            handler.postDelayed(autoCollapse, 9000)
        }
        return when (event.actionMasked) {
            MotionEvent.ACTION_DOWN -> { pointerDown(x, y); true }
            MotionEvent.ACTION_MOVE -> { pointerMove(x, y); true }
            MotionEvent.ACTION_UP -> { pointerUp(x, y); true }
            MotionEvent.ACTION_CANCEL -> { cancelPointer(); true }
            else -> true
        }
    }

    fun pointerDown(x: Float, y: Float) {
        if (state != St.EXPANDED) return
        if (!finalRect().contains(x, y)) {
            collapseNow()
            return
        }
        if (limitlessStyle) {
            val basePanel = basePanelRectInto(basePanelScratch)
            for (idx in 0..1) {
                limitlessPillRect(basePanel, idx, pillTmpRect)
                if (pillTmpRect.contains(x, y)) {
                    limitlessDownBtn = -1
                    limitlessDownIdle = -1
                    limitlessDragPill = idx
                    if (idx == 0) {
                        val v = sliderValue(pillTmpRect, x)
                        limitlessDragVal = v
                        AppState.tabletBrightness = v
                        lastBrightMs = SystemClock.uptimeMillis()
                        listener?.onTabletBrightness(v)
                    } else {
                        val v = sliderValue(pillTmpRect, x)
                        limitlessDragVal = v
                        applyLimitlessVolumePct(v, true)
                    }
                    if (touchMode) { handler.removeCallbacks(autoCollapse); handler.postDelayed(autoCollapse, 9000) }
                    redraw()
                    return
                }
            }
            limitlessDownBtn = -1
            limitlessDownHeader = -1
            limitlessDownIdle = -1
            limitlessDownMedia = -1
            limitlessDownMixerMutePid = -1
            for (idx in 0..1) {
                limitlessHeaderBtnRect(basePanel, idx, pillTmpRect)
                if (pillTmpRect.contains(x, y)) {
                    limitlessDownHeader = idx
                    if (touchMode) { handler.removeCallbacks(autoCollapse); handler.postDelayed(autoCollapse, 9000) }
                    redraw()
                    return
                }
            }
            for (idx in 0..2) {
                limitlessActionBtnRect(basePanel, idx, pillTmpRect)
                if (pillTmpRect.contains(x, y)) {
                    limitlessDownBtn = idx
                    if (touchMode) { handler.removeCallbacks(autoCollapse); handler.postDelayed(autoCollapse, 9000) }
                    redraw()
                    return
                }
            }
            if (ditherHero.isMediaVisible()) {
                if (ditherHero.currentDurSec() > 0) {
                    limitlessSeekbarRect(basePanel, pillTmpRect)
                    if (pillTmpRect.contains(x, y)) {
                        limitlessDraggingSeek = true
                        ditherHero.onSeekStartOrClick(seekFracFromX(basePanel, x))
                        if (touchMode) { handler.removeCallbacks(autoCollapse); handler.postDelayed(autoCollapse, 9000) }
                        redraw()
                        return
                    }
                }
                for (idx in 0..2) {
                    limitlessMediaBtnRect(basePanel, idx, pillTmpRect)
                    if (pillTmpRect.contains(x, y)) {
                        limitlessDownMedia = idx
                        if (idx == 1) ditherHero.onPlayPressed(true)
                        if (touchMode) { handler.removeCallbacks(autoCollapse); handler.postDelayed(autoCollapse, 9000) }
                        redraw()
                        return
                    }
                }
            } else {
                for (idx in 0..2) {
                    limitlessIdleBtnRect(basePanel, idx, pillTmpRect)
                    if (pillTmpRect.contains(x, y)) {
                        limitlessDownIdle = idx
                        if (touchMode) { handler.removeCallbacks(autoCollapse); handler.postDelayed(autoCollapse, 9000) }
                        redraw()
                        return
                    }
                }
            }
            if (limitlessMixerOpen && limitlessMixerH > 20f) {
                val uu = u()
                val apps = activeLimitlessMixerApps()
                for ((idx, app) in apps.withIndex()) {
                    lMixRowRect(basePanel, idx, uu, mixRowScratch)
                    if (mixRowScratch.contains(x, y)) {
                        lMixMuteRect(mixRowScratch, uu, mixMuteScratch)
                        if (mixMuteScratch.contains(x, y)) {
                            limitlessDownMixerMutePid = app.pid
                            if (touchMode) { handler.removeCallbacks(autoCollapse); handler.postDelayed(autoCollapse, 9000) }
                            redraw()
                            return
                        }
                        lMixTrackRect(mixRowScratch, uu, mixTrackScratch)
                        if (mixTrackScratch.contains(x, y)) {
                            val v = sliderValue(mixTrackScratch, x)
                            limitlessDragMixerPid = app.pid
                            limitlessDragMixerVal = v
                            PcTelemetryStore.patchMixer(app.pid, vol = v)
                            appOverridePid = app.pid
                            appOverrideVal = v
                            appOverrideUntil = SystemClock.uptimeMillis() + 1600
                            sendAppVolume(app.pid, v, true)
                            if (touchMode) { handler.removeCallbacks(autoCollapse); handler.postDelayed(autoCollapse, 9000) }
                            redraw()
                            return
                        }
                    }
                }
            }
            return
        }
        rebuildHits()
        downHit = hitTest(x, y)
        val h = downHit
        if (h != null) {
            when (h.kind) {
                H_MASTER -> {
                    dragKind = H_MASTER
                    dragPid = -1
                    dragVal = AppState.masterVolume
                    if (touchMode) { handler.removeCallbacks(autoCollapse); handler.postDelayed(autoCollapse, 9000) }
                    updateDragAt(x, true)
                }
                H_BRIGHT -> {
                    dragKind = H_BRIGHT
                    dragPid = -1
                    dragVal = AppState.tabletBrightness
                    if (touchMode) { handler.removeCallbacks(autoCollapse); handler.postDelayed(autoCollapse, 9000) }
                    updateDragAt(x, true)
                }
                H_APP -> {
                    val pid = h.value.toIntOrNull()
                    val app = mixerApps().firstOrNull { it.pid == pid }
                    if (app != null) {
                        dragKind = H_APP
                        dragPid = app.pid
                        dragVal = app.vol
                        if (touchMode) { handler.removeCallbacks(autoCollapse); handler.postDelayed(autoCollapse, 9000) }
                        updateDragAt(x, true)
                    }
                }
            }
        }
        redraw()
    }

    fun pointerMove(x: Float, y: Float) {
        if (state != St.EXPANDED) return
        if (limitlessStyle) {
            val basePanel = basePanelRectInto(basePanelScratch)
            if (limitlessDraggingSeek) {
                if (ditherHero.currentDurSec() > 0) {
                    ditherHero.onSeekMove(seekFracFromX(basePanel, x))
                    if (touchMode) { handler.removeCallbacks(autoCollapse); handler.postDelayed(autoCollapse, 9000) }
                    redraw()
                }
                return
            }
            if (limitlessDragMixerPid >= 0) {
                val uu = u()
                val apps = activeLimitlessMixerApps()
                val idx = apps.indexOfFirst { it.pid == limitlessDragMixerPid }
                if (idx >= 0) {
                    lMixRowRect(basePanel, idx, uu, mixRowScratch)
                    lMixTrackRect(mixRowScratch, uu, mixTrackScratch)
                    val v = sliderValue(mixTrackScratch, x)
                    if (v != limitlessDragMixerVal) {
                        limitlessDragMixerVal = v
                        PcTelemetryStore.patchMixer(limitlessDragMixerPid, vol = v)
                        redraw()
                    }
                    sendAppVolume(limitlessDragMixerPid, v, false)
                }
                if (touchMode) { handler.removeCallbacks(autoCollapse); handler.postDelayed(autoCollapse, 9000) }
                return
            }
            if (limitlessDownMedia == 1) {
                limitlessMediaBtnRect(basePanel, 1, pillTmpRect)
                ditherHero.onPlayPressed(pillTmpRect.contains(x, y))
            }
            if (limitlessDragPill >= 0) {
                limitlessPillRect(basePanel, limitlessDragPill, pillTmpRect)
                if (limitlessDragPill == 0) {
                    val v = sliderValue(pillTmpRect, x)
                    if (v != limitlessDragVal) {
                        limitlessDragVal = v
                        AppState.tabletBrightness = v
                        redraw()
                    }
                    val now = SystemClock.uptimeMillis()
                    if (now - lastBrightMs >= 25) {
                        lastBrightMs = now
                        listener?.onTabletBrightness(v)
                    }
                } else {
                    val v = sliderValue(pillTmpRect, x)
                    if (v != limitlessDragVal) {
                        limitlessDragVal = v
                        applyLimitlessVolumePct(v, false)
                        redraw()
                    } else if (!AppState.audioToTablet) {
                        sendVolume(v, false)
                    }
                }
            }
            return
        }
        if (dragKind != 0) {
            updateDragAt(x, false)
            return
        }
        val h = hitTest(x, y)
        if (!sameHit(h, hoverHit)) {
            hoverHit = h
            redraw()
        }
    }

    fun pointerUp(x: Float, y: Float) {
        if (state != St.EXPANDED) return
        if (limitlessStyle) {
            val basePanel = basePanelRectInto(basePanelScratch)
            if (limitlessDraggingSeek) {
                limitlessDraggingSeek = false
                val targetSec = ditherHero.onSeekEnd(seekFracFromX(basePanel, x))
                if (ditherHero.currentDurSec() > 0) {
                    listener?.onIslandAction("Media", "media_seek", "{\"posSec\":$targetSec}")
                }
                if (touchMode) { handler.removeCallbacks(autoCollapse); handler.postDelayed(autoCollapse, 9000) }
                redraw()
                return
            }
            if (limitlessDragMixerPid >= 0) {
                val pid = limitlessDragMixerPid
                val uu = u()
                val apps = activeLimitlessMixerApps()
                val idx = apps.indexOfFirst { it.pid == pid }
                val finalVol = if (idx >= 0) {
                    lMixRowRect(basePanel, idx, uu, mixRowScratch)
                    lMixTrackRect(mixRowScratch, uu, mixTrackScratch)
                    sliderValue(mixTrackScratch, x)
                } else limitlessDragMixerVal
                limitlessDragMixerPid = -1
                PcTelemetryStore.patchMixer(pid, vol = finalVol)
                appOverridePid = pid
                appOverrideVal = finalVol
                appOverrideUntil = SystemClock.uptimeMillis() + 1600
                sendAppVolume(pid, finalVol, true)
                if (touchMode) { handler.removeCallbacks(autoCollapse); handler.postDelayed(autoCollapse, 9000) }
                redraw()
                return
            }
            if (limitlessDownMixerMutePid >= 0) {
                val pid = limitlessDownMixerMutePid
                limitlessDownMixerMutePid = -1
                val uu = u()
                val apps = activeLimitlessMixerApps()
                val idx = apps.indexOfFirst { it.pid == pid }
                if (idx >= 0) {
                    lMixRowRect(basePanel, idx, uu, mixRowScratch)
                    lMixMuteRect(mixRowScratch, uu, mixMuteScratch)
                    if (mixMuteScratch.contains(x, y)) {
                        val next = !apps[idx].muted
                        PcTelemetryStore.patchMixer(pid, muted = next)
                        listener?.onIslandAction("App mute", "set_app_mute", "{\"pid\":$pid,\"muted\":$next}")
                    }
                }
                if (touchMode) { handler.removeCallbacks(autoCollapse); handler.postDelayed(autoCollapse, 9000) }
                redraw()
                return
            }
            if (limitlessDragPill >= 0) {
                limitlessPillRect(basePanel, limitlessDragPill, pillTmpRect)
                if (limitlessDragPill == 0) {
                    val v = sliderValue(pillTmpRect, x)
                    limitlessDragVal = v
                    AppState.tabletBrightness = v
                    listener?.onTabletBrightness(v)
                } else {
                    val v = sliderValue(pillTmpRect, x)
                    limitlessDragVal = v
                    applyLimitlessVolumePct(v, true)
                }
                limitlessDragPill = -1
                if (touchMode) { handler.removeCallbacks(autoCollapse); handler.postDelayed(autoCollapse, 9000) }
                redraw()
            } else if (limitlessDownHeader in 0..1) {
                val h = limitlessDownHeader
                limitlessDownHeader = -1
                limitlessHeaderBtnRect(basePanel, h, pillTmpRect)
                if (pillTmpRect.contains(x, y)) {
                    listener?.onIslandMode(if (h == 0) 0 else 2)
                }
                if (touchMode) { handler.removeCallbacks(autoCollapse); handler.postDelayed(autoCollapse, 9000) }
                redraw()
            } else if (limitlessDownBtn in 0..2) {
                val b = limitlessDownBtn
                limitlessDownBtn = -1
                limitlessActionBtnRect(basePanel, b, pillTmpRect)
                if (pillTmpRect.contains(x, y)) {
                    when (b) {
                        0 -> listener?.onIslandAction("Tablet audio", "audio_to_tablet", "{}")
                        1 -> listener?.onIslandAction("Camera override", "camera_override", "{}")
                        2 -> listener?.onIslandAction("Snipping", "snipping_tool", "{}")
                    }
                }
                if (touchMode) { handler.removeCallbacks(autoCollapse); handler.postDelayed(autoCollapse, 9000) }
                redraw()
            } else if (limitlessDownIdle in 0..2) {
                val ib = limitlessDownIdle
                limitlessDownIdle = -1
                if (!ditherHero.isMediaVisible()) {
                    limitlessIdleBtnRect(basePanel, ib, pillTmpRect)
                    if (pillTmpRect.contains(x, y)) {
                        when (ib) {
                            0 -> listener?.onIslandAction("Screen off", "tablet_screen_off", "{}")
                            1 -> listener?.onIslandAction("Touch lock", "tablet_touch_lock", "{}")
                            2 -> toggleLimitlessMixer()
                        }
                    }
                }
                if (touchMode) { handler.removeCallbacks(autoCollapse); handler.postDelayed(autoCollapse, 9000) }
                redraw()
            } else if (limitlessDownMedia in 0..2) {
                val m = limitlessDownMedia
                limitlessDownMedia = -1
                if (m == 1) ditherHero.onPlayPressed(false)
                limitlessMediaBtnRect(basePanel, m, pillTmpRect)
                if (pillTmpRect.contains(x, y)) {
                    when (m) {
                        0 -> ditherHero.onSkipClicked(false)
                        1 -> ditherHero.onPlayPauseClicked()
                        2 -> ditherHero.onSkipClicked(true)
                    }
                    val act = when (m) { 0 -> "prev"; 1 -> "play_pause"; else -> "next" }
                    listener?.onIslandAction("Media", "media_control", "{\"action\":\"$act\"}")
                }
                if (touchMode) { handler.removeCallbacks(autoCollapse); handler.postDelayed(autoCollapse, 9000) }
                redraw()
            }
            return
        }
        if (dragKind != 0) {
            updateDragAt(x, false)
            endDragInternal(true)
            if (touchMode) { handler.removeCallbacks(autoCollapse); handler.postDelayed(autoCollapse, 9000) }
            redraw()
            return
        }
        val d = downHit
        downHit = null
        val h = hitTest(x, y)
        if (h != null && sameHit(h, d)) activate(h)
        redraw()
    }

    private fun cancelPointer() {
        downHit = null
        limitlessDragPill = -1
        limitlessDownBtn = -1
        limitlessDownHeader = -1
        limitlessDownIdle = -1
        limitlessDownMedia = -1
        limitlessDragMixerPid = -1
        limitlessDownMixerMutePid = -1
        limitlessDraggingSeek = false
        ditherHero.onPlayPressed(false)
        ditherHero.onSeekCancel()
        ditherHero.onHostCollapsed()
        endDragInternal(false)
        redraw()
    }

    private fun endDragInternal(sendFinal: Boolean) {
        if (dragKind == 0) return
        if (sendFinal) {
            when (dragKind) {
                H_MASTER -> sendVolume(dragVal, true)
                H_BRIGHT -> listener?.onTabletBrightness(dragVal)
                H_APP -> {
                    if (dragPid >= 0) {
                        PcTelemetryStore.patchMixer(dragPid, vol = dragVal)
                        appOverridePid = dragPid
                        appOverrideVal = dragVal
                        appOverrideUntil = SystemClock.uptimeMillis() + 1600
                        sendAppVolume(dragPid, dragVal, true)
                    }
                }
            }
        }
        dragKind = 0
        dragPid = -1
    }

    private fun sliderValue(track: RectF, x: Float): Int {
        if (track.width() <= 1f) return 0
        return (((x - track.left) / track.width()).coerceIn(0f, 1f) * 100f).roundToInt().coerceIn(0, 100)
    }

    private fun updateDragAt(x: Float, force: Boolean) {
        val g = Geo()
        val now = SystemClock.uptimeMillis()
        when (dragKind) {
            H_MASTER -> {
                val v = sliderValue(g.masterTrack, x)
                if (v != dragVal) {
                    dragVal = v
                    AppState.masterVolume = v
                    redraw()
                }
                sendVolume(v, force)
            }
            H_BRIGHT -> {
                val v = sliderValue(g.brightTrack, x).coerceIn(5, 100)
                if (v != dragVal) {
                    dragVal = v
                    AppState.tabletBrightness = v
                    redraw()
                }
                if (force || now - lastBrightMs >= 30) {
                    lastBrightMs = now
                    listener?.onTabletBrightness(v)
                }
            }
            H_APP -> {
                val apps = mixerApps()
                val idx = apps.indexOfFirst { it.pid == dragPid }
                if (idx < 0) return
                val cell = g.appCellRect(minOf(idx, 3))
                val track = g.appTrack(cell)
                val v = sliderValue(track, x)
                if (v != dragVal) {
                    dragVal = v
                    redraw()
                }
                if (force || now - lastRpcMs >= 45) sendAppVolume(dragPid, v, force)
            }
        }
    }

    private fun sendVolume(v: Int, force: Boolean) {
        val now = SystemClock.uptimeMillis()
        if (!force && now - lastRpcMs < 45) return
        if (v == lastSentMaster && now - lastSentMasterMs < 350) return
        lastRpcMs = now
        lastSentMaster = v
        lastSentMasterMs = now
        listener?.onIslandAction("Master volume", "set_volume", "{\"level\":$v}")
    }

    private fun sendAppVolume(pid: Int, v: Int, force: Boolean) {
        val now = SystemClock.uptimeMillis()
        if (!force && now - lastRpcMs < 45) return
        if (pid == lastSentAppPid && v == lastSentAppVal && now - lastSentAppMs < 350) return
        lastRpcMs = now
        lastSentAppPid = pid
        lastSentAppVal = v
        lastSentAppMs = now
        listener?.onIslandAction("App volume", "set_app_volume", "{\"pid\":$pid,\"level\":$v}")
    }

    /** Host-forwarded mouse wheel over the expanded panel: adjusts the control under the cursor. */
    fun onWheel(steps: Int) {
        if (steps == 0 || state != St.EXPANDED) return
        val x = lastCursorX
        val y = lastCursorY
        if (x < 0f) return
        if (limitlessStyle) {
            val basePanel = basePanelRectInto(basePanelScratch)
            val delta = steps * 5
            limitlessPillRect(basePanel, 0, pillTmpRect)
            if (pillTmpRect.contains(x, y)) {
                val v = (AppState.tabletBrightness + delta).coerceIn(5, 100)
                AppState.tabletBrightness = v
                listener?.onTabletBrightness(v)
                redraw()
                return
            }
            limitlessPillRect(basePanel, 1, pillTmpRect)
            if (pillTmpRect.contains(x, y)) {
                val v = (getLimitlessActiveVolumePct() + delta).coerceIn(0, 100)
                applyLimitlessVolumePct(v, true)
                redraw()
                return
            }
            if (limitlessMixerOpen && limitlessMixerH > 20f) {
                val uu = u()
                val now = SystemClock.uptimeMillis()
                val apps = activeLimitlessMixerApps()
                for ((idx, app) in apps.withIndex()) {
                    lMixRowRect(basePanel, idx, uu, mixRowScratch)
                    if (mixRowScratch.contains(x, y)) {
                        lMixMuteRect(mixRowScratch, uu, mixMuteScratch)
                        if (mixMuteScratch.contains(x, y)) return
                        val cur = if (appOverridePid == app.pid && now < appOverrideUntil) appOverrideVal else app.vol
                        val v = (cur + delta).coerceIn(0, 100)
                        PcTelemetryStore.patchMixer(app.pid, vol = v)
                        appOverridePid = app.pid
                        appOverrideVal = v
                        appOverrideUntil = now + 1200
                        sendAppVolume(app.pid, v, true)
                        redraw()
                        return
                    }
                }
            }
            return
        }
        val g = Geo()
        val delta = steps * 5
        if (g.masterCard.contains(x, y)) {
            if (g.muteRect.contains(x, y) || expandRect(g.mixerBtn, 5f * g.u).contains(x, y)) return
            val v = (AppState.masterVolume + delta).coerceIn(0, 100)
            AppState.masterVolume = v
            sendVolume(v, true)
            redraw()
            return
        }
        if (g.brightCard.contains(x, y)) {
            val v = (AppState.tabletBrightness + delta).coerceIn(5, 100)
            AppState.tabletBrightness = v
            listener?.onTabletBrightness(v)
            redraw()
            return
        }
        if (mixer > 0.5f) {
            val apps = mixerApps().take(4)
            for ((idx, app) in apps.withIndex()) {
                val cell = g.appCellRect(idx)
                if (cell.contains(x, y)) {
                    val cur = if (appOverridePid == app.pid && SystemClock.uptimeMillis() < appOverrideUntil) appOverrideVal else app.vol
                    val v = (cur + delta).coerceIn(0, 100)
                    PcTelemetryStore.patchMixer(app.pid, vol = v)
                    appOverridePid = app.pid
                    appOverrideVal = v
                    appOverrideUntil = SystemClock.uptimeMillis() + 1200
                    sendAppVolume(app.pid, v, true)
                    redraw()
                    return
                }
            }
        }
    }

    private fun activate(h: Hit) {
        when (h.kind) {
            H_MODE -> listener?.onIslandMode(h.value.toIntOrNull() ?: return)
            H_QUICK -> {
                val q = quickItems().getOrNull(h.value.toIntOrNull() ?: return) ?: return
                listener?.onIslandAction(q.labelText, q.op, q.args)
            }
            H_MUTE_MASTER -> {
                val next = !AppState.masterMuted
                AppState.masterMuted = next
                listener?.onIslandAction("Master mute", "set_mute", "{\"muted\":$next}")
            }
            H_MIXER_TOGGLE -> toggleMixer()
            H_APP_MUTE -> {
                val pid = h.value.toIntOrNull() ?: return
                val app = mixerApps().firstOrNull { it.pid == pid } ?: return
                val next = !app.muted
                PcTelemetryStore.patchMixer(pid, muted = next)
                listener?.onIslandAction("App mute", "set_app_mute", "{\"pid\":$pid,\"muted\":$next}")
            }
        }
    }

    private fun toggleLimitlessMixer() {
        limitlessMixerOpen = !limitlessMixerOpen
        val th = limitlessMixerTargetH()
        limitlessLastGeoTargetH = th
        startAnim()
        listener?.onIslandGeometry(finalRect())
        redraw()
    }

    private fun toggleMixer() {
        mixerTarget = !mixerTarget
        mixerAnimating = true
        captureAnimSnapshot(true)
        // After the transition the live cache signature reflects the new mixer open/closed state.
        lastContentSig = contentSignature(mixerTarget)
        startAnim()
        listener?.onIslandGeometry(finalRect())
        redraw()
    }

    // ------------------------------------------------------------------ liquid glass rendering
    private fun withAlpha(color: Int, a: Float): Int {
        val aa = (Color.alpha(color) * a.coerceIn(0f, 1f)).toInt()
        return (color and 0x00FFFFFF) or (aa shl 24)
    }

    private fun glassFill(c: Canvas, rect: RectF, rad: Float, uu: Float, alpha: Float, active: Boolean, hot: Boolean) {
        fillPaint.shader = null
        fillPaint.alpha = 255
        if (active) {
            fillPaint.shader = LinearGradient(rect.left, rect.top, rect.right, rect.bottom,
                intArrayOf(withAlpha(0xFFEE0039.toInt(), alpha), withAlpha(0xFFB3002B.toInt(), alpha), withAlpha(0xFF54091B.toInt(), alpha)),
                floatArrayOf(0f, 0.55f, 1f), Shader.TileMode.CLAMP)
            c.drawRoundRect(rect, rad, rad, fillPaint)
            fillPaint.shader = null
            c.save()
            glassClip.reset()
            glassClip.addRoundRect(rect, rad, rad, Path.Direction.CW)
            c.clipPath(glassClip)
            fillPaint.shader = LinearGradient(rect.left, rect.top, rect.left, rect.bottom,
                intArrayOf(withAlpha(0x66FFFFFF, alpha), withAlpha(0x0AFFFFFF, alpha), 0x00FFFFFF),
                floatArrayOf(0f, 0.42f, 1f), Shader.TileMode.CLAMP)
            fillPaint.alpha = 255
            c.drawRect(rect, fillPaint)
            fillPaint.shader = null
            c.restore()
        } else {
            fillPaint.shader = LinearGradient(rect.left, rect.top, rect.right, rect.bottom,
                intArrayOf(withAlpha(if (hot) 0x40FFFFFF else 0x24FFFFFF, alpha), withAlpha(0x0FFFFFFF, alpha), withAlpha(if (hot) 0x1AFFFFFF else 0x09FFFFFF, alpha)),
                floatArrayOf(0f, 0.48f, 1f), Shader.TileMode.CLAMP)
            c.drawRoundRect(rect, rad, rad, fillPaint)
            fillPaint.shader = null
        }
        borderPaint.pathEffect = null
        borderPaint.shader = LinearGradient(rect.left, rect.top, rect.right, rect.bottom,
            intArrayOf(withAlpha(if (active) 0x99FFFFFF.toInt() else if (hot) 0x80FFFFFF.toInt() else 0x4DFFFFFF, alpha), withAlpha(0x14FFFFFF, alpha), withAlpha(if (active) 0x55FFFFFF else 0x33FFFFFF, alpha)),
            floatArrayOf(0f, 0.5f, 1f), Shader.TileMode.CLAMP)
        borderPaint.strokeWidth = 1.05f * uu
        c.drawRoundRect(rect, rad, rad, borderPaint)
        borderPaint.shader = null
    }

    private fun drawLiquidPanel(c: Canvas, cur: RectF, rad: Float, uu: Float, alpha: Float) {
        if (animating) {
            // Lightweight 120 Hz transition shell: solid translucent body + simple shadow + solid
            // rim (3 solid draws, zero gradient shaders, zero clip paths). Full liquid-glass caustics
            // and layered gradients return as soon as the spring settles.
            fillPaint.shader = null
            fillPaint.alpha = 255
            fillPaint.color = Color.argb((44 * alpha).toInt(), 0, 0, 0)
            scratchRect.set(cur.left - 1f * uu, cur.top + 6f * uu, cur.right + 1f * uu, cur.bottom + 10f * uu)
            c.drawRoundRect(scratchRect, rad + 1f * uu, rad + 1f * uu, fillPaint)
            fillPaint.color = Color.argb((218 * alpha).toInt(), 19, 15, 24)
            c.drawRoundRect(cur, rad, rad, fillPaint)
            fillPaint.color = Color.argb(((92 * alpha).toInt()), 255, 255, 255)
            scratchRect.set(cur.left + 18f * uu, cur.top + 1.4f * uu, cur.right - 18f * uu, cur.top + 2.6f * uu)
            c.drawRoundRect(scratchRect, 0.6f * uu, 0.6f * uu, fillPaint)
            borderPaint.pathEffect = null
            borderPaint.shader = null
            borderPaint.color = Color.argb((150 * alpha).toInt(), 255, 255, 255)
            borderPaint.strokeWidth = 1.3f * uu
            scratchRect.set(cur.left + 0.75f * uu, cur.top + 0.75f * uu, cur.right - 0.75f * uu, cur.bottom - 0.75f * uu)
            c.drawRoundRect(scratchRect, rad, rad, borderPaint)
            return
        }
        // soft layered shadow
        fillPaint.shader = null
        for (i in 0..2) {
            val grow = (i * 0.9f + 0.4f) * uu
            fillPaint.alpha = 255
            fillPaint.color = Color.argb(((34 - i * 9) * alpha).toInt(), 0, 0, 0)
            scratchRect.set(cur.left - grow, cur.top + (6f + i * 4f) * uu, cur.right + grow, cur.bottom + (10f + i * 5f) * uu)
            c.drawRoundRect(scratchRect, rad + grow, rad + grow, fillPaint)
        }
        // smoked glass body
        bgPaint.shader = LinearGradient(cur.left, cur.top, cur.right, cur.bottom,
            intArrayOf(
                Color.argb((224 * alpha).toInt(), 28, 25, 34),
                Color.argb((210 * alpha).toInt(), 12, 11, 17),
                Color.argb((222 * alpha).toInt(), 25, 13, 20)
            ),
            floatArrayOf(0f, 0.52f, 1f), Shader.TileMode.CLAMP)
        c.drawRoundRect(cur, rad, rad, bgPaint)
        bgPaint.shader = null

        panelClip.reset()
        panelClip.addRoundRect(cur, rad, rad, Path.Direction.CW)
        c.save()
        c.clipPath(panelClip)

        // slowly drifting liquid-light caustics
        val phase = (SystemClock.uptimeMillis() % 14000L) / 14000f * 6.2831855f
        val w = cur.width()
        val h = cur.height()
        val b1x = cur.left + w * (0.16f + 0.055f * sin(phase))
        val b1y = cur.top + h * (0.04f + 0.09f * cos(phase * 1.25f))
        fillPaint.shader = RadialGradient(b1x, b1y, w * 0.44f,
            intArrayOf(Color.argb((76 * alpha).toInt(), 255, 255, 255), Color.argb((18 * alpha).toInt(), 255, 255, 255), 0x00FFFFFF),
            floatArrayOf(0f, 0.46f, 1f), Shader.TileMode.CLAMP)
        fillPaint.alpha = 255
        c.drawRect(cur, fillPaint)
        val b2x = cur.right - w * (0.12f + 0.06f * cos(phase * 0.9f + 0.6f))
        val b2y = cur.bottom - h * (0.02f + 0.12f * sin(phase * 1.1f + 1.2f))
        fillPaint.shader = RadialGradient(b2x, b2y, w * 0.36f,
            intArrayOf(Color.argb((58 * alpha).toInt(), 255, 59, 102), Color.argb((14 * alpha).toInt(), 124, 15, 41), 0x0054091B),
            floatArrayOf(0f, 0.44f, 1f), Shader.TileMode.CLAMP)
        fillPaint.alpha = 255
        c.drawRect(cur, fillPaint)
        val b3x = cur.left + w * (0.60f + 0.08f * sin(phase * 0.7f + 2f))
        val b3y = cur.top + h * (0.78f + 0.10f * cos(phase * 0.8f))
        fillPaint.shader = RadialGradient(b3x, b3y, w * 0.30f,
            intArrayOf(Color.argb((26 * alpha).toInt(), 186, 224, 255), 0x00B8DCFF),
            floatArrayOf(0f, 1f), Shader.TileMode.CLAMP)
        fillPaint.alpha = 255
        c.drawRect(cur, fillPaint)
        fillPaint.shader = null

        // frosted top sheet (glass thickness)
        fillPaint.shader = LinearGradient(cur.left, cur.top, cur.left, cur.bottom,
            intArrayOf(Color.argb((96 * alpha).toInt(), 255, 255, 255), Color.argb((22 * alpha).toInt(), 255, 255, 255), 0x00FFFFFF),
            floatArrayOf(0f, 0.30f, 0.62f), Shader.TileMode.CLAMP)
        fillPaint.alpha = 255
        c.drawRect(cur, fillPaint)
        fillPaint.shader = null
        c.restore()

        // refractive rim + crisp specular edge
        borderPaint.pathEffect = null
        borderPaint.shader = LinearGradient(cur.left, cur.top, cur.right, cur.bottom,
            intArrayOf(Color.argb((190 * alpha).toInt(), 255, 255, 255), Color.argb((54 * alpha).toInt(), 255, 255, 255),
                Color.argb((20 * alpha).toInt(), 255, 255, 255), Color.argb((104 * alpha).toInt(), 255, 255, 255)),
            floatArrayOf(0f, 0.32f, 0.58f, 1f), Shader.TileMode.CLAMP)
        borderPaint.strokeWidth = 1.5f * uu
        scratchRect.set(cur.left + 0.75f * uu, cur.top + 0.75f * uu, cur.right - 0.75f * uu, cur.bottom - 0.75f * uu)
        c.drawRoundRect(scratchRect, rad, rad, borderPaint)
        borderPaint.shader = LinearGradient(cur.left, cur.top, cur.right, cur.top,
            intArrayOf(Color.argb((150 * alpha).toInt(), 255, 255, 255), Color.argb((20 * alpha).toInt(), 255, 255, 255)),
            floatArrayOf(0f, 1f), Shader.TileMode.CLAMP)
        borderPaint.strokeWidth = 1.0f * uu
        val inset = 4f * uu
        scratchRect.set(cur.left + inset, cur.top + inset, cur.right - inset, cur.bottom - inset)
        c.drawRoundRect(scratchRect, (rad - inset).coerceAtLeast(2f), (rad - inset).coerceAtLeast(2f), borderPaint)
        borderPaint.shader = null
    }

    private fun drawSliderCard(
        c: Canvas, g: Geo, card: RectF, uu: Float, alpha: Float, label: String, value: String, icon: Int,
        track: RectF, frac: Float, dim: Boolean, hot: Boolean, pressed: Boolean = false
    ) {
        glassFill(c, card, 22f * uu, uu, alpha, false, hot)
        Art.textC(c, label, card.left + 22f * uu, card.top + 25f * uu, 9.6f * uu, withAlpha(Palette.TEXT_DIM, alpha), Fonts.monoMedium, spacing = 0.1f)
        Art.textC(c, value, card.right - 18f * uu, card.top + 26f * uu, 23f * uu, withAlpha(if (dim) Palette.TEXT_DIM else Palette.TEXT, alpha), Fonts.semi, Paint.Align.RIGHT, -0.02f)
        Art.slider(c, track, frac, uu, active = true, dim = dim, icon = icon, pressed = pressed || hot)
    }

    override fun onDraw(c: Canvas) {
        super.onDraw(c)
        if (width == 0) return
        val ep = expand
        if (ep <= 0.001f) { drawnRect.setEmpty(); return }
        val uu = u()
        val cur = currentRectInto(animRect)
        val g = cachedGeo()
        drawnRect.set(cur.left - 8f * uu, cur.top - 8f * uu, cur.right + 8f * uu, cur.bottom + 30f * uu)
        val p = ep.coerceIn(0f, 1f)
        val rad = PILL_H * uu / 2f + (30f * uu - PILL_H * uu / 2f) * smoothstep(0.04f, 0.94f, p)
        val a = smoothstep(0f, 0.26f, p)

        if (!limitlessStyle) drawLiquidPanel(c, cur, rad, uu, a)
        else drawAppleMusicGradient(c, cur, rad, uu, a)

        // collapsed pill identity: fused with the glass fade so text never pops ahead of the shell
        val pillA = a * (1f - smoothstep(0.03f, 0.38f, p))
        if (pillA > 0.01f) {
            val cx = cur.centerX()
            val cy = cur.top + PILL_H * uu / 2f
            Art.mark(c, cx - 68f * uu, cy - 8.5f * uu, 17f * uu, withAlpha(Color.WHITE, pillA), 2.1f * uu)
            Art.textC(c, "LIMITLESS", cx - 44f * uu, cy, 13.5f * uu, withAlpha(Color.WHITE, pillA), Fonts.semi, spacing = 0.14f)
            Art.dot(c, cx + 66f * uu, cy, 3.0f * uu, withAlpha(Palette.PINK, pillA))
            if (AppState.controlConnected) Art.dot(c, cx + 77f * uu, cy, 2.2f * uu, withAlpha(Color.WHITE, 0.68f * pillA))
        }

        if (limitlessStyle) {
            if (p > 0.02f) {
                val basePanel = basePanelRectInto(basePanelScratch)
                val targetMixerH = limitlessMixerTargetH()
                if (state == St.EXPANDED && abs(targetMixerH - limitlessMixerH) > 0.5f && !animating) {
                    startAnim()
                }
                if (state == St.EXPANDED && targetMixerH != limitlessLastGeoTargetH) {
                    limitlessLastGeoTargetH = targetMixerH
                    listener?.onIslandGeometry(finalRect())
                }
                val contentScale = (cur.width() / basePanel.width().coerceAtLeast(1f)).coerceIn(0f, 1f)
                val alpha = if (animating) smoothstep(0.12f, 0.68f, p) else 1f
                if (contentScale > 0.02f && alpha > 0.005f) {
                    c.save()
                    panelClip.reset()
                    panelClip.addRoundRect(cur, rad, rad, Path.Direction.CW)
                    c.clipPath(panelClip)
                    if (abs(contentScale - 1f) > 0.001f ||
                        abs(cur.centerX() - basePanel.centerX()) > 0.5f
                    ) {
                        c.translate(cur.centerX(), cur.top)
                        c.scale(contentScale, contentScale)
                        c.translate(-basePanel.centerX(), -basePanel.top)
                    }
                    drawLimitlessContent(c, basePanel, uu, alpha)
                    c.restore()
                }
            }
            if (animating || (state == St.EXPANDED && (ditherHero.isMoving() || isHoveringInteractive()))) {
                handler.removeCallbacks(idleFrame)
                postInvalidateOnAnimation()
            } else if (state == St.EXPANDED) {
                // Only the soft background drifts now: about 30 frames a second is enough for it.
                handler.removeCallbacks(idleFrame)
                handler.postDelayed(idleFrame, 33)
            }
            return
        }
        if (animating && snapValid) {
            drawTransitionContent(c, cur, rad, uu, p, g)
        } else if (p > 0.02f) {
            val includeMixer = mixerTarget && mixer > 0.5f
            val sig = contentSignature(includeMixer)
            if (!snapValid || sig != lastContentSig || (includeMixer && !snapIncludesMixer)) {
                captureAnimSnapshot(includeMixer)
            }
            drawSnapshotAtOneToOne(c, cur, rad, uu)
            if (!limitlessStyle) {
                drawHeaderStatus(c, g, uu)
                if (hoverHit != null || downHit != null) {
                    c.save()
                    panelClip.reset()
                    panelClip.addRoundRect(cur, rad, rad, Path.Direction.CW)
                    c.clipPath(panelClip)
                    drawHoverOverlay(c, g, uu)
                    c.restore()
                }
            }
        }
        if (state == St.EXPANDED && p > 0.9f && !limitlessStyle) rebuildHits()
    }

    private fun drawLimitlessContent(c: Canvas, panel: RectF, uu: Float, alpha: Float) {
        val aInt = (alpha * 255f).toInt().coerceIn(0, 255)
        contentPaint.alpha = aInt
        lowSatPaint.alpha = aInt
        inactiveBtnPaint.alpha = aInt

        // Limitless Island Header: single sharp parallelogram divided by angled '/' slash
        val curMode = modeProvider()
        val targetSlide = if (curMode == 2) 1f else 0f
        val hNow = SystemClock.uptimeMillis()
        if (headerSlide < 0f) {
            headerSlide = targetSlide
        } else {
            val hDt = ((hNow - lastHeaderSlideMs).coerceIn(1L, 50L) / 1000f)
            val diff = targetSlide - headerSlide
            headerSlide = if (abs(diff) < 0.005f) targetSlide else (headerSlide + diff * (hDt * 14f).coerceIn(0f, 1f))
        }
        lastHeaderSlideMs = hNow

        val xL = panel.left + (85f / 3f) * uu
        val xM = panel.left + (463f / 3f) * uu
        val xR = panel.left + (838f / 3f) * uu
        val skew = (32f / 3f) * uu
        val yT = panel.top + (42f / 3f) * uu
        val yB = panel.top + (162f / 3f) * uu

        val rCorner = (yB - yT) * 0.18f
        val dxEdge = kotlin.math.hypot(skew, yB - yT)
        val ux = if (dxEdge > 0.001f) skew / dxEdge else 0f
        val uy = if (dxEdge > 0.001f) (yB - yT) / dxEdge else 1f
        fun buildPara(px0: Float, px1: Float, p: Path) {
            p.reset()
            p.moveTo(px0 + skew + rCorner, yT)
            p.lineTo(px1 + skew - rCorner, yT)
            p.quadTo(px1 + skew, yT, px1 + skew - ux * rCorner, yT + uy * rCorner)
            p.lineTo(px1 + ux * rCorner, yB - uy * rCorner)
            p.quadTo(px1, yB, px1 - rCorner, yB)
            p.lineTo(px0 + rCorner, yB)
            p.quadTo(px0, yB, px0 + ux * rCorner, yB - uy * rCorner)
            p.lineTo(px0 + skew - ux * rCorner, yT + uy * rCorner)
            p.quadTo(px0 + skew, yT, px0 + skew + rCorner, yT)
            p.close()
        }

        buildPara(xL, xR, headerPath)
        c.save()
        c.clipPath(headerPath)
        fillPaint.shader = null
        fillPaint.alpha = 255
        fillPaint.color = withAlpha(0xFF281217.toInt(), alpha)
        c.drawPath(headerPath, fillPaint)

        val activeX0 = xL + (xM - xL) * headerSlide
        val activeX1 = xM + (xR - xM) * headerSlide
        buildPara(activeX0, activeX1, glassClip)
        fillPaint.color = withAlpha(0xFFF6F4F5.toInt(), alpha)
        c.drawPath(glassClip, fillPaint)
        c.restore()

        borderPaint.shader = null
        borderPaint.color = withAlpha(0x66FFFFFF, alpha)
        borderPaint.strokeWidth = 1.4f * uu
        borderPaint.strokeJoin = Paint.Join.ROUND
        c.drawPath(headerPath, borderPaint)
        c.drawLine(xM + skew, yT, xM, yB, borderPaint)

        val textSize = (yB - yT) * 0.42f
        val textY = (yT + yB) * 0.5f
        val dispCol = withAlpha(if (headerSlide < 0.5f) 0xFF231015.toInt() else 0xFFF2EAEB.toInt(), alpha)
        val voidCol = withAlpha(if (headerSlide >= 0.5f) 0xFF231015.toInt() else 0xFFF2EAEB.toInt(), alpha)
        Art.textC(c, "Display", (xL + xM + skew) * 0.5f, textY, textSize, dispCol, Fonts.semi, Paint.Align.CENTER, 0.02f)
        Art.textC(c, "Void", (xM + xR + skew) * 0.5f, textY, textSize, voidCol, Fonts.semi, Paint.Align.CENTER, 0.02f)

        // Hero Card: song-dependent static bubble gradient + transparent Bayer dither + Dither Music Player
        heroCardRectFromPanel(panel, heroCardScratch)
        val cardRad = heroCardScratch.height() * (112f / 1003f)
        if (cachedCardBgShader == null ||
            cachedCardColors[0] != curCardColors[0] ||
            cachedCardColors[1] != curCardColors[1] ||
            cachedCardColors[2] != curCardColors[2] ||
            cachedCardRect != heroCardScratch
        ) {
            cachedCardColors[0] = curCardColors[0]
            cachedCardColors[1] = curCardColors[1]
            cachedCardColors[2] = curCardColors[2]
            cachedCardRect.set(heroCardScratch)
            cachedCardBgShader = LinearGradient(
                heroCardScratch.left, heroCardScratch.top, heroCardScratch.right, heroCardScratch.bottom,
                intArrayOf(curCardColors[0], curCardColors[1], curCardColors[2]),
                floatArrayOf(0f, 0.48f, 1f),
                Shader.TileMode.CLAMP
            )
        }
        heroClipPath.reset()
        heroClipPath.addRoundRect(heroCardScratch, cardRad, cardRad, Path.Direction.CW)
        c.save()
        c.clipPath(heroClipPath)
        fillPaint.shader = cachedCardBgShader
        fillPaint.alpha = aInt
        c.drawRect(heroCardScratch, fillPaint)
        fillPaint.shader = null
        fillPaint.alpha = 255
        ditherHero.draw(c, heroCardScratch, cardRad, curCardColors, alpha, limitlessMixerOpen, activeLimitlessMixerApps().size)
        c.restore()

        // Upper & Lower pills
        for (idx in 0..1) {
            limitlessPillRect(panel, idx, scratchRect)
            val pRad = scratchRect.height() * (72f / 284f)
            val pct = if (idx == 0) {
                if (limitlessDragPill == 0) limitlessDragVal else AppState.tabletBrightness
            } else {
                if (limitlessDragPill == 1) limitlessDragVal else getLimitlessActiveVolumePct()
            }
            val frac = (pct / 100f).coerceIn(0f, 1f)
            val custom = customPillBmps[idx]
            c.save()
            glassClip.reset()
            glassClip.addRoundRect(scratchRect, pRad, pRad, Path.Direction.CW)
            c.clipPath(glassClip)
            if (custom != null) {
                pillSrcRect.set(0, 0, custom.width, custom.height)
                c.drawBitmap(custom, pillSrcRect, scratchRect, lowSatPaint)
                if (frac > 0.002f) {
                    val splitX = scratchRect.left + scratchRect.width() * frac
                    c.save()
                    c.clipRect(scratchRect.left, scratchRect.top, splitX, scratchRect.bottom)
                    c.drawBitmap(custom, pillSrcRect, scratchRect, contentPaint)
                    c.restore()
                }
            } else {
                fillPaint.shader = null
                fillPaint.color = withAlpha(0xFF281217.toInt(), alpha)
                c.drawRoundRect(scratchRect, pRad, pRad, fillPaint)
                val fillW = scratchRect.width() * frac
                if (fillW > 1f) {
                    val fw = fillW.coerceAtLeast(pRad * 0.4f).coerceAtMost(scratchRect.width())
                    pillTmpRect.set(scratchRect.left, scratchRect.top, scratchRect.left + fw, scratchRect.bottom)
                    fillPaint.color = withAlpha(0xFFF6F4F5.toInt(), alpha)
                    c.drawRoundRect(pillTmpRect, pRad, pRad, fillPaint)
                }
                borderPaint.shader = null
                borderPaint.color = withAlpha(0x33FFFFFF, alpha)
                borderPaint.strokeWidth = 1.2f * uu
                c.drawRoundRect(scratchRect, pRad, pRad, borderPaint)

                val iconR = scratchRect.height() * 0.17f
                val icx = scratchRect.left + scratchRect.height() * 0.46f
                val icy = scratchRect.centerY()
                val iconDark = fillW > (icx - scratchRect.left + iconR * 0.4f)
                val iconCol = withAlpha(if (iconDark) 0xFF231015.toInt() else 0xFFF2EAEB.toInt(), alpha)
                borderPaint.color = iconCol
                borderPaint.strokeWidth = (scratchRect.height() * 0.045f).coerceAtLeast(1.5f)
                borderPaint.strokeCap = Paint.Cap.ROUND
                fillPaint.color = iconCol
                if (idx == 0) {
                    c.drawCircle(icx, icy, iconR * 0.46f, fillPaint)
                    for (k in 0 until 8) {
                        val ang = k * (Math.PI / 4.0)
                        val r1 = iconR * 0.72f
                        val r2 = iconR * 1.04f
                        c.drawLine(
                            icx + (cos(ang) * r1).toFloat(),
                            icy + (sin(ang) * r1).toFloat(),
                            icx + (cos(ang) * r2).toFloat(),
                            icy + (sin(ang) * r2).toFloat(),
                            borderPaint
                        )
                    }
                } else {
                    val sw = iconR * 0.85f
                    val sh = iconR * 0.75f
                    glassClip.reset()
                    glassClip.moveTo(icx - sw * 0.9f, icy - sh * 0.42f)
                    glassClip.lineTo(icx - sw * 0.38f, icy - sh * 0.42f)
                    glassClip.lineTo(icx + sw * 0.15f, icy - sh * 0.92f)
                    glassClip.lineTo(icx + sw * 0.15f, icy + sh * 0.92f)
                    glassClip.lineTo(icx - sw * 0.38f, icy + sh * 0.42f)
                    glassClip.lineTo(icx - sw * 0.9f, icy + sh * 0.42f)
                    glassClip.close()
                    c.drawPath(glassClip, fillPaint)
                    if (frac <= 0.01f) {
                        c.drawLine(icx + sw * 0.35f, icy - sh * 0.42f, icx + sw * 0.95f, icy + sh * 0.42f, borderPaint)
                        c.drawLine(icx + sw * 0.95f, icy - sh * 0.42f, icx + sw * 0.35f, icy + sh * 0.42f, borderPaint)
                    } else {
                        val rA = iconR * 0.58f
                        val rB = iconR * 0.98f
                        pillTmpRect.set(icx + sw * 0.05f - rA, icy - rA, icx + sw * 0.05f + rA, icy + rA)
                        c.drawArc(pillTmpRect, -48f, 96f, false, borderPaint)
                        if (frac > 0.35f) {
                            pillTmpRect.set(icx + sw * 0.05f - rB, icy - rB, icx + sw * 0.05f + rB, icy + rB)
                            c.drawArc(pillTmpRect, -48f, 96f, false, borderPaint)
                        }
                    }
                }
            }
            c.restore()
        }

        // 3 bottom-right action buttons: 0=Speaker, 1=Camera, 2=Snipping
        for (b in 0..2) {
            limitlessActionBtnRect(panel, b, scratchRect)
            val bRad = scratchRect.height() * (72f / 284f)
            val active = when (b) {
                0 -> AppState.audioToTablet
                1 -> AppState.cameraOverride
                else -> false // Snip is a one-shot action
            }
            val customBtn = customPillBmps[2 + b]
            c.save()
            glassClip.reset()
            glassClip.addRoundRect(scratchRect, bRad, bRad, Path.Direction.CW)
            c.clipPath(glassClip)
            if (customBtn != null) {
                pillSrcRect.set(0, 0, customBtn.width, customBtn.height)
                c.drawBitmap(customBtn, pillSrcRect, scratchRect, if (active) contentPaint else inactiveBtnPaint)
                if (active) {
                    borderPaint.shader = null
                    borderPaint.color = withAlpha(0xFFFFFFFF.toInt(), alpha)
                    borderPaint.strokeWidth = 2.6f * uu
                    c.drawRoundRect(scratchRect, bRad, bRad, borderPaint)
                }
            } else {
                fillPaint.shader = null
                fillPaint.color = withAlpha(if (active) 0xFFF6F4F5.toInt() else 0xFF281217.toInt(), alpha)
                c.drawRoundRect(scratchRect, bRad, bRad, fillPaint)
                borderPaint.shader = null
                borderPaint.color = withAlpha(if (active) 0x88FFFFFF.toInt() else 0x33FFFFFF, alpha)
                borderPaint.strokeWidth = 1.2f * uu
                c.drawRoundRect(scratchRect, bRad, bRad, borderPaint)
                val iconId = when (b) {
                    0 -> Icons.SPEAKER
                    1 -> Icons.CAMERA
                    else -> Icons.SHOT
                }
                val iconCol = withAlpha(if (active) 0xFF231015.toInt() else 0xFFF2EAEB.toInt(), alpha)
                Icons.draw(c, iconId, scratchRect.centerX(), scratchRect.centerY(), scratchRect.height() * 0.42f, iconCol)
            }
            c.restore()
        }

        if (limitlessMixerH > 8f) {
            drawLimitlessMixerSection(c, panel, uu, alpha)
        }

        val ov = customOverlayBmp
        if (ov != null && overlayW > 0.005f && overlayH > 0.005f) {
            val ovL = heroCardScratch.right + (overlayX * 1280f - 838f) * uu
            val ovT = panel.top + overlayY * (1289f / 3f) * uu
            val ovW = overlayW * 1280f * uu
            val ovH = overlayH * (1289f / 3f) * uu
            scratchRect.set(ovL, ovT, ovL + ovW, ovT + ovH)
            c.drawBitmap(ov, null, scratchRect, contentPaint)
        }

        contentPaint.alpha = 255
        lowSatPaint.alpha = 255
        inactiveBtnPaint.alpha = 255
    }

    private fun drawLimitlessMixerSection(c: Canvas, basePanel: RectF, uu: Float, alpha: Float) {
        val apps = activeLimitlessMixerApps()
        val aInt = (alpha * 255f).toInt().coerceIn(0, 255)
        if (apps.isEmpty()) {
            lMixRowRect(basePanel, 0, uu, mixRowScratch)
            val rRad = 20f * uu
            fillPaint.shader = null
            fillPaint.color = withAlpha(0xFF281217.toInt(), alpha * 0.92f)
            c.drawRoundRect(mixRowScratch, rRad, rRad, fillPaint)
            borderPaint.shader = null
            borderPaint.color = withAlpha(0x30FFFFFF, alpha)
            borderPaint.strokeWidth = 1.1f * uu
            c.drawRoundRect(mixRowScratch, rRad, rRad, borderPaint)
            Art.textC(
                c, "NO ACTIVE AUDIO APPS",
                mixRowScratch.centerX(), mixRowScratch.centerY(), 12.5f * uu,
                withAlpha(0xB8FFFFFF.toInt(), alpha), Fonts.monoMedium, Paint.Align.CENTER, 0.10f
            )
            return
        }
        val now = SystemClock.uptimeMillis()
        for ((idx, app) in apps.withIndex()) {
            lMixRowRect(basePanel, idx, uu, mixRowScratch)
            val rRad = 20f * uu
            fillPaint.shader = null
            fillPaint.color = withAlpha(0xFF281217.toInt(), alpha * 0.94f)
            c.drawRoundRect(mixRowScratch, rRad, rRad, fillPaint)
            borderPaint.shader = null
            borderPaint.color = withAlpha(0x30FFFFFF, alpha)
            borderPaint.strokeWidth = 1.1f * uu
            c.drawRoundRect(mixRowScratch, rRad, rRad, borderPaint)

            drawAppIcon(c, mixRowScratch.left + 32f * uu, mixRowScratch.centerY(), 34f * uu, app, uu)
            val appName = Art.fit(app.name, 14.5f * uu, Fonts.medium, 0f, 180f * uu)
            Art.textC(
                c, appName,
                mixRowScratch.left + 62f * uu, mixRowScratch.centerY(), 14.5f * uu,
                withAlpha(0xFFF6F4F5.toInt(), alpha), Fonts.medium
            )

            val vol = when {
                limitlessDragMixerPid == app.pid -> limitlessDragMixerVal
                appOverridePid == app.pid && now < appOverrideUntil -> appOverrideVal
                else -> app.vol
            }.coerceIn(0, 100)

            lMixTrackRect(mixRowScratch, uu, mixTrackScratch)
            val trackH = 12f * uu
            val trackTop = mixTrackScratch.centerY() - trackH * 0.5f
            val trackRad = trackH * 0.5f
            pillTmpRect.set(mixTrackScratch.left, trackTop, mixTrackScratch.right, trackTop + trackH)
            fillPaint.shader = null
            fillPaint.color = withAlpha(0x520D0609, alpha)
            c.drawRoundRect(pillTmpRect, trackRad, trackRad, fillPaint)

            val frac = vol / 100f
            val fillW = (pillTmpRect.width() * frac).coerceAtLeast(if (frac > 0.01f) trackH else 0f)
            if (fillW > 0.5f) {
                pillTmpRect.right = pillTmpRect.left + fillW.coerceAtMost(mixTrackScratch.width())
                fillPaint.color = withAlpha(if (app.muted) 0x72F6F4F5 else 0xFFF6F4F5.toInt(), alpha)
                c.drawRoundRect(pillTmpRect, trackRad, trackRad, fillPaint)
            }

            Art.textC(
                c, "$vol%",
                mixRowScratch.right - 72f * uu, mixRowScratch.centerY(), 13.5f * uu,
                withAlpha(if (app.muted) 0x72FFFFFF else 0xCCF6F4F5.toInt(), alpha),
                Fonts.monoMedium, Paint.Align.RIGHT, 0.02f
            )

            lMixMuteRect(mixRowScratch, uu, mixMuteScratch)
            val mCx = mixMuteScratch.centerX()
            val mCy = mixMuteScratch.centerY()
            val mRad = mixMuteScratch.width() * 0.5f
            fillPaint.shader = null
            fillPaint.color = withAlpha(if (app.muted) 0xFFF6F4F5.toInt() else 0x33FFFFFF, alpha)
            c.drawCircle(mCx, mCy, mRad, fillPaint)
            borderPaint.shader = null
            borderPaint.color = withAlpha(if (app.muted) 0x99FFFFFF.toInt() else 0x3DFFFFFF, alpha)
            borderPaint.strokeWidth = 1.1f * uu
            c.drawCircle(mCx, mCy, mRad, borderPaint)
            Icons.draw(
                c, if (app.muted) Icons.MUTE else Icons.VOLUME,
                mCx, mCy, 18f * uu,
                withAlpha(if (app.muted) 0xFF231015.toInt() else 0xFFF2EAEB.toInt(), alpha),
                1.8f * uu
            )
        }
        fillPaint.alpha = aInt
    }

    /** Draw the cached panel content during open/close/mixer transitions without slicing text. */
    private fun drawTransitionContent(c: Canvas, cur: RectF, rad: Float, uu: Float, p: Float, g: Geo) {
        val bmp = snapBmp ?: return
        val sw = snapW.toFloat()
        val sh = snapH.toFloat()
        if (sw <= 0f || sh <= 0f) return
        panelClip.reset()
        panelClip.addRoundRect(cur, rad, rad, Path.Direction.CW)
        if (mixerAnimating && state == St.EXPANDED && expand > 0.985f) {
            // Mixer toggle: base panel is settled at 1:1; the growing rounded clip reveals the mixer.
            drawSnapshotAtOneToOne(c, cur, rad, uu)
            c.save()
            c.clipPath(panelClip)
            drawHeaderStatus(c, g, uu)
            c.restore()
            return
        }
        val alpha = smoothstep(0.18f, 0.78f, p)
        if (alpha <= 0.005f) return
        val logicalH = (activeBaseH() + if (!limitlessStyle && mixer > 0.5f) MIXER_H else 0f) * uu
        val s = min(cur.width() / sw, cur.height() / logicalH).coerceIn(0f, 1f)
        if (s <= 0.01f) return
        val dw = sw * s
        val dh = sh * s
        val left = cur.centerX() - dw / 2f
        val top = cur.top + (cur.height() - logicalH * s) * 0.5f
        dstRect.set(left, top, left + dw, top + dh)
        contentPaint.alpha = (alpha * 255f).toInt().coerceIn(0, 255)
        // The uniform-fit snapshot already stays inside the panel bounds; skip the per-frame
        // rounded clipPath during morph so 120 Hz transitions avoid stencil/mask GPU cost.
        c.drawBitmap(bmp, null, dstRect, contentPaint)
        // Keep live status riding along with the scaled/faded content during open/close.
        if (!limitlessStyle) {
            val contentLeft = (width.toFloat() - activePanelW() * uu) / 2f
            val contentTop = TOP * uu
            c.save()
            c.translate(left, top)
            c.scale(s, s)
            c.translate(-contentLeft, -contentTop)
            drawHeaderStatus(c, g, uu, alpha)
            c.restore()
        }
        contentPaint.alpha = 255
    }

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        super.onSizeChanged(w, h, oldw, oldh)
        snapValid = false
        drawnRect.setEmpty()
        if (expand <= 0.001f) invalidate()
    }

    private fun drawPanelContent(c: Canvas, g: Geo, uu: Float, includeMixer: Boolean = mixer > 0.001f) {
        val p = g.p
        val mode = modeProvider()

        // header: brand (live status is drawn over the cached bitmap so telemetry never re-renders it)
        val hy = g.headerCy
        Art.mark(c, g.innerL, hy - 9f * uu, 18f * uu, Palette.ACCENT_BRIGHT, 2.0f * uu)
        Art.textC(c, "LIMITLESS", g.innerL + 26f * uu, hy, 15.5f * uu, Palette.TEXT, Fonts.semi, spacing = 0.12f)

        // mode glass switch: DISPLAY / DECK (only switch location)
        val vals = modeValues()
        val labels = modeLabels()
        // soft glass track
        glassFill(c, g.tabR, g.tabR.height() / 2f, uu, 1f, false, false)
        val segW = g.tabR.width() / 2f
        for (i in 0..1) {
            val r = RectF(g.tabR.left + i * segW + 3f * uu, g.tabR.top + 3f * uu, g.tabR.left + (i + 1) * segW - 3f * uu, g.tabR.bottom - 3f * uu)
            val selected = vals[i] == mode
            val hot = hoverHit?.let { it.kind == H_MODE && it.value == vals[i].toString() } == true ||
                downHit?.let { it.kind == H_MODE && it.value == vals[i].toString() } == true
            if (selected) {
                // luminous frosted white glass selection
                fillPaint.shader = null
                fillPaint.alpha = 255
                fillPaint.color = Color.argb(70, 255, 255, 255)
                c.drawRoundRect(RectF(r.left, r.top + 2f * uu, r.right, r.bottom + 2f * uu), r.height() / 2f, r.height() / 2f, fillPaint)
                fillPaint.shader = LinearGradient(r.left, r.top, r.right, r.bottom,
                    intArrayOf(0xFAFFFFFF.toInt(), 0xF1ECE2E6.toInt(), 0xE2D9CBD2.toInt()),
                    floatArrayOf(0f, 0.52f, 1f), Shader.TileMode.CLAMP)
                fillPaint.alpha = 255
                c.drawRoundRect(r, r.height() / 2f, r.height() / 2f, fillPaint)
                fillPaint.shader = null
                borderPaint.color = 0xAAFFFFFF.toInt()
                borderPaint.shader = null
                borderPaint.strokeWidth = 1.0f * uu
                c.drawRoundRect(r, r.height() / 2f, r.height() / 2f, borderPaint)
            } else if (hot) {
                glassFill(c, r, r.height() / 2f, uu, 1f, false, true)
            }
            Art.textC(c, labels[i], r.centerX(), r.centerY(), 12.2f * uu,
                if (selected) 0xFF171013.toInt() else if (hot) Palette.TEXT else Palette.TEXT_DIM,
                if (selected) Fonts.monoMedium else Fonts.mono, Paint.Align.CENTER, 0.14f)
        }

        // ---------------- slider glass cards
        val masterVal = if (dragKind == H_MASTER) dragVal else AppState.masterVolume
        val muted = AppState.masterMuted
        val masterKnown = AppState.masterKnown || dragKind == H_MASTER
        val masterHot = hoverHit?.kind == H_MASTER || downHit?.kind == H_MASTER
        drawSliderCard(c, g, g.masterCard, uu, 1f, "MASTER", if (masterKnown) "$masterVal%" else "--%",
            if (muted) Icons.MUTE else Icons.VOLUME, g.masterTrack, if (masterKnown) masterVal / 100f else 0f, muted, masterHot,
            pressed = dragKind == H_MASTER)
        // mute button
        val mHot = hoverHit?.kind == H_MUTE_MASTER || downHit?.kind == H_MUTE_MASTER
        if (muted) {
            fillPaint.shader = LinearGradient(g.muteCx - g.muteR, g.muteCy - g.muteR, g.muteCx + g.muteR, g.muteCy + g.muteR,
                intArrayOf(Palette.ACCENT, Palette.BURGUNDY), floatArrayOf(0f, 1f), Shader.TileMode.CLAMP)
            fillPaint.alpha = 255
            c.drawCircle(g.muteCx, g.muteCy, g.muteR, fillPaint)
            fillPaint.shader = null
            borderPaint.color = 0x88FFFFFF.toInt()
        } else {
            fillPaint.shader = null
            fillPaint.alpha = 255
            fillPaint.color = if (mHot) 0xFF3D2B34.toInt() else 0x33FFFFFF
            c.drawCircle(g.muteCx, g.muteCy, g.muteR, fillPaint)
            borderPaint.shader = null
            borderPaint.color = if (mHot) 0x88FFFFFF.toInt() else 0x40FFFFFF
        }
        borderPaint.strokeWidth = 1.0f * uu
        c.drawCircle(g.muteCx, g.muteCy, g.muteR, borderPaint)
        Icons.draw(c, if (muted) Icons.MUTE else Icons.VOLUME, g.muteCx, g.muteCy, 15f * uu, Palette.TEXT, 1.8f * uu)

        // mixer glass pill toggle
        val mxHot = hoverHit?.kind == H_MIXER_TOGGLE || downHit?.kind == H_MIXER_TOGGLE
        glassFill(c, g.mixerBtn, g.mixerBtn.height() / 2f, uu, 1f, mixerTarget, mxHot)
        val mixTxt = "MIX"
        val chevCx = g.mixerBtn.right - 14f * uu
        Art.textC(c, mixTxt, g.mixerBtn.left + 14f * uu, g.mixerBtn.centerY(), 9.6f * uu, if (mixerTarget) Palette.ON_GRADIENT else Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.1f)
        c.save()
        c.rotate(180f * mixer.coerceIn(0f, 1f), chevCx, g.mixerBtn.centerY())
        Icons.draw(c, Icons.CHEVRON, chevCx, g.mixerBtn.centerY(), 12f * uu, if (mixerTarget) Palette.ON_GRADIENT else Palette.TEXT_DIM, 1.9f * uu)
        c.restore()

        // brightness glass card
        val brightVal = if (dragKind == H_BRIGHT) dragVal else AppState.tabletBrightness
        val brightHot = hoverHit?.kind == H_BRIGHT || downHit?.kind == H_BRIGHT
        drawSliderCard(c, g, g.brightCard, uu, 1f, "BRIGHTNESS", "$brightVal%", Icons.BRIGHTNESS,
            g.brightTrack, brightVal / 100f, false, brightHot, pressed = dragKind == H_BRIGHT)

        // ---------------- quick action glass tiles
        val quicks = quickItems()
        for ((i, q) in quicks.withIndex()) {
            val r = g.quickRect(i)
            val active = q.activeKind == 1
            val hot = hoverHit?.let { it.kind == H_QUICK && it.value == i.toString() } == true
            val pressed = downHit?.let { it.kind == H_QUICK && it.value == i.toString() } == true
            glassFill(c, r, 18f * uu, uu, 1f, active, hot || pressed)
            val iconCol = if (active) Palette.ON_GRADIENT else if (hot || pressed) Palette.TEXT else Palette.TEXT_DIM
            Icons.draw(c, q.icon, r.centerX(), r.top + 26f * uu, 21f * uu, iconCol, 1.85f * uu)
            Art.textC(c, q.label, r.centerX(), r.top + 51f * uu, 9.4f * uu, if (active) Palette.ON_GRADIENT else if (hot) Palette.TEXT else Palette.TEXT_DIM, Fonts.monoMedium, Paint.Align.CENTER, 0.05f)
            val sub = Art.fit(q.sub, 8.4f * uu, Fonts.mono, 0.06f, r.width() - 12f * uu)
            Art.textC(c, sub, r.centerX(), r.top + 65f * uu, 8.4f * uu, if (active) Palette.ON_GRADIENT_DIM else Palette.TEXT_FAINT, Fonts.mono, Paint.Align.CENTER, 0.06f)
        }

        // ---------------- expandable glass app mixer
        if (includeMixer) {
            Art.hr(c, g.innerL, g.innerR, g.dividerY, 0x33FFFFFF, 1.0f * uu)
            Art.textC(c, "APP AUDIO", g.innerL + 4f * uu, g.mixerHeaderCy, 10.5f * uu, Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.14f)
            val apps = mixerApps()
            val info = if (apps.isEmpty()) "NO ACTIVE APPS" else if (apps.size > 4) "${apps.size} APPS  +${apps.size - 4} MORE" else "${apps.size} APPS"
            Art.textC(c, info, g.innerR - 4f * uu, g.mixerHeaderCy, 9.2f * uu, Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.12f)
            if (apps.isEmpty()) {
                val areaTop = g.gridTop
                val areaBottom = p.top + (BASE_H + MIXER_H - 16f) * uu
                glassFill(c, RectF(g.innerL, areaTop, g.innerR, areaBottom), 20f * uu, uu, 1f, false, false)
                Art.textC(c, "NO ACTIVE AUDIO APPS", g.innerL + g.innerW / 2f, (areaTop + areaBottom) / 2f, 12.5f * uu, Palette.TEXT_DIM, Fonts.monoMedium, Paint.Align.CENTER, 0.12f)
            } else {
                val now = SystemClock.uptimeMillis()
                for ((idx, app) in apps.take(4).withIndex()) {
                    drawMixerCell(c, g, g.appCellRect(idx), app, uu, now)
                }
            }
        }
    }

    /** Live header status/result; kept out of the content cache so 1 Hz telemetry never recaptures it. */
    private fun drawHeaderStatus(c: Canvas, g: Geo, uu: Float, alpha: Float = 1f) {
        if (alpha <= 0.01f) return
        val hy = g.headerCy
        val nowMs = SystemClock.uptimeMillis()
        val resultFresh = !resultOk && nowMs < resultUntil && resultText.isNotEmpty()
        if (resultFresh) {
            statusCacheText = resultText.uppercase(Locale.US)
            statusCacheAt = 0L
        } else if (statusCacheAt == 0L || nowMs - statusCacheAt >= 90L) {
            statusCacheText = statusLine()
            statusCacheAt = nowMs
        }
        val status = statusCacheText
        val statusCol = if (resultFresh) Palette.ERROR else Palette.TEXT_DIM
        val maxStatusW = g.innerW - 190f * uu
        val shown = Art.fit(status, 9.8f * uu, Fonts.mono, 0.08f, maxStatusW)
        val sw = Art.measure(shown, 9.8f * uu, Fonts.mono, 0.08f)
        val live = AppState.controlConnected
        Art.dot(c, g.innerR - sw - 12f * uu, hy, 3.2f * uu, withAlpha(if (live) Palette.PINK else Palette.TEXT_FAINT, alpha))
        Art.textC(c, shown, g.innerR, hy, 9.8f * uu, withAlpha(statusCol, alpha), Fonts.mono, Paint.Align.RIGHT, 0.08f)
    }

    /** Lightweight hover/press overlay drawn live over the cached base bitmap (no bitmap rebuild). */
    private fun drawHoverOverlay(c: Canvas, g: Geo, uu: Float) {
        val down = downHit
        val h = down ?: hoverHit ?: return
        when (h.kind) {
            H_QUICK -> {
                val idx = h.value.toIntOrNull() ?: return
                val q = quickItems().getOrNull(idx) ?: return
                val r = g.quickRect(idx)
                val active = q.activeKind == 1
                drawHotHighlight(c, r, 18f * uu, uu)
                Icons.draw(c, q.icon, r.centerX(), r.top + 26f * uu, 21f * uu,
                    if (active || down != null) Palette.ON_GRADIENT else Palette.TEXT, 1.85f * uu)
                Art.textC(c, q.label, r.centerX(), r.top + 51f * uu, 9.4f * uu,
                    if (active || down != null) Palette.ON_GRADIENT else Palette.TEXT,
                    Fonts.monoMedium, Paint.Align.CENTER, 0.05f)
            }
            H_MODE -> {
                val vals = modeValues()
                val labels = modeLabels()
                val v = h.value.toIntOrNull() ?: return
                if (v == modeProvider()) return
                val i = vals.indexOf(v)
                if (i !in labels.indices) return
                val segW = g.tabR.width() / 2f
                val r = RectF(g.tabR.left + i * segW + 3f * uu, g.tabR.top + 3f * uu,
                    g.tabR.left + (i + 1) * segW - 3f * uu, g.tabR.bottom - 3f * uu)
                drawHotHighlight(c, r, r.height() / 2f, uu)
                Art.textC(c, labels[i], r.centerX(), r.centerY(), 12.2f * uu, Palette.TEXT,
                    Fonts.mono, Paint.Align.CENTER, 0.14f)
            }
            H_MASTER -> if (dragKind == 0) drawHotHighlight(c, g.masterCard, 22f * uu, uu)
            H_BRIGHT -> if (dragKind == 0) drawHotHighlight(c, g.brightCard, 22f * uu, uu)
            H_MUTE_MASTER -> {
                val muted = AppState.masterMuted
                fillPaint.shader = null
                fillPaint.alpha = 255
                fillPaint.color = if (muted) 0x40FFFFFF else 0xFF3D2B34.toInt()
                c.drawCircle(g.muteCx, g.muteCy, g.muteR, fillPaint)
                borderPaint.shader = null
                borderPaint.color = 0x88FFFFFF.toInt()
                borderPaint.strokeWidth = 1.0f * uu
                c.drawCircle(g.muteCx, g.muteCy, g.muteR, borderPaint)
                Icons.draw(c, if (muted) Icons.MUTE else Icons.VOLUME, g.muteCx, g.muteCy, 15f * uu, Palette.TEXT, 1.8f * uu)
            }
            H_MIXER_TOGGLE -> {
                drawHotHighlight(c, g.mixerBtn, g.mixerBtn.height() / 2f, uu)
                Art.textC(c, "MIX", g.mixerBtn.left + 14f * uu, g.mixerBtn.centerY(), 9.6f * uu,
                    if (mixerTarget) Palette.ON_GRADIENT else Palette.TEXT, Fonts.monoMedium, spacing = 0.1f)
                val chevCx = g.mixerBtn.right - 14f * uu
                c.save()
                c.rotate(180f * mixer.coerceIn(0f, 1f), chevCx, g.mixerBtn.centerY())
                Icons.draw(c, Icons.CHEVRON, chevCx, g.mixerBtn.centerY(), 12f * uu,
                    if (mixerTarget) Palette.ON_GRADIENT else Palette.TEXT, 1.9f * uu)
                c.restore()
            }
            H_APP -> if (mixer > 0.5f && dragKind == 0) {
                val pid = h.value.toIntOrNull() ?: return
                val idx = mixerApps().take(4).indexOfFirst { it.pid == pid }
                if (idx >= 0) drawHotHighlight(c, g.appCellRect(idx), 20f * uu, uu)
            }
            H_APP_MUTE -> if (mixer > 0.5f) {
                val pid = h.value.toIntOrNull() ?: return
                val apps = mixerApps().take(4)
                val idx = apps.indexOfFirst { it.pid == pid }
                if (idx < 0) return
                val app = apps[idx]
                val cell = g.appCellRect(idx)
                val mcx = cell.right - 24f * uu
                val mcy = cell.top + 19f * uu
                val mr = 12.5f * uu
                fillPaint.shader = null
                fillPaint.alpha = 255
                fillPaint.color = if (app.muted) 0x40FFFFFF else 0xFF3D2B34.toInt()
                c.drawCircle(mcx, mcy, mr, fillPaint)
                borderPaint.shader = null
                borderPaint.color = 0x88FFFFFF.toInt()
                borderPaint.strokeWidth = 1.0f * uu
                c.drawCircle(mcx, mcy, mr, borderPaint)
                Icons.draw(c, if (app.muted) Icons.MUTE else Icons.VOLUME, mcx, mcy, 13.5f * uu, Palette.TEXT, 1.7f * uu)
            }
        }
    }

    private fun drawHotHighlight(c: Canvas, r: RectF, rad: Float, uu: Float) {
        fillPaint.shader = LinearGradient(r.left, r.top, r.right, r.bottom,
            intArrayOf(0x3AFFFFFF, 0x14FFFFFF, 0x22FFFFFF),
            floatArrayOf(0f, 0.48f, 1f), Shader.TileMode.CLAMP)
        fillPaint.alpha = 255
        c.drawRoundRect(r, rad, rad, fillPaint)
        fillPaint.shader = null
        borderPaint.pathEffect = null
        borderPaint.shader = LinearGradient(r.left, r.top, r.right, r.bottom,
            intArrayOf(0x80FFFFFF.toInt(), 0x20FFFFFF, 0x44FFFFFF),
            floatArrayOf(0f, 0.5f, 1f), Shader.TileMode.CLAMP)
        borderPaint.strokeWidth = 1.05f * uu
        c.drawRoundRect(r, rad, rad, borderPaint)
        borderPaint.shader = null
    }

    private fun drawMixerCell(c: Canvas, g: Geo, cell: RectF, app: MixerApp, uu: Float, now: Long) {
        val hot = hoverHit?.let { it.kind == H_APP && it.value == app.pid.toString() } == true
        glassFill(c, cell, 20f * uu, uu, 1f, false, hot)
        drawAppIcon(c, cell.left + 25f * uu, cell.top + 20f * uu, 25f * uu, app, uu)
        val nameMax = cell.width() - 46f * uu - 92f * uu
        val name = Art.fit(app.name, 12f * uu, Fonts.medium, 0f, nameMax)
        Art.textC(c, name, cell.left + 44f * uu, cell.top + 19f * uu, 12f * uu, Palette.TEXT, Fonts.medium)
        if (app.active) Art.dot(c, cell.left + 44f * uu - 6f * uu, cell.top + 19f * uu, 2.4f * uu, Palette.ACCENT_BRIGHT)
        val vol = when {
            dragKind == H_APP && dragPid == app.pid -> dragVal
            appOverridePid == app.pid && now < appOverrideUntil -> appOverrideVal
            else -> app.vol
        }
        val mcx = cell.right - 24f * uu
        val mcy = cell.top + 19f * uu
        val mr = 12.5f * uu
        val mHot = hoverHit?.let { it.kind == H_APP_MUTE && it.value == app.pid.toString() } == true
        if (app.muted) {
            fillPaint.shader = LinearGradient(mcx - mr, mcy - mr, mcx + mr, mcy + mr, intArrayOf(Palette.ACCENT, Palette.BURGUNDY), floatArrayOf(0f, 1f), Shader.TileMode.CLAMP)
            fillPaint.alpha = 255
            c.drawCircle(mcx, mcy, mr, fillPaint)
            fillPaint.shader = null
            borderPaint.color = 0x88FFFFFF.toInt()
        } else {
            fillPaint.shader = null
            fillPaint.alpha = 255
            fillPaint.color = if (mHot) 0xFF3D2B34.toInt() else 0x33FFFFFF
            c.drawCircle(mcx, mcy, mr, fillPaint)
            borderPaint.shader = null
            borderPaint.color = if (mHot) 0x88FFFFFF.toInt() else 0x3DFFFFFF
        }
        borderPaint.strokeWidth = 1.0f * uu
        c.drawCircle(mcx, mcy, mr, borderPaint)
        Icons.draw(c, if (app.muted) Icons.MUTE else Icons.VOLUME, mcx, mcy, 13.5f * uu, Palette.TEXT, 1.7f * uu)
        Art.textC(c, "$vol%", cell.right - 42f * uu, cell.top + 19f * uu, 10.2f * uu, if (app.muted) Palette.TEXT_FAINT else Palette.TEXT_DIM, Fonts.monoMedium, Paint.Align.RIGHT, 0.03f)
        Art.slider(c, g.appTrack(cell), vol / 100f, uu, active = true, dim = app.muted,
            icon = 0, pressed = dragKind == H_APP && dragPid == app.pid)
    }

    private fun drawAppIcon(c: Canvas, cx: Float, cy: Float, size: Float, app: MixerApp, uu: Float) {
        val half = size / 2f
        val dst = RectF(cx - half, cy - half, cx + half, cy + half)
        val bmp: Bitmap? = AppIcons.bitmapFor(app.icon)
        fillPaint.shader = null
        fillPaint.alpha = 255
        fillPaint.color = 0x55281C22
        c.drawRoundRect(dst, 7f * uu, 7f * uu, fillPaint)
        if (bmp != null) {
            c.save()
            glassClip.reset()
            glassClip.addRoundRect(dst, 7f * uu, 7f * uu, Path.Direction.CW)
            c.clipPath(glassClip)
            c.drawBitmap(bmp, null, dst, iconPaint)
            c.restore()
        } else if (app.pid == 0 || app.app == "system_sounds") {
            Icons.draw(c, Icons.SPEAKER, cx, cy, size * 0.56f, Palette.TEXT, 1.8f * uu)
        } else {
            val ch = (app.name.firstOrNull() ?: '?').uppercaseChar().toString()
            Art.textC(c, ch, cx, cy, 11f * uu, Palette.TEXT, Fonts.semi, Paint.Align.CENTER)
        }
        borderPaint.shader = null
        borderPaint.color = 0x33FFFFFF
        borderPaint.strokeWidth = 0.9f * uu
        c.drawRoundRect(dst, 7f * uu, 7f * uu, borderPaint)
    }

    private fun statusLine(): String {
        val pc = PcTelemetryStore.latest
        val st = AppState.stats
        val fps = pc?.sendFps ?: st.fpsPresented.toDouble().takeIf { it > 0.5 }
        val lat = pc?.streamLatencyMs ?: (st.e2eAvgUs / 1000.0).takeIf { it > 0.05 }
        val bat = AppState.tabletBatteryPct
        val parts = ArrayList<String>()
        if (AppState.mode == 0) {
            parts.add(if (AppState.controlConnected || fps != null) "LIVE" else "STANDBY")
            if (fps != null) parts.add(String.format(Locale.US, "%.0f FPS", fps))
            if (lat != null) parts.add(String.format(Locale.US, "%.0f MS", lat))
        } else {
            parts.add(if (AppState.controlConnected) "LINKED" else "OFFLINE")
        }
        if (bat >= 0) parts.add("$bat%" + if (AppState.tabletCharging) " CHG" else "")
        return parts.joinToString("   ")
    }

    companion object {
        private const val H_MODE = 0
        private const val H_QUICK = 1
        private const val H_MASTER = 2
        private const val H_BRIGHT = 3
        private const val H_MUTE_MASTER = 4
        private const val H_MIXER_TOGGLE = 5
        private const val H_APP = 6
        private const val H_APP_MUTE = 7
    }
}
