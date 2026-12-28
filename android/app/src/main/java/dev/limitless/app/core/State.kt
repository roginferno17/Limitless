package dev.limitless.app.core

import android.view.Surface

/** Live stream statistics shared between decoder threads, HUD and control channel. */
class StreamStats {
    @Volatile var decoded: Long = 0
    @Volatile var presented: Long = 0
    @Volatile var dropped: Long = 0
    @Volatile var lastSeq: Long = -1
    /** Seq of the latest frame handed to SurfaceFlinger (VStats v1.1 credit feedback). */
    @Volatile var renderedSeq: Long = -1
    @Volatile var queueDepth: Int = 0
    @Volatile var decodeAvgUs: Long = 0
    @Volatile var e2eAvgUs: Long = 0
    @Volatile var fpsPresented: Float = 0f
    @Volatile var fpsDecoded: Float = 0f
    @Volatile var bitrateKbps: Long = 0
    @Volatile var width: Int = 0
    @Volatile var height: Int = 0
    @Volatile var codecName: String = "-"
    @Volatile var awaitKey: Boolean = true
    @Volatile var lastError: String? = null
    @Volatile var bytesInWindow: Long = 0
    /** Device-time (us) of the most recent output buffer handed to SurfaceFlinger. */
    @Volatile var lastPresentedUs: Long = 0
    @Volatile var resets: Long = 0
}

object AppState {
    val stats = StreamStats()

    @Volatile var surface: Surface? = null
    @Volatile var hdrSurface: Surface? = null
    @Volatile var hdrModeActive: Boolean = false
    @Volatile var testDirectSdr: Boolean = false
    val useNativeVideoSurface: Boolean get() = hdrModeActive || testDirectSdr
    @Volatile var onHdrModeChange: ((Boolean) -> Unit)? = null
    /** Lockstep presentation hook: the video renderer calls this once per display vsync to release
     *  the next decoded frame into the SurfaceTexture (ordered, one frame per vsync, no drops). */
    @Volatile var releaseNextDecoded: (() -> Boolean)? = null
    /** Credit-feedback wake: called on the GL thread right after a frame seq is handed to the display
     *  so the control stats thread can send VStats immediately (120 Hz) instead of polling. */
    @Volatile var onFrameRendered: (() -> Unit)? = null
    /** hostUs = devUs + clockOffsetUs */
    @Volatile var clockOffsetUs: Long = 0
    @Volatile var clockValid: Boolean = false
    @Volatile var token: Int = 0
    @Volatile var mode: Int = Proto.MODE_SECONDARY
    @Volatile var refreshHz: Float = 0f
    /** Target refresh requested by host Adaptive Power Sync (120 or 60). */
    @Volatile var hostRefreshHz: Int = 120
    @Volatile var panelWidth: Int = 2560
    @Volatile var panelHeight: Int = 1600
    /** Current stream pixel dimensions from host DisplayInfo (portrait: 1200x1920, landscape: 1920x1200). */
    @Volatile var streamWidth: Int = 1920
    @Volatile var streamHeight: Int = 1200
    /** Current physical display orientation snapshot reported to the host. */
    @Volatile var orientationWidth: Int = 0
    @Volatile var orientationHeight: Int = 0
    @Volatile var orientationRotation: Int = 0
    /** True while the host is streaming PC audio to the tablet speakers. */
    @Volatile var audioToTablet: Boolean = false
    /** True while the PC is using the tablet camera override (virtual camera / webcam overridden). */
    @Volatile var cameraOverride: Boolean = false
    /** Host master output volume/mute (Windows default render endpoint), synced over the control channel. */
    @Volatile var masterVolume: Int = 50
    @Volatile var masterMuted: Boolean = false
    @Volatile var masterKnown: Boolean = false
    /** Host immersive mode (hides the secondary display taskbar on the Tablet/VDD monitor). */
    @Volatile var immersive: Boolean = false
    @Volatile var displayLockActive: Boolean = false
    @Volatile var displayLockTarget: String = ""
    /** Host tablet-audio FX state (SOUND FX card / audio_fx RPC). values are 0..100 = slider 0.0..10.0. */
    @Volatile var audioFxEnabled: Boolean = true
    @Volatile var lightMode: Boolean = false // plain-screen mode is running
    @Volatile var audioFxProfile: Int = 0
    @Volatile var audioFxValues: IntArray = intArrayOf(45, 20, 35, 45, 40)
    @Volatile var audioFxKnown: Boolean = false
    /** Tablet panel brightness override (percent 1..100), applied to this fullscreen window. */
    @Volatile var tabletBrightness: Int = 50
    /** True while tablet screen is blacked out via Limitless Idle Moon button. */
    @Volatile var screenOff: Boolean = false
    /** True while physical finger touch on Limitless Android app is disabled (re-enabled via PC mouse click or disconnect). */
    @Volatile var touchLock: Boolean = false
    @Volatile var controlConnected: Boolean = false
    @Volatile var tabletBatteryPct: Int = -1
    @Volatile var tabletCharging: Boolean = false
    @Volatile var tabletTempC: Float = 0f
    @Volatile var tabletCurrentUa: Int = 0

    fun nowUs(): Long = System.nanoTime() / 1000L

    /** Resets per-session stream counters when a new video connection starts. */
    fun resetStats() {
        val s = stats
        s.decoded = 0
        s.presented = 0
        s.dropped = 0
        s.lastSeq = -1
        s.renderedSeq = -1
        s.queueDepth = 0
        s.decodeAvgUs = 0
        s.e2eAvgUs = 0
        s.fpsPresented = 0f
        s.fpsDecoded = 0f
        s.bitrateKbps = 0
        s.bytesInWindow = 0
        s.resets = 0
        s.awaitKey = true
        s.lastError = null
        s.lastPresentedUs = 0
    }

    /** Clears host-derived live state when the control link drops. */
    fun resetHostState() {
        audioToTablet = false
        cameraOverride = false
        immersive = false
        displayLockActive = false
        displayLockTarget = ""
        audioFxKnown = false
        masterKnown = false
        // screenOff stays: it is a tablet state, and MainActivity needs it to take the blackout down.
        touchLock = false
    }
}
