package dev.limitless.app.ui

import android.annotation.TargetApi
import android.graphics.Bitmap
import android.graphics.BitmapShader
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.Rect
import android.graphics.RectF
import android.graphics.RuntimeShader
import android.graphics.Shader
import android.os.Build
import android.os.SystemClock
import dev.limitless.app.core.AppState
import dev.limitless.app.core.PcTelemetryStore
import java.util.Locale
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.ceil
import kotlin.math.cos
import kotlin.math.exp
import kotlin.math.floor
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min
import kotlin.math.pow
import kotlin.math.roundToInt
import kotlin.math.sin

/**
 * Native Android/Canvas + AGSL implementation of `@wolfie2007/components/dither-music-player`
 * adapted for Limitless Island's canonical Hero Card (`819 x 334.28 uu`) over the song-dependent
 * static bubble gradient (`curCardColors`).
 */
internal class DitherMusicHero {
    companion object {
        const val CARD_W = 819.0f
        const val CARD_H = 334.28f
        private const val PAD_X = 32.0f
        private const val INNER_W = CARD_W - PAD_X * 2f // 755.0

        private const val THUMB_L = 32.0f
        private const val THUMB_T = 26.0f
        private const val THUMB_SIZE = 104.0f
        private const val THUMB_R = THUMB_L + THUMB_SIZE
        private const val THUMB_B = THUMB_T + THUMB_SIZE
        private const val THUMB_CX = THUMB_L + THUMB_SIZE * 0.5f // 84.0
        private const val THUMB_CY = THUMB_T + THUMB_SIZE * 0.5f // 78.0
        private const val THUMB_RAD = 27.1f // 104 * (24 / 92)

        private const val TEXT_L = 158.0f
        private const val TEXT_R = CARD_W - PAD_X // 787.0
        private const val TEXT_MAX_W = TEXT_R - TEXT_L // 629.0
        private const val TITLE_SIZE = 48.0f
        private const val TITLE_Y = 76.0f
        private const val ARTIST_Y = 109.0f
        private const val DITHER_CELL = 5.0f

        private const val EQ_COLS = 116
        private const val COL_PITCH = 6.5f
        private const val EQ_LEFT = (CARD_W - (EQ_COLS - 1) * COL_PITCH) * 0.5f // 35.75
        private const val ROW_PITCH = 5.4f
        private const val MAX_EQ_ROWS = 10
        private const val BASELINE_Y = 212.0f

        private const val SEEK_HIT_L = PAD_X
        private const val SEEK_HIT_T = 142.0f
        private const val SEEK_HIT_R = CARD_W - PAD_X
        private const val SEEK_HIT_B = 228.0f

        private const val TRANSPORT_CY = 276.0f
        private const val PLAY_CX = CARD_W * 0.5f // 409.5
        private const val PLAY_SIZE = 72.0f
        private const val PLAY_RAD = 24.0f
        private const val SKIP_SIZE = 56.0f
        private const val SKIP_RAD = 18.0f
        private const val PREV_CX = PLAY_CX - 92.0f // 317.5
        private const val NEXT_CX = PLAY_CX + 92.0f // 501.5

        // Idle 3 vertical quick-action buttons inside left non-overlay zone [20..112] x [20..314.28]
        private const val IDLE_L = 20.0f
        private const val IDLE_T = 20.0f
        private const val IDLE_GAP_Y = 12.0f
        private const val IDLE_CELL_W = 92.0f
        private const val IDLE_CELL_H = (CARD_H - IDLE_T * 2f - IDLE_GAP_Y * 2f) / 3f // 90.09
        private const val IDLE_RAD = 22.0f

        private const val DISSOLVE_MS = 800f
        private const val THUMB_FADE_MS = 420f
        private const val SHOCK_MS = 650f
        private const val SKIP_ANIM_MS = 260f
        private const val ROLL_DIGIT_MS = 220f
        private const val MEDIA_FADE_MS = 300f

        private val BAYER_8 = floatArrayOf(
             0f, 32f,  8f, 40f,  2f, 34f, 10f, 42f,
            48f, 16f, 56f, 24f, 50f, 18f, 58f, 26f,
            12f, 44f,  4f, 36f, 14f, 46f,  6f, 38f,
            60f, 28f, 52f, 20f, 62f, 30f, 54f, 22f,
             3f, 35f, 11f, 43f,  1f, 33f,  9f, 41f,
            51f, 19f, 59f, 27f, 49f, 17f, 57f, 25f,
            15f, 47f,  7f, 39f, 13f, 45f,  5f, 37f,
            63f, 31f, 55f, 23f, 61f, 29f, 53f, 21f
        )

        /** Exact superellipse / squircle path builder (`smoothing = 0.6`). */
        fun buildSquirclePath(out: Path, l: Float, t: Float, r: Float, b: Float, radius: Float, smoothing: Float = 0.6f) {
            out.reset()
            val w = (r - l).coerceAtLeast(0f)
            val h = (b - t).coerceAtLeast(0f)
            if (w <= 0.1f || h <= 0.1f) return
            val maxR = min(w, h) * 0.5f
            val rad = radius.coerceIn(0f, maxR)
            val p = min(maxR, rad * (1f + smoothing * 0.48f))
            val k = rad * (0.45f * (1f - smoothing * 0.35f))
            out.moveTo(l + p, t)
            out.lineTo(r - p, t)
            out.cubicTo(r - k, t, r, t + k, r, t + p)
            out.lineTo(r, b - p)
            out.cubicTo(r, b - k, r - k, b, r - p, b)
            out.lineTo(l + p, b)
            out.cubicTo(l + k, b, l, b - k, l, b - p)
            out.lineTo(l, t + p)
            out.cubicTo(l, t + k, l + k, t, l + p, t)
            out.close()
        }

        private fun linChan(v: Int): Float {
            val x = v / 255f
            return if (x <= 0.04045f) x / 12.92f else ((x + 0.055f) / 1.055f).toDouble().pow(2.4).toFloat()
        }

        fun relLuminance(argb: Int): Float {
            return 0.2126f * linChan((argb ushr 16) and 0xFF) +
                   0.7152f * linChan((argb ushr 8) and 0xFF) +
                   0.0722f * linChan(argb and 0xFF)
        }

        private fun hue2rgb(p: Float, q: Float, tIn: Float): Float {
            var t = tIn
            if (t < 0f) t += 1f
            if (t > 1f) t -= 1f
            return when {
                t < 1f / 6f -> p + (q - p) * 6f * t
                t < 0.5f -> q
                t < 2f / 3f -> p + (q - p) * (2f / 3f - t) * 6f
                else -> p
            }
        }

        private fun hslToArgb(h: Float, s: Float, l: Float): Int {
            val r: Float; val g: Float; val b: Float
            if (s <= 0.001f) {
                r = l; g = l; b = l
            } else {
                val q = if (l < 0.5f) l * (1f + s) else l + s - l * s
                val p = 2f * l - q
                r = hue2rgb(p, q, h + 1f / 3f)
                g = hue2rgb(p, q, h)
                b = hue2rgb(p, q, h - 1f / 3f)
            }
            return Color.argb(
                255,
                (r * 255f).roundToInt().coerceIn(0, 255),
                (g * 255f).roundToInt().coerceIn(0, 255),
                (b * 255f).roundToInt().coerceIn(0, 255)
            )
        }

        /**
         * Derives a vivid, non-black Hero Card bubble gradient stop from album colors while
         * keeping WCAG relative luminance capped cleanly so white text & dots never wash out.
         */
        fun shapeBubbleColor(baseRgb: Int, minY: Float, maxY: Float, chromaBoost: Float): Int {
            val r = ((baseRgb ushr 16) and 0xFF) / 255f
            val g = ((baseRgb ushr 8) and 0xFF) / 255f
            val b = (baseRgb and 0xFF) / 255f
            val mx = max(r, max(g, b))
            val mn = min(r, min(g, b))
            val d = mx - mn
            var l = (mx + mn) * 0.5f
            var s = 0f
            var h = 0f
            if (d > 1e-4f) {
                s = if (l > 0.5f) d / (2f - mx - mn) else d / (mx + mn)
                h = when (mx) {
                    r -> (g - b) / d + (if (g < b) 6f else 0f)
                    g -> (b - r) / d + 2f
                    else -> (r - g) / d + 4f
                } / 6f
            }
            val boostedS = if (s > 0.08f) (s * chromaBoost).coerceIn(0.42f, 0.88f) else s * 0.55f
            val curY = relLuminance(hslToArgb(h, boostedS, l))
            if (curY in minY..maxY) return hslToArgb(h, boostedS, l)
            val targetY = curY.coerceIn(minY, maxY)
            var lo = 0.04f
            var hi = 0.72f
            repeat(10) {
                val mid = (lo + hi) * 0.5f
                if (relLuminance(hslToArgb(h, boostedS, mid)) < targetY) lo = mid else hi = mid
            }
            return hslToArgb(h, boostedS, (lo + hi) * 0.5f)
        }
    }

    // ------------------------------------------------------------------ Media & sync state
    private var mediaActive = false
    private var mediaFade = 0f
    private var isPlaying = false
    private var optimisticPlayHoldUntilMs = 0L
    private var optimisticPlaying = false

    private var trackKey = ""
    private var title = ""
    private var artist = ""
    private var durSec = 0
    private var smoothPosSec = 0f
    private var anchorPosSec = 0f
    private var anchorMs = 0L
    private var lastFrameMs = 0L
    private var seekHoldUntilMs = 0L
    private var pendingSeekSec = 0
    private var scrubbing = false

    private var titleWords: List<String> = emptyList()
    private var wordRevealStartMs = 0L
    private var titleMeasuredW = 0f
    private var marqueeCycleStartMs = 0L

    private var curThumbBmp: Bitmap? = null
    private var prevThumbBmp: Bitmap? = null
    private var curShaderBmp: Bitmap? = null
    private var prevShaderBmp: Bitmap? = null
    private var thumbFadeStartMs = 0L
    private var dissolveStartMs = 0L
    private var hasArt = false
    private var hadPrevArt = false

    // Real audio spectrum state (T_SPOTIFY_SPECTRUM = 26)
    private var liveBass = 0f
    private var smoothedBass = 0f
    private val liveBands = FloatArray(24)
    private var lastSpectrumMs = 0L

    // Shockwave & skip animations
    private var shockStartMs = 0L
    private var prevClickMs = 0L
    private var nextClickMs = 0L
    private var playPressed = false
    private var playScale = 1f
    private var playScaleVel = 0f

    // Equalizer state
    private val eqHeight = FloatArray(EQ_COLS)
    private val eqVel = FloatArray(EQ_COLS)
    private val eqPeak = FloatArray(EQ_COLS)
    private val eqPeakVel = FloatArray(EQ_COLS)
    private val eqPeakHoldUntil = LongArray(EQ_COLS)
    private var rippleCol = -1f
    private var rippleStartMs = 0L

    // RollingTime state
    private var rollCurStr = ""
    private val rollOldChar = CharArray(8)
    private val rollStartMs = LongArray(8)

    // ------------------------------------------------------------------ Pre-allocated drawing tools
    private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG)
    private val strokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.STROKE }
    private val bmpPaint = Paint(Paint.ANTI_ALIAS_FLAG or Paint.FILTER_BITMAP_FLAG)
    private val ditherPaint = Paint(Paint.ANTI_ALIAS_FLAG)
    private val titlePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.WHITE
        letterSpacing = -0.015f
    }
    private val artistPaint = Paint(Paint.ANTI_ALIAS_FLAG)
    private val timePaint = Paint(Paint.ANTI_ALIAS_FLAG)
    private val eqBucketPaints = Array(6) { Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Color.WHITE } }
    private val dotPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Color.WHITE }

    private val thumbPath = Path().apply {
        buildSquirclePath(this, THUMB_L, THUMB_T, THUMB_R, THUMB_B, THUMB_RAD, 0.6f)
    }
    private val idleCellPath = Path()
    private val playPath = Path().apply {
        buildSquirclePath(
            this,
            PLAY_CX - PLAY_SIZE * 0.5f,
            TRANSPORT_CY - PLAY_SIZE * 0.5f,
            PLAY_CX + PLAY_SIZE * 0.5f,
            TRANSPORT_CY + PLAY_SIZE * 0.5f,
            PLAY_RAD,
            0.6f
        )
    }
    private val playInnerPath = Path().apply {
        buildSquirclePath(
            this,
            PLAY_CX - PLAY_SIZE * 0.5f + 0.8f,
            TRANSPORT_CY - PLAY_SIZE * 0.5f + 0.8f,
            PLAY_CX + PLAY_SIZE * 0.5f - 0.8f,
            TRANSPORT_CY + PLAY_SIZE * 0.5f - 0.8f,
            PLAY_RAD - 0.8f,
            0.6f
        )
    }
    private val thumbRect = RectF(THUMB_L, THUMB_T, THUMB_R, THUMB_B)
    private val scratchRect = RectF()
    private val srcRect = Rect()

    private val playBezelFill = LinearGradient(
        0f, TRANSPORT_CY - PLAY_SIZE * 0.5f,
        0f, TRANSPORT_CY + PLAY_SIZE * 0.5f,
        intArrayOf(0x1CFFFFFF, 0x08FFFFFF, 0x73000000),
        floatArrayOf(0f, 0.48f, 1f),
        Shader.TileMode.CLAMP
    )
    private val playBezelRim = LinearGradient(
        0f, TRANSPORT_CY - PLAY_SIZE * 0.5f,
        0f, TRANSPORT_CY + PLAY_SIZE * 0.5f,
        intArrayOf(0x57FFFFFF, 0x14FFFFFF, 0x08FFFFFF),
        floatArrayOf(0f, 0.42f, 1f),
        Shader.TileMode.CLAMP
    )
    private val topScrimShader = LinearGradient(
        0f, 0f, 0f, 165f,
        intArrayOf(0x28000000, 0x14000000, 0x00000000),
        floatArrayOf(0f, 0.55f, 1f),
        Shader.TileMode.CLAMP
    )
    private val marqueeFadeShader = LinearGradient(
        TEXT_L, 0f, TEXT_R, 0f,
        intArrayOf(0x00FFFFFF, Color.WHITE, Color.WHITE, 0x00FFFFFF),
        floatArrayOf(0f, 16f / TEXT_MAX_W, 1f - 16f / TEXT_MAX_W, 1f),
        Shader.TileMode.CLAMP
    )

    // Precomputed 20x20 Play <-> Pause morph dot pairs
    private data class MorphPair(
        val ax: Float, val ay: Float, val bx: Float, val by: Float,
        val perpX: Float, val perpY: Float,
        val playOnly: Boolean, val pauseOnly: Boolean,
        val col: Int
    )
    private val morphPairs: Array<MorphPair>
    private val morphPos: FloatArray
    private val morphVel: FloatArray
    private val morphDelayRemaining: FloatArray
    private var morphTargetPause = false
    private var lastMorphGoalPause = false

    // Precomputed 16x16 Skip button dot lattices
    private val prevBarX: FloatArray
    private val prevBarY: FloatArray
    private val prevTriX: FloatArray
    private val prevTriY: FloatArray
    private val nextBarX: FloatArray
    private val nextBarY: FloatArray
    private val nextTriX: FloatArray
    private val nextTriY: FloatArray

    // AGSL (API 33+) and fallback Bayer dither renderers
    private val agslDither: AgslDither? = if (Build.VERSION.SDK_INT >= 33) AgslDither.tryCreate() else null
    private var fallbackGridCols = 0
    private var fallbackGridRows = 0
    private var fallbackNewRgb = IntArray(0)
    private var fallbackOldRgb = IntArray(0)
    private var fallbackNewLum = FloatArray(0)
    private var fallbackOldLum = FloatArray(0)

    init {
        val playPts = ArrayList<Pair<Int, Int>>()
        val pausePts = ArrayList<Pair<Int, Int>>()
        for (c in 0 until 11) {
            for (r in 0 until 11) {
                val px = c + 0.5f
                val py = r + 0.5f
                if (pointInTriangle(px, py, 2.0f, 0.8f, 2.0f, 10.2f, 9.6f, 5.5f)) {
                    playPts.add(c to r)
                }
                if (r in 1..9 && (c in 2..3 || c in 7..8)) {
                    pausePts.add(c to r)
                }
            }
        }
        playPts.sortWith(compareBy({ it.first }, { it.second }))
        pausePts.sortWith(compareBy({ it.first }, { it.second }))
        val n = max(playPts.size, pausePts.size)
        val pairs = ArrayList<MorphPair>(n)
        for (i in 0 until n) {
            val pA = if (i < playPts.size) playPts[i] else playPts[(i * playPts.size) / n]
            val pB = if (i < pausePts.size) pausePts[i] else pausePts[(i * pausePts.size) / n]
            val dx = (pB.first - pA.first).toFloat()
            val dy = (pB.second - pA.second).toFloat()
            val len = hypot(dx, dy)
            val px = if (len > 0.05f) -dy / len else 0f
            val py = if (len > 0.05f) dx / len else 0f
            pairs.add(
                MorphPair(
                    pA.first.toFloat(), pA.second.toFloat(),
                    pB.first.toFloat(), pB.second.toFloat(),
                    px, py,
                    playOnly = i >= pausePts.size,
                    pauseOnly = i >= playPts.size,
                    col = pA.first
                )
            )
        }
        morphPairs = pairs.toTypedArray()
        morphPos = FloatArray(morphPairs.size)
        morphVel = FloatArray(morphPairs.size)
        morphDelayRemaining = FloatArray(morphPairs.size)

        val pbX = ArrayList<Float>(); val pbY = ArrayList<Float>()
        val ptX = ArrayList<Float>(); val ptY = ArrayList<Float>()
        val nbX = ArrayList<Float>(); val nbY = ArrayList<Float>()
        val ntX = ArrayList<Float>(); val ntY = ArrayList<Float>()
        for (c in 0 until 9) {
            for (r in 0 until 9) {
                val px = c + 0.5f
                val py = r + 0.5f
                // Next (>|)
                if (r in 1..7 && c == 7) { nbX.add(px); nbY.add(py) }
                if (pointInTriangle(px, py, 1.0f, 1.2f, 1.0f, 7.8f, 6.2f, 4.5f)) { ntX.add(px); ntY.add(py) }
                // Prev (|<)
                if (r in 1..7 && c == 1) { pbX.add(px); pbY.add(py) }
                if (pointInTriangle(px, py, 8.0f, 1.2f, 8.0f, 7.8f, 2.8f, 4.5f)) { ptX.add(px); ptY.add(py) }
            }
        }
        prevBarX = pbX.toFloatArray(); prevBarY = pbY.toFloatArray()
        prevTriX = ptX.toFloatArray(); prevTriY = ptY.toFloatArray()
        nextBarX = nbX.toFloatArray(); nextBarY = nbY.toFloatArray()
        nextTriX = ntX.toFloatArray(); nextTriY = ntY.toFloatArray()
    }

    private fun pointInTriangle(px: Float, py: Float, x0: Float, y0: Float, x1: Float, y1: Float, x2: Float, y2: Float): Boolean {
        val d1 = (px - x1) * (y0 - y1) - (x0 - x1) * (py - y1)
        val d2 = (px - x2) * (y1 - y2) - (x1 - x2) * (py - y2)
        val d3 = (px - x0) * (y2 - y0) - (x2 - x0) * (py - y0)
        val hasNeg = d1 < 0f || d2 < 0f || d3 < 0f
        val hasPos = d1 > 0f || d2 > 0f || d3 > 0f
        return !(hasNeg && hasPos)
    }

    // ------------------------------------------------------------------ Public API
    fun isMediaVisible(): Boolean = mediaActive
    fun currentDurSec(): Int = durSec
    fun isPlayingVisual(): Boolean {
        val now = SystemClock.uptimeMillis()
        return if (now < optimisticPlayHoldUntilMs) optimisticPlaying else isPlaying
    }

    fun onHostCollapsed() {
        if (!mediaActive) {
            mediaFade = 0f
            clearMediaAssets()
        }
    }

    private fun clearMediaAssets() {
        trackKey = ""
        title = ""
        artist = ""
        durSec = 0
        smoothPosSec = 0f
        anchorPosSec = 0f
        anchorMs = 0L
        hasArt = false
        hadPrevArt = false
        curThumbBmp = null
        prevThumbBmp = null
        curShaderBmp = null
        prevShaderBmp = null
        agslDither?.clearTextures()
    }

    fun setSpotifyMedia(
        active: Boolean,
        playbackState: Int,
        artPending: Boolean,
        newTitle: String,
        newArtist: String,
        posSec: Float,
        newDurSec: Int
    ) {
        val now = SystemClock.uptimeMillis()
        val prevActive = mediaActive
        mediaActive = active
        if (!active) {
            isPlaying = false
            optimisticPlayHoldUntilMs = 0L
            // Defer clearing title/art until mediaFade reaches 0 during visible crossfade-out
            if (mediaFade <= 0.005f) {
                clearMediaAssets()
            }
            return
        }

        val playingNow = playbackState == 1
        isPlaying = playingNow
        if (now < optimisticPlayHoldUntilMs && playingNow == optimisticPlaying) {
            optimisticPlayHoldUntilMs = 0L
        }

        val newKey = "$newTitle\u0000$newArtist"
        val trackChanged = newKey != trackKey
        if (trackChanged) {
            trackKey = newKey
            title = newTitle
            artist = newArtist
            durSec = newDurSec.coerceAtLeast(0)
            smoothPosSec = posSec.coerceIn(0f, max(durSec, 0).toFloat())
            anchorPosSec = smoothPosSec
            anchorMs = now
            seekHoldUntilMs = 0L
            rollCurStr = ""

            titleWords = newTitle.trim().split(Regex("\\s+")).filter { it.isNotEmpty() }
            wordRevealStartMs = now
            titlePaint.textSize = TITLE_SIZE
            titlePaint.typeface = Fonts.serif
            titleMeasuredW = if (newTitle.isEmpty()) 0f else titlePaint.measureText(newTitle)
            marqueeCycleStartMs = now + titleWords.size * 45L + 340L + 1500L

            if (!artPending) {
                if (curShaderBmp != null) {
                    prevShaderBmp = curShaderBmp
                    prevThumbBmp = curThumbBmp
                    hadPrevArt = hasArt
                    dissolveStartMs = now
                    thumbFadeStartMs = now
                }
                curThumbBmp = null
                curShaderBmp = null
                hasArt = false
                agslDither?.setTextures(prevShaderBmp, null, hadPrevArt, false)
                if (agslDither == null) rebuildFallbackSampleGrid()
            }
            if (!prevActive) {
                // Snap morph state on fresh appearance without stale swing
                setMorphImmediate(playingNow)
            }
        } else {
            durSec = newDurSec.coerceAtLeast(0)
            if (!scrubbing) {
                val locked = now < seekHoldUntilMs
                if (locked) {
                    if (abs(posSec - pendingSeekSec) <= 2.0f) {
                        seekHoldUntilMs = 0L
                        smoothPosSec = posSec.coerceIn(0f, max(durSec, 0).toFloat())
                        anchorPosSec = smoothPosSec
                        anchorMs = now
                    }
                } else {
                    anchorPosSec = posSec.coerceIn(0f, max(durSec, 0).toFloat())
                    anchorMs = now
                    val drift = abs(posSec - smoothPosSec)
                    if (!playingNow || drift > 1.75f) {
                        smoothPosSec = anchorPosSec
                    } else if (drift > 0.35f) {
                        smoothPosSec += (posSec - smoothPosSec) * 0.35f
                    }
                }
            }
        }
    }

    fun setSpotifyArt(key: String, thumbBmp: Bitmap?, shaderBmp: Bitmap?) {
        if (!mediaActive || key != trackKey) return
        val now = SystemClock.uptimeMillis()
        prevThumbBmp = curThumbBmp
        prevShaderBmp = curShaderBmp
        hadPrevArt = hasArt && prevShaderBmp != null
        curThumbBmp = thumbBmp
        curShaderBmp = shaderBmp
        hasArt = thumbBmp != null || shaderBmp != null
        thumbFadeStartMs = now
        dissolveStartMs = now
        agslDither?.setTextures(prevShaderBmp, curShaderBmp, hadPrevArt, hasArt)
        if (agslDither == null) rebuildFallbackSampleGrid()
    }

    fun setSpotifySpectrum(bass: Float, bands: FloatArray) {
        liveBass = bass.coerceIn(0f, 1f)
        val n = min(24, bands.size)
        for (i in 0 until n) liveBands[i] = bands[i].coerceIn(0f, 1f)
        lastSpectrumMs = SystemClock.uptimeMillis()
    }

    fun onPlayPressed(pressed: Boolean) {
        playPressed = pressed
    }

    fun onPlayPauseClicked() {
        val now = SystemClock.uptimeMillis()
        val next = !isPlayingVisual()
        optimisticPlaying = next
        optimisticPlayHoldUntilMs = now + 1200L
        anchorPosSec = smoothPosSec
        anchorMs = now
        shockStartMs = now
        triggerMorph(next)
    }

    fun onSkipClicked(isNext: Boolean) {
        val now = SystemClock.uptimeMillis()
        if (isNext) nextClickMs = now else prevClickMs = now
    }

    fun onSeekStartOrClick(fracX: Float): Int {
        scrubbing = true
        val target = if (durSec > 0) (fracX.coerceIn(0f, 1f) * durSec).roundToInt().coerceIn(0, durSec) else 0
        smoothPosSec = if (durSec > 0) fracX.coerceIn(0f, 1f) * durSec else 0f
        pendingSeekSec = target
        seekHoldUntilMs = SystemClock.uptimeMillis() + 1400L
        rippleCol = fracX.coerceIn(0f, 1f) * (EQ_COLS - 1)
        rippleStartMs = SystemClock.uptimeMillis()
        return target
    }

    fun onSeekMove(fracX: Float): Int {
        val target = if (durSec > 0) (fracX.coerceIn(0f, 1f) * durSec).roundToInt().coerceIn(0, durSec) else 0
        smoothPosSec = if (durSec > 0) fracX.coerceIn(0f, 1f) * durSec else 0f
        pendingSeekSec = target
        seekHoldUntilMs = SystemClock.uptimeMillis() + 1400L
        return target
    }

    fun onSeekEnd(fracX: Float): Int {
        scrubbing = false
        val target = if (durSec > 0) (fracX.coerceIn(0f, 1f) * durSec).roundToInt().coerceIn(0, durSec) else 0
        smoothPosSec = target.toFloat()
        anchorPosSec = smoothPosSec
        anchorMs = SystemClock.uptimeMillis()
        pendingSeekSec = target
        seekHoldUntilMs = anchorMs + 1400L
        return target
    }

    fun onSeekCancel() {
        scrubbing = false
    }

    fun fracFromCardX(cardX: Float): Float {
        return ((cardX - EQ_LEFT) / ((EQ_COLS - 1) * COL_PITCH)).coerceIn(0f, 1f)
    }

    fun getMediaBtnRectInCard(idx: Int, out: RectF) {
        when (idx) {
            0 -> out.set(PREV_CX - SKIP_SIZE * 0.5f, TRANSPORT_CY - SKIP_SIZE * 0.5f, PREV_CX + SKIP_SIZE * 0.5f, TRANSPORT_CY + SKIP_SIZE * 0.5f)
            1 -> out.set(PLAY_CX - PLAY_SIZE * 0.5f, TRANSPORT_CY - PLAY_SIZE * 0.5f, PLAY_CX + PLAY_SIZE * 0.5f, TRANSPORT_CY + PLAY_SIZE * 0.5f)
            else -> out.set(NEXT_CX - SKIP_SIZE * 0.5f, TRANSPORT_CY - SKIP_SIZE * 0.5f, NEXT_CX + SKIP_SIZE * 0.5f, TRANSPORT_CY + SKIP_SIZE * 0.5f)
        }
    }

    fun getSeekbarRectInCard(out: RectF) {
        out.set(SEEK_HIT_L, SEEK_HIT_T, SEEK_HIT_R, SEEK_HIT_B)
    }

    fun getIdleBtnRectInCard(idx: Int, out: RectF) {
        val r = idx.coerceIn(0, 2)
        val t = IDLE_T + r * (IDLE_CELL_H + IDLE_GAP_Y)
        out.set(IDLE_L, t, IDLE_L + IDLE_CELL_W, t + IDLE_CELL_H)
    }

    // ------------------------------------------------------------------ Physics & drawing
    private fun setMorphImmediate(toPause: Boolean) {
        morphTargetPause = toPause
        lastMorphGoalPause = toPause
        val v = if (toPause) 1f else 0f
        for (i in morphPairs.indices) {
            morphPos[i] = v
            morphVel[i] = 0f
            morphDelayRemaining[i] = 0f
        }
    }

    private fun triggerMorph(toPause: Boolean) {
        if (toPause == morphTargetPause && toPause == lastMorphGoalPause) return
        morphTargetPause = toPause
        lastMorphGoalPause = toPause
        for (i in morphPairs.indices) {
            morphDelayRemaining[i] = min(0.150f, morphPairs[i].col * 0.007f)
        }
    }

    private fun solveCubicBezierEaseInOut(x: Float): Float {
        if (x <= 0f) return 0f
        if (x >= 1f) return 1f
        // cubic-bezier(0.65, 0.0, 0.35, 1.0)
        var u = x
        repeat(5) {
            val inv = 1f - u
            val bx = 3f * inv * inv * u * 0.65f + 3f * inv * u * u * 0.35f + u * u * u
            val db = 3f * inv * inv * 0.65f + 6f * inv * u * (0.35f - 0.65f) + 3f * u * u * (1f - 0.35f)
            if (abs(db) < 1e-4f) return@repeat
            u = (u - (bx - x) / db).coerceIn(0f, 1f)
        }
        return u * u * (3f - 2f * u)
    }

    fun draw(c: Canvas, card: RectF, cardRad: Float, cardColors: IntArray, alpha: Float, mixerOpen: Boolean = false, activeMixerCount: Int = 0) {
        if (alpha <= 0.005f || card.width() < 8f || card.height() < 8f) return
        val now = SystemClock.uptimeMillis()
        val dt = if (lastFrameMs == 0L) 1f / 120f else ((now - lastFrameMs).coerceIn(1L, 48L) / 1000f)
        lastFrameMs = now

        val targetFade = if (mediaActive) 1f else 0f
        if (mediaFade != targetFade) {
            val step = dt * (1000f / MEDIA_FADE_MS)
            mediaFade = if (targetFade > mediaFade) min(1f, mediaFade + step) else max(0f, mediaFade - step)
        }
        if (!mediaActive && mediaFade <= 0.005f && trackKey.isNotEmpty()) {
            clearMediaAssets()
        }

        val playingNow = isPlayingVisual()
        if (playingNow != lastMorphGoalPause) {
            triggerMorph(playingNow)
        }
        if (playingNow && !scrubbing && durSec > 0) {
            if (now < seekHoldUntilMs || anchorMs == 0L) {
                smoothPosSec = (smoothPosSec + dt).coerceIn(0f, durSec.toFloat())
            } else {
                val expected = (anchorPosSec + (now - anchorMs) / 1000f).coerceIn(0f, durSec.toFloat())
                smoothPosSec = if (abs(expected - smoothPosSec) > 0.8f) expected else (smoothPosSec + dt).coerceIn(0f, durSec.toFloat())
            }
        }

        val bassTarget = if (playingNow) {
            if (now - lastSpectrumMs < 350L) liveBass
            else {
                val t = now / 1000f
                (0.45f + 0.35f * sin(t * 2.4f) * cos(t * 1.35f) + 0.20f * sin(t * 5.1f)).coerceIn(0f, 1f)
            }
        } else 0f
        smoothedBass += (bassTarget - smoothedBass) * min(1f, dt * 14f)

        // Update Play/Pause button scale spring & particle morph springs
        val pTargetScale = if (playPressed) 0.93f else 1.0f
        playScaleVel += (340f * (pTargetScale - playScale) - 24f * playScaleVel) * dt
        playScale += playScaleVel * dt
        updateMorphSprings(dt, morphTargetPause)
        updateEqSprings(now, dt, playingNow)

        // Clear transition prev bitmaps once dissolve + thumb fade settle
        val dissolveRaw = if (dissolveStartMs == 0L) 1f else ((now - dissolveStartMs) / DISSOLVE_MS).coerceIn(0f, 1f)
        val thumbFadeRaw = if (thumbFadeStartMs == 0L) 1f else ((now - thumbFadeStartMs) / THUMB_FADE_MS).coerceIn(0f, 1f)
        if (dissolveRaw >= 1f && thumbFadeRaw >= 1f && (prevShaderBmp != null || prevThumbBmp != null)) {
            prevShaderBmp = null
            prevThumbBmp = null
            hadPrevArt = false
            agslDither?.setTextures(null, curShaderBmp, false, hasArt)
        }

        val sc = card.height() / CARD_H
        if (sc <= 0.02f) return

        c.save()
        c.translate(card.left, card.top)
        c.scale(sc, sc)

        val idleA = alpha * (1f - mediaFade)
        if (idleA > 0.01f) {
            drawIdleGrid(c, idleA, mixerOpen, activeMixerCount)
        }

        val mediaA = alpha * mediaFade
        if (mediaA > 0.01f) {
            fillPaint.shader = null
            fillPaint.color = Color.argb((mediaA * 255f).roundToInt().coerceIn(0, 255), 11, 11, 11)
            c.drawRect(0f, 0f, CARD_W, CARD_H, fillPaint)
            val avgLum = 0f
            drawDitherLayer(c, now, dissolveRaw, mediaA)
            if (avgLum > 0.14f) {
                fillPaint.shader = topScrimShader
                fillPaint.alpha = (mediaA * 255f).toInt().coerceIn(0, 255)
                c.drawRect(0f, 0f, CARD_W, 165f, fillPaint)
                fillPaint.shader = null
                fillPaint.alpha = 255
            }
            drawThumbnail(c, thumbFadeRaw, mediaA)
            drawTitleAndArtist(c, now, mediaA, avgLum)
            drawProgressDots(c, now, mediaA, avgLum)
            drawTransportRow(c, now, mediaA)
        }

        c.restore()
    }

    // ------------------------------------------------------------------ Layer 2: Bayer Dither
    private fun drawDitherLayer(c: Canvas, now: Long, dissolveRaw: Float, mediaA: Float) {
        val dissolve = solveCubicBezierEaseInOut(dissolveRaw)
        val shockP = if (shockStartMs > 0L && now - shockStartMs < SHOCK_MS.toLong()) {
            (now - shockStartMs) / SHOCK_MS
        } else -1f
        val bias = 0.08f * smoothedBass

        val agsl = agslDither
        if (agsl != null && c.isHardwareAccelerated) {
            agsl.draw(
                c, ditherPaint,
                CARD_W, CARD_H,
                THUMB_CX, THUMB_CY,
                PLAY_CX, TRANSPORT_CY,
                DITHER_CELL,
                dissolve,
                hadPrevArt, hasArt,
                bias,
                shockP, 120f,
                0.44f, mediaA
            )
            return
        }
        drawFallbackBayer(c, dissolve, bias, shockP, mediaA)
    }

    private fun rebuildFallbackSampleGrid() {
        val cell = DITHER_CELL
        val cols = ceil(CARD_W / cell).toInt()
        val rows = ceil((CARD_H * 0.70f) / cell).toInt()
        fallbackGridCols = cols
        fallbackGridRows = rows
        val count = cols * rows
        if (fallbackNewRgb.size != count) {
            fallbackNewRgb = IntArray(count)
            fallbackOldRgb = IntArray(count)
            fallbackNewLum = FloatArray(count)
            fallbackOldLum = FloatArray(count)
        }
        sampleBmpToGrid(curShaderBmp, cols, rows, fallbackNewRgb, fallbackNewLum, 17.3f)
        sampleBmpToGrid(prevShaderBmp, cols, rows, fallbackOldRgb, fallbackOldLum, 41.7f)
    }

    private fun sampleBmpToGrid(bmp: Bitmap?, cols: Int, rows: Int, outRgb: IntArray, outLum: FloatArray, seed: Float) {
        val cardAspect = CARD_W / CARD_H
        if (bmp == null) {
            for (r in 0 until rows) {
                for (cIdx in 0 until cols) {
                    val idx = r * cols + cIdx
                    val h = ((sin((cIdx + seed) * 12.9898f + r * 78.233f) * 43758.545f) % 1f).let { abs(it) }
                    val v = (165 + 90 * h).roundToInt().coerceIn(0, 255)
                    outRgb[idx] = Color.rgb(v, v, v)
                    outLum[idx] = 0.18f + 0.22f * h
                }
            }
            return
        }
        val bw = bmp.width
        val bh = bmp.height
        val texAspect = bw.toFloat() / max(bh, 1)
        for (r in 0 until rows) {
            val ny = ((r + 0.5f) * DITHER_CELL) / CARD_H
            val vy = if (cardAspect > texAspect) ny * (texAspect / cardAspect) else ny
            val py = (vy.coerceIn(0f, 1f) * (bh - 1)).roundToInt().coerceIn(0, bh - 1)
            for (cIdx in 0 until cols) {
                val nx = ((cIdx + 0.5f) * DITHER_CELL) / CARD_W
                val ux = if (cardAspect > texAspect) nx else 0.5f + (nx - 0.5f) * (cardAspect / max(texAspect, 0.001f))
                val px = (ux.coerceIn(0f, 1f) * (bw - 1)).roundToInt().coerceIn(0, bw - 1)
                val rgb = bmp.getPixel(px, py)
                val idx = r * cols + cIdx
                val rf = Color.red(rgb) / 255f
                val gf = Color.green(rgb) / 255f
                val bf = Color.blue(rgb) / 255f
                val rawL = 0.2126f * rf + 0.7152f * gf + 0.0722f * bf
                val L = ((rawL.coerceAtLeast(0.0001f).pow(0.9f) - 0.5f) * 1.25f + 0.5f).coerceIn(0f, 1f)
                val br = (rawL + (rf - rawL) * 1.28f).coerceIn(0f, 1f)
                val bg = (rawL + (gf - rawL) * 1.28f).coerceIn(0f, 1f)
                val bb = (rawL + (bf - rawL) * 1.28f).coerceIn(0f, 1f)
                outRgb[idx] = Color.rgb((br * 255f).roundToInt(), (bg * 255f).roundToInt(), (bb * 255f).roundToInt())
                outLum[idx] = L
            }
        }
    }

    private fun drawFallbackBayer(c: Canvas, dissolve: Float, bias: Float, shockP: Float, mediaA: Float) {
        if (fallbackGridCols <= 0) rebuildFallbackSampleGrid()
        val cols = fallbackGridCols
        val rows = fallbackGridRows
        val cell = DITHER_CELL
        val diag = hypot(CARD_W, CARD_H)
        val maxA = if (hasArt) 0.44f else 0.16f
        for (r in 0 until rows) {
            val cy = (r + 0.5f) * cell
            val ny = cy / CARD_H
            val vMask = when {
                ny <= 0.30f -> 1.0f - 0.15f * (ny / 0.30f)
                ny <= 0.55f -> 0.85f - 0.60f * ((ny - 0.30f) / 0.25f)
                ny <= 0.70f -> 0.25f * (1f - (ny - 0.55f) / 0.15f)
                else -> 0f
            }
            if (vMask <= 0.01f) continue
            val rowAlpha = (vMask * maxA * mediaA * 255f).roundToInt().coerceIn(0, 255)
            if (rowAlpha <= 1) continue
            for (cIdx in 0 until cols) {
                val cx = (cIdx + 0.5f) * cell
                val bayer = BAYER_8[(r and 7) * 8 + (cIdx and 7)] / 64f
                val idx = r * cols + cIdx
                val mixF = if (dissolve >= 0.999f) 1f else {
                    val radial = hypot(cx - THUMB_CX, cy - THUMB_CY) / diag
                    val thr = 0.70f * (radial * 1.15f).coerceIn(0f, 1f) + 0.30f * bayer
                    smoothstep(thr - 0.08f, thr + 0.08f, dissolve)
                }
                val L = fallbackOldLum[idx] + (fallbackNewLum[idx] - fallbackOldLum[idx]) * mixF
                var shockBias = 0f
                if (shockP in 0f..0.999f) {
                    val sd = hypot(cx - PLAY_CX, cy - TRANSPORT_CY)
                    val sr = shockP * diag * 0.95f
                    val d = (sd - sr) / 120f
                    shockBias = 0.50f * exp(-d * d) * (1f - shockP)
                }
                val rad = 0.46f * cell * smoothstep(-0.08f, 0.08f, L + bias + shockBias - bayer)
                if (rad <= 0.35f) continue
                val colA = fallbackOldRgb[idx]
                val colB = fallbackNewRgb[idx]
                val rCh = (Color.red(colA) + (Color.red(colB) - Color.red(colA)) * mixF).roundToInt()
                val gCh = (Color.green(colA) + (Color.green(colB) - Color.green(colA)) * mixF).roundToInt()
                val bCh = (Color.blue(colA) + (Color.blue(colB) - Color.blue(colA)) * mixF).roundToInt()
                dotPaint.color = Color.argb(rowAlpha, rCh, gCh, bCh)
                c.drawCircle(cx, cy, rad, dotPaint)
            }
        }
    }

    private fun smoothstep(e0: Float, e1: Float, x: Float): Float {
        val t = ((x - e0) / (e1 - e0)).coerceIn(0f, 1f)
        return t * t * (3f - 2f * t)
    }

    // ------------------------------------------------------------------ Thumbnail & Typography
    private fun drawThumbnail(c: Canvas, thumbFadeRaw: Float, mediaA: Float) {
        val breathScale = 1.0f + smoothedBass * 0.012f
        c.save()
        c.translate(THUMB_CX, THUMB_CY)
        c.scale(breathScale, breathScale)
        c.translate(-THUMB_CX, -THUMB_CY)

        // Subtle elevation shadow under thumbnail
        fillPaint.shader = null
        fillPaint.color = Color.argb((76f * mediaA).roundToInt().coerceIn(0, 255), 0, 0, 0)
        c.save()
        c.translate(0f, 4f)
        c.drawPath(thumbPath, fillPaint)
        c.restore()

        c.save()
        c.clipPath(thumbPath)
        fillPaint.color = Color.argb((175f * mediaA).roundToInt().coerceIn(0, 255), 18, 16, 20)
        c.drawRect(thumbRect, fillPaint)

        val prev = prevThumbBmp
        val cur = curThumbBmp
        if (prev != null && !prev.isRecycled && thumbFadeRaw < 0.999f) {
            bmpPaint.alpha = ((1f - thumbFadeRaw) * mediaA * 255f).roundToInt().coerceIn(0, 255)
            drawBitmapCenterCrop(c, prev, thumbRect, bmpPaint)
        }
        if (cur != null && !cur.isRecycled) {
            val curA = if (prev != null && !prev.isRecycled) thumbFadeRaw else 1f
            bmpPaint.alpha = (curA * mediaA * 255f).roundToInt().coerceIn(0, 255)
            drawBitmapCenterCrop(c, cur, thumbRect, bmpPaint)
        } else {
            // Subtle music note mark while art is pending/missing
            strokePaint.shader = null
            strokePaint.color = Color.argb((110f * mediaA).roundToInt().coerceIn(0, 255), 255, 255, 255)
            strokePaint.strokeWidth = 2.6f
            strokePaint.strokeCap = Paint.Cap.ROUND
            c.drawLine(THUMB_CX + 8f, THUMB_CY - 16f, THUMB_CX + 8f, THUMB_CY + 10f, strokePaint)
            c.drawLine(THUMB_CX + 8f, THUMB_CY - 16f, THUMB_CX + 20f, THUMB_CY - 11f, strokePaint)
            fillPaint.color = Color.argb((110f * mediaA).roundToInt().coerceIn(0, 255), 255, 255, 255)
            c.drawCircle(THUMB_CX + 1f, THUMB_CY + 11f, 7.5f, fillPaint)
        }
        bmpPaint.alpha = 255
        c.restore()

        // Crisp 1.2px inner white rim
        strokePaint.shader = null
        strokePaint.color = Color.argb((28f * mediaA).roundToInt().coerceIn(0, 255), 255, 255, 255)
        strokePaint.strokeWidth = 1.2f
        c.drawPath(thumbPath, strokePaint)
        c.restore()
    }

    private fun drawBitmapCenterCrop(c: Canvas, bmp: Bitmap, dst: RectF, paint: Paint) {
        val bw = bmp.width
        val bh = bmp.height
        if (bw <= 0 || bh <= 0) return
        val side = min(bw, bh)
        val sx = (bw - side) / 2
        val sy = (bh - side) / 2
        srcRect.set(sx, sy, sx + side, sy + side)
        c.drawBitmap(bmp, srcRect, dst, paint)
    }

    private fun drawTitleAndArtist(c: Canvas, now: Long, mediaA: Float, avgLum: Float) {
        val shadowA = ((56f + avgLum * 120f).coerceAtMost(96f) * mediaA).roundToInt().coerceIn(0, 255)
        titlePaint.textSize = TITLE_SIZE
        titlePaint.typeface = Fonts.serif
        titlePaint.setShadowLayer(5f, 0f, 1.5f, Color.argb(shadowA, 0, 0, 0))

        val revealElapsed = now - wordRevealStartMs
        val wordCount = titleWords.size
        val revealEndMs = wordCount * 45L + 320L

        if (title.isNotEmpty()) {
            c.save()
            c.clipRect(TEXT_L, 18f, TEXT_R, 128f)
            if (revealElapsed < revealEndMs && wordCount > 0) {
                titlePaint.shader = if (titleMeasuredW > TEXT_MAX_W) marqueeFadeShader else null
                var cursorX = TEXT_L
                val spaceW = titlePaint.measureText(" ")
                for (i in 0 until wordCount) {
                    val w = titleWords[i]
                    val t = ((revealElapsed - i * 45L) / 320f).coerceIn(0f, 1f)
                    val inv = 1f - t
                    val ease = 1f - inv * inv * inv
                    titlePaint.alpha = (ease * mediaA * 255f).roundToInt().coerceIn(0, 255)
                    val dy = (1f - ease) * 9f
                    c.drawText(w, cursorX, TITLE_Y + dy, titlePaint)
                    cursorX += titlePaint.measureText(w) + spaceW
                }
                titlePaint.shader = null
            } else if (titleMeasuredW <= TEXT_MAX_W) {
                titlePaint.shader = null
                val t = if (wordCount > 0) (revealElapsed / 320f).coerceIn(0f, 1f) else 1f
                titlePaint.alpha = (t * mediaA * 255f).roundToInt().coerceIn(0, 255)
                c.drawText(title, TEXT_L, TITLE_Y, titlePaint)
            } else {
                // Smooth horizontal marquee (`56 uu/s`, 1.5s initial delay, 2.0s pauses, 16px edge fade)
                titlePaint.shader = marqueeFadeShader
                titlePaint.alpha = (mediaA * 255f).roundToInt().coerceIn(0, 255)
                val gap = 56f
                val cycleDist = titleMeasuredW + gap
                val speed = 56f
                val scrollDur = cycleDist / speed
                val cycleTotal = scrollDur + 2.0f
                val tSec = (now - marqueeCycleStartMs) / 1000f
                val offset = if (tSec <= 0f) 0f else {
                    val inCycle = tSec % cycleTotal
                    if (inCycle < scrollDur) inCycle * speed else 0f
                }
                c.drawText(title, TEXT_L - offset, TITLE_Y, titlePaint)
                if (offset > 0f) {
                    c.drawText(title, TEXT_L - offset + cycleDist, TITLE_Y, titlePaint)
                }
                titlePaint.shader = null
            }
            c.restore()
        }

        if (artist.isNotEmpty()) {
            artistPaint.textSize = 18f
            artistPaint.typeface = Fonts.medium
            artistPaint.color = Color.argb((178f * mediaA).roundToInt().coerceIn(0, 255), 255, 255, 255)
            artistPaint.setShadowLayer(4f, 0f, 1f, Color.argb(shadowA, 0, 0, 0))
            val shownArtist = Art.fit(artist, 18f, Fonts.medium, 0f, TEXT_MAX_W)
            c.drawText(shownArtist, TEXT_L, ARTIST_Y, artistPaint)
        }
    }

    // ------------------------------------------------------------------ ProgressDots Equalizer
    private fun updateEqSprings(now: Long, dt: Float, playingNow: Boolean) {
        val progress = if (durSec > 0) (smoothPosSec / durSec).coerceIn(0f, 1f) else 0f
        val playheadCol = progress * (EQ_COLS - 1)
        val hasSpectrum = playingNow && (now - lastSpectrumMs) < 350L
        val tSec = now / 1000f
        val steps = if (dt > 0.016f) 2 else 1
        val hDt = dt / steps

        for (cIdx in 0 until EQ_COLS) {
            val d = abs(cIdx - playheadCol)
            val env = if (d < 23f) exp(-(d / 12.5f).pow(4)) else 0f
            val target = if (playingNow && env > 0.008f) {
                val raw = if (hasSpectrum) {
                    val bA = (cIdx * 7) % 24
                    val bB = (cIdx * 13 + 5) % 24
                    max(0.08f, liveBands[bA] * 0.72f + liveBands[bB] * 0.28f)
                } else {
                    val wave = 0.42f +
                        0.28f * sin(tSec * 4.3f + cIdx * 0.42f) +
                        0.18f * cos(tSec * 7.1f - cIdx * 0.73f) +
                        0.12f * sin(tSec * 11.7f + cIdx * 1.11f)
                    wave.coerceIn(0.10f, 0.94f)
                }
                raw * env * 0.86f * MAX_EQ_ROWS
            } else 0f

            var h = eqHeight[cIdx]
            var v = eqVel[cIdx]
            repeat(steps) {
                val f = 260f * (target - h) - 20f * v
                v += f * hDt
                h = max(0f, h + v * hDt)
            }
            eqHeight[cIdx] = h
            eqVel[cIdx] = v

            if (h >= eqPeak[cIdx]) {
                eqPeak[cIdx] = h
                eqPeakVel[cIdx] = 0f
                eqPeakHoldUntil[cIdx] = now + 200L
            } else if (now >= eqPeakHoldUntil[cIdx]) {
                val pv = eqPeakVel[cIdx] + 28f * dt
                eqPeakVel[cIdx] = pv
                eqPeak[cIdx] = max(h, eqPeak[cIdx] - pv * dt)
            }
        }
    }

    private fun drawProgressDots(c: Canvas, now: Long, mediaA: Float, avgLum: Float) {
        val progress = if (durSec > 0) (smoothPosSec / durSec).coerceIn(0f, 1f) else 0f
        val playheadCol = progress * (EQ_COLS - 1)
        val unplayedA = (0.26f + avgLum * 0.65f).coerceIn(0.26f, 0.42f)

        // Update 6 alpha buckets
        for (b in 0..5) {
            val frac = b / 5f
            val a = unplayedA + (0.95f - unplayedA) * frac
            eqBucketPaints[b].alpha = (a * mediaA * 255f).roundToInt().coerceIn(0, 255)
        }

        val rippleT = if (rippleCol >= 0f) (now - rippleStartMs) / 1000f else 99f
        val rippleActive = rippleT in 0f..1.25f

        for (cIdx in 0 until EQ_COLS) {
            val x = EQ_LEFT + cIdx * COL_PITCH
            val played = cIdx <= playheadCol
            var rippleY = 0f
            if (rippleActive) {
                val distCss = abs(cIdx - rippleCol) * COL_PITCH * 0.52f
                val front = 360f * rippleT
                rippleY = -7.5f * sin(0.09f * (distCss - front)) *
                    exp(-rippleT / 0.40f) *
                    exp(-max(0f, front - distCss) * 0.012f)
            }
            val scrubMag = if (scrubbing) {
                val sd = abs(cIdx - playheadCol)
                if (sd < 5f) 1f + 0.55f * exp(-(sd / 2.2f).pow(2)) else 1f
            } else 1f

            val baseY = BASELINE_Y + rippleY
            val baseR = (if (played) 1.60f else 1.25f) * scrubMag
            val baseBucket = if (scrubbing && abs(cIdx - playheadCol) < 0.8f) 5 else if (played) 5 else 0
            c.drawCircle(x, baseY, baseR, eqBucketPaints[baseBucket])

            // Equalizer vertical dots above baseline
            val hRows = eqHeight[cIdx]
            val topRow = floor(hRows).toInt().coerceIn(0, MAX_EQ_ROWS)
            if (topRow >= 1) {
                val colDist = abs(cIdx - playheadCol)
                val envFade = if (colDist < 23f) (0.50f + 0.50f * exp(-(colDist / 12.5f).pow(4))) else 0.50f
                for (r in 1..topRow) {
                    val colFade = ((1f - (r.toFloat() / (MAX_EQ_ROWS + 1)) * 0.45f) * envFade).coerceIn(0f, 1f)
                    val bIdx = (colFade * 5.99f).toInt().coerceIn(1, 5)
                    val dotY = baseY - r * ROW_PITCH
                    c.drawCircle(x, dotY, 1.45f * scrubMag, eqBucketPaints[bIdx])
                }
            }
            // Peak-hold floating dot
            val pk = eqPeak[cIdx]
            val pkRow = pk.roundToInt()
            if (pkRow > topRow && pkRow in 1..MAX_EQ_ROWS) {
                c.drawCircle(x, baseY - pkRow * ROW_PITCH, 1.30f, eqBucketPaints[2])
            }
        }
    }

    // ------------------------------------------------------------------ Transport Row
    private fun updateMorphSprings(dt: Float, toPause: Boolean) {
        val target = if (toPause) 1f else 0f
        val k = if (toPause) 220f else 200f
        val d = if (toPause) 22f else 24f
        val steps = if (dt > 0.016f) 2 else 1
        val hDt = dt / steps
        for (i in morphPairs.indices) {
            if (morphDelayRemaining[i] > 0f) {
                morphDelayRemaining[i] = max(0f, morphDelayRemaining[i] - dt)
                continue
            }
            var p = morphPos[i]
            var v = morphVel[i]
            if (abs(p - target) < 0.001f && abs(v) < 0.005f) {
                morphPos[i] = target
                morphVel[i] = 0f
                continue
            }
            repeat(steps) {
                val f = k * (target - p) - d * v
                v += f * hDt
                p += v * hDt
            }
            morphPos[i] = p
            morphVel[i] = v
        }
    }

    private fun drawTransportRow(c: Canvas, now: Long, mediaA: Float) {
        // Left: RollingTime elapsed
        val elapsedStr = formatMmSs(floor(smoothPosSec).toInt().coerceAtLeast(0))
        drawRollingTime(c, elapsedStr, PAD_X, TRANSPORT_CY, now, mediaA)

        // Right: Total duration
        val durStr = formatMmSs(durSec)
        timePaint.textSize = 21f
        timePaint.typeface = Fonts.monoMedium
        timePaint.textAlign = Paint.Align.RIGHT
        timePaint.color = Color.argb((192f * mediaA).roundToInt().coerceIn(0, 255), 255, 255, 255)
        timePaint.setShadowLayer(3f, 0f, 1f, Color.argb((72f * mediaA).roundToInt().coerceIn(0, 255), 0, 0, 0))
        val durBaseY = TRANSPORT_CY - (timePaint.ascent() + timePaint.descent()) * 0.5f
        c.drawText(durStr, TEXT_R, durBaseY, timePaint)

        // Prev SkipDotButton (16x16)
        drawSkipButton(c, PREV_CX, TRANSPORT_CY, prevBarX, prevBarY, prevTriX, prevTriY, -1f, prevClickMs, now, mediaA)

        // Center PlayPauseMorph (72x72 raised squircle + 20x20 dot morph)
        drawPlayPauseMorph(c, mediaA)

        // Next SkipDotButton (16x16)
        drawSkipButton(c, NEXT_CX, TRANSPORT_CY, nextBarX, nextBarY, nextTriX, nextTriY, 1f, nextClickMs, now, mediaA)
    }

    private fun drawRollingTime(c: Canvas, str: String, x: Float, cy: Float, now: Long, mediaA: Float) {
        if (rollCurStr.isEmpty() || rollCurStr.length != str.length || scrubbing) {
            rollCurStr = str
            for (i in str.indices) {
                rollOldChar[i] = str[i]
                rollStartMs[i] = 0L
            }
        } else if (str != rollCurStr) {
            for (i in str.indices) {
                if (i < 8 && str[i] != rollCurStr[i]) {
                    rollOldChar[i] = rollCurStr[i]
                    rollStartMs[i] = now
                }
            }
            rollCurStr = str
        }

        timePaint.textSize = 21f
        timePaint.typeface = Fonts.monoMedium
        timePaint.textAlign = Paint.Align.LEFT
        timePaint.setShadowLayer(3f, 0f, 1f, Color.argb((72f * mediaA).roundToInt().coerceIn(0, 255), 0, 0, 0))
        val charW = timePaint.measureText("0")
        val baseY = cy - (timePaint.ascent() + timePaint.descent()) * 0.5f

        var curX = x
        for (i in str.indices) {
            val ch = str[i]
            val start = if (i < 8) rollStartMs[i] else 0L
            if (start > 0L && now - start < ROLL_DIGIT_MS.toLong()) {
                val t = ((now - start) / ROLL_DIGIT_MS).coerceIn(0f, 1f)
                val inv = 1f - t
                val ease = 1f - inv * inv * inv
                c.save()
                c.clipRect(curX - 1f, cy - 13f, curX + charW + 1f, cy + 13f)
                timePaint.color = Color.argb(((1f - ease) * 194f * mediaA).roundToInt().coerceIn(0, 255), 255, 255, 255)
                c.drawText(rollOldChar[i].toString(), curX, baseY - 11f * ease, timePaint)
                timePaint.color = Color.argb((ease * 194f * mediaA).roundToInt().coerceIn(0, 255), 255, 255, 255)
                c.drawText(ch.toString(), curX, baseY + 11f * (1f - ease), timePaint)
                c.restore()
            } else {
                timePaint.color = Color.argb((194f * mediaA).roundToInt().coerceIn(0, 255), 255, 255, 255)
                c.drawText(ch.toString(), curX, baseY, timePaint)
            }
            curX += if (ch == ':') timePaint.measureText(":") else charW
        }
    }

    private fun drawSkipButton(
        c: Canvas, cx: Float, cy: Float,
        barX: FloatArray, barY: FloatArray,
        triX: FloatArray, triY: FloatArray,
        dir: Float, clickMs: Long, now: Long, mediaA: Float
    ) {
        val elapsed = if (clickMs > 0L) (now - clickMs) / SKIP_ANIM_MS else 2f
        val p = if (elapsed in 0f..1f) sin(PI.toFloat() * elapsed) else 0f
        val slide = dir * 6f * p
        val barAlpha = (218f * mediaA).roundToInt().coerceIn(0, 255)
        val triAlpha = ((1f - 0.70f * p) * 218f * mediaA).roundToInt().coerceIn(0, 255)

        val pitch = 3.20f
        val dotR = 0.96f
        val ox = cx - 4.5f * pitch
        val oy = cy - 4.5f * pitch

        dotPaint.color = Color.argb(barAlpha, 255, 255, 255)
        for (i in barX.indices) {
            c.drawCircle(ox + barX[i] * pitch, oy + barY[i] * pitch, dotR, dotPaint)
        }
        dotPaint.color = Color.argb(triAlpha, 255, 255, 255)
        for (i in triX.indices) {
            c.drawCircle(ox + triX[i] * pitch + slide, oy + triY[i] * pitch, dotR, dotPaint)
        }
    }

    private fun drawPlayPauseMorph(c: Canvas, mediaA: Float) {
        c.save()
        if (abs(playScale - 1f) > 0.001f) {
            c.translate(PLAY_CX, TRANSPORT_CY)
            c.scale(playScale, playScale)
            c.translate(-PLAY_CX, -TRANSPORT_CY)
        }

        // Soft drop shadow
        fillPaint.shader = null
        fillPaint.color = Color.argb((110f * mediaA).roundToInt().coerceIn(0, 255), 0, 0, 0)
        c.save()
        c.translate(0f, 5f)
        c.drawPath(playPath, fillPaint)
        c.restore()

        // Base #121214 squircle body + top-lit bezel gradient
        fillPaint.color = Color.argb((255f * mediaA).roundToInt().coerceIn(0, 255), 18, 18, 20)
        c.drawPath(playPath, fillPaint)
        fillPaint.shader = playBezelFill
        fillPaint.alpha = (mediaA * 255f).roundToInt().coerceIn(0, 255)
        c.drawPath(playPath, fillPaint)
        fillPaint.shader = null
        fillPaint.alpha = 255

        // Specular top edge stroke
        strokePaint.shader = playBezelRim
        strokePaint.strokeWidth = 1.3f
        strokePaint.alpha = (mediaA * 255f).roundToInt().coerceIn(0, 255)
        c.drawPath(playInnerPath, strokePaint)
        strokePaint.shader = null
        strokePaint.alpha = 255

        // 11x11 crisp dot-matrix Play <-> Pause particle morph
        val pitch = 2.95f
        val dotR = 0.96f
        val ox = PLAY_CX - 5.5f * pitch
        val oy = TRANSPORT_CY - 5.5f * pitch

        for (i in morphPairs.indices) {
            val mp = morphPairs[i]
            val p = morphPos[i]
            val pc = p.coerceIn(0f, 1f)
            val arc = 1.8f * pitch * sin(PI.toFloat() * pc)
            val gx = mp.ax + (mp.bx - mp.ax) * p + mp.perpX * arc
            val gy = mp.ay + (mp.by - mp.ay) * p + mp.perpY * arc
            val visA = when {
                mp.playOnly -> (1f - pc)
                mp.pauseOnly -> pc
                else -> 1f
            }
            if (visA <= 0.02f) continue
            val bayerShade = 0.72f + 0.28f * (BAYER_8[((gy.roundToInt() and 7) * 8) + (gx.roundToInt() and 7)] / 63f)
            dotPaint.color = Color.argb((246f * visA * bayerShade * mediaA).roundToInt().coerceIn(0, 255), 255, 255, 255)
            c.drawCircle(ox + (gx + 0.5f) * pitch, oy + (gy + 0.5f) * pitch, dotR, dotPaint)
        }

        c.restore()
    }

    // ------------------------------------------------------------------ Idle 6-Section Grid (CPU Temp, GPU Temp, Weather / Screen Off, Touch Lock, Mixer)
    private fun weatherIconForCode(code: Int?): Int {
        if (code == null) return Icons.WEATHER_CLOUD
        return when (code) {
            113 -> Icons.WEATHER_SUN
            116 -> Icons.WEATHER_PARTLY
            119, 122 -> Icons.WEATHER_CLOUD
            143, 248, 260 -> Icons.WEATHER_FOG
            200, 386, 389, 392, 395 -> Icons.WEATHER_STORM
            179, 182, 185, 227, 230, 323, 326, 329, 332, 335, 338, 368, 371, 374, 377 -> Icons.WEATHER_SNOW
            else -> if (code >= 176) Icons.WEATHER_RAIN else Icons.WEATHER_CLOUD
        }
    }

    private fun shortWeatherLabel(desc: String?): String {
        val raw = desc?.trim().orEmpty()
        if (raw.isEmpty()) return "WEATHER"
        val up = raw.uppercase(Locale.US)
        return when {
            up.contains("THUNDER") || up.contains("STORM") -> "STORM"
            up.contains("RAIN") || up.contains("DRIZZLE") || up.contains("SHOWER") -> "RAIN"
            up.contains("SNOW") || up.contains("SLEET") -> "SNOW"
            up.contains("MIST") || up.contains("FOG") || up.contains("HAZE") -> "MIST"
            up.contains("PARTLY") -> "PARTLY"
            up.contains("OVERCAST") -> "OVERCAST"
            up.contains("CLOUD") -> "CLOUDY"
            up.contains("CLEAR") || up.contains("SUN") -> "CLEAR"
            else -> up.substringBefore(' ').take(8)
        }
    }

    private fun drawIdleGrid(c: Canvas, alpha: Float, mixerOpen: Boolean, activeMixerCount: Int) {
        val cornerSmooth = 0.6f

        // 3 vertical buttons in left non-overlay zone: 0=Screen Off (Moon), 1=Touch Lock (Hand), 2=Per-App Audio Mixer
        for (col in 0..2) {
            getIdleBtnRectInCard(col, scratchRect)
            buildSquirclePath(idleCellPath, scratchRect.left, scratchRect.top, scratchRect.right, scratchRect.bottom, IDLE_RAD, cornerSmooth)
            val active = when (col) {
                0 -> AppState.screenOff
                1 -> AppState.touchLock
                else -> mixerOpen
            }
            fillPaint.shader = null
            fillPaint.color = if (active) {
                Color.argb((246f * alpha).roundToInt().coerceIn(0, 255), 246, 244, 245)
            } else {
                Color.argb((215f * alpha).roundToInt().coerceIn(0, 255), 40, 18, 23)
            }
            c.drawPath(idleCellPath, fillPaint)
            strokePaint.shader = null
            strokePaint.color = if (active) {
                Color.argb((148f * alpha).roundToInt().coerceIn(0, 255), 255, 255, 255)
            } else {
                Color.argb((54f * alpha).roundToInt().coerceIn(0, 255), 255, 255, 255)
            }
            strokePaint.strokeWidth = 1.2f
            c.drawPath(idleCellPath, strokePaint)

            val iconId = when (col) {
                0 -> Icons.MOON
                1 -> Icons.HAND
                else -> Icons.MIXER
            }
            val iconCol = if (active) {
                Color.argb((255f * alpha).roundToInt().coerceIn(0, 255), 35, 16, 21)
            } else {
                Color.argb((242f * alpha).roundToInt().coerceIn(0, 255), 242, 234, 235)
            }
            Icons.draw(c, iconId, scratchRect.centerX(), scratchRect.centerY(), 36f, iconCol, 2.0f)

            if (col == 2 && activeMixerCount > 0) {
                // Subtle live-source counter badge in top-right corner of the Mixer button
                val badgeCx = scratchRect.right - 20f
                val badgeCy = scratchRect.top + 20f
                fillPaint.color = if (active) {
                    Color.argb((235f * alpha).roundToInt().coerceIn(0, 255), 35, 16, 21)
                } else {
                    Color.argb((58f * alpha).roundToInt().coerceIn(0, 255), 255, 255, 255)
                }
                c.drawCircle(badgeCx, badgeCy, 10.5f, fillPaint)
                Art.textC(
                    c, activeMixerCount.toString(),
                    badgeCx, badgeCy, 10.5f,
                    Color.argb((246f * alpha).roundToInt().coerceIn(0, 255), 255, 255, 255),
                    Fonts.monoMedium, android.graphics.Paint.Align.CENTER
                )
            }
        }
    }

    private fun formatMmSs(sec: Int): String {
        val s = sec.coerceAtLeast(0)
        return String.format(Locale.US, "%d:%02d", s / 60, s % 60)
    }

    // ------------------------------------------------------------------ AGSL Shader (API 33+)
    @TargetApi(33)
    private class AgslDither private constructor(private val shader: RuntimeShader) {
        private val dummyBmp = Bitmap.createBitmap(1, 1, Bitmap.Config.ARGB_8888).apply { eraseColor(0) }
        private val dummyShader = BitmapShader(dummyBmp, Shader.TileMode.CLAMP, Shader.TileMode.CLAMP)
        private var boundPrevBmp: Bitmap? = null
        private var boundCurBmp: Bitmap? = null
        private var prevShader: BitmapShader = dummyShader
        private var curShader: BitmapShader = dummyShader
        private var prevW = 1f
        private var prevH = 1f
        private var curW = 1f
        private var curH = 1f

        init {
            shader.setInputShader("u_prevTex", dummyShader)
            shader.setInputShader("u_tex", dummyShader)
        }

        fun clearTextures() {
            boundPrevBmp = null
            boundCurBmp = null
            prevShader = dummyShader
            curShader = dummyShader
            prevW = 1f; prevH = 1f
            curW = 1f; curH = 1f
            shader.setInputShader("u_prevTex", dummyShader)
            shader.setInputShader("u_tex", dummyShader)
        }

        fun setTextures(prevBmp: Bitmap?, curBmp: Bitmap?, hasOld: Boolean, hasNew: Boolean) {
            if (!hasOld || prevBmp == null || prevBmp.isRecycled) {
                if (boundPrevBmp != null) {
                    boundPrevBmp = null
                    prevShader = dummyShader
                    prevW = 1f; prevH = 1f
                    shader.setInputShader("u_prevTex", dummyShader)
                }
            } else if (prevBmp !== boundPrevBmp) {
                boundPrevBmp = prevBmp
                prevShader = BitmapShader(prevBmp, Shader.TileMode.CLAMP, Shader.TileMode.CLAMP).apply {
                    filterMode = BitmapShader.FILTER_MODE_LINEAR
                }
                prevW = prevBmp.width.toFloat().coerceAtLeast(1f)
                prevH = prevBmp.height.toFloat().coerceAtLeast(1f)
                shader.setInputShader("u_prevTex", prevShader)
            }

            if (!hasNew || curBmp == null || curBmp.isRecycled) {
                if (boundCurBmp != null) {
                    boundCurBmp = null
                    curShader = dummyShader
                    curW = 1f; curH = 1f
                    shader.setInputShader("u_tex", dummyShader)
                }
            } else if (curBmp !== boundCurBmp) {
                boundCurBmp = curBmp
                curShader = BitmapShader(curBmp, Shader.TileMode.CLAMP, Shader.TileMode.CLAMP).apply {
                    filterMode = BitmapShader.FILTER_MODE_LINEAR
                }
                curW = curBmp.width.toFloat().coerceAtLeast(1f)
                curH = curBmp.height.toFloat().coerceAtLeast(1f)
                shader.setInputShader("u_tex", curShader)
            }
        }

        fun draw(
            c: Canvas, paint: Paint,
            cardW: Float, cardH: Float,
            thumbCx: Float, thumbCy: Float,
            shockCx: Float, shockCy: Float,
            cell: Float,
            dissolve: Float,
            hasOld: Boolean, hasNew: Boolean,
            bias: Float,
            shockProgress: Float, shockWidth: Float,
            maxAlpha: Float, alphaScale: Float
        ) {
            shader.setFloatUniform("u_cardSize", cardW, cardH)
            shader.setFloatUniform("u_texSize", curW, curH)
            shader.setFloatUniform("u_prevTexSize", prevW, prevH)
            shader.setFloatUniform("u_thumbCenter", thumbCx, thumbCy)
            shader.setFloatUniform("u_shockCenter", shockCx, shockCy)
            shader.setFloatUniform("u_cell", cell)
            shader.setFloatUniform("u_dissolve", dissolve)
            shader.setFloatUniform("u_hasOld", if (hasOld && boundPrevBmp != null) 1f else 0f)
            shader.setFloatUniform("u_hasNew", if (hasNew && boundCurBmp != null) 1f else 0f)
            shader.setFloatUniform("u_bias", bias)
            shader.setFloatUniform("u_shockProgress", shockProgress)
            shader.setFloatUniform("u_shockWidth", shockWidth)
            shader.setFloatUniform("u_maxAlpha", maxAlpha)
            shader.setFloatUniform("u_alphaScale", alphaScale)
            paint.shader = shader
            c.drawRect(0f, 0f, cardW, cardH, paint)
            paint.shader = null
        }

        companion object {
            private const val DITHER_AGSL = """
                uniform shader u_tex;
                uniform shader u_prevTex;
                uniform float2 u_cardSize;
                uniform float2 u_texSize;
                uniform float2 u_prevTexSize;
                uniform float2 u_thumbCenter;
                uniform float2 u_shockCenter;
                uniform float u_cell;
                uniform float u_dissolve;
                uniform float u_hasOld;
                uniform float u_hasNew;
                uniform float u_bias;
                uniform float u_shockProgress;
                uniform float u_shockWidth;
                uniform float u_maxAlpha;
                uniform float u_alphaScale;

                float bayer8(float2 cell) {
                    float x = mod(floor(cell.x), 8.0);
                    float y = mod(floor(cell.y), 8.0);
                    float x2 = floor(x * 0.25);
                    float y2 = floor(y * 0.25);
                    float x1 = floor(mod(x, 4.0) * 0.5);
                    float y1 = floor(mod(y, 4.0) * 0.5);
                    float x0 = mod(x, 2.0);
                    float y0 = mod(y, 2.0);
                    float b0 = 2.0 * abs(x0 - y0) + y0;
                    float b1 = 2.0 * abs(x1 - y1) + y1;
                    float b2 = 2.0 * abs(x2 - y2) + y2;
                    return (b0 * 16.0 + b1 * 4.0 + b2) / 64.0;
                }

                float2 coverUv(float2 uv, float cardAspect, float texAspect) {
                    if (cardAspect > texAspect) {
                        return float2(uv.x, uv.y * (texAspect / cardAspect));
                    } else {
                        float s = cardAspect / max(texAspect, 0.001);
                        return float2(0.5 + (uv.x - 0.5) * s, uv.y);
                    }
                }

                float hash12(float2 p) {
                    float3 p3 = fract(float3(p.xyx) * 0.1031);
                    p3 += dot(p3, p3.yzx + 33.33);
                    return fract((p3.x + p3.y) * p3.z);
                }

                float sampleLum(float3 rgb) {
                    float l = pow(max(dot(rgb, float3(0.2126, 0.7152, 0.0722)), 0.0001), 0.9);
                    return clamp((l - 0.5) * 1.25 + 0.5, 0.0, 1.0);
                }

                half4 main(float2 coord) {
                    float2 cellId = floor(coord / u_cell);
                    float2 cellCenter = (cellId + 0.5) * u_cell;
                    float2 norm = clamp(cellCenter / max(u_cardSize, float2(1.0)), 0.0, 1.0);

                    float vMask = 0.0;
                    if (norm.y <= 0.30) {
                        vMask = mix(1.0, 0.85, norm.y / 0.30);
                    } else if (norm.y <= 0.55) {
                        vMask = mix(0.85, 0.25, (norm.y - 0.30) / 0.25);
                    } else if (norm.y <= 0.70) {
                        vMask = mix(0.25, 0.0, (norm.y - 0.55) / 0.15);
                    }
                    if (vMask <= 0.001) return half4(0.0);

                    float cardAspect = u_cardSize.x / max(u_cardSize.y, 1.0);
                    float bayer = bayer8(cellId);

                    float3 oldRgb = float3(0.0);
                    float oldL = 0.0;
                    if (u_hasOld > 0.5) {
                        float2 oldUv = coverUv(norm, cardAspect, u_prevTexSize.x / max(u_prevTexSize.y, 1.0));
                        oldRgb = u_prevTex.eval(clamp(oldUv, 0.004, 0.996) * u_prevTexSize).rgb;
                        oldL = sampleLum(oldRgb);
                    } else {
                        float n = hash12(cellId + 17.3);
                        oldRgb = float3(0.65 + 0.35 * n);
                        oldL = 0.18 + 0.22 * n;
                    }

                    float3 newRgb = float3(0.0);
                    float newL = 0.0;
                    if (u_hasNew > 0.5) {
                        float2 newUv = coverUv(norm, cardAspect, u_texSize.x / max(u_texSize.y, 1.0));
                        newRgb = u_tex.eval(clamp(newUv, 0.004, 0.996) * u_texSize).rgb;
                        newL = sampleLum(newRgb);
                    } else {
                        float n = hash12(cellId + 41.7);
                        newRgb = float3(0.65 + 0.35 * n);
                        newL = 0.18 + 0.22 * n;
                    }

                    float diag = length(u_cardSize);
                    float radial = length(cellCenter - u_thumbCenter) / max(diag, 1.0);
                    float threshold = 0.70 * clamp(radial * 1.15, 0.0, 1.0) + 0.30 * bayer;
                    float mixFactor = (u_dissolve >= 0.999) ? 1.0 : smoothstep(threshold - 0.08, threshold + 0.08, u_dissolve);

                    float3 artRgb = mix(oldRgb, newRgb, mixFactor);
                    float L = mix(oldL, newL, mixFactor);

                    float shockBias = 0.0;
                    if (u_shockProgress >= 0.0 && u_shockProgress < 1.0) {
                        float shockDist = length(cellCenter - u_shockCenter);
                        float shockR = u_shockProgress * diag * 0.95;
                        float d = (shockDist - shockR) / max(u_shockWidth, 1.0);
                        float ring = exp(-d * d);
                        shockBias = 0.50 * ring * (1.0 - u_shockProgress);
                    }

                    float radius = 0.46 * u_cell * smoothstep(-0.08, 0.08, L + u_bias + shockBias - bayer);
                    float dist = length(coord - cellCenter);
                    float circle = 1.0 - smoothstep(max(0.0, radius - 0.75), radius + 0.75, dist);

                    float rawGray = dot(artRgb, float3(0.2126, 0.7152, 0.0722));
                    float3 dotColor = clamp(mix(float3(rawGray), artRgb, 1.28), 0.0, 1.0);

                    float artWeight = mix(u_hasOld, u_hasNew, mixFactor);
                    float maxA = mix(0.16, u_maxAlpha, artWeight);
                    float alpha = circle * vMask * maxA * u_alphaScale;
                    return half4(dotColor * alpha, alpha);
                }
            """

            fun tryCreate(): AgslDither? {
                return try {
                    AgslDither(RuntimeShader(DITHER_AGSL))
                } catch (_: Throwable) {
                    null
                }
            }
        }
    }
}
