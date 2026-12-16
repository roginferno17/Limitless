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
import android.graphics.Typeface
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
import kotlin.math.min
import kotlin.math.roundToInt

/**
 * Limitless Island - compact obsidian/burgundy command pill that expands into a unified control
 * center: mode switch, master volume slider (real Windows endpoint + wheel), tablet brightness
 * slider, display lock / screenshot / camera / speaker / window teleport / immersive actions and an
 * expandable per-application audio mixer. Native Canvas only; no focus stealing.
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
    private var zoneCenterPermille = 500
    private var zoneWidthPermille = 340
    private var zoneHeightPx = 64 // host value is in stream pixels (stream height 1200)

    private enum class St { HIDDEN, ARMED, EXPANDED, COLLAPSING }
    private var state = St.HIDDEN

    // geometry in design pixels (2560-wide design grid, scaled by u = width / 2560)
    private val DESIGN_W = 2560f
    private val PILL_W = 268f
    private val PILL_H = 48f
    private val PANEL_W = 1320f
    private val BASE_H = 470f
    private val MIXER_H = 238f
    private val TOP = 22f

    // smooth expand / mixer animation (Choreographer only while animating)
    private var expand = 0f
    private var expandFrom = 0f
    private var expandTo = 0f
    private var expandStart = 0L
    private var expandDur = 220
    private var mixer = 0f
    private var mixerFrom = 0f
    private var mixerTo = 0f
    private var mixerStart = 0L
    private var mixerDur = 220
    private var mixerTarget = false
    private var animating = false

    private var dismissPending = false
    private var touchMode = false
    private var suppressHoverUntilExit = false
    private var hoverHit: Hit? = null
    private var downHit: Hit? = null
    private var lastCursorX = -1f
    private var lastCursorY = -1f
    private var lastCursorVisible = false

    // slider dragging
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

    // transient action result shown in header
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
                invalidate()
                handler.postDelayed(this, 250)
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

    fun panelFinal(): RectF = finalRect()

    private fun currentRect(): RectF {
        val uu = u()
        val w = width.toFloat()
        val pw = PANEL_W * uu
        val pillW = PILL_W * uu
        val pillH = PILL_H * uu
        val top = TOP * uu
        val curW = pillW + (pw - pillW) * expand
        val curH = pillH + (BASE_H * uu - pillH) * expand + MIXER_H * uu * expand * mixer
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
        val pad = 28f * u
        val innerL = p.left + pad
        val innerR = p.right - pad
        val innerW = innerR - innerL
        val tabR = RectF(innerL, p.top + 86f * u, innerR, p.top + 138f * u)
        val cardW = (innerW - 18f * u) / 2f
        val masterCard = RectF(innerL, p.top + 152f * u, innerL + cardW, p.top + 288f * u)
        val brightCard = RectF(innerR - cardW, p.top + 152f * u, innerR, p.top + 288f * u)
        val masterTrack = RectF(masterCard.left + 30f * u, masterCard.top + 96f * u, masterCard.right - 30f * u, masterCard.top + 110f * u)
        val brightTrack = RectF(brightCard.left + 30f * u, brightCard.top + 96f * u, brightCard.right - 30f * u, brightCard.top + 110f * u)
        val muteCx = masterCard.right - 42f * u
        val muteCy = masterCard.top + 44f * u
        val muteR = 21f * u
        val muteRect = RectF(muteCx - muteR - 6f * u, muteCy - muteR - 6f * u, muteCx + muteR + 6f * u, muteCy + muteR + 6f * u)
        val mixerBtn = RectF(masterCard.right - 73f * u - 112f * u, masterCard.top + 25f * u, masterCard.right - 73f * u, masterCard.top + 63f * u)
        val quickGap = 14f * u
        val quickW = (innerW - 5 * quickGap) / 6f
        val quickTop = p.top + 302f * u
        val quickH = 140f * u
        val dividerY = p.top + 466f * u
        val mixerHeaderCy = p.top + 489f * u
        val gridTop = p.top + 511f * u
        val cellGapX = 16f * u
        val cellGapY = 12f * u
        val cellW = (innerW - cellGapX) / 2f
        val cellH = 84f * u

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
            RectF(cell.left + 72f * u, cell.top + 58f * u, cell.right - 24f * u, cell.top + 68f * u)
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
        val key = AppState.teleportKey.uppercase(Locale.US)
        return listOf(
            Quick("LOCK", if (lock) "LOCKED" else "DISPLAY", Icons.CURSOR_LOCK, "Display lock", "display_lock", "{}", if (lock) 1 else 0),
            Quick("SHOT", "CURSOR", Icons.SHOT, "Screenshot", "screenshot", "{}", 0),
            Quick("CAMERA", if (cam) "ON" else "OFF", Icons.CAMERA, "Camera override", "camera_override", "{}", if (cam) 1 else 0),
            Quick("SPEAKER", if (speaker) "TABLET" else "PC", Icons.SPEAKER, "Tablet audio", "audio_to_tablet", "{}", if (speaker) 1 else 0),
            Quick("TELEPORT", key, Icons.TELEPORT, "Window teleport", "window_teleport", "{}", 0),
            Quick("IMMERSIVE", if (imm) "ON" else "OFF", Icons.IMMERSIVE, "Immersive mode", "immersive", "{}", if (imm) 1 else 0)
        )
    }

    private fun mixerApps(): List<MixerApp> = PcTelemetryStore.latest?.mixer ?: emptyList()

    // ------------------------------------------------------------------ hit testing
    private fun expandRect(r: RectF, d: Float): RectF = RectF(r.left - d, r.top - d, r.right + d, r.bottom + d)

    private fun rebuildHits() {
        hits.clear()
        if (width == 0) return
        val g = Geo()
        val segW = g.tabR.width() / 3f
        for (i in 0..2) {
            hits.add(Hit(H_MODE, i.toString(), RectF(g.tabR.left + i * segW, g.tabR.top, g.tabR.left + (i + 1) * segW, g.tabR.bottom)))
        }
        for (i in 0..5) hits.add(Hit(H_QUICK, i.toString(), g.quickRect(i)))
        hits.add(Hit(H_MUTE_MASTER, "", expandRect(g.muteRect, 0f)))
        hits.add(Hit(H_MIXER_TOGGLE, "", expandRect(g.mixerBtn, 4f * g.u)))
        hits.add(Hit(H_MASTER, "", RectF(g.masterCard.left + 16f * g.u, g.masterCard.top + 82f * g.u, g.masterCard.right - 16f * g.u, g.masterCard.top + 128f * g.u)))
        hits.add(Hit(H_BRIGHT, "", RectF(g.brightCard.left + 16f * g.u, g.brightCard.top + 82f * g.u, g.brightCard.right - 16f * g.u, g.brightCard.top + 128f * g.u)))
        if (mixer > 0.25f) {
            mixerApps().take(4).forEachIndexed { idx, app ->
                val cell = g.appCellRect(idx)
                hits.add(Hit(H_APP_MUTE, app.pid.toString(), RectF(cell.right - 56f * g.u, cell.top + 8f * g.u, cell.right - 6f * g.u, cell.top + 56f * g.u)))
                hits.add(Hit(H_APP, app.pid.toString(), RectF(cell.left + 54f * g.u, cell.top + 49f * g.u, cell.right - 14f * g.u, cell.bottom - 2f * g.u)))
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
        if (state == St.EXPANDED && expandTo == 1f) return
        state = St.EXPANDED
        hoverHit = null
        suppressHoverUntilExit = false
        expandFrom = expand
        expandTo = 1f
        expandStart = SystemClock.uptimeMillis()
        expandDur = animMs.coerceAtLeast(80)
        startAnim()
        listener?.onIslandExpanded(finalRect())
        handler.removeCallbacks(ticker)
        handler.postDelayed(ticker, 250)
        invalidate()
    }

    fun collapseNow() {
        if (state == St.HIDDEN) return
        handler.removeCallbacks(hoverRunnable)
        handler.removeCallbacks(dismissRunnable)
        handler.removeCallbacks(ticker)
        handler.removeCallbacks(autoCollapse)
        dismissPending = false
        state = St.COLLAPSING
        touchMode = false
        hoverHit = null
        downHit = null
        endDragInternal(false)
        if (mixerTarget || mixer > 0.001f) {
            mixerTarget = false
            mixerFrom = mixer
            mixerTo = 0f
            mixerStart = SystemClock.uptimeMillis()
            mixerDur = animMs.coerceAtLeast(80)
        }
        expandFrom = expand
        expandTo = 0f
        expandStart = SystemClock.uptimeMillis()
        expandDur = animMs.coerceAtLeast(80)
        startAnim()
        listener?.onIslandCollapsed()
        invalidate()
    }

    private fun startAnim() {
        if (!animating) {
            animating = true
            Choreographer.getInstance().postFrameCallback(frameCb)
        }
    }

    private val frameCb: Choreographer.FrameCallback = Choreographer.FrameCallback { _ ->
        if (!animating) return@FrameCallback
        val now = SystemClock.uptimeMillis()
        var busy = false
        if (expand != expandTo) {
            val t = ((now - expandStart).toFloat() / expandDur.coerceAtLeast(1)).coerceIn(0f, 1f)
            val e = if (expandTo > expandFrom) easeOutCubic(t) else easeInOutCubic(t)
            expand = expandFrom + (expandTo - expandFrom) * e
            if (t < 1f) busy = true else expand = expandTo
        }
        if (mixer != mixerTo) {
            val t = ((now - mixerStart).toFloat() / mixerDur.coerceAtLeast(1)).coerceIn(0f, 1f)
            mixer = mixerFrom + (mixerTo - mixerFrom) * easeOutCubic(t)
            if (t < 1f) busy = true else mixer = mixerTo
        }
        if (!busy) {
            animating = false
            if (expand <= 0.0001f) state = St.HIDDEN
        } else {
            Choreographer.getInstance().postFrameCallback(frameCb)
        }
        invalidate()
    }

    private fun easeOutCubic(t: Float): Float {
        val x = 1f - t
        return 1f - x * x * x
    }

    private fun easeInOutCubic(t: Float): Float =
        if (t < 0.5f) 4f * t * t * t else 1f - ((-2f * t + 2f).let { it * it * it }) / 2f

    /** Called with cursor coordinates in view (screen) pixels. */
    fun onHostCursor(x: Float, y: Float, visible: Boolean) {
        lastCursorX = x
        lastCursorY = y
        lastCursorVisible = visible
        if (width == 0) return
        val inZone = visible && zoneRect().contains(x, y)
        val inPanel = visible && finalRect().contains(x, y)
        if (suppressHoverUntilExit && !inZone && !inPanel) suppressHoverUntilExit = false
        when (state) {
            St.HIDDEN -> {
                if (hoverHit != null) { hoverHit = null; invalidate() }
                if (inZone && !suppressHoverUntilExit) {
                    state = St.ARMED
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
                val h = if (inPanel && expand > 0.85f) hitTest(x, y) else null
                if (!sameHit(h, hoverHit)) {
                    hoverHit = h
                    invalidate()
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
                if (hoverHit != null) { hoverHit = null; invalidate() }
            }
        }
    }

    fun configure(centerPermille: Int, widthPermille: Int, heightPx: Int, h: Int, d: Int, a: Int) {
        if (centerPermille in 150..850) zoneCenterPermille = centerPermille
        if (widthPermille in 50..1000) zoneWidthPermille = widthPermille
        if (heightPx in 8..400) zoneHeightPx = heightPx
        if (h in 30..3000) hoverMs = h
        if (d in 30..5000) dismissMs = d
        if (a in 60..1500) animMs = a
    }

    fun onDeckResult(ok: Boolean, msg: String) {
        resultOk = ok
        resultText = msg
        resultUntil = SystemClock.uptimeMillis() + 3200
        invalidate()
    }

    // ------------------------------------------------------------------ touch / pointer / wheel
    override fun onTouchEvent(event: MotionEvent): Boolean {
        val x = event.x
        val y = event.y
        if (state == St.HIDDEN || state == St.COLLAPSING) {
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
        invalidate()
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
            invalidate()
        }
    }

    fun pointerUp(x: Float, y: Float) {
        if (state != St.EXPANDED) return
        if (dragKind != 0) {
            updateDragAt(x, false)
            endDragInternal(true)
            if (touchMode) { handler.removeCallbacks(autoCollapse); handler.postDelayed(autoCollapse, 9000) }
            invalidate()
            return
        }
        val d = downHit
        downHit = null
        val h = hitTest(x, y)
        if (h != null && sameHit(h, d)) activate(h)
        invalidate()
    }

    private fun cancelPointer() {
        downHit = null
        endDragInternal(false)
        invalidate()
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
                    invalidate()
                }
                if (force || v != dragVal || now - lastRpcMs >= 45) sendVolume(v, force)
            }
            H_BRIGHT -> {
                val v = sliderValue(g.brightTrack, x).coerceIn(5, 100)
                if (v != dragVal) {
                    dragVal = v
                    AppState.tabletBrightness = v
                    invalidate()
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
                    invalidate()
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
            invalidate()
            return
        }
        if (g.brightCard.contains(x, y)) {
            val v = (AppState.tabletBrightness + delta).coerceIn(5, 100)
            AppState.tabletBrightness = v
            listener?.onTabletBrightness(v)
            invalidate()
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
                    invalidate()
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
        mixerFrom = mixer
        mixerTo = if (mixerTarget) 1f else 0f
        mixerStart = SystemClock.uptimeMillis()
        mixerDur = animMs.coerceAtLeast(80)
        startAnim()
        listener?.onIslandGeometry(finalRect())
        invalidate()
    }

    // ------------------------------------------------------------------ rendering
    private fun withAlpha(color: Int, a: Float): Int {
        val aa = (Color.alpha(color) * a.coerceIn(0f, 1f)).toInt()
        return (color and 0x00FFFFFF) or (aa shl 24)
    }

    override fun onDraw(c: Canvas) {
        super.onDraw(c)
        if (width == 0) return
        val t = expand
        if (t <= 0.001f) return
        val uu = u()
        val cur = currentRect()
        val p = finalRect()
        val rad = PILL_H * uu / 2f + (46f * uu - PILL_H * uu / 2f) * easeOutCubic(t.coerceIn(0f, 1f))
        val a = min(1f, t * 2.6f)

        // drop shadow
        fillPaint.shader = null
        fillPaint.alpha = 255
        fillPaint.color = Color.argb((150 * a).toInt(), 0, 0, 0)
        c.drawRoundRect(RectF(cur.left - 2f * uu, cur.top + 9f * uu, cur.right + 2f * uu, cur.bottom + 13f * uu), rad + 2f * uu, rad + 2f * uu, fillPaint)

        // obsidian / burgundy body
        bgPaint.shader = LinearGradient(
            cur.left, cur.top, cur.right, cur.bottom,
            intArrayOf(
                Color.argb((255 * a).toInt(), 30, 19, 24),
                Color.argb((252 * a).toInt(), 15, 10, 13),
                Color.argb((252 * a).toInt(), 25, 9, 15)
            ),
            floatArrayOf(0f, 0.55f, 1f), Shader.TileMode.CLAMP
        )
        c.drawRoundRect(cur, rad, rad, bgPaint)
        bgPaint.shader = null

        c.save()
        val clip = Path()
        clip.addRoundRect(cur, rad, rad, Path.Direction.CW)
        c.clipPath(clip)
        fillPaint.shader = RadialGradient(
            cur.left + cur.width() * 0.08f, cur.top, maxOf(cur.width() * 0.72f, 1f),
            intArrayOf(Color.argb((78 * a).toInt(), 238, 0, 57), Color.argb((18 * a).toInt(), 180, 0, 44), 0x00000000),
            floatArrayOf(0f, 0.48f, 1f), Shader.TileMode.CLAMP
        )
        fillPaint.alpha = 255
        c.drawRect(cur, fillPaint)
        fillPaint.shader = null
        fillPaint.shader = LinearGradient(
            cur.left, cur.top, cur.left, cur.bottom,
            intArrayOf(0x16FFFFFF, 0x00FFFFFF), floatArrayOf(0f, 0.45f), Shader.TileMode.CLAMP
        )
        fillPaint.alpha = 255
        c.drawRect(cur, fillPaint)
        fillPaint.shader = null
        c.restore()

        borderPaint.color = Color.argb((105 * a).toInt(), 255, 255, 255)
        borderPaint.strokeWidth = 1.5f * uu
        c.drawRoundRect(RectF(cur.left + 0.8f * uu, cur.top + 0.8f * uu, cur.right - 0.8f * uu, cur.bottom - 0.8f * uu), rad, rad, borderPaint)
        borderPaint.color = Color.argb((40 * a).toInt(), 255, 255, 255)
        borderPaint.strokeWidth = 1.0f * uu
        c.drawRoundRect(RectF(cur.left + 4.0f * uu, cur.top + 4.0f * uu, cur.right - 4.0f * uu, cur.bottom - 4.0f * uu), (rad - 3.5f * uu).coerceAtLeast(2f), (rad - 3.5f * uu).coerceAtLeast(2f), borderPaint)

        // collapsed pill identity
        val pillA = (1f - t / 0.44f).coerceIn(0f, 1f)
        if (pillA > 0.01f) {
            val cx = cur.centerX()
            val cy = cur.top + PILL_H * uu / 2f
            Art.mark(c, cx - 92f * uu, cy - 11f * uu, 22f * uu, Color.argb((255 * pillA).toInt(), 255, 255, 255), 2.6f * uu)
            Art.textC(c, "LIMITLESS", cx - 60f * uu, cy, 17f * uu, Color.argb((255 * pillA).toInt(), 255, 255, 255), Fonts.semi, spacing = 0.12f)
            Art.dot(c, cx + 100f * uu, cy, 3.5f * uu, Color.argb((255 * pillA).toInt(), 255, 177, 196))
            // tiny live/status dot when connected
            if (AppState.controlConnected) Art.dot(c, cx + 112f * uu, cy, 2.4f * uu, Color.argb((170 * pillA).toInt(), 255, 255, 255))
        }

        // expanded content
        val ca = ((t - 0.46f) / 0.38f).coerceIn(0f, 1f)
        if (ca > 0.01f) {
            c.save()
            c.clipPath(clip)
            c.saveLayerAlpha(cur, (ca * 255).toInt())
            drawPanelContent(c, Geo(), uu)
            c.restore()
            c.restore()
        }
        if (state == St.EXPANDED && t > 0.9f) rebuildHits()
    }

    private fun drawPanelContent(c: Canvas, g: Geo, uu: Float) {
        val p = g.p
        val mode = modeProvider()

        // header: brand + live status
        val hy = p.top + 46f * uu
        Art.mark(c, g.innerL, hy - 14f * uu, 28f * uu, Palette.ACCENT_BRIGHT, 2.8f * uu)
        Art.textC(c, "LIMITLESS", g.innerL + 40f * uu, hy, 24f * uu, Palette.TEXT, Fonts.semi, spacing = 0.06f)
        val resultFresh = SystemClock.uptimeMillis() < resultUntil && resultText.isNotEmpty()
        val status = if (resultFresh) resultText.uppercase(Locale.US) else statusLine()
        val statusCol = if (resultFresh) (if (resultOk) Palette.PINK else Palette.ERROR) else Palette.TEXT_DIM
        val sw = min(Art.measure(status, 13.5f * uu, Fonts.mono, 0.08f), g.innerW - 340f * uu)
        val shown = Art.fit(status, 13.5f * uu, Fonts.mono, 0.08f, g.innerW - 340f * uu)
        val live = AppState.controlConnected
        Art.dot(c, g.innerR - min(sw, Art.measure(shown, 13.5f * uu, Fonts.mono, 0.08f)) - 16f * uu, hy, 4.2f * uu, if (live) Palette.PINK else Palette.TEXT_FAINT)
        Art.textC(c, shown, g.innerR, hy, 13.5f * uu, statusCol, Fonts.mono, Paint.Align.RIGHT, 0.08f)

        // mode segmented rail
        Art.inset(c, g.tabR, 26f * uu, uu, 0xFF171114.toInt(), Palette.LINE_SOFT)
        val segW = g.tabR.width() / 3f
        val labels = arrayOf("DISPLAY", "PERFORMANCE", "DECK")
        for (i in 0..2) {
            val r = RectF(g.tabR.left + i * segW + 4f * uu, g.tabR.top + 4f * uu, g.tabR.left + (i + 1) * segW - 4f * uu, g.tabR.bottom - 4f * uu)
            val selected = i == mode
            val hot = hoverHit?.let { it.kind == H_MODE && it.value == i.toString() } == true ||
                downHit?.let { it.kind == H_MODE && it.value == i.toString() } == true
            if (selected) {
                fillPaint.shader = LinearGradient(r.left, r.top, r.right, r.bottom, intArrayOf(0xFFFFFFFF.toInt(), 0xFFEDE4E7.toInt()), floatArrayOf(0f, 1f), Shader.TileMode.CLAMP)
                fillPaint.alpha = 255
                c.drawRoundRect(r, 22f * uu, 22f * uu, fillPaint)
                fillPaint.shader = null
            } else if (hot) {
                Art.inset(c, r, 22f * uu, uu, 0xFF2A1B22.toInt(), Palette.LINE)
            }
            Art.textC(
                c, labels[i], r.centerX(), r.centerY(), 15.5f * uu,
                if (selected) 0xFF171013.toInt() else if (hot) Palette.TEXT else Palette.TEXT_DIM,
                if (selected) Fonts.monoMedium else Fonts.mono, Paint.Align.CENTER, 0.1f
            )
        }

        // ---------------- slider cards
        val masterVal = if (dragKind == H_MASTER) dragVal else AppState.masterVolume
        val muted = AppState.masterMuted
        val masterKnown = AppState.masterKnown || dragKind == H_MASTER
        drawSliderCard(c, g, g.masterCard, uu, "MASTER VOLUME", if (masterKnown) "$masterVal%" else "--%",
            if (muted) Icons.MUTE else Icons.VOLUME, Palette.PINK.takeIf { muted } ?: Palette.TEXT_DIM, g.masterTrack,
            if (masterKnown) masterVal / 100f else 0f, dim = muted)
        // mute button
        val mHot = hoverHit?.kind == H_MUTE_MASTER || downHit?.kind == H_MUTE_MASTER
        if (muted) {
            fillPaint.shader = LinearGradient(g.muteCx - g.muteR, g.muteCy - g.muteR, g.muteCx + g.muteR, g.muteCy + g.muteR,
                intArrayOf(Palette.ACCENT, Palette.BURGUNDY), floatArrayOf(0f, 1f), Shader.TileMode.CLAMP)
            fillPaint.alpha = 255
            c.drawCircle(g.muteCx, g.muteCy, g.muteR, fillPaint)
            fillPaint.shader = null
        } else {
            fillPaint.color = if (mHot) 0xFF33222A.toInt() else 0xFF231920.toInt()
            fillPaint.alpha = 255
            c.drawCircle(g.muteCx, g.muteCy, g.muteR, fillPaint)
            borderPaint.color = Palette.LINE
            borderPaint.strokeWidth = 1.2f * uu
            c.drawCircle(g.muteCx, g.muteCy, g.muteR, borderPaint)
        }
        Icons.draw(c, if (muted) Icons.MUTE else Icons.VOLUME, g.muteCx, g.muteCy, 22f * uu, Palette.TEXT, 2.0f * uu)

        // mixer toggle button
        val mxHot = hoverHit?.kind == H_MIXER_TOGGLE || downHit?.kind == H_MIXER_TOGGLE
        if (mixerTarget) {
            fillPaint.shader = LinearGradient(g.mixerBtn.left, g.mixerBtn.top, g.mixerBtn.right, g.mixerBtn.bottom,
                intArrayOf(0xFF7C0F29.toInt(), 0xFF3B0A17.toInt()), floatArrayOf(0f, 1f), Shader.TileMode.CLAMP)
            fillPaint.alpha = 255
            c.drawRoundRect(g.mixerBtn, 19f * uu, 19f * uu, fillPaint)
            fillPaint.shader = null
            borderPaint.color = 0x55FFFFFF
        } else {
            fillPaint.color = if (mxHot) 0xFF31212A.toInt() else 0xFF21171D.toInt()
            fillPaint.alpha = 255
            c.drawRoundRect(g.mixerBtn, 19f * uu, 19f * uu, fillPaint)
            borderPaint.color = Palette.LINE
        }
        borderPaint.strokeWidth = 1.2f * uu
        c.drawRoundRect(g.mixerBtn, 19f * uu, 19f * uu, borderPaint)
        val mixLbl = "MIXER"
        val chevCx = g.mixerBtn.right - 18f * uu
        Art.textC(c, mixLbl, g.mixerBtn.left + 15f * uu, g.mixerBtn.centerY(), 12.5f * uu, if (mixerTarget) Palette.TEXT else Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.1f)
        c.save()
        c.rotate(180f * mixer.coerceIn(0f, 1f), chevCx, g.mixerBtn.centerY())
        Icons.draw(c, Icons.CHEVRON, chevCx, g.mixerBtn.centerY(), 14f * uu, if (mixerTarget) Palette.TEXT else Palette.TEXT_DIM, 2.2f * uu)
        c.restore()

        // brightness card
        val brightVal = if (dragKind == H_BRIGHT) dragVal else AppState.tabletBrightness
        drawSliderCard(c, g, g.brightCard, uu, "TABLET BRIGHTNESS", "$brightVal%", Icons.BRIGHTNESS, Palette.TEXT_DIM,
            g.brightTrack, brightVal / 100f, dim = false)

        // ---------------- quick action tiles
        val quicks = quickItems()
        for ((i, q) in quicks.withIndex()) {
            val r = g.quickRect(i)
            val active = q.activeKind == 1
            val hot = hoverHit?.let { it.kind == H_QUICK && it.value == i.toString() } == true
            val pressed = downHit?.let { it.kind == H_QUICK && it.value == i.toString() } == true
            if (active) {
                fillPaint.shader = LinearGradient(r.left, r.top, r.right, r.bottom,
                    intArrayOf(Palette.ACCENT, Palette.ACCENT_DARK, Palette.BURGUNDY),
                    floatArrayOf(0f, 0.55f, 1f), Shader.TileMode.CLAMP)
                fillPaint.alpha = 255
                c.drawRoundRect(r, 26f * uu, 26f * uu, fillPaint)
                fillPaint.shader = null
                borderPaint.color = 0x55FFFFFF
            } else {
                fillPaint.shader = null
                fillPaint.alpha = 255
                fillPaint.color = if (pressed) 0xFF33222A.toInt() else if (hot) 0xFF291C23.toInt() else 0xFF1A1217.toInt()
                c.drawRoundRect(r, 26f * uu, 26f * uu, fillPaint)
                borderPaint.color = if (hot || pressed) 0x44FFFFFF else Palette.LINE_SOFT
            }
            borderPaint.strokeWidth = 1.2f * uu
            c.drawRoundRect(r, 26f * uu, 26f * uu, borderPaint)
            val iconCol = if (active) Palette.ON_GRADIENT else if (hot || pressed) Palette.TEXT else Palette.TEXT_DIM
            Icons.draw(c, q.icon, r.centerX(), r.top + 46f * uu, 34f * uu, iconCol, 2.2f * uu)
            Art.textC(c, q.label, r.centerX(), r.top + 94f * uu, 13.5f * uu, if (active) Palette.ON_GRADIENT else Palette.TEXT, Fonts.monoMedium, Paint.Align.CENTER, 0.08f)
            val sub = Art.fit(q.sub, 10.5f * uu, Fonts.mono, 0.08f, r.width() - 16f * uu)
            Art.textC(c, sub, r.centerX(), r.top + 118f * uu, 10.5f * uu, if (active) Palette.ON_GRADIENT_DIM else Palette.TEXT_FAINT, Fonts.mono, Paint.Align.CENTER, 0.08f)
        }

        // ---------------- expandable per-app mixer
        if (mixer > 0.001f) {
            val ma = mixer.coerceIn(0f, 1f)
            c.saveLayerAlpha(RectF(p.left, g.dividerY - 4f * uu, p.right, p.top + (BASE_H + MIXER_H) * uu), (ma * 255).toInt())
            Art.hr(c, g.innerL, g.innerR, g.dividerY, Palette.LINE_SOFT, 1.2f * uu)
            Art.textC(c, "APP AUDIO MIXER", g.innerL + 4f * uu, g.mixerHeaderCy, 13.5f * uu, Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.14f)
            val apps = mixerApps()
            val info = if (apps.isEmpty()) "NO ACTIVE APPS" else if (apps.size > 4) "${apps.size} APPS  +${apps.size - 4} MORE" else "${apps.size} APPS"
            Art.textC(c, info, g.innerR - 4f * uu, g.mixerHeaderCy, 11.5f * uu, Palette.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.12f)
            if (apps.isEmpty()) {
                val areaTop = g.gridTop
                val areaBottom = p.top + (BASE_H + MIXER_H - 18f) * uu
                Art.textC(c, "NO ACTIVE AUDIO APPS", g.innerL + g.innerW / 2f, (areaTop + areaBottom) / 2f - 12f * uu, 18f * uu, Palette.TEXT_DIM, Fonts.monoMedium, Paint.Align.CENTER, 0.14f)
                Art.textC(c, "AUDIO PLAYING ON THE PC APPEARS HERE", g.innerL + g.innerW / 2f, (areaTop + areaBottom) / 2f + 18f * uu, 11.5f * uu, Palette.TEXT_FAINT, Fonts.mono, Paint.Align.CENTER, 0.1f)
            } else {
                val now = SystemClock.uptimeMillis()
                for ((idx, app) in apps.take(4).withIndex()) {
                    val cell = g.appCellRect(idx)
                    drawMixerCell(c, g, cell, app, uu, now)
                }
            }
            c.restore()
        }
    }

    private fun drawSliderCard(
        c: Canvas, g: Geo, card: RectF, uu: Float, label: String, value: String, icon: Int, iconColor: Int,
        track: RectF, frac: Float, dim: Boolean
    ) {
        Art.inset(c, card, 26f * uu, uu, 0xFF1A1216.toInt(), Palette.LINE_SOFT)
        Icons.draw(c, icon, card.left + 38f * uu, card.top + 46f * uu, 28f * uu, iconColor, 2.0f * uu)
        Art.text(c, label, card.left + 66f * uu, card.top + 37f * uu, 13f * uu, Palette.TEXT_DIM, Fonts.monoMedium, spacing = 0.12f)
        Art.text(c, value, card.left + 66f * uu, card.top + 74f * uu, 31f * uu, if (dim) Palette.TEXT_DIM else Palette.TEXT, Fonts.semi, spacing = -0.01f)
        Art.slider(c, track, frac, uu, active = true, dim = dim)
    }

    private fun drawMixerCell(c: Canvas, g: Geo, cell: RectF, app: MixerApp, uu: Float, now: Long) {
        Art.inset(c, cell, 20f * uu, uu, 0xFF1A1216.toInt(), Palette.LINE_SOFT)
        drawAppIcon(c, cell.left + 38f * uu, cell.top + 37f * uu, 38f * uu, app, uu)
        val name = Art.fit(app.name, 16f * uu, Fonts.medium, 0f, cell.width() - 72f * uu - 124f * uu)
        Art.textC(c, name, cell.left + 68f * uu, cell.top + 32f * uu, 16f * uu, Palette.TEXT, Fonts.medium)
        if (app.active) Art.dot(c, cell.left + 68f * uu - 9f * uu, cell.top + 32f * uu, 3f * uu, Palette.ACCENT_BRIGHT)
        val vol = when {
            dragKind == H_APP && dragPid == app.pid -> dragVal
            appOverridePid == app.pid && now < appOverrideUntil -> appOverrideVal
            else -> app.vol
        }
        // mute button
        val mcx = cell.right - 30f * uu
        val mcy = cell.top + 32f * uu
        val mr = 17f * uu
        val mHot = hoverHit?.let { it.kind == H_APP_MUTE && it.value == app.pid.toString() } == true
        if (app.muted) {
            fillPaint.shader = LinearGradient(mcx - mr, mcy - mr, mcx + mr, mcy + mr, intArrayOf(Palette.ACCENT, Palette.BURGUNDY), floatArrayOf(0f, 1f), Shader.TileMode.CLAMP)
            fillPaint.alpha = 255
            c.drawCircle(mcx, mcy, mr, fillPaint)
            fillPaint.shader = null
        } else {
            fillPaint.color = if (mHot) 0xFF34232B.toInt() else 0xFF241A20.toInt()
            fillPaint.alpha = 255
            c.drawCircle(mcx, mcy, mr, fillPaint)
            borderPaint.color = Palette.LINE_SOFT
            borderPaint.strokeWidth = 1.1f * uu
            c.drawCircle(mcx, mcy, mr, borderPaint)
        }
        Icons.draw(c, if (app.muted) Icons.MUTE else Icons.VOLUME, mcx, mcy, 18f * uu, Palette.TEXT, 2.0f * uu)
        Art.textC(c, "$vol%", cell.right - 56f * uu, cell.top + 32f * uu, 13f * uu, if (app.muted) Palette.TEXT_FAINT else Palette.TEXT_DIM, Fonts.monoMedium, Paint.Align.RIGHT, 0.04f)
        Art.slider(c, g.appTrack(cell), vol / 100f, uu, active = true, dim = app.muted)
    }

    private fun drawAppIcon(c: Canvas, cx: Float, cy: Float, size: Float, app: MixerApp, uu: Float) {
        val half = size / 2f
        val dst = RectF(cx - half, cy - half, cx + half, cy + half)
        val bmp: Bitmap? = AppIcons.bitmapFor(app.icon)
        // base tile
        fillPaint.shader = null
        fillPaint.alpha = 255
        fillPaint.color = 0xFF281C22.toInt()
        c.drawRoundRect(dst, 11f * uu, 11f * uu, fillPaint)
        if (bmp != null) {
            c.save()
            val path = Path()
            path.addRoundRect(dst, 11f * uu, 11f * uu, Path.Direction.CW)
            c.clipPath(path)
            c.drawBitmap(bmp, null, dst, iconPaint)
            c.restore()
        } else {
            val ch = (app.name.firstOrNull() ?: '?').uppercaseChar().toString()
            Art.textC(c, ch, cx, cy, 18f * uu, Palette.TEXT, Fonts.semi, Paint.Align.CENTER)
        }
        borderPaint.color = 0x26FFFFFF
        borderPaint.strokeWidth = 1.0f * uu
        c.drawRoundRect(dst, 11f * uu, 11f * uu, borderPaint)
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
            if (fps != null) parts.add(String.format(Locale.US, "%.1f FPS", fps))
            if (lat != null) parts.add(String.format(Locale.US, "%.1f MS", lat))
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
