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
import android.view.InputDevice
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
    private lateinit var hdrSurfaceView: android.view.SurfaceView
    private var hdrVsyncRunning = false
    private val hdrVsyncCb = object : android.view.Choreographer.FrameCallback {
        override fun doFrame(frameTimeNanos: Long) {
            if (!hdrVsyncRunning) return
            AppState.releaseNextDecoded?.invoke()
            android.view.Choreographer.getInstance().postFrameCallback(this)
        }
    }
    private lateinit var dashboard: DashboardView
    private lateinit var cursorView: CursorView
    private lateinit var island: IslandView
    private lateinit var blackoutView: View
    private var blackoutDownX = 0f
    private var blackoutDownY = 0f
    private var blackoutDownMs = 0L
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
    private val artExecutor = java.util.concurrent.Executors.newSingleThreadExecutor { r ->
        Thread(r, "LimitlessArt").apply { isDaemon = true }
    }
    private val spotifyArtGen = java.util.concurrent.atomic.AtomicLong(0L)
    private val spectrumLock = Any()
    private var pendBass = 0f
    private val pendBands = FloatArray(24)
    private val uiBands = FloatArray(24)
    private val spectrumPosted = java.util.concurrent.atomic.AtomicBoolean(false)
    private val applySpectrumRunnable = Runnable {
        spectrumPosted.set(false)
        val b: Float
        synchronized(spectrumLock) {
            b = pendBass
            System.arraycopy(pendBands, 0, uiBands, 0, 24)
        }
        if (::island.isInitialized) island.setSpotifySpectrum(b, uiBands)
    }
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
        AppState.testDirectSdr = intent?.getBooleanExtra("testDirectSdr", false) ?: false
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        applyDisplayMode()
        initTabletBrightness()

        root = FrameLayout(this)
        root.setBackgroundColor(Color.BLACK)
        surfaceView = VideoGlView(this)
        // GPU RGB path: MediaCodec -> SurfaceTexture -> GLSurfaceView textured quad.
        // This avoids the NV12 HWC video overlay path which latched at only 60-90 fps on this panel.
        root.addView(surfaceView, FrameLayout.LayoutParams(-1, -1))
        hdrSurfaceView = android.view.SurfaceView(this).apply {
            setZOrderMediaOverlay(true)
            visibility = if (AppState.testDirectSdr) View.VISIBLE else View.GONE
            holder.addCallback(object : android.view.SurfaceHolder.Callback {
                override fun surfaceCreated(holder: android.view.SurfaceHolder) {
                    AppState.hdrSurface = holder.surface
                }
                override fun surfaceChanged(holder: android.view.SurfaceHolder, format: Int, width: Int, height: Int) {
                    AppState.hdrSurface = holder.surface
                }
                override fun surfaceDestroyed(holder: android.view.SurfaceHolder) {
                    AppState.hdrSurface = null
                }
            })
        }
        root.addView(hdrSurfaceView, FrameLayout.LayoutParams(-1, -1))
        AppState.onHdrModeChange = { hdr -> runOnUiThread { applyHdrMode(hdr) } }
        dashboard = DashboardView(this)
        dashboard.listener = this
        dashboard.visibility = View.GONE
        root.addView(dashboard, FrameLayout.LayoutParams(-1, -1))
        cursorView = CursorView(this)
        root.addView(cursorView, FrameLayout.LayoutParams(-1, -1))
        island = IslandView(this)
        island.listener = this
        island.modeProvider = { AppState.mode }
        for (i in 0..4) {
            try {
                val f = java.io.File(filesDir, "pill_$i.png")
                if (f.exists() && f.length() > 0) {
                    val opts = android.graphics.BitmapFactory.Options().apply {
                        inScaled = false
                        inPreferredConfig = android.graphics.Bitmap.Config.ARGB_8888
                    }
                    android.graphics.BitmapFactory.decodeFile(f.absolutePath, opts)?.let {
                        island.setCustomPillBitmap(i, it)
                    }
                }
            } catch (_: Throwable) {
            }
        }
        try {
            val ovf = java.io.File(filesDir, "overlay.png")
            if (ovf.exists() && ovf.length() > 0) {
                val sp = getSharedPreferences("limitless", MODE_PRIVATE)
                val ox = sp.getFloat("overlayX", 0f)
                val oy = sp.getFloat("overlayY", 0f)
                val ow = sp.getFloat("overlayW", 0f)
                val oh = sp.getFloat("overlayH", 0f)
                if (ow > 0.005f && oh > 0.005f) {
                    val opts = android.graphics.BitmapFactory.Options().apply {
                        inScaled = false
                        inPreferredConfig = android.graphics.Bitmap.Config.ARGB_8888
                    }
                    android.graphics.BitmapFactory.decodeFile(ovf.absolutePath, opts)?.let {
                        island.setCustomOverlay(it, ox, oy, ow, oh)
                    }
                }
            }
        } catch (_: Throwable) {
        }
        root.addView(island, FrameLayout.LayoutParams(-1, -1))
        // Keep the pointer above the Island panel so the user can see/aim at Island controls.
        cursorView.bringToFront()
        blackoutView = View(this).apply {
            setBackgroundColor(Color.BLACK)
            visibility = View.GONE
            isClickable = false
            isFocusable = false
        }
        root.addView(blackoutView, FrameLayout.LayoutParams(-1, -1))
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
        val screenVal = 0.02f + 0.98f * (v / 100f)
        try {
            AppState.tabletBrightness = v
            if (!AppState.screenOff && window.attributes.screenBrightness != screenVal) {
                val lp = window.attributes
                lp.screenBrightness = screenVal
                window.attributes = lp
                Log.i(TAG, "tablet brightness -> $v%")
            }
            if (lastSavedBrightness < 0 || kotlin.math.abs(v - lastSavedBrightness) >= 2) {
                lastSavedBrightness = v
                getSharedPreferences("limitless", MODE_PRIVATE).edit().putInt("tabletBrightness", v).apply()
            }
        } catch (t: Throwable) {
            Log.w(TAG, "brightness apply: $t")
        }
    }

    private fun setTabletScreenOff(off: Boolean) {
        if (AppState.screenOff == off) return
        AppState.screenOff = off
        if (off) {
            cancelForwardedPointers()
            if (island.isOpen()) island.collapseNow()
            try {
                val lp = window.attributes
                lp.screenBrightness = 0.0f
                window.attributes = lp
            } catch (_: Throwable) {
            }
            blackoutView.animate().cancel()
            blackoutView.alpha = 0f
            blackoutView.visibility = View.VISIBLE
            blackoutView.animate().alpha(1f).setDuration(140L).start()
        } else {
            blackoutView.animate().cancel()
            blackoutView.visibility = View.GONE
            blackoutView.alpha = 1f
            try {
                val lp = window.attributes
                lp.screenBrightness = 0.02f + 0.98f * (AppState.tabletBrightness.coerceIn(0, 100) / 100f)
                window.attributes = lp
            } catch (_: Throwable) {
            }
        }
        updateGlRunning()
        control?.sendScreenOffState(off)
        island.invalidate()
        dashboard.invalidate()
    }

    private val swipeInterpolator = android.view.animation.PathInterpolator(0.22f, 1.0f, 0.36f, 1.0f)
    private var modeSwiping = false

    private fun applyMode(mode: Int) {
        val safeMode = if (mode == Proto.MODE_DECK) Proto.MODE_DECK else Proto.MODE_SECONDARY
        val prevMode = AppState.mode
        if (prevMode != safeMode) {
            if (prevMode == Proto.MODE_DECK) dashboard.remoteTouch(3, 0f, 0f)
            if (island.isOpen()) island.collapseNow()
        }
        if (safeMode != Proto.MODE_SECONDARY) cancelForwardedPointers()
        AppState.mode = safeMode
        updateIslandAvailability()
        ensureViewport()
        val secondary = safeMode == Proto.MODE_SECONDARY
        surfaceView.animate().cancel()
        dashboard.animate().cancel()
        val direct = AppState.useNativeVideoSurface
        hdrSurfaceView.visibility = if (secondary && direct) View.VISIBLE else View.GONE
        if (secondary && direct) updateHdrViewport()
        val w = root.width.toFloat()
        if (!direct && w > 10f && prevMode != safeMode && ::surfaceView.isInitialized && ::dashboard.isInitialized) {
            modeSwiping = true
            surfaceView.visibility = View.VISIBLE
            dashboard.visibility = View.VISIBLE
            dashboard.invalidate()
            updateGlRunning()
            val dur = 360L
            if (!secondary) {
                // Display -> Void: Void enters right-to-left, Display exits right-to-left
                dashboard.translationX = w
                surfaceView.translationX = 0f
                dashboard.animate().translationX(0f).setDuration(dur).setInterpolator(swipeInterpolator).withLayer().start()
                surfaceView.animate().translationX(-w).setDuration(dur).setInterpolator(swipeInterpolator).withEndAction {
                    modeSwiping = false
                    if (AppState.mode == Proto.MODE_DECK) {
                        surfaceView.visibility = View.INVISIBLE
                        surfaceView.translationX = 0f
                        updateGlRunning()
                    }
                }.start()
            } else {
                // Void -> Display: Display enters left-to-right, Void exits left-to-right
                surfaceView.translationX = -w
                dashboard.translationX = 0f
                surfaceView.animate().translationX(0f).setDuration(dur).setInterpolator(swipeInterpolator).start()
                dashboard.animate().translationX(w).setDuration(dur).setInterpolator(swipeInterpolator).withLayer().withEndAction {
                    modeSwiping = false
                    if (AppState.mode == Proto.MODE_SECONDARY) {
                        dashboard.visibility = View.GONE
                        dashboard.translationX = 0f
                    }
                }.start()
            }
        } else {
            modeSwiping = false
            surfaceView.translationX = 0f
            dashboard.translationX = 0f
            surfaceView.visibility = if (secondary && !direct) View.VISIBLE else View.INVISIBLE
            dashboard.visibility = if (secondary) View.GONE else View.VISIBLE
            dashboard.invalidate()
            updateGlRunning()
        }
        // Pointer overlay is shown in every mode; secondary Display renders it inside the GL video
        // surface, while Deck / expanded Island use this native View above the other layers.
        cursorView.visibility = View.VISIBLE
        updateCursorLayers()
        if (secondary) applyRefresh(AppState.hostRefreshHz)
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
        val useGl = secondary && !AppState.useNativeVideoSurface && !islandShowing && !island.isOpen()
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

    private fun applyHdrMode(hdr: Boolean) {
        if (AppState.hdrModeActive == hdr) return
        AppState.hdrModeActive = hdr
        try {
            if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.O) {
                window.colorMode = if (hdr) android.content.pm.ActivityInfo.COLOR_MODE_HDR
                                   else android.content.pm.ActivityInfo.COLOR_MODE_DEFAULT
            }
        } catch (_: Throwable) {
        }
        if (::hdrSurfaceView.isInitialized) {
            hdrSurfaceView.visibility = if (AppState.mode == Proto.MODE_SECONDARY && AppState.useNativeVideoSurface) View.VISIBLE else View.GONE
            updateHdrViewport()
        }
        if (::surfaceView.isInitialized) {
            surfaceView.visibility = if (AppState.mode == Proto.MODE_SECONDARY && !AppState.useNativeVideoSurface) View.VISIBLE else View.INVISIBLE
        }
        updateGlRunning()
        updateCursorLayers()
    }

    private fun updateHdrViewport() {
        if (!::hdrSurfaceView.isInitialized || !AppState.useNativeVideoSurface) return
        ensureViewport()
        val lp = hdrSurfaceView.layoutParams as? FrameLayout.LayoutParams ?: return
        val w = vpW.roundToInt().coerceAtLeast(1)
        val h = vpH.roundToInt().coerceAtLeast(1)
        val l = vpX.roundToInt()
        val t = vpY.roundToInt()
        if (lp.width != w || lp.height != h || lp.leftMargin != l || lp.topMargin != t) {
            lp.width = w
            lp.height = h
            lp.leftMargin = l
            lp.topMargin = t
            hdrSurfaceView.layoutParams = lp
        }
    }

    /** Continuous GL rendering only runs while the activity is resumed and in Secondary Display (SDR). */
    private fun updateGlRunning() {
        if (!::surfaceView.isInitialized) return
        val activeDisp = activityResumed && !AppState.screenOff && (AppState.mode == Proto.MODE_SECONDARY || modeSwiping)
        val wantGl = activeDisp && !AppState.useNativeVideoSurface
        if (wantGl != glRunning) {
            glRunning = wantGl
            if (wantGl) surfaceView.onResume() else surfaceView.onPause()
        }
        val wantHdrVsync = activeDisp && AppState.useNativeVideoSurface
        if (wantHdrVsync != hdrVsyncRunning) {
            hdrVsyncRunning = wantHdrVsync
            val ch = android.view.Choreographer.getInstance()
            ch.removeFrameCallback(hdrVsyncCb)
            if (wantHdrVsync) ch.postFrameCallback(hdrVsyncCb)
        }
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
            }
            root.postDelayed({
                @Suppress("DEPRECATION")
                val actual = (display ?: windowManager.defaultDisplay).refreshRate
                AppState.refreshHz = actual
                Log.i(TAG, "stream target=${AppState.hostRefreshHz} fps, panel=${actual}Hz")
            }, 500)
            Log.i(TAG, "host refresh request ${h}Hz (requested mode=${target?.modeId})")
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
        updateHdrViewport()
    }

    // ------------------------------------------------------------ Activity touch → PC mouse (Secondary Display)
    private fun cancelForwardedPointers() {
        if (forwardedPointers.isEmpty()) return
        control?.sendTouchFrame(3, 0, IntArray(0), IntArray(0), IntArray(0), 0)
        forwardedPointers.clear()
    }

    private fun isPhysicalPointerMouse(ev: MotionEvent): Boolean {
        if (ev.isFromSource(InputDevice.SOURCE_MOUSE)) return true
        return ev.pointerCount > 0 && ev.getToolType(0) == MotionEvent.TOOL_TYPE_MOUSE
    }

    override fun dispatchTouchEvent(ev: MotionEvent): Boolean {
        if (AppState.screenOff) {
            // When screen is blacked out, consume all touches/clicks; a deliberate tap or mouse click
            // wakes the screen cleanly without registering a click on any element underneath.
            if (!AppState.touchLock || isPhysicalPointerMouse(ev)) {
                when (ev.actionMasked) {
                    MotionEvent.ACTION_DOWN -> {
                        blackoutDownX = ev.x
                        blackoutDownY = ev.y
                        blackoutDownMs = android.os.SystemClock.uptimeMillis()
                    }
                    MotionEvent.ACTION_UP -> {
                        val dt = android.os.SystemClock.uptimeMillis() - blackoutDownMs
                        val dx = ev.x - blackoutDownX
                        val dy = ev.y - blackoutDownY
                        if (dt < 600L && (dx * dx + dy * dy) < 1600f) {
                            setTabletScreenOff(false)
                        }
                    }
                }
            }
            return true
        }
        if (AppState.touchLock && !isPhysicalPointerMouse(ev)) {
            return true
        }
        return super.dispatchTouchEvent(ev)
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        if (AppState.screenOff || (AppState.touchLock && !isPhysicalPointerMouse(event))) return true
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
        // Island hover/pointer handling works in every mode (Secondary Display, Performance, Deck).
        if (island.visibility == View.VISIBLE) island.onHostCursor(vx, vy, visible)
        val effectiveShape = if (island.isOpen() && island.isHoveringInteractive()) 2 else shape
        if (!glCursorActive) cursorView.updateCursor(vx, vy, visible, effectiveShape)
    }

    override fun onHostTouch(action: Int, x: Int, y: Int, deck: Boolean) {
        runOnUiThread {
            if (AppState.screenOff) {
                if (action == 2) setTabletScreenOff(false)
                return@runOnUiThread
            }
            ensureViewport()
            val vx = vpX + x * vpW / vpStreamW
            val vy = vpY + y * vpH / vpStreamH
            if (deck) {
                // The host already routed this gesture at button-down. Keep that target
                // even if the pointer crosses the Island before the button is released.
                if (AppState.mode == Proto.MODE_DECK) dashboard.remoteTouch(action, vx, vy)
            } else if (island.isOpen()) {
                when (action) {
                    0 -> island.pointerDown(vx, vy)
                    1 -> island.pointerMove(vx, vy)
                    2 -> island.pointerUp(vx, vy)
                }
            } else if (AppState.mode == Proto.MODE_DECK) {
                // Older hosts send unmarked Deck clicks while the Island is closed.
                dashboard.remoteTouch(action, vx, vy)
            }
        }
    }

    override fun onIslandConfig(zoneCenterPermille: Int, zoneWidthPermille: Int, zoneHeightPx: Int, hoverMs: Int, dismissMs: Int, animMs: Int, keybind: Boolean, limitlessStyle: Boolean) {
        runOnUiThread { island.configure(zoneCenterPermille, zoneWidthPermille, zoneHeightPx, hoverMs, dismissMs, animMs, keybind, limitlessStyle) }
    }

    override fun onScreenOffWake() {
        runOnUiThread {
            if (AppState.screenOff) setTabletScreenOff(false)
        }
    }

    override fun onControlDisconnected() {
        spotifyArtGen.incrementAndGet()
        runOnUiThread {
            cancelForwardedPointers()
            if (AppState.screenOff) setTabletScreenOff(false)
            if (AppState.hdrModeActive) applyHdrMode(false)
            AppState.resetHostState()
            island.setSpotifyMedia(false, 0, false, "", "", 0f, 0)
            island.setGradientPalette(false, IntArray(0))
            if (island.isOpen()) island.collapseNow()
            island.invalidate()
            streamModeRequest = 0
            showAppliedMode = false
            AppState.lightMode = false
            updateIslandAvailability()
            dashboard.clearStreamMode()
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

    private fun prepareScaledBitmap(src: android.graphics.Bitmap, maxDim: Int): android.graphics.Bitmap {
        val w = src.width.coerceAtLeast(1)
        val h = src.height.coerceAtLeast(1)
        val maxSide = maxOf(w, h)
        if (maxSide <= maxDim && src.config == android.graphics.Bitmap.Config.ARGB_8888) return src
        val scale = if (maxSide > maxDim) maxDim.toFloat() / maxSide else 1f
        val tw = (w * scale).roundToInt().coerceAtLeast(1)
        val th = (h * scale).roundToInt().coerceAtLeast(1)
        val scaled = android.graphics.Bitmap.createScaledBitmap(src, tw, th, true)
        if (scaled.config == android.graphics.Bitmap.Config.ARGB_8888) return scaled
        val copy = scaled.copy(android.graphics.Bitmap.Config.ARGB_8888, false)
        if (scaled !== src && copy != null) scaled.recycle()
        return copy ?: scaled
    }

    private var lastSpotifyTrackKey = ""

    override fun onSpotifyMedia(
        active: Boolean,
        playbackState: Int,
        hasArt: Boolean,
        title: String,
        artist: String,
        posSec: Int,
        posTenths: Int,
        durSec: Int,
        artBytes: ByteArray
    ) {
        val exactPos = posSec.coerceAtLeast(0) + posTenths.coerceIn(0, 9) / 10f
        val willDecode = active && hasArt && artBytes.isNotEmpty()
        val trackKey = if (active) "$title\u0000$artist" else ""
        if (!active || trackKey != lastSpotifyTrackKey) {
            spotifyArtGen.incrementAndGet()
            lastSpotifyTrackKey = trackKey
        }
        runOnUiThread {
            island.setSpotifyMedia(active, playbackState, willDecode, title, artist, exactPos, durSec)
        }
        if (!willDecode) return
        val gen = spotifyArtGen.incrementAndGet()
        artExecutor.execute {
            if (gen != spotifyArtGen.get()) return@execute
            val decoded = try {
                android.graphics.BitmapFactory.decodeByteArray(artBytes, 0, artBytes.size)
            } catch (_: Throwable) {
                null
            } ?: return@execute
            if (gen != spotifyArtGen.get()) {
                decoded.recycle()
                return@execute
            }
            val thumbBmp = prepareScaledBitmap(decoded, 224)
            val shaderBmp = prepareScaledBitmap(decoded, 128)
            if (thumbBmp !== decoded && shaderBmp !== decoded) decoded.recycle()
            if (gen != spotifyArtGen.get()) {
                if (thumbBmp !== shaderBmp) thumbBmp.recycle()
                shaderBmp.recycle()
                return@execute
            }
            runOnUiThread {
                if (gen == spotifyArtGen.get()) {
                    island.setSpotifyArt(trackKey, thumbBmp, shaderBmp)
                } else {
                    if (thumbBmp !== shaderBmp) thumbBmp.recycle()
                    shaderBmp.recycle()
                }
            }
        }
    }

    override fun onSpotifySpectrum(bass: Int, bands: ByteArray) {
        synchronized(spectrumLock) {
            pendBass = (bass and 0xFF) / 255f
            for (i in 0 until 24) pendBands[i] = (bands[i].toInt() and 0xFF) / 255f
        }
        if (spectrumPosted.compareAndSet(false, true)) {
            uiHandler.post(applySpectrumRunnable)
        }
    }

    override fun onIslandGradient(active: Boolean, colors: IntArray) {
        runOnUiThread { island.setGradientPalette(active, colors) }
    }

    override fun onIslandOverlay(x: Float, y: Float, w: Float, h: Float, pngBytes: ByteArray) {
        try {
            val f = java.io.File(filesDir, "overlay.png")
            val sp = getSharedPreferences("limitless", MODE_PRIVATE)
            if (pngBytes.isEmpty() || w <= 0.005f || h <= 0.005f) {
                if (f.exists()) f.delete()
                sp.edit().remove("overlayX").remove("overlayY").remove("overlayW").remove("overlayH").apply()
                runOnUiThread { island.setCustomOverlay(null, 0f, 0f, 0f, 0f) }
            } else {
                f.writeBytes(pngBytes)
                sp.edit().putFloat("overlayX", x).putFloat("overlayY", y).putFloat("overlayW", w).putFloat("overlayH", h).apply()
                val opts = android.graphics.BitmapFactory.Options().apply {
                    inScaled = false
                    inPreferredConfig = android.graphics.Bitmap.Config.ARGB_8888
                }
                val bmp = android.graphics.BitmapFactory.decodeByteArray(pngBytes, 0, pngBytes.size, opts)
                runOnUiThread { island.setCustomOverlay(bmp, x, y, w, h) }
            }
        } catch (_: Throwable) {
        }
    }

    override fun onPillImage(index: Int, pngBytes: ByteArray) {
        val idx = index.coerceIn(0, 4)
        try {
            val f = java.io.File(filesDir, "pill_$idx.png")
            if (pngBytes.isEmpty()) {
                if (f.exists()) f.delete()
                runOnUiThread { island.setCustomPillBitmap(idx, null) }
            } else {
                f.writeBytes(pngBytes)
                val opts = android.graphics.BitmapFactory.Options().apply {
                    inScaled = false
                    inPreferredConfig = android.graphics.Bitmap.Config.ARGB_8888
                }
                val bmp = android.graphics.BitmapFactory.decodeByteArray(pngBytes, 0, pngBytes.size, opts)
                runOnUiThread { island.setCustomPillBitmap(idx, bmp) }
            }
        } catch (_: Throwable) {
        }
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

    private var streamModeRequest = 0
    private var showAppliedMode = false

    private fun modeNotice(message: String) {
        android.widget.Toast.makeText(this, message, android.widget.Toast.LENGTH_SHORT).show()
    }

    override fun onDeckResult(reqId: Int, ok: Boolean, msg: String) {
        runOnUiThread {
            dashboard.setDeckResult(ok, msg)
            island.onDeckResult(ok, msg)
            if (reqId != 0 && reqId == streamModeRequest) {
                streamModeRequest = 0
                when {
                    !ok -> modeNotice(msg)
                    AppState.mode == Proto.MODE_DECK -> {
                        showAppliedMode = true
                        island.collapseNow()
                        setMode(Proto.MODE_SECONDARY, true)
                    }
                }
            }
        }
    }

    override fun onHotkey(id: Int) {
        runOnUiThread {
            if (AppState.screenOff) setTabletScreenOff(false)
            if (id == 1 && island.visibility == View.VISIBLE) island.forceToggle()
        }
    }

    override fun onStreamMode(lightChosen: Boolean, light: Boolean, acknowledged: Boolean, width: Int, height: Int,
                              fps: Int, targetMbps: Int, measuredMbpsX100: Int) {
        runOnUiThread {
            if (AppState.lightMode != light) {
                AppState.lightMode = light
                if (light && island.isOpen()) island.collapseNow()
                updateIslandAvailability()
                if (light && AppState.mode == Proto.MODE_SECONDARY) {
                    modeNotice("Light mode: plain screen. Go back for controls.")
                }
            }
            dashboard.updateStreamMode(lightChosen, light, true, width, height, fps, targetMbps, measuredMbpsX100)
            if (acknowledged && showAppliedMode && AppState.mode == Proto.MODE_SECONDARY) {
                showAppliedMode = false
                if (!light) modeNotice("Smooth · ${width}×${height} · $fps fps")
            }
        }
    }

    /** Light mode is a plain screen: the Island exists only on the Deck page, where the mode can be changed. */
    private fun updateIslandAvailability() {
        island.visibility = if (AppState.lightMode && AppState.mode == Proto.MODE_SECONDARY) View.GONE else View.VISIBLE
    }

    @Deprecated("Deprecated in Java")
    override fun onBackPressed() {
        // With the Island hidden, Back is the way to the controls and back to the picture.
        if (AppState.lightMode && AppState.controlConnected) {
            setMode(if (AppState.mode == Proto.MODE_DECK) Proto.MODE_SECONDARY else Proto.MODE_DECK, true)
        } else {
            @Suppress("DEPRECATION")
            super.onBackPressed()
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
        when (op) {
            "tablet_screen_off" -> setTabletScreenOff(!AppState.screenOff)
            "tablet_touch_lock" -> {
                AppState.touchLock = !AppState.touchLock
                if (AppState.touchLock) cancelForwardedPointers()
                island.invalidate()
                dashboard.invalidate()
            }
            "camera_override" -> requestCameraToggle()
            else -> {
                if (op == "snipping_tool") island.collapseNow()
                sendDeck(label, op, argsJson)
            }
        }
    }

    override fun onTabletBrightness(pct: Int) {
        applyTabletBrightness(pct)
    }

    private fun requestCameraToggle() {
        if (checkSelfPermission(Manifest.permission.CAMERA) != PackageManager.PERMISSION_GRANTED) {
            pendingCameraToggle = true
            requestPermissions(arrayOf(Manifest.permission.CAMERA), REQ_CAMERA)
        } else {
            // Immediate visual feedback while host completes PnP webcam swap + virtual camera start
            AppState.cameraOverride = !AppState.cameraOverride
            island.invalidate()
            dashboard.invalidate()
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
        when (op) {
            "camera_override" -> requestCameraToggle()
            "stream_mode" -> {
                if (!AppState.controlConnected || control == null) {
                    modeNotice("PC is disconnected")
                    return
                }
                val id = reqSeq.incrementAndGet()
                streamModeRequest = id
                control?.sendDeckExec(id, op, argsJson)
                dashboard.setDeckResult(true, "Applying $label")
                root.postDelayed({
                    if (streamModeRequest == id) {
                        streamModeRequest = 0
                        modeNotice("The PC did not confirm the mode")
                    }
                }, 3000)
            }
            else -> sendDeck(label, op, argsJson)
        }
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
        if (intent.hasExtra("testDirectSdr")) {
            val direct = intent.getBooleanExtra("testDirectSdr", false)
            if (direct != AppState.testDirectSdr) {
                AppState.testDirectSdr = direct
                applyMode(AppState.mode)
            }
        }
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
            val wantHz = AppState.hostRefreshHz.toFloat()
            val target = modes.filter { Math.abs(it.refreshRate - wantHz) < 1.5f }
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
        uiHandler.removeCallbacks(applySpectrumRunnable)
        artExecutor.shutdownNow()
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
