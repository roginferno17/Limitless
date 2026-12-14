package dev.limitless.app

import android.app.Activity
import android.graphics.Color
import android.os.Build
import android.os.Bundle
import android.util.Log
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.View
import android.view.WindowManager
import android.widget.FrameLayout
import dev.limitless.app.core.AppState
import dev.limitless.app.net.ControlChannel
import dev.limitless.app.net.TelemetryChannel
import dev.limitless.app.net.VideoServer
import dev.limitless.app.ui.OverlayView

class MainActivity : Activity(), SurfaceHolder.Callback {
    private lateinit var surfaceView: SurfaceView
    private lateinit var overlay: OverlayView
    private var control: ControlChannel? = null
    private var telemetry: TelemetryChannel? = null
    private var video: VideoServer? = null

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val token = intent?.getIntExtra("token", 0) ?: 0
        AppState.token = token
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        applyDisplayMode()

        val root = FrameLayout(this)
        root.setBackgroundColor(Color.BLACK)
        surfaceView = SurfaceView(this)
        surfaceView.holder.addCallback(this)
        root.addView(surfaceView, FrameLayout.LayoutParams(-1, -1))
        overlay = OverlayView(this)
        root.addView(overlay, FrameLayout.LayoutParams(-1, -1))
        setContentView(root)
        hideSystemBars()
        startChannels(token)
    }

    private fun startChannels(token: Int) {
        val ctl = ControlChannel(PORT_CONTROL, token)
        control = ctl
        val tel = TelemetryChannel(PORT_TELEMETRY, token, applicationContext)
        telemetry = tel
        val vid = VideoServer(PORT_VIDEO, token) { reason -> ctl.sendRequestIdr(reason) }
        video = vid
        ctl.start()
        tel.start()
        vid.start()
    }

    override fun onNewIntent(intent: android.content.Intent) {
        super.onNewIntent(intent)
        setIntent(intent)
        val token = intent.getIntExtra("token", 0)
        if (token != AppState.token) {
            AppState.token = token
            control?.token = token
            telemetry?.token = token
            video?.token = token
            Log.i(TAG, "session token updated")
        }
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) hideSystemBars()
    }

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
                AppState.panelWidth = minOf(target.physicalWidth, target.physicalHeight).let { if (it > 2000) it else it }
                AppState.panelHeight = if (target.physicalWidth > target.physicalHeight) target.physicalWidth else target.physicalHeight
                AppState.panelWidth = minOf(target.physicalWidth, target.physicalHeight)
                Log.i(TAG, "display mode ${target.modeId} ${target.physicalWidth}x${target.physicalHeight}@${target.refreshRate}")
            }
        } catch (t: Throwable) {
            Log.w(TAG, "display mode: $t")
        }
    }

    override fun surfaceCreated(holder: SurfaceHolder) {
        AppState.surface = holder.surface
        if (Build.VERSION.SDK_INT >= 31) {
            try {
                holder.surface.setFrameRate(120f, android.view.Surface.FRAME_RATE_COMPATIBILITY_FIXED_SOURCE)
            } catch (t: Throwable) {
                Log.w(TAG, "setFrameRate: $t")
            }
        }
    }

    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) {
        AppState.surface = holder.surface
        if (Build.VERSION.SDK_INT >= 31) {
            try {
                holder.surface.setFrameRate(120f, android.view.Surface.FRAME_RATE_COMPATIBILITY_FIXED_SOURCE)
            } catch (_: Throwable) {
            }
        }
    }

    override fun surfaceDestroyed(holder: SurfaceHolder) {
        if (AppState.surface === holder.surface) AppState.surface = null
    }

    override fun onDestroy() {
        try {
            video?.stop()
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
        super.onDestroy()
    }

    companion object {
        private const val TAG = "LimitlessMain"
        const val PORT_VIDEO = 44001
        const val PORT_CONTROL = 44002
        const val PORT_TELEMETRY = 44003
    }
}
