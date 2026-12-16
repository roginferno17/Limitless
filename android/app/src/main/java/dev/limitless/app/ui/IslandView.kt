package dev.limitless.app.ui

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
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
 * tablet brightness, six quick actions and an expandable per-app mixer.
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

    var hoverMs = 250
    var dismissMs = 400
    var animMs = 220
    var pinned = false
    private var islandTheme = 0 // 0 = Obsidian/Burgundy, 1 = experimental Violet Glass
    private val violet: Boolean get() = islandTheme == 1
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
    // Cached static violet shell for idle/hover frames (animated transitions still draw the live shell).
    private var shellBmp: Bitmap? = null
    private var shellCanvas: Canvas? = null
    private var shellW = 0
    private var shellH = 0
    private var shellLeft = 0f
    private var shellTop = 0f
    private var shellRadCached = 0f
    private var shellValid = false
    private val shellCur = RectF()
    // Background renderer for the heavy experimental Violet Glass theme (keeps UI frames <8 ms).
    private val renderLock = java.lang.Object()
    private var pendingSnapData: VioletPanelData? = null
    @Volatile private var pendingSnapSig = Long.MIN_VALUE
    private var pendingShellReq: VioletShellRequest? = null
    private var shellReqGen = 0L
    private var shellReqInFlight = false
    private val shellReqCurKey = RectF()
    private var shellReqRad = -1f
    private val freeSnapBitmaps = ArrayDeque<Bitmap>()
    private val freeShellBitmaps = ArrayDeque<Bitmap>()
    private var renderWorkerStopped = false
    private var pendingExpand = false
    private var hardwareShellWarmed = false
    private var lastWarmedSnap: Bitmap? = null
    private var hardwareWarmPending = false
    private val hiddenPrewarmRunnable = Runnable {
        if (violet && width > 0 && expand <= 0.001f) warmVioletAsync()
    }
    private val renderThread = Thread({ renderWorkerLoop() }, "LimitlessIslandRender").apply {
        isDaemon = true
        start()
    }
    private val contentPaint = Paint(Paint.ANTI_ALIAS_FLAG or Paint.FILTER_BITMAP_FLAG or Paint.DITHER_FLAG)
    private val panelClip = Path()
    private val glassClip = Path()
    private val dstRect = RectF()
    private val scratchRect = RectF()
    private val dirtyRect = RectF()
    private val drawnRect = RectF()

    private var dismissPending = false
    private var touchMode = false
    private var suppressHoverUntilExit = false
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
    private val ticker = object : Runnable {
        override fun run() {
            if (state == St.EXPANDED) {
                // Slow liquid-glass caustics while expanded; transition frames are driven by Choreographer.
                if (!animating) redraw()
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

    private fun finalRect(): RectF {
        val uu = u()
        val w = width.toFloat()
        val pw = PANEL_W * uu
        val ph = (BASE_H + if (mixerTarget) MIXER_H else 0f) * uu
        val left = (w - pw) / 2f
        return RectF(left, TOP * uu, left + pw, TOP * uu + ph)
    }

    private fun currentRect(): RectF {
        val uu = u()
        val w = width.toFloat()
        val pw = PANEL_W * uu
        val pillW = PILL_W * uu
        val pillH = PILL_H * uu
        val top = TOP * uu
        val e = expand.coerceIn(0f, 1.02f)
        val mx = mixer.coerceIn(0f, 1.02f)
        val curW = pillW + (pw - pillW) * e
        val curH = pillH + (BASE_H * uu - pillH) * e + MIXER_H * uu * e * mx
        val left = (w - curW) / 2f
        return RectF(left, top, left + curW, top + curH)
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
        val quickW = (innerW - 5 * quickGap) / 6f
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
            Quick("TELEPORT", "SWAP", Icons.TELEPORT, "Swap laptop/tablet windows", "window_teleport", "{}", 0),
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
        for (i in 0..5) hits.add(Hit(H_QUICK, i.toString(), g.quickRect(i)))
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

    fun forceToggle() {
        if (state == St.EXPANDED) collapseNow() else {
            touchMode = false
            expandNow()
        }
    }

    /** Host right-click "peek": vanish immediately and stay gone until the cursor leaves the Island. */
    fun dismissByHostRightClick() {
        if (state != St.EXPANDED) return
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
        val wasExpanded = state == St.EXPANDED
        // Pre-rendered while hovering in ARMED / hidden; violet waits for its async cache if stale.
        val baseSig = contentSignature(false)
        if (violet) {
            if (!snapValid || lastContentSig != baseSig) {
                requestVioletSnapshot(false)
                pendingExpand = true
                return
            }
            requestShellBaseAsync()
        } else {
            val baseSig = contentSignature(false)
            if (!snapValid || baseSig != lastContentSig) captureAnimSnapshot(false)
        }
        state = St.EXPANDED
        hoverHit = null
        mixerAnimating = false
        hardwareWarmPending = false
        expandTarget = 1f
        startAnim()
        listener?.onIslandExpanded(finalRect())
        handler.removeCallbacks(ticker)
        handler.postDelayed(ticker, 70)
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
        pendingExpand = false
        if (!wasCollapsing) {
            // Reuse the live content cache unless the visible content changed since its last render.
            val includeMixerNow = mixer > 0.5f
            if (violet) {
                if (!snapValid) captureAnimSnapshot(includeMixerNow) // emergency fallback only
            } else if (!snapValid || contentSignature(includeMixerNow) != lastContentSig) {
                captureAnimSnapshot(includeMixerNow)
            }
        } else if (!snapValid) {
            captureAnimSnapshot(mixer > 0.5f)
        }
        state = St.COLLAPSING
        mixerAnimating = false
        touchMode = false
        hoverHit = null
        downHit = null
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
        val mk = springK * 1.25f
        val mc = springC * 1.12f
        val steps = ceil(dt / 0.004f).toInt().coerceIn(1, 8)
        val h = dt / steps
        repeat(steps) {
            expandVel += (springK * (expandTarget - expand) - springC * expandVel) * h
            expand += expandVel * h
            mixerVel += (mk * (mTarget - mixer) - mc * mixerVel) * h
            mixer += mixerVel * h
        }
        if (expand < 0f && expandTarget <= 0f) { expand = 0f; expandVel = 0f }
        if (expand > 1.03f) { expand = 1.03f; if (expandVel > 0f) expandVel = 0f }
        if (mixer < 0f && !mixerTarget) { mixer = 0f; mixerVel = 0f }
        if (mixer > 1.03f) { mixer = 1.03f; if (mixerVel > 0f) mixerVel = 0f }
        val eDone = abs(expand - expandTarget) < 0.0008f && abs(expandVel) < 0.012f
        if (eDone) { expand = expandTarget; expandVel = 0f }
        val mDone = abs(mixer - mTarget) < 0.0008f && abs(mixerVel) < 0.012f
        if (mDone) { mixer = mTarget; mixerVel = 0f; mixerAnimating = false }
        val busy = !eDone || !mDone
        if (!busy) {
            animating = false
            lastFrameNs = 0L
            if (expandTarget <= 0f) state = St.HIDDEN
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
        val fullH = (BASE_H + if (includeMixer) MIXER_H else 0f) * uu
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
        mix(modeProvider().toLong())
        mix(islandTheme.toLong())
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
            val cur = currentRect()
            val l = cur.left - 8f * uu
            val t = cur.top - 8f * uu
            val r = cur.right + 8f * uu
            val b = cur.bottom + 30f * uu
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
        if (width == 0) return
        val inZone = visible && zoneRect().contains(x, y)
        val inPanel = visible && finalRect().contains(x, y)
        if (suppressHoverUntilExit && !inZone && !inPanel) suppressHoverUntilExit = false
        when (state) {
            St.HIDDEN -> {
                if (hoverHit != null) { hoverHit = null; redraw() }
                if (inZone && !suppressHoverUntilExit) {
                    state = St.ARMED
                    if (violet) {
                        val baseSig = contentSignature(false)
                        if (!snapValid || lastContentSig != baseSig) requestVioletSnapshot(false)
                        requestShellBaseAsync()
                    } else {
                        // Warm/refresh the content bitmap while hover dwell counts down so expansion starts jank-free.
                        if (!snapValid || contentSignature(false) != lastContentSig) captureAnimSnapshot(false)
                    }
                    handler.removeCallbacks(hoverRunnable)
                    handler.postDelayed(hoverRunnable, hoverMs.toLong())
                }
            }
            St.ARMED -> {
                if (!inZone || suppressHoverUntilExit) {
                    state = St.HIDDEN
                    handler.removeCallbacks(hoverRunnable)
                    if (!touchMode) pendingExpand = false
                }
            }
            St.EXPANDED -> {
                if (dragKind != 0) {
                    if (visible) updateDragAt(x, false)
                    return
                }
                val over = inZone || inPanel
                val h = if (inPanel && expand > 0.85f) hitTest(x, y) else null
                if (!sameHit(h, hoverHit)) {
                    hoverHit = h
                    redraw()
                }
                if (over) {
                    dismissPending = false
                    handler.removeCallbacks(dismissRunnable)
                } else if (!pinned && !touchMode && !dismissPending) {
                    dismissPending = true
                    handler.postDelayed(dismissRunnable, dismissMs.toLong())
                }
            }
            St.COLLAPSING -> {
                if (hoverHit != null) { hoverHit = null; redraw() }
            }
        }
    }

    fun configure(centerPermille: Int, widthPermille: Int, heightPx: Int, h: Int, d: Int, a: Int, theme: Int = 0) {
        if (centerPermille in 150..850) zoneCenterPermille = centerPermille
        if (widthPermille in 50..1000) zoneWidthPermille = widthPermille
        if (heightPx in 8..400) zoneHeightPx = heightPx
        if (h in 30..3000) hoverMs = h
        if (d in 30..5000) dismissMs = d
        if (a in 60..1500) animMs = a
        springOmega = 22.5f * (220f / animMs.coerceIn(100, 1200).toFloat())
        springK = springOmega * springOmega
        springC = 2f * 0.88f * springOmega
        if (theme in 0..1 && theme != islandTheme) {
            islandTheme = theme
            snapValid = false
            shellValid = false
            pendingExpand = false
            pendingSnapSig = Long.MIN_VALUE
            hardwareShellWarmed = false
            lastWarmedSnap = null
            hardwareWarmPending = false
            if (width > 0) {
                if (expand <= 0.001f) invalidate() else redraw()
            }
            scheduleHiddenPrewarm()
        }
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
            collapseNow()
            return false
        }
        if (state == St.HIDDEN || state == St.COLLAPSING || state == St.ARMED) {
            if (event.actionMasked == MotionEvent.ACTION_DOWN && zoneRect().contains(x, y)) {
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

    private fun toggleMixer() {
        mixerTarget = !mixerTarget
        mixerAnimating = true
        if (violet) {
            // Background-render the new mixer content; the animation reuses the current cache meanwhile.
            requestVioletSnapshot(true)
            if (width > 0) requestVioletShellForMixer(mixerTarget)
        } else {
            captureAnimSnapshot(true)
            // After the transition the live cache signature reflects the new mixer open/closed state.
            lastContentSig = contentSignature(mixerTarget)
        }
        startAnim()
        listener?.onIslandGeometry(finalRect())
        redraw()
    }

    private fun buildVioletPanelData(includeMixer: Boolean, sig: Long): VioletPanelData {
        val uu = u()
        val left = (width.toFloat() - PANEL_W * uu) / 2f
        val top = TOP * uu
        val heightDesign = BASE_H + if (includeMixer) MIXER_H else 0f
        val mode = modeProvider()
        val quick = quickItems().map { VioletQuickData(it.icon, it.label, it.sub, it.activeKind == 1) }
        val masterVal = if (dragKind == H_MASTER) dragVal else AppState.masterVolume
        val masterKnown = AppState.masterKnown || dragKind == H_MASTER
        val brightVal = if (dragKind == H_BRIGHT) dragVal else AppState.tabletBrightness
        val now = SystemClock.uptimeMillis()
        val allApps = mixerApps()
        val apps = if (includeMixer) allApps.take(4).map { app ->
            val vol = when {
                dragKind == H_APP && dragPid == app.pid -> dragVal
                appOverridePid == app.pid && now < appOverrideUntil -> appOverrideVal
                else -> app.vol
            }
            VioletMixerData(app.name, app.icon, vol, app.muted, app.active,
                dragKind == H_APP && dragPid == app.pid)
        } else emptyList()
        return VioletPanelData(
            mode, quick,
            masterVal, masterKnown, AppState.masterMuted, dragKind == H_MASTER,
            brightVal, dragKind == H_BRIGHT,
            mixerTarget, includeMixer, apps, allApps.size,
            uu, left, top, PANEL_W * uu, heightDesign * uu, sig
        )
    }

    private fun requestVioletSnapshot(includeMixer: Boolean) {
        if (!violet || width == 0) return
        val sig = contentSignature(includeMixer)
        if (sig == pendingSnapSig) return
        pendingSnapSig = sig
        val data = buildVioletPanelData(includeMixer, sig)
        synchronized(renderLock) {
            pendingSnapData = data
            (renderLock as java.lang.Object).notifyAll()
        }
    }

    private fun scheduleHiddenPrewarm() {
        if (!violet || width == 0 || expand > 0.001f) return
        handler.removeCallbacks(hiddenPrewarmRunnable)
        handler.postDelayed(hiddenPrewarmRunnable, 120)
    }

    override fun invalidate() {
        super.invalidate()
        scheduleHiddenPrewarm()
    }

    private fun warmVioletAsync() {
        if (!violet || width == 0) return
        val baseSig = contentSignature(false)
        if (!snapValid || lastContentSig != baseSig) requestVioletSnapshot(false)
        requestShellBaseAsync()
    }

    private fun requestShellBaseAsync() {
        if (!violet || width == 0) return
        val uu = u()
        val left = (width.toFloat() - PANEL_W * uu) / 2f
        val top = TOP * uu
        val cur = RectF(left, top, left + PANEL_W * uu, top + BASE_H * uu)
        requestShellRender(cur, 36f * uu, uu)
    }

    private fun requestVioletShellForMixer(mixerOpen: Boolean) {
        if (!violet || width == 0) return
        val uu = u()
        val left = (width.toFloat() - PANEL_W * uu) / 2f
        val top = TOP * uu
        val h = (BASE_H + if (mixerOpen) MIXER_H else 0f) * uu
        requestShellRender(RectF(left, top, left + PANEL_W * uu, top + h), 36f * uu, uu)
    }

    private fun requestShellRender(cur: RectF, rad: Float, uu: Float) {
        if (!violet) return
        if (shellReqInFlight && shellReqRad == rad && shellReqCurKey == cur) return
        if (shellValid && shellRadCached == rad && shellCur == cur) return
        shellReqGen++
        shellReqRad = rad
        shellReqCurKey.set(cur)
        shellReqInFlight = true
        val gen = shellReqGen
        val req = VioletShellRequest(RectF(cur), rad, uu,
            (SystemClock.uptimeMillis() % 14000L) / 14000f * 6.2831855f, gen)
        synchronized(renderLock) {
            pendingShellReq = req
            (renderLock as java.lang.Object).notifyAll()
        }
    }

    private fun renderWorkerLoop() {
        try {
            while (true) {
                var snap: VioletPanelData? = null
                var shell: VioletShellRequest? = null
                synchronized(renderLock) {
                    while (!renderWorkerStopped && pendingSnapData == null && pendingShellReq == null) {
                        (renderLock as java.lang.Object).wait()
                    }
                    if (renderWorkerStopped) return
                    snap = pendingSnapData
                    if (snap != null) {
                        pendingSnapData = null
                    } else {
                        shell = pendingShellReq
                        pendingShellReq = null
                    }
                }
                if (snap != null) renderSnapOnWorker(snap) else if (shell != null) renderShellOnWorker(shell)
            }
        } catch (_: InterruptedException) {
        }
    }

    private fun renderSnapOnWorker(data: VioletPanelData) {
        val w = ceil(data.panelWidth).toInt().coerceAtLeast(1)
        val h = ceil(data.panelHeight).toInt().coerceAtLeast(1)
        var bmp: Bitmap? = null
        synchronized(renderLock) {
            val it = freeSnapBitmaps.iterator()
            while (it.hasNext()) {
                val b = it.next()
                it.remove()
                if (b.width == w && b.height == h && !b.isRecycled) { bmp = b; break } else b.recycle()
            }
        }
        if (bmp == null) bmp = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888)
        val b = bmp ?: return
        b.eraseColor(Color.TRANSPARENT)
        val cv = Canvas(b)
        cv.save()
        cv.translate(-data.panelLeft, -data.panelTop)
        VioletRender.renderPanel(cv, data)
        cv.restore()
        handler.post { onVioletSnapshotReady(data, b, w, h) }
    }

    private fun onVioletSnapshotReady(data: VioletPanelData, bmp: Bitmap, w: Int, h: Int) {
        if (!violet) {
            synchronized(renderLock) { freeSnapBitmaps.addLast(bmp); (renderLock as java.lang.Object).notifyAll() }
            return
        }
        if (data.sig == pendingSnapSig) pendingSnapSig = Long.MIN_VALUE
        val old = snapBmp
        snapBmp = bmp
        snapCanvas = null
        snapW = w
        snapH = h
        snapValid = true
        snapIncludesMixer = data.includeMixer
        lastContentSig = data.sig
        if (old != null && old !== bmp) {
            synchronized(renderLock) { freeSnapBitmaps.addLast(old); (renderLock as java.lang.Object).notifyAll() }
        }
        if (expand <= 0.001f) scheduleHardwareWarmIfHidden() else redraw()
        if (pendingExpand) {
            pendingExpand = false
            expandNow()
        }
    }

    private fun renderShellOnWorker(req: VioletShellRequest) {
        val l = req.cur.left - 10f * req.u
        val t = req.cur.top - 10f * req.u
        val w = ceil(req.cur.width() + 20f * req.u).toInt().coerceAtLeast(1)
        val h = ceil(req.cur.height() + 44f * req.u).toInt().coerceAtLeast(1)
        var bmp: Bitmap? = null
        synchronized(renderLock) {
            val it = freeShellBitmaps.iterator()
            while (it.hasNext()) {
                val b = it.next()
                it.remove()
                if (b.width == w && b.height == h && !b.isRecycled) { bmp = b; break } else b.recycle()
            }
        }
        if (bmp == null) bmp = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888)
        val b = bmp ?: return
        b.eraseColor(Color.TRANSPARENT)
        val cv = Canvas(b)
        cv.save()
        cv.translate(-l, -t)
        VioletGlass.liquidPanel(cv, req.cur, req.rad, req.u, 1f, req.phase)
        cv.restore()
        handler.post { onVioletShellReady(req, b, l, t, w, h) }
    }

    private fun onVioletShellReady(req: VioletShellRequest, bmp: Bitmap, l: Float, t: Float, w: Int, h: Int) {
        if (!violet || req.gen != shellReqGen) {
            synchronized(renderLock) { freeShellBitmaps.addLast(bmp); (renderLock as java.lang.Object).notifyAll() }
            return
        }
        shellReqInFlight = false
        val old = shellBmp
        shellBmp = bmp
        shellCanvas = null
        shellW = w
        shellH = h
        shellLeft = l
        shellTop = t
        shellRadCached = req.rad
        shellCur.set(req.cur)
        shellValid = true
        if (old != null && old !== bmp) {
            synchronized(renderLock) { freeShellBitmaps.addLast(old); (renderLock as java.lang.Object).notifyAll() }
        }
        if (expand <= 0.001f) scheduleHardwareWarmIfHidden() else redraw()
    }

    private fun scheduleHardwareWarmIfHidden() {
        if (!violet || width == 0 || expand > 0.001f) return
        if (!snapValid || !shellValid || snapBmp == null || shellBmp == null) return
        if (hardwareShellWarmed && lastWarmedSnap === snapBmp) return
        if (hardwareWarmPending) return
        hardwareWarmPending = true
        super.invalidate()
    }

    private fun drawVioletShellCached(c: Canvas, cur: RectF, rad: Float, uu: Float) {
        if (shellValid && shellCur == cur && shellRadCached == rad) {
            val bmp = shellBmp
            if (bmp != null) {
                c.drawBitmap(bmp, shellLeft, shellTop, null)
                return
            }
        }
        requestShellRender(cur, rad, uu)
        VioletGlass.liquidPanel(c, cur, rad, uu, 1f, (SystemClock.uptimeMillis() % 14000L) / 14000f * 6.2831855f)
    }

    override fun onDetachedFromWindow() {
        super.onDetachedFromWindow()
        handler.removeCallbacks(hiddenPrewarmRunnable)
        synchronized(renderLock) {
            renderWorkerStopped = true
            (renderLock as java.lang.Object).notifyAll()
        }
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
        if (violet) {
            VioletGlass.panel(c, card, 28f * uu, uu, alpha, hot, false)
            Art.textC(c, label, card.left + 24f * uu, card.top + 25f * uu, 10.0f * uu,
                withAlpha(VioletGlass.TEXT_DIM, alpha), Fonts.medium, spacing = 0.08f)
            Art.textC(c, value, card.right - 20f * uu, card.top + 26f * uu, 23f * uu,
                withAlpha(if (dim) VioletGlass.TEXT_DIM else VioletGlass.TEXT, alpha), Fonts.semi, Paint.Align.RIGHT, -0.02f)
            VioletGlass.slider(c, track, frac, uu, dim = dim, icon = icon, pressed = pressed || hot)
            return
        }
        glassFill(c, card, 22f * uu, uu, alpha, false, hot)
        Art.textC(c, label, card.left + 22f * uu, card.top + 25f * uu, 9.6f * uu, withAlpha(Palette.TEXT_DIM, alpha), Fonts.monoMedium, spacing = 0.1f)
        Art.textC(c, value, card.right - 18f * uu, card.top + 26f * uu, 23f * uu, withAlpha(if (dim) Palette.TEXT_DIM else Palette.TEXT, alpha), Fonts.semi, Paint.Align.RIGHT, -0.02f)
        Art.slider(c, track, frac, uu, active = true, dim = dim, icon = icon, pressed = pressed || hot)
    }

    override fun onDraw(c: Canvas) {
        super.onDraw(c)
        if (width == 0) return
        val ep = expand
        if (ep <= 0.001f) {
            drawnRect.setEmpty()
            if (violet && hardwareWarmPending) {
                hardwareWarmPending = false
                drawHiddenHardwareWarmup(c)
            }
            return
        }
        val uu = u()
        val cur = currentRect()
        drawnRect.set(cur.left - 8f * uu, cur.top - 8f * uu, cur.right + 8f * uu, cur.bottom + 30f * uu)
        val p = ep.coerceIn(0f, 1f)
        val endRad = (if (violet) 36f else 30f) * uu
        val rad = PILL_H * uu / 2f + (endRad - PILL_H * uu / 2f) * smoothstep(0.04f, 0.94f, p)
        val a = smoothstep(0f, 0.26f, p)

        if (violet) {
            if (!animating && p > 0.995f) {
                drawVioletShellCached(c, cur, rad, uu)
            } else {
                VioletGlass.liquidPanel(c, cur, rad, uu, a, (SystemClock.uptimeMillis() % 14000L) / 14000f * 6.2831855f)
            }
        } else {
            drawLiquidPanel(c, cur, rad, uu, a)
        }

        // collapsed pill identity: fused with the glass fade so text never pops ahead of the shell
        val pillA = a * (1f - smoothstep(0.03f, 0.38f, p))
        if (pillA > 0.01f) {
            val cx = cur.centerX()
            val cy = cur.top + PILL_H * uu / 2f
            if (violet) {
                Art.mark(c, cx - 68f * uu, cy - 8.5f * uu, 17f * uu, withAlpha(VioletGlass.ICE, pillA), 2.1f * uu)
                Art.textC(c, "LIMITLESS", cx - 44f * uu, cy, 13.5f * uu, withAlpha(VioletGlass.TEXT, pillA), Fonts.semi, spacing = 0.14f)
                Art.dot(c, cx + 66f * uu, cy, 3.0f * uu, withAlpha(VioletGlass.PINK, pillA))
                if (AppState.controlConnected) Art.dot(c, cx + 77f * uu, cy, 2.2f * uu, withAlpha(VioletGlass.CYAN, 0.85f * pillA))
            } else {
                Art.mark(c, cx - 68f * uu, cy - 8.5f * uu, 17f * uu, withAlpha(Color.WHITE, pillA), 2.1f * uu)
                Art.textC(c, "LIMITLESS", cx - 44f * uu, cy, 13.5f * uu, withAlpha(Color.WHITE, pillA), Fonts.semi, spacing = 0.14f)
                Art.dot(c, cx + 66f * uu, cy, 3.0f * uu, withAlpha(Palette.PINK, pillA))
                if (AppState.controlConnected) Art.dot(c, cx + 77f * uu, cy, 2.2f * uu, withAlpha(Color.WHITE, 0.68f * pillA))
            }
        }

        if (animating && snapValid) {
            drawTransitionContent(c, cur, rad, uu, p)
        } else if (p > 0.02f) {
            val includeMixer = mixerTarget && mixer > 0.5f
            val sig = contentSignature(includeMixer)
            if (violet) {
                if ((!snapValid || sig != lastContentSig || (includeMixer && !snapIncludesMixer)) && pendingSnapSig != sig) {
                    requestVioletSnapshot(includeMixer)
                }
                if (snapValid && snapBmp != null) {
                    drawSnapshotAtOneToOne(c, cur, rad, uu)
                } else {
                    c.save()
                    panelClip.reset()
                    panelClip.addRoundRect(cur, rad, rad, Path.Direction.CW)
                    c.clipPath(panelClip)
                    drawPanelContent(c, Geo(), uu, includeMixer)
                    c.restore()
                }
            } else {
                if (!snapValid || sig != lastContentSig || (includeMixer && !snapIncludesMixer)) {
                    captureAnimSnapshot(includeMixer)
                }
                drawSnapshotAtOneToOne(c, cur, rad, uu)
            }
            val g = Geo()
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
        if (state == St.EXPANDED && p > 0.9f) rebuildHits()
    }

    private fun drawHiddenHardwareWarmup(c: Canvas) {
        if (width == 0 || height == 0 || !violet) return
        val bmp = snapBmp ?: return
        if (shellBmp == null) return
        val uu = u()
        val left = (width.toFloat() - PANEL_W * uu) / 2f
        val top = TOP * uu
        val cur = RectF(left, top, left + PANEL_W * uu, top + BASE_H * uu)
        val rad = 36f * uu
        val layer = RectF(0f, height - 16f, 16f, height.toFloat())
        c.save()
        c.clipRect(layer)
        c.saveLayerAlpha(layer, 18)
        val s = 12f / cur.width()
        c.translate(1f, height - 15f)
        c.scale(s, s)
        c.translate(-cur.left, -cur.top)
        if (!hardwareShellWarmed) {
            val g = Geo()
            VioletGlass.liquidPanel(c, cur, rad, uu, 1f, 0f)
            VioletGlass.hotOutline(c, g.masterCard, 28f * uu, uu)
            val qr = g.quickRect(0)
            VioletGlass.hotTileOverlay(c, qr, 28f * uu, uu, qr.centerX(), qr.top + 28f * uu, 18.7f * uu)
            VioletGlass.orb(c, g.muteCx, g.muteCy, g.muteR, uu, VioletGlass.ORB_BRIGHT, true)
            VioletGlass.orb(c, g.muteCx + 40f * uu, g.muteCy, g.muteR, uu, VioletGlass.ORB_PINK, true)
            VioletGlass.orb(c, g.muteCx + 80f * uu, g.muteCy, g.muteR, uu, VioletGlass.ORB_DARK, true)
            VioletGlass.pill(c, g.mixerBtn, uu, true, false)
            VioletGlass.pill(c, g.mixerBtn, uu, false, true)
            hardwareShellWarmed = true
        }
        val dst = RectF(cur.left, cur.top, cur.left + bmp.width.toFloat(), cur.top + bmp.height.toFloat())
        c.drawBitmap(bmp, null, dst, null)
        lastWarmedSnap = bmp
        drawHeaderStatus(c, Geo(), uu)
        c.restore()
        c.restore()
        invalidate(0, (height - 18).coerceAtLeast(0), 18, height)
    }

    /** Draw the cached panel content during open/close/mixer transitions without slicing text. */
    private fun drawTransitionContent(c: Canvas, cur: RectF, rad: Float, uu: Float, p: Float) {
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
            drawHeaderStatus(c, Geo(), uu)
            c.restore()
            return
        }
        val alpha = smoothstep(0.18f, 0.78f, p)
        if (alpha <= 0.005f) return
        val logicalH = (BASE_H + if (mixer > 0.5f) MIXER_H else 0f) * uu
        val s = min(cur.width() / sw, cur.height() / logicalH).coerceIn(0f, 1f)
        if (s <= 0.01f) return
        val dw = sw * s
        val dh = sh * s
        val left = cur.centerX() - dw / 2f
        val top = cur.top + (cur.height() - logicalH * s) * 0.5f
        dstRect.set(left, top, left + dw, top + dh)
        c.save()
        c.clipPath(panelClip)
        contentPaint.alpha = (alpha * 255f).toInt().coerceIn(0, 255)
        c.drawBitmap(bmp, null, dstRect, contentPaint)
        // Keep live status riding along with the scaled/faded content during open/close.
        val contentLeft = (width.toFloat() - PANEL_W * uu) / 2f
        val contentTop = TOP * uu
        c.save()
        c.translate(left, top)
        c.scale(s, s)
        c.translate(-contentLeft, -contentTop)
        drawHeaderStatus(c, Geo(), uu, alpha)
        c.restore()
        c.restore()
        contentPaint.alpha = 255
    }

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        super.onSizeChanged(w, h, oldw, oldh)
        snapValid = false
        shellValid = false
        pendingSnapSig = Long.MIN_VALUE
        drawnRect.setEmpty()
        scheduleHiddenPrewarm()
        if (expand <= 0.001f) invalidate()
    }

    private fun drawPanelContent(c: Canvas, g: Geo, uu: Float, includeMixer: Boolean = mixer > 0.001f) {
        val p = g.p
        val mode = modeProvider()

        // header: brand (live status is drawn over the cached bitmap so telemetry never re-renders it)
        val hy = g.headerCy
        if (violet) {
            Art.mark(c, g.innerL, hy - 9f * uu, 18f * uu, VioletGlass.ICE, 2.0f * uu)
            Art.textC(c, "LIMITLESS", g.innerL + 26f * uu, hy, 15.5f * uu, VioletGlass.TEXT, Fonts.semi, spacing = 0.12f)
        } else {
            Art.mark(c, g.innerL, hy - 9f * uu, 18f * uu, Palette.ACCENT_BRIGHT, 2.0f * uu)
            Art.textC(c, "LIMITLESS", g.innerL + 26f * uu, hy, 15.5f * uu, Palette.TEXT, Fonts.semi, spacing = 0.12f)
        }

        // mode glass switch: DISPLAY / DECK (only switch location)
        val vals = modeValues()
        val labels = modeLabels()
        val segW = g.tabR.width() / 2f
        if (violet) {
            VioletGlass.panel(c, g.tabR, g.tabR.height() / 2f, uu, 1f, false, false)
        } else {
            glassFill(c, g.tabR, g.tabR.height() / 2f, uu, 1f, false, false)
        }
        for (i in 0..1) {
            val r = RectF(g.tabR.left + i * segW + 3f * uu, g.tabR.top + 3f * uu, g.tabR.left + (i + 1) * segW - 3f * uu, g.tabR.bottom - 3f * uu)
            val selected = vals[i] == mode
            val hot = hoverHit?.let { it.kind == H_MODE && it.value == vals[i].toString() } == true ||
                downHit?.let { it.kind == H_MODE && it.value == vals[i].toString() } == true
            if (violet) {
                if (selected) {
                    VioletGlass.pill(c, r, uu, true, false)
                } else if (hot) {
                    VioletGlass.pill(c, r, uu, false, true)
                }
                Art.textC(c, labels[i], r.centerX(), r.centerY(), 12.1f * uu,
                    if (selected) VioletGlass.ICON_DARK else if (hot) VioletGlass.ICE else VioletGlass.TEXT_DIM,
                    if (selected) Fonts.medium else Fonts.regular, Paint.Align.CENTER, 0.07f)
                continue
            }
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
        if (violet) {
            val style = if (muted) VioletGlass.ORB_PINK else VioletGlass.ORB_BRIGHT
            VioletGlass.orb(c, g.muteCx, g.muteCy, g.muteR, uu, style, false)
            Icons.draw(c, if (muted) Icons.MUTE else Icons.VOLUME, g.muteCx, g.muteCy, 13f * uu, VioletGlass.orbInk(style), 1.7f * uu)
        } else {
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
        }

        // mixer glass pill toggle
        val mxHot = hoverHit?.kind == H_MIXER_TOGGLE || downHit?.kind == H_MIXER_TOGGLE
        val mixTxt = "MIX"
        val chevCx = g.mixerBtn.right - 14f * uu
        if (violet) {
            VioletGlass.pill(c, g.mixerBtn, uu, mixerTarget, false)
            val fg = if (mixerTarget) VioletGlass.ICON_DARK else VioletGlass.TEXT_DIM
            Art.textC(c, mixTxt, g.mixerBtn.left + 15f * uu, g.mixerBtn.centerY(), 10.0f * uu, fg, Fonts.medium, spacing = 0.06f)
            c.save()
            c.rotate(180f * mixer.coerceIn(0f, 1f), chevCx, g.mixerBtn.centerY())
            Icons.draw(c, Icons.CHEVRON, chevCx, g.mixerBtn.centerY(), 12f * uu, fg, 1.9f * uu)
            c.restore()
        } else {
            glassFill(c, g.mixerBtn, g.mixerBtn.height() / 2f, uu, 1f, mixerTarget, mxHot)
            Art.textC(c, mixTxt, g.mixerBtn.left + 14f * uu, g.mixerBtn.centerY(), 9.6f * uu, if (mixerTarget) Palette.ON_GRADIENT else Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.1f)
            c.save()
            c.rotate(180f * mixer.coerceIn(0f, 1f), chevCx, g.mixerBtn.centerY())
            Icons.draw(c, Icons.CHEVRON, chevCx, g.mixerBtn.centerY(), 12f * uu, if (mixerTarget) Palette.ON_GRADIENT else Palette.TEXT_DIM, 1.9f * uu)
            c.restore()
        }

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
            if (violet) {
                drawVioletQuickTile(c, r, uu, q, active, hot || pressed)
                continue
            }
            glassFill(c, r, 18f * uu, uu, 1f, active, hot || pressed)
            val iconCol = if (active) Palette.ON_GRADIENT else if (hot || pressed) Palette.TEXT else Palette.TEXT_DIM
            Icons.draw(c, q.icon, r.centerX(), r.top + 26f * uu, 21f * uu, iconCol, 1.85f * uu)
            Art.textC(c, q.label, r.centerX(), r.top + 51f * uu, 9.4f * uu, if (active) Palette.ON_GRADIENT else if (hot) Palette.TEXT else Palette.TEXT_DIM, Fonts.monoMedium, Paint.Align.CENTER, 0.05f)
            val sub = Art.fit(q.sub, 8.4f * uu, Fonts.mono, 0.06f, r.width() - 12f * uu)
            Art.textC(c, sub, r.centerX(), r.top + 65f * uu, 8.4f * uu, if (active) Palette.ON_GRADIENT_DIM else Palette.TEXT_FAINT, Fonts.mono, Paint.Align.CENTER, 0.06f)
        }

        // ---------------- expandable glass app mixer
        if (includeMixer) {
            val apps = mixerApps()
            val info = if (apps.isEmpty()) "NO ACTIVE APPS" else if (apps.size > 4) "${apps.size} APPS  +${apps.size - 4} MORE" else "${apps.size} APPS"
            if (violet) {
                VioletGlass.divider(c, g.innerL, g.innerR, g.dividerY, uu)
                Art.textC(c, "APP AUDIO", g.innerL + 4f * uu, g.mixerHeaderCy, 10.6f * uu, VioletGlass.TEXT_DIM, Fonts.medium, spacing = 0.07f)
                Art.textC(c, info, g.innerR - 4f * uu, g.mixerHeaderCy, 9.0f * uu, VioletGlass.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.1f)
                if (apps.isEmpty()) {
                    val areaTop = g.gridTop
                    val areaBottom = p.top + (BASE_H + MIXER_H - 16f) * uu
                    VioletGlass.panel(c, RectF(g.innerL, areaTop, g.innerR, areaBottom), 22f * uu, uu, 1f, false, true)
                    Art.textC(c, "NO ACTIVE AUDIO APPS", g.innerL + g.innerW / 2f, (areaTop + areaBottom) / 2f - 8f * uu, 12.5f * uu, VioletGlass.TEXT_DIM, Fonts.monoMedium, Paint.Align.CENTER, 0.12f)
                    Art.textC(c, "PLAY AUDIO ON THE PC", g.innerL + g.innerW / 2f, (areaTop + areaBottom) / 2f + 12f * uu, 9.2f * uu, VioletGlass.TEXT_FAINT, Fonts.mono, Paint.Align.CENTER, 0.1f)
                } else {
                    val now = SystemClock.uptimeMillis()
                    for ((idx, app) in apps.take(4).withIndex()) {
                        drawMixerCell(c, g, g.appCellRect(idx), app, uu, now)
                    }
                }
            } else {
                Art.hr(c, g.innerL, g.innerR, g.dividerY, 0x33FFFFFF, 1.0f * uu)
                Art.textC(c, "APP AUDIO", g.innerL + 4f * uu, g.mixerHeaderCy, 10.5f * uu, Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.14f)
                Art.textC(c, info, g.innerR - 4f * uu, g.mixerHeaderCy, 9.2f * uu, Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.12f)
                if (apps.isEmpty()) {
                    val areaTop = g.gridTop
                    val areaBottom = p.top + (BASE_H + MIXER_H - 16f) * uu
                    glassFill(c, RectF(g.innerL, areaTop, g.innerR, areaBottom), 20f * uu, uu, 1f, false, false)
                    Art.textC(c, "NO ACTIVE AUDIO APPS", g.innerL + g.innerW / 2f, (areaTop + areaBottom) / 2f - 8f * uu, 12.5f * uu, Palette.TEXT_DIM, Fonts.monoMedium, Paint.Align.CENTER, 0.12f)
                    Art.textC(c, "PLAY AUDIO ON THE PC", g.innerL + g.innerW / 2f, (areaTop + areaBottom) / 2f + 12f * uu, 9.2f * uu, Palette.TEXT_FAINT, Fonts.mono, Paint.Align.CENTER, 0.1f)
                } else {
                    val now = SystemClock.uptimeMillis()
                    for ((idx, app) in apps.take(4).withIndex()) {
                        drawMixerCell(c, g, g.appCellRect(idx), app, uu, now)
                    }
                }
            }
        }
    }

    private fun drawVioletQuickTile(
        c: Canvas, r: RectF, uu: Float, q: Quick, active: Boolean, hot: Boolean
    ) {
        VioletGlass.panel(c, r, 28f * uu, uu, 1f, hot, active)
        val style = if (active) VioletGlass.ORB_PINK else VioletGlass.ORB_BRIGHT
        val ocx = r.centerX()
        val ocy = r.top + 28f * uu
        VioletGlass.orb(c, ocx, ocy, 15.6f * uu, uu, style, hot)
        val ink = VioletGlass.orbInk(style)
        Icons.draw(c, q.icon, ocx, ocy, 19f * uu, ink, 1.8f * uu)
        val labelCol = when {
            active -> 0xFFFFFFFF.toInt()
            hot -> 0xFFFFFFFF.toInt()
            else -> VioletGlass.TEXT
        }
        Art.textC(c, q.label, r.centerX(), r.top + 58f * uu, 9.4f * uu, labelCol, Fonts.medium, Paint.Align.CENTER, 0.03f)
        val sub = Art.fit(q.sub, 7.7f * uu, Fonts.mono, 0.06f, r.width() - 12f * uu)
        val subCol = when {
            active -> 0xFFFFE8FB.toInt()
            hot -> VioletGlass.TEXT_DIM
            else -> VioletGlass.TEXT_DIM
        }
        Art.textC(c, sub, r.centerX(), r.top + 70f * uu, 7.7f * uu, subCol, Fonts.mono, Paint.Align.CENTER, 0.06f)
    }

    /** Live header status/result; kept out of the content cache so 1 Hz telemetry never recaptures it. */
    private fun drawHeaderStatus(c: Canvas, g: Geo, uu: Float, alpha: Float = 1f) {
        if (alpha <= 0.01f) return
        val hy = g.headerCy
        val resultFresh = SystemClock.uptimeMillis() < resultUntil && resultText.isNotEmpty()
        val status = if (resultFresh) resultText.uppercase(Locale.US) else statusLine()
        val statusCol = if (resultFresh) {
            if (resultOk) (if (violet) VioletGlass.PINK else Palette.PINK) else Palette.ERROR
        } else if (violet) VioletGlass.TEXT_DIM else Palette.TEXT_DIM
        val maxStatusW = g.innerW - 190f * uu
        val shown = Art.fit(status, 9.8f * uu, Fonts.mono, 0.08f, maxStatusW)
        val sw = Art.measure(shown, 9.8f * uu, Fonts.mono, 0.08f)
        val live = AppState.controlConnected
        val dotCol = if (live) (if (violet) VioletGlass.CYAN else Palette.PINK) else (if (violet) VioletGlass.TEXT_FAINT else Palette.TEXT_FAINT)
        Art.dot(c, g.innerR - sw - 12f * uu, hy, 3.2f * uu, withAlpha(dotCol, alpha))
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
                if (violet) {
                    VioletGlass.hotTileOverlay(c, r, 28f * uu, uu, r.centerX(), r.top + 28f * uu, 18.7f * uu)
                    return
                }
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
                if (violet) {
                    VioletGlass.pill(c, r, uu, false, true)
                    Art.textC(c, labels[i], r.centerX(), r.centerY(), 12.1f * uu, VioletGlass.ICE,
                        Fonts.regular, Paint.Align.CENTER, 0.07f)
                    return
                }
                drawHotHighlight(c, r, r.height() / 2f, uu)
                Art.textC(c, labels[i], r.centerX(), r.centerY(), 12.2f * uu, Palette.TEXT,
                    Fonts.mono, Paint.Align.CENTER, 0.14f)
            }
            H_MASTER -> if (dragKind == 0) {
                if (violet) VioletGlass.hotOutline(c, g.masterCard, 28f * uu, uu)
                else drawHotHighlight(c, g.masterCard, 22f * uu, uu)
            }
            H_BRIGHT -> if (dragKind == 0) {
                if (violet) VioletGlass.hotOutline(c, g.brightCard, 28f * uu, uu)
                else drawHotHighlight(c, g.brightCard, 22f * uu, uu)
            }
            H_MUTE_MASTER -> {
                val muted = AppState.masterMuted
                if (violet) {
                    val style = if (muted) VioletGlass.ORB_PINK else VioletGlass.ORB_BRIGHT
                    VioletGlass.orb(c, g.muteCx, g.muteCy, g.muteR, uu, style, true)
                    Icons.draw(c, if (muted) Icons.MUTE else Icons.VOLUME, g.muteCx, g.muteCy, 13f * uu,
                        VioletGlass.orbInk(style), 1.7f * uu)
                    return
                }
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
                val chevCx = g.mixerBtn.right - 14f * uu
                if (violet) {
                    VioletGlass.pill(c, g.mixerBtn, uu, mixerTarget, true)
                    val fg = if (mixerTarget) VioletGlass.ICON_DARK else VioletGlass.ICE
                    Art.textC(c, "MIX", g.mixerBtn.left + 15f * uu, g.mixerBtn.centerY(), 10.0f * uu, fg, Fonts.medium, spacing = 0.06f)
                    c.save()
                    c.rotate(180f * mixer.coerceIn(0f, 1f), chevCx, g.mixerBtn.centerY())
                    Icons.draw(c, Icons.CHEVRON, chevCx, g.mixerBtn.centerY(), 12f * uu, fg, 1.9f * uu)
                    c.restore()
                    return
                }
                drawHotHighlight(c, g.mixerBtn, g.mixerBtn.height() / 2f, uu)
                Art.textC(c, "MIX", g.mixerBtn.left + 14f * uu, g.mixerBtn.centerY(), 9.6f * uu,
                    if (mixerTarget) Palette.ON_GRADIENT else Palette.TEXT, Fonts.monoMedium, spacing = 0.1f)
                c.save()
                c.rotate(180f * mixer.coerceIn(0f, 1f), chevCx, g.mixerBtn.centerY())
                Icons.draw(c, Icons.CHEVRON, chevCx, g.mixerBtn.centerY(), 12f * uu,
                    if (mixerTarget) Palette.ON_GRADIENT else Palette.TEXT, 1.9f * uu)
                c.restore()
            }
            H_APP -> if (mixer > 0.5f && dragKind == 0) {
                val pid = h.value.toIntOrNull() ?: return
                val idx = mixerApps().take(4).indexOfFirst { it.pid == pid }
                if (idx >= 0) {
                    if (violet) VioletGlass.hotOutline(c, g.appCellRect(idx), 24f * uu, uu)
                    else drawHotHighlight(c, g.appCellRect(idx), 20f * uu, uu)
                }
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
                if (violet) {
                    val style = if (app.muted) VioletGlass.ORB_PINK else VioletGlass.ORB_BRIGHT
                    VioletGlass.orb(c, mcx, mcy, mr, uu, style, true)
                    Icons.draw(c, if (app.muted) Icons.MUTE else Icons.VOLUME, mcx, mcy, 12.5f * uu,
                        VioletGlass.orbInk(style), 1.55f * uu)
                    return
                }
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
        if (violet) {
            drawVioletMixerCell(c, g, cell, app, uu, now)
            return
        }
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

    private fun drawVioletMixerCell(c: Canvas, g: Geo, cell: RectF, app: MixerApp, uu: Float, now: Long) {
        val hot = hoverHit?.let { it.kind == H_APP && it.value == app.pid.toString() } == true
        VioletGlass.panel(c, cell, 24f * uu, uu, 1f, hot, false)
        drawVioletAppIcon(c, cell.left + 26f * uu, cell.top + 20f * uu, 26f * uu, app, uu)
        val nameMax = cell.width() - 48f * uu - 92f * uu
        val name = Art.fit(app.name, 12f * uu, Fonts.medium, 0f, nameMax)
        Art.textC(c, name, cell.left + 46f * uu, cell.top + 19f * uu, 12f * uu, VioletGlass.TEXT, Fonts.medium)
        if (app.active) Art.dot(c, cell.left + 40f * uu, cell.top + 19f * uu, 2.4f * uu, VioletGlass.CYAN)
        val vol = when {
            dragKind == H_APP && dragPid == app.pid -> dragVal
            appOverridePid == app.pid && now < appOverrideUntil -> appOverrideVal
            else -> app.vol
        }
        val mcx = cell.right - 24f * uu
        val mcy = cell.top + 19f * uu
        val mr = 12.5f * uu
        val mHot = hoverHit?.let { it.kind == H_APP_MUTE && it.value == app.pid.toString() } == true
        val style = when {
            app.muted -> VioletGlass.ORB_PINK
            else -> VioletGlass.ORB_BRIGHT
        }
        VioletGlass.orb(c, mcx, mcy, mr, uu, style, false)
        Icons.draw(c, if (app.muted) Icons.MUTE else Icons.VOLUME, mcx, mcy, 12.5f * uu, VioletGlass.orbInk(style), 1.55f * uu)
        Art.textC(c, "$vol%", cell.right - 42f * uu, cell.top + 19f * uu, 10.2f * uu,
            if (app.muted) VioletGlass.TEXT_FAINT else VioletGlass.TEXT_DIM, Fonts.monoMedium, Paint.Align.RIGHT, 0.03f)
        VioletGlass.slider(c, g.appTrack(cell), vol / 100f, uu, dim = app.muted, icon = 0,
            pressed = dragKind == H_APP && dragPid == app.pid)
    }

    private fun drawVioletAppIcon(c: Canvas, cx: Float, cy: Float, size: Float, app: MixerApp, uu: Float) {
        val r = size / 2f
        VioletGlass.orb(c, cx, cy, r, uu, VioletGlass.ORB_DARK, false)
        val bmp = AppIcons.bitmapFor(app.icon)
        if (bmp != null) {
            val hr = r * 0.74f
            val dst = RectF(cx - hr, cy - hr, cx + hr, cy + hr)
            c.save()
            glassClip.reset()
            glassClip.addCircle(cx, cy, hr, Path.Direction.CW)
            c.clipPath(glassClip)
            c.drawBitmap(bmp, null, dst, iconPaint)
            c.restore()
        } else {
            val ch = (app.name.firstOrNull() ?: '?').uppercaseChar().toString()
            Art.textC(c, ch, cx, cy, 11f * uu, VioletGlass.TEXT, Fonts.semi, Paint.Align.CENTER)
        }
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
