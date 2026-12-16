package dev.limitless.app

import android.Manifest
import android.app.Activity
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.PackageManager
import android.content.res.Configuration
import android.graphics.Color
import android.graphics.RectF
import android.os.BatteryManager
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.provider.Settings
import android.util.Log
import android.view.MotionEvent
import android.view.Surface
import android.view.View
import android.view.WindowManager
import android.widget.FrameLayout
import dev.limitless.app.core.AppState
import dev.limitless.app.core.Proto
import dev.limitless.app.net.AudioServer
import dev.limitless.app.net.CameraServer
import dev.limitless.app.net.ControlChannel
import dev.limitless.app.net.ControlListener
import dev.limitless.app.net.TelemetryChannel
import dev.limitless.app.net.VideoServer
import dev.limitless.app.ui.CursorView
import dev.limitless.app.ui.DashboardView
import dev.limitless.app.ui.Fonts
import dev.limitless.app.ui.IslandView
import dev.limitless.app.ui.VideoGlView
import java.util.concurrent.atomic.AtomicInteger
import kotlin.math.roundToInt

class MainActivity : Activity(), ControlListener, IslandView.Listener, DashboardView.Listener {
    private lateinit var root: FrameLayout
    private lateinit var surfaceView: VideoGlView
    private lateinit var dashboard: DashboardView
    private lateinit var cursorView: CursorView
    private lateinit var island: IslandView
    private var control: ControlChannel? = null
    private var telemetry: TelemetryChannel? = null
    private var video: VideoServer? = null
    private var audio: AudioServer? = null
    private var camera: CameraServer? = null
    private var pendingCameraToggle = false
    private var lastSavedBrightness = -1
    private val reqSeq = AtomicInteger(1000)
    private var pausedStream = false
    // Cursor rendering: secondary Display uses the GL video renderer (lockstep 120 Hz, no extra
    // HWUI layer updates); Deck and an expanded Island use the native CursorView overlay on top.
    @Volatile private var glCursorActive = false
    @Volatile private var islandShowing = false
    @Volatile private var cursorNearIsland = false
    private var lastCursorPx = 0f
    private var lastCursorPy = 0f
    private var lastCursorVis = false
    private var lastCursorShape = 0
    // Cached stream->view mapping (recomputed only when root size, mode or stream dimensions change)
    // so the 120 Hz cursor/touch hot paths do no per-packet allocations or layout math.
    private var vpViewW = 0f
    private var vpViewH = 0f
    private var vpX = 0f
    private var vpY = 0f
    private var vpW = 0f
    private var vpH = 0f
    private var vpStreamW = 1920f
    private var vpStreamH = 1200f
    private var vpStreamWI = 1920
    private var vpStreamHI = 1200
    private var vpMode = -1
    private class VpTransform(val x: Float, val y: Float, val sx: Float, val sy: Float, val topLimit: Float)
    @Volatile private var vpTransform: VpTransform? = null
    private val uiHandler = Handler(Looper.getMainLooper())
    private val islandHideRunnable = Runnable {
        if (!island.isOpen()) {
            islandShowing = false
            updateCursorLayers()
        }
    }
    // Active forwarded tablet touch contacts: pointerId -> packed stream-space (x shl 32 | y).
    private val forwardedPointers = LinkedHashMap<Int, Long>()
    private val frameIds = IntArray(10)
    private val frameXs = IntArray(10)
    private val frameYs = IntArray(10)
    private var activityResumed = false
    private var glRunning = true
    private var batteryRegistered = false
    private val batteryReceiver = object : BroadcastReceiver() {
        override fun onReceive(context: Context?, intent: Intent?) { updateBattery(intent) }
    }

    private fun updateBattery(intent: Intent?) {
        if (intent == null) return
        try {
            val level = intent.getIntExtra(BatteryManager.EXTRA_LEVEL, -1)
            val scale = intent.getIntExtra(BatteryManager.EXTRA_SCALE, 100)
            val status = intent.getIntExtra(BatteryManager.EXTRA_STATUS, -1)
            val tempTenths = intent.getIntExtra(BatteryManager.EXTRA_TEMPERATURE, Int.MIN_VALUE)
            if (level >= 0 && scale > 0) AppState.tabletBatteryPct = level * 100 / scale
            AppState.tabletCharging = status == BatteryManager.BATTERY_STATUS_CHARGING || status == BatteryManager.BATTERY_STATUS_FULL
            AppState.tabletTempC = if (tempTenths != Int.MIN_VALUE) tempTenths / 10f else 0f
        } catch (_: Throwable) {
        }
        try {
            val bm = getSystemService(Context.BATTERY_SERVICE) as? BatteryManager
            val curUa = bm?.getIntProperty(BatteryManager.BATTERY_PROPERTY_CURRENT_NOW) ?: Int.MIN_VALUE
            AppState.tabletCurrentUa = if (curUa != Int.MIN_VALUE && curUa != 0) curUa else 0
        } catch (_: Throwable) {
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        Fonts.init(this)
        val token = intent?.getIntExtra("token", 0) ?: 0
        AppState.token = token
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        applyDisplayMode()
        initTabletBrightness()

        root = FrameLayout(this)
        root.setBackgroundColor(Color.BLACK)
        surfaceView = VideoGlView(this)
        // GPU RGB path: MediaCodec -> SurfaceTexture -> GLSurfaceView textured quad.
        // This avoids the NV12 HWC video overlay path which latched at only 60-90 fps on this panel.
        root.addView(surfaceView, FrameLayout.LayoutParams(-1, -1))
        dashboard = DashboardView(this)
        dashboard.listener = this
        dashboard.visibility = View.GONE
        root.addView(dashboard, FrameLayout.LayoutParams(-1, -1))
        cursorView = CursorView(this)
        root.addView(cursorView, FrameLayout.LayoutParams(-1, -1))
        island = IslandView(this)
        island.listener = this
        island.modeProvider = { AppState.mode }
        root.addView(island, FrameLayout.LayoutParams(-1, -1))
        // Keep the pointer above the Island panel so the user can see/aim at Island controls.
        cursorView.bringToFront()
        root.addOnLayoutChangeListener { _, _, _, _, _, _, _, _, _ ->
            ensureViewport()
        }
        setContentView(root)
        hideSystemBars()
        updateOrientationState(false)
        startChannels(token)
        applyMode(AppState.mode)
    }

    private fun startChannels(token: Int) {
        val ctl = ControlChannel(PORT_CONTROL, token)
        ctl.listener = this
        control = ctl
        AppState.onFrameRendered = { ctl.wakeVStats() }
        val tel = TelemetryChannel(PORT_TELEMETRY, token)
        telemetry = tel
        val vid = VideoServer(PORT_VIDEO, token) { reason -> ctl.sendRequestIdr(reason) }
        video = vid
        val aud = AudioServer(applicationContext, PORT_AUDIO, token)
        audio = aud
        val cam = CameraServer(PORT_CAMERA, token, applicationContext)
        camera = cam
        ctl.start()
        tel.start()
        vid.start()
        aud.start()
        cam.start()
    }

    // ------------------------------------------------------------ tablet brightness (fullscreen window override)
    private fun initTabletBrightness() {
        var pct = 50
        try {
            val prefs = getSharedPreferences("limitless", MODE_PRIVATE)
            val saved = prefs.getInt("tabletBrightness", -1)
            if (saved in 5..100) {
                pct = saved
            } else {
                val raw = Settings.System.getInt(contentResolver, Settings.System.SCREEN_BRIGHTNESS, 128)
                pct = (raw * 100f / 255f).roundToInt().coerceIn(5, 100)
            }
        } catch (_: Throwable) {
        }
        applyTabletBrightness(pct)
    }

    private fun applyTabletBrightness(pct: Int) {
        val v = pct.coerceIn(5, 100)
        try {
            if (window.attributes.screenBrightness == v / 100f) {
                AppState.tabletBrightness = v
                return
            }
            AppState.tabletBrightness = v
            val lp = window.attributes
            lp.screenBrightness = v / 100f
            window.attributes = lp
            Log.i(TAG, "tablet brightness -> $v%")
            if (lastSavedBrightness < 0 || kotlin.math.abs(v - lastSavedBrightness) >= 2) {
                lastSavedBrightness = v
                getSharedPreferences("limitless", MODE_PRIVATE).edit().putInt("tabletBrightness", v).apply()
            }
        } catch (t: Throwable) {
            Log.w(TAG, "brightness apply: $t")
        }
    }

    private fun applyMode(mode: Int) {
        val safeMode = if (mode == Proto.MODE_DECK) Proto.MODE_DECK else Proto.MODE_SECONDARY
        if (safeMode != Proto.MODE_SECONDARY) cancelForwardedPointers()
        AppState.mode = safeMode
        ensureViewport()
        val secondary = safeMode == Proto.MODE_SECONDARY
        surfaceView.visibility = if (secondary) View.VISIBLE else View.INVISIBLE
        dashboard.visibility = if (secondary) View.GONE else View.VISIBLE
        dashboard.invalidate()
        // Pointer overlay is shown in every mode; secondary Display renders it inside the GL video
        // surface, while Deck / expanded Island use this native View above the other layers.
        cursorView.visibility = View.VISIBLE
        updateCursorLayers()
        if (secondary) applyRefresh(AppState.hostRefreshHz)
        updateGlRunning()
    }

    private fun updateCursorLayers() {
        if (!::surfaceView.isInitialized || !::cursorView.isInitialized || !::island.isInitialized) return
        // Sync the last cursor from the coalesced pending state (the GL path may have skipped UI
        // posts while the pointer was far from the Island).
        val vp = vpTransform
        if (vp != null) {
            val cx: Int; val cy: Int; val cv: Boolean; val cs: Int
            synchronized(cursorLock) {
                cx = pendCursorX; cy = pendCursorY; cv = pendCursorVisible; cs = pendCursorShape
            }
            lastCursorPx = vp.x + cx * vp.sx
            lastCursorPy = vp.y + cy * vp.sy
            lastCursorVis = cv
            lastCursorShape = cs
        }
        val secondary = AppState.mode == Proto.MODE_SECONDARY
        val useGl = secondary && !islandShowing && !island.isOpen()
        glCursorActive = useGl
        if (useGl) {
            // Clear any stale native-overlay cursor first; the GL renderer draws it every vsync.
            cursorView.updateCursor(0f, 0f, false, 0)
            surfaceView.setGlCursorOverlayActive(true)
        } else {
            surfaceView.setGlCursorOverlayActive(false)
            cursorView.updateCursor(lastCursorPx, lastCursorPy, lastCursorVis, lastCursorShape)
        }
    }

    /** Continuous GL rendering only runs while the activity is resumed and in Secondary Display. */
    private fun updateGlRunning() {
        if (!::surfaceView.isInitialized) return
        val want = activityResumed && AppState.mode == Proto.MODE_SECONDARY
        if (want == glRunning) return
        glRunning = want
        if (want) surfaceView.onResume() else surfaceView.onPause()
    }

    /** Adaptive Power Sync: switch Surface frame rate + tablet panel refresh (120 <-> 60 Hz). */
    private fun applyRefresh(hz: Int) {
        val h = if (hz == 60) 60 else 120
        AppState.hostRefreshHz = h
        // Preferred display mode switches the panel between 60 and 120 Hz. Frame presentation is
        // paced by the GL video renderer (VideoGlView) + decoder output rate, not by Surface hints.
        try {
            @Suppress("DEPRECATION")
            val d = display ?: windowManager.defaultDisplay
            val modes = d.supportedModes
            val target = modes.filter { Math.abs(it.refreshRate - h.toFloat()) < 1.5f }
                .maxByOrNull { it.physicalWidth.toLong() * it.physicalHeight.toLong() }
            if (target != null) {
                if (window.attributes.preferredDisplayModeId != target.modeId) {
                    val lp = window.attributes
                    lp.preferredDisplayModeId = target.modeId
                    window.attributes = lp
                }
                AppState.refreshHz = target.refreshRate
            }
            Log.i(TAG, "host refresh request ${h}Hz (panel mode=${target?.modeId} ${target?.refreshRate}Hz)")
        } catch (t: Throwable) {
            Log.w(TAG, "applyRefresh: $t")
        }
    }

    private fun setMode(mode: Int, notifyHost: Boolean) {
        val safe = if (mode == Proto.MODE_DECK) Proto.MODE_DECK else Proto.MODE_SECONDARY
        applyMode(safe)
        if (notifyHost) control?.sendModeChanged(safe)
    }

    private fun ensureViewport() {
        if (!::root.isInitialized) return
        val rw = root.width
        val rh = root.height
        if (rw <= 1 || rh <= 1) return
        val vw = rw.toFloat()
        val vh = rh.toFloat()
        val swRaw = AppState.streamWidth.takeIf { it > 100 } ?: AppState.stats.width.takeIf { it > 100 } ?: 1920
        val shRaw = AppState.streamHeight.takeIf { it > 100 } ?: AppState.stats.height.takeIf { it > 100 } ?: 1200
        val mode = AppState.mode
        if (vw == vpViewW && vh == vpViewH && swRaw == vpStreamWI && shRaw == vpStreamHI && mode == vpMode) return
        vpViewW = vw
        vpViewH = vh
        vpStreamWI = swRaw
        vpStreamHI = shRaw
        vpStreamW = swRaw.toFloat()
        vpStreamH = shRaw.toFloat()
        vpMode = mode
        if (mode != Proto.MODE_SECONDARY) {
            vpX = 0f; vpY = 0f; vpW = vw; vpH = vh
        } else {
            val sar = vpStreamW / vpStreamH
            val varRatio = vw / vh
            if (sar > varRatio) {
                val h = vw / sar
                vpX = 0f; vpY = (vh - h) / 2f; vpW = vw; vpH = h
            } else {
                val w = vh * sar
                vpX = (vw - w) / 2f; vpY = 0f; vpW = w; vpH = vh
            }
        }
        vpTransform = VpTransform(vpX, vpY, vpW / vpStreamW, vpH / vpStreamH, vh * 0.22f)
    }

    // ------------------------------------------------------------ Activity touch → PC mouse (Secondary Display)
    private fun cancelForwardedPointers() {
        if (forwardedPointers.isEmpty()) return
        control?.sendTouchFrame(3, 0, IntArray(0), IntArray(0), IntArray(0), 0)
        forwardedPointers.clear()
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        if (AppState.mode != Proto.MODE_SECONDARY) return super.onTouchEvent(event)
        if (!AppState.controlConnected) return super.onTouchEvent(event)
        if (event.actionMasked == MotionEvent.ACTION_DOWN) {
            // Deliver the rest of this gesture as soon as samples arrive instead of batching to vsync.
            try { root.requestUnbufferedDispatch(event) } catch (_: Throwable) {}
        }
        ensureViewport()
        val swMax = (vpStreamWI - 1).coerceAtLeast(0)
        val shMax = (vpStreamHI - 1).coerceAtLeast(0)
        fun inViewport(x: Float, y: Float): Boolean =
            x >= vpX && x <= vpX + vpW && y >= vpY && y <= vpY + vpH
        fun mapToStream(x: Float, y: Float): Long {
            val sx = ((x - vpX) * vpStreamW / vpW).toInt().coerceIn(0, swMax)
            val sy = ((y - vpY) * vpStreamH / vpH).toInt().coerceIn(0, shMax)
            return (sx.toLong() shl 32) or (sy.toLong() and 0xFFFFFFFFL)
        }
        fun sendFrame(frameEvent: Int, changed: Int) {
            val n = minOf(forwardedPointers.size, 10)
            var i = 0
            for ((id, p) in forwardedPointers) {
                if (i >= n) break
                frameIds[i] = id
                frameXs[i] = (p ushr 32).toInt()
                frameYs[i] = p.toInt()
                i++
            }
            control?.sendTouchFrame(frameEvent, changed, frameIds, frameXs, frameYs, n)
        }
        fun updateForwardedPositions() {
            val count = event.pointerCount
            for (i in 0 until count) {
                val id = event.getPointerId(i)
                if (!forwardedPointers.containsKey(id)) continue
                forwardedPointers[id] = mapToStream(event.getX(i), event.getY(i))
            }
        }
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                val idx = event.actionIndex
                val x = event.getX(idx); val y = event.getY(idx)
                if (!inViewport(x, y)) return true
                val id = event.getPointerId(idx)
                forwardedPointers[id] = mapToStream(x, y)
                sendFrame(1, id)
            }
            MotionEvent.ACTION_POINTER_DOWN -> {
                val idx = event.actionIndex
                val x = event.getX(idx); val y = event.getY(idx)
                if (!inViewport(x, y)) return true
                if (forwardedPointers.size >= 10) return true
                val id = event.getPointerId(idx)
                forwardedPointers[id] = mapToStream(x, y)
                sendFrame(1, id)
            }
            MotionEvent.ACTION_MOVE -> {
                updateForwardedPositions()
                if (forwardedPointers.isNotEmpty()) sendFrame(0, 255)
            }
            MotionEvent.ACTION_POINTER_UP -> {
                val idx = event.actionIndex
                val id = event.getPointerId(idx)
                if (!forwardedPointers.containsKey(id)) return true
                forwardedPointers[id] = mapToStream(event.getX(idx), event.getY(idx))
                sendFrame(2, id)
                forwardedPointers.remove(id)
            }
            MotionEvent.ACTION_UP -> {
                val idx = event.actionIndex
                val id = event.getPointerId(idx)
                if (forwardedPointers.containsKey(id)) {
                    forwardedPointers[id] = mapToStream(event.getX(idx), event.getY(idx))
                    sendFrame(2, id)
                    forwardedPointers.remove(id)
                }
                // Defensive: if the system delivered UP without per-pointer ups, cancel stragglers.
                if (forwardedPointers.isNotEmpty()) cancelForwardedPointers()
            }
            MotionEvent.ACTION_CANCEL -> {
                cancelForwardedPointers()
            }
            else -> return false
        }
        return true
    }

    // ------------------------------------------------------------ ControlListener (called on control thread)
    override fun onSetMode(mode: Int) {
        runOnUiThread { applyMode(mode) }
    }

    private val cursorLock = Any()
    private var pendCursorX = 0
    private var pendCursorY = 0
    private var pendCursorVisible = false
    private var pendCursorShape = 0
    private var pendCursorSeq = 0L
    @Volatile private var cursorDirectSeq = 0L
    private val cursorPosted = java.util.concurrent.atomic.AtomicBoolean(false)
    private val applyCursorRunnable: Runnable = object : Runnable {
        override fun run() {
            cursorPosted.set(false)
            if (!::root.isInitialized || root.width <= 1 || root.height <= 1) {
                uiHandler.postDelayed(this, 16)
                return
            }
            val cx: Int; val cy: Int; val cv: Boolean; val cs: Int; val cseq: Long
            synchronized(cursorLock) {
                cx = pendCursorX; cy = pendCursorY; cv = pendCursorVisible; cs = pendCursorShape; cseq = pendCursorSeq
            }
            applyCursor(cx, cy, cv, cs, cseq)
        }
    }

    override fun onCursor(x: Int, y: Int, visible: Boolean, shape: Int) {
        val seq: Long
        synchronized(cursorLock) {
            pendCursorSeq++
            seq = pendCursorSeq
            pendCursorX = x; pendCursorY = y; pendCursorVisible = visible; pendCursorShape = shape
        }
        // Display-mode GL cursor: update directly from the control thread (pure volatile state) so
        // the GL thread samples fresh pointer position at the next vsync with zero UI-thread hop.
        val vp = vpTransform
        var needUi = true
        if (vp != null && ::surfaceView.isInitialized) {
            val vx = vp.x + x * vp.sx
            val vy = vp.y + y * vp.sy
            surfaceView.updateGlCursor(vx, vy, visible, shape)
            cursorDirectSeq = seq
            // In pure Display mode only Island hover needs the UI thread; skip UI posts entirely
            // while the pointer is far from the top Island zone (GL cursor already updated).
            val nearIsland = vy <= vp.topLimit
            needUi = !glCursorActive || islandShowing || nearIsland || cursorNearIsland
            cursorNearIsland = nearIsland
        }
        if (!needUi) return
        // Coalesce bursts of host cursor packets into at most one pending UI update; the UI thread
        // applies the freshest position/visibility/shape to Island hover / native overlay.
        if (!cursorPosted.compareAndSet(false, true)) return
        uiHandler.post(applyCursorRunnable)
    }

    private fun applyCursor(x: Int, y: Int, visible: Boolean, shape: Int, seq: Long) {
        ensureViewport()
        val vx = vpX + x * vpW / vpStreamW
        val vy = vpY + y * vpH / vpStreamH
        lastCursorPx = vx; lastCursorPy = vy; lastCursorVis = visible; lastCursorShape = shape
        if (glCursorActive && seq > cursorDirectSeq) {
            // Fallback when the direct control-thread update had no layout-ready transform yet.
            surfaceView.updateGlCursor(vx, vy, visible, shape)
        }
        if (!glCursorActive) cursorView.updateCursor(vx, vy, visible, shape)
        // Island hover/pointer handling works in every mode (Secondary Display, Performance, Deck).
        island.onHostCursor(vx, vy, visible)
    }

    override fun onHostTouch(action: Int, x: Int, y: Int) {
        runOnUiThread {
            ensureViewport()
            val vx = vpX + x * vpW / vpStreamW
            val vy = vpY + y * vpH / vpStreamH
            if (island.isOpen()) {
                when (action) {
                    0 -> island.pointerDown(vx, vy)
                    1 -> island.pointerMove(vx, vy)
                    2 -> island.pointerUp(vx, vy)
                }
            } else if (AppState.mode != Proto.MODE_SECONDARY) {
                // PC mouse over the tablet display drives the native Control Deck UI too.
                dashboard.remoteTouch(action, vx, vy)
            }
        }
    }

    override fun onIslandConfig(zoneCenterPermille: Int, zoneWidthPermille: Int, zoneHeightPx: Int, hoverMs: Int, dismissMs: Int, animMs: Int) {
        runOnUiThread { island.configure(zoneCenterPermille, zoneWidthPermille, zoneHeightPx, hoverMs, dismissMs, animMs) }
    }

    override fun onControlDisconnected() {
        runOnUiThread {
            cancelForwardedPointers()
            AppState.resetHostState()
            if (island.isOpen()) island.collapseNow()
            island.invalidate()
            dashboard.invalidate()
        }
    }

    override fun onAudioState(active: Boolean) {
        runOnUiThread {
            AppState.audioToTablet = active
            island.invalidate()
            dashboard.invalidate()
        }
    }

    override fun onCameraState(active: Boolean) {
        runOnUiThread {
            AppState.cameraOverride = active
            island.invalidate()
            dashboard.invalidate()
            // Some OEM policies temporarily drop the panel to 60 Hz while a camera client is active;
            // re-assert our preferred display mode (120 Hz requested by the host).
            applyRefresh(AppState.hostRefreshHz)
            if (active) {
                window.decorView.postDelayed({ if (AppState.cameraOverride) applyRefresh(AppState.hostRefreshHz) }, 350)
                window.decorView.postDelayed({ if (AppState.cameraOverride) applyRefresh(AppState.hostRefreshHz) }, 900)
            }
        }
    }

    override fun onCameraPermissionRequest() {
        runOnUiThread {
            if (checkSelfPermission(Manifest.permission.CAMERA) != PackageManager.PERMISSION_GRANTED) {
                requestPermissions(arrayOf(Manifest.permission.CAMERA), REQ_CAMERA)
            }
        }
    }

    override fun onIslandDismiss() {
        runOnUiThread { island.dismissByHostRightClick() }
    }

    override fun onAudioLevel(master: Int, muted: Boolean) {
        runOnUiThread {
            island.invalidate()
            dashboard.invalidate()
        }
    }

    override fun onImmersiveState(active: Boolean) {
        runOnUiThread {
            island.invalidate()
            dashboard.invalidate()
        }
    }

    override fun onAudioFxState(enabled: Boolean, profile: Int, values: IntArray) {
        runOnUiThread {
            AppState.audioFxEnabled = enabled
            AppState.audioFxProfile = profile.coerceIn(0, 8)
            AppState.audioFxValues = values.copyOf()
            AppState.audioFxKnown = true
            dashboard.invalidate()
            island.invalidate()
        }
    }

    override fun onIslandScroll(steps: Int) {
        runOnUiThread { island.onWheel(steps) }
    }

    override fun onRequestPermissionsResult(requestCode: Int, permissions: Array<out String>, grantResults: IntArray) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        if (requestCode == REQ_CAMERA) {
            val granted = grantResults.isNotEmpty() && grantResults[0] == PackageManager.PERMISSION_GRANTED
            if (!granted) {
                dashboard.setDeckResult(false, "Camera permission denied on tablet")
                pendingCameraToggle = false
            } else if (pendingCameraToggle) {
                pendingCameraToggle = false
                sendDeck("Camera override", "camera_override", "{}")
            }
        }
    }

    override fun onDeckResult(reqId: Int, ok: Boolean, msg: String) {
        runOnUiThread {
            dashboard.setDeckResult(ok, msg)
            island.onDeckResult(ok, msg)
        }
    }

    override fun onHotkey(id: Int) {
        runOnUiThread {
            if (id == 1) island.forceToggle()
        }
    }

    override fun onDisplayInfo(width: Int, height: Int, refreshHz: Int) {
        runOnUiThread {
            if (width > 100 && height > 100) {
                AppState.streamWidth = width
                AppState.streamHeight = height
                ensureViewport()
                surfaceView.setVideoSize(width, height)
                Log.i(TAG, "host display info ${width}x${height}@${refreshHz}Hz")
            }
            applyRefresh(refreshHz)
        }
    }

    // ------------------------------------------------------------ IslandView.Listener
    override fun onIslandMode(mode: Int) {
        Log.i(TAG, "island mode -> $mode")
        setMode(mode, true)
    }

    override fun onIslandAction(label: String, op: String, argsJson: String) {
        if (op == "camera_override") requestCameraToggle()
        else sendDeck(label, op, argsJson)
    }

    override fun onTabletBrightness(pct: Int) {
        applyTabletBrightness(pct)
    }

    private fun requestCameraToggle() {
        if (checkSelfPermission(Manifest.permission.CAMERA) != PackageManager.PERMISSION_GRANTED) {
            pendingCameraToggle = true
            requestPermissions(arrayOf(Manifest.permission.CAMERA), REQ_CAMERA)
        } else {
            sendDeck("Camera override", "camera_override", "{}")
        }
    }

    private fun sendIslandRect(rectInView: RectF) {
        if (root.width <= 1 || root.height <= 1) {
            root.postOnAnimation { sendIslandRect(rectInView) }
            return
        }
        ensureViewport()
        control?.sendIslandState(
            2,
            ((rectInView.left - vpX) * vpStreamW / vpW).toInt(),
            ((rectInView.top - vpY) * vpStreamH / vpH).toInt(),
            (rectInView.width() * vpStreamW / vpW).toInt(),
            (rectInView.height() * vpStreamH / vpH).toInt()
        )
    }

    override fun onIslandExpanded(rectInView: RectF) {
        islandShowing = true
        uiHandler.removeCallbacks(islandHideRunnable)
        updateCursorLayers()
        sendIslandRect(rectInView)
    }

    override fun onIslandGeometry(rectInView: RectF) {
        if (island.isOpen()) sendIslandRect(rectInView)
    }

    override fun onIslandCollapsed() {
        control?.sendIslandState(0, 0, 0, 0, 0)
        uiHandler.removeCallbacks(islandHideRunnable)
        uiHandler.postDelayed(islandHideRunnable, 320L)
    }

    // ------------------------------------------------------------ DashboardView.Listener
    override fun onDeck(label: String, op: String, argsJson: String) {
        if (op == "camera_override") requestCameraToggle()
        else sendDeck(label, op, argsJson)
    }

    override fun onDeckBrightness(pct: Int) {
        applyTabletBrightness(pct)
    }

    private fun sendDeck(label: String, op: String, argsJson: String) {
        if (!AppState.controlConnected) {
            dashboard.setDeckResult(false, "$label - PC not connected")
            island.onDeckResult(false, "$label - PC not connected")
            return
        }
        val id = reqSeq.incrementAndGet()
        control?.sendDeckExec(id, op, argsJson)
        dashboard.setDeckResult(true, "$label sent")
    }

    // ------------------------------------------------------------ lifecycle / window
    override fun onConfigurationChanged(newConfig: Configuration) {
        super.onConfigurationChanged(newConfig)
        hideSystemBars()
        root.post { updateOrientationState(true) }
    }

    /** Reports current physical orientation (pixels + Surface rotation) so the host can rotate the VDD display. */
    private fun updateOrientationState(notifyHost: Boolean) {
        try {
            val bounds = windowManager.currentWindowMetrics.bounds
            val dm = resources.displayMetrics
            val w = if (bounds.width() > 0) bounds.width() else dm.widthPixels
            val h = if (bounds.height() > 0) bounds.height() else dm.heightPixels
            val rot = try {
                @Suppress("DEPRECATION")
                (display ?: windowManager.defaultDisplay).rotation
            } catch (_: Throwable) {
                Surface.ROTATION_0
            }
            val portrait = if (w > 0 && h > 0) w < h else (rot == Surface.ROTATION_90 || rot == Surface.ROTATION_270)
            AppState.orientationWidth = w
            AppState.orientationHeight = h
            AppState.orientationRotation = rot
            Log.i(TAG, "orientation ${w}x${h} rotation=$rot portrait=$portrait notify=$notifyHost")
            if (notifyHost) control?.sendOrientation(w, h, rot)
        } catch (t: Throwable) {
            Log.w(TAG, "orientation report failed: $t")
        }
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        setIntent(intent)
        val token = intent.getIntExtra("token", 0)
        // Launcher/recents intents carry no token extra: never overwrite a live session token with 0
        if (token != 0 && token != AppState.token) {
            AppState.token = token
            control?.token = token
            telemetry?.token = token
            video?.token = token
            audio?.token = token
            camera?.token = token
            Log.i(TAG, "session token updated")
        }
    }

    override fun onPause() {
        super.onPause()
        activityResumed = false
        updateGlRunning()
        if (batteryRegistered) {
            try {
                unregisterReceiver(batteryReceiver)
            } catch (_: Throwable) {
            }
            batteryRegistered = false
        }
        try {
            val v = AppState.tabletBrightness.coerceIn(5, 100)
            getSharedPreferences("limitless", MODE_PRIVATE).edit().putInt("tabletBrightness", v).apply()
        } catch (_: Throwable) {
        }
    }

    override fun onResume() {
        super.onResume()
        activityResumed = true
        updateGlRunning()
        if (!batteryRegistered) {
            try {
                val filter = IntentFilter(Intent.ACTION_BATTERY_CHANGED)
                val sticky = if (Build.VERSION.SDK_INT >= 33) {
                    registerReceiver(batteryReceiver, filter, Context.RECEIVER_NOT_EXPORTED)
                } else {
                    @Suppress("UnspecifiedRegisterReceiverFlag")
                    registerReceiver(batteryReceiver, filter)
                }
                batteryRegistered = true
                updateBattery(sticky)
            } catch (_: Throwable) {
            }
        }
    }

    override fun onStop() {
        super.onStop()
        // The SurfaceView surface is destroyed when the app leaves the foreground; stop the host stream
        // cleanly instead of letting the decoder hit a dead surface and wedge the video socket.
        val now = AppState.nowUs()
        val recentlyPresenting = AppState.stats.lastPresentedUs > 0 && (now - AppState.stats.lastPresentedUs) in 0..1_500_000L
        if (AppState.mode == Proto.MODE_SECONDARY && AppState.controlConnected && recentlyPresenting) {
            pausedStream = true
            control?.sendDeckExec(reqSeq.incrementAndGet(), "stream_stop", "{}")
        }
    }

    override fun onStart() {
        super.onStart()
        if (pausedStream) {
            pausedStream = false
            if (AppState.controlConnected && AppState.mode == Proto.MODE_SECONDARY) {
                control?.sendDeckExec(reqSeq.incrementAndGet(), "stream_start", "{}")
            }
        }
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) hideSystemBars()
    }

    @Suppress("DEPRECATION")
    private fun hideSystemBars() {
        @Suppress("DEPRECATION")
        window.decorView.systemUiVisibility = (View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
            or View.SYSTEM_UI_FLAG_FULLSCREEN
            or View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
            or View.SYSTEM_UI_FLAG_LAYOUT_STABLE
            or View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
            or View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION)
        if (Build.VERSION.SDK_INT >= 30) {
            try {
                window.setDecorFitsSystemWindows(false)
                window.insetsController?.let {
                    it.hide(android.view.WindowInsets.Type.systemBars())
                    it.systemBarsBehavior = android.view.WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
                }
            } catch (t: Throwable) {
                Log.w(TAG, "insets: $t")
            }
        }
    }

    private fun applyDisplayMode() {
        try {
            @Suppress("DEPRECATION")
            val d = display ?: windowManager.defaultDisplay
            val modes = d.supportedModes
            val target = modes.filter { Math.abs(it.refreshRate - 120f) < 1.5f }
                .maxByOrNull { it.physicalWidth.toLong() * it.physicalHeight.toLong() }
                ?: modes.maxByOrNull { it.refreshRate }
            if (target != null) {
                val lp = window.attributes
                lp.preferredDisplayModeId = target.modeId
                window.attributes = lp
                AppState.refreshHz = target.refreshRate
                AppState.panelWidth = minOf(target.physicalWidth, target.physicalHeight)
                AppState.panelHeight = maxOf(target.physicalWidth, target.physicalHeight)
                Log.i(TAG, "display mode ${target.modeId} ${target.physicalWidth}x${target.physicalHeight}@${target.refreshRate}")
            }
        } catch (t: Throwable) {
            Log.w(TAG, "display mode: $t")
        }
    }


    override fun onDestroy() {
        try {
            video?.stop()
        } catch (_: Throwable) {
        }
        try {
            audio?.stop()
        } catch (_: Throwable) {
        }
        try {
            camera?.stop()
        } catch (_: Throwable) {
        }
        try {
            control?.stop()
        } catch (_: Throwable) {
        }
        try {
            telemetry?.stop()
        } catch (_: Throwable) {
        }
        AppState.surface = null
        AppState.onFrameRendered = null
        uiHandler.removeCallbacks(applyCursorRunnable)
        super.onDestroy()
    }

    companion object {
        private const val TAG = "LimitlessMain"
        const val PORT_VIDEO = 44001
        const val PORT_CONTROL = 44002
        const val PORT_TELEMETRY = 44003
        const val PORT_AUDIO = 44004
        const val PORT_CAMERA = 44005
        const val REQ_CAMERA = 43
    }
}
