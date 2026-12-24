package dev.limitless.app.stream

import android.media.MediaCodec
import android.media.MediaFormat
import android.os.Handler
import android.os.HandlerThread
import android.util.Log
import android.view.Surface
import dev.limitless.app.core.AppState
import dev.limitless.app.core.Proto
import dev.limitless.app.core.StreamStats
import java.util.ArrayDeque

/**
 * Hardware decoder: MediaCodec (OMX.qcom.video.decoder.hevc / avc — the Qualcomm hardware codecs
 * exposed by this HyperOS build) in async mode rendering directly to the SurfaceView surface.
 *
 * Backpressure: the video socket reader thread blocks when the pending queue is full, which closes
 * the TCP window and throttles the host instead of dropping compressed reference frames.
 * Frame buffers are pooled by the video server and recycled as soon as they are copied into a
 * MediaCodec input buffer (only captureUs is kept per seq), avoiding per-frame allocations/GC.
 */
class VideoDecoder(
    private val stats: StreamStats,
    private val onNeedIdr: (Int) -> Unit
) {
    class Frame(
        val seq: Long,
        val captureUs: Long,
        val flags: Int,
        val width: Int,
        val height: Int,
        val codec: Int,
        val data: ByteArray,
        val size: Int = data.size,
        val recycle: ((ByteArray) -> Unit)? = null
    )

    @Suppress("PLATFORM_CLASS_MAPPED_TO_KOTLIN")
    private val lock = java.lang.Object()
    private val thread = HandlerThread("LimitlessDecoder", android.os.Process.THREAD_PRIORITY_URGENT_DISPLAY).apply { start() }
    private val handler = Handler(thread.looper)
    private var codec: MediaCodec? = null
    private var codecHdr10: Boolean = false
    private var inputIdx: Int = -1
    private var configData: ByteArray? = null
    private var configDirty: Boolean = false
    private val pending = ArrayDeque<Frame>()
    private var inFlight = 0 // frames submitted to codec but not yet released to the display
    // Primitive rings (seq/presentation order is FIFO): no per-frame OutBuf/Long boxing/HashMap churn.
    private val captureRing = LongArray(64)
    private val captureSeq = LongArray(64) { Long.MIN_VALUE }
    private val queueTimeRing = LongArray(64)
    private val queueSeq = LongArray(64) { Long.MIN_VALUE }
    private val outIndexRing = IntArray(64)
    private val outSeqRing = LongArray(64)
    private var outHead = 0
    private var outCount = 0
    @Volatile private var stopped = false
    private var pendingReset = false // set from codec callbacks; applied on the video thread to avoid callback-thread deadlocks
    private val pumpRunnable = Runnable { synchronized(lock) { pumpLocked() } }

    private fun releaseFrame(f: Frame) {
        try {
            f.recycle?.invoke(f.data)
        } catch (_: Throwable) {
        }
    }

    private val callback = object : MediaCodec.Callback() {
        override fun onInputBufferAvailable(mc: MediaCodec, index: Int) {
            synchronized(lock) {
                if (codec !== mc) return
                inputIdx = index
                pumpLocked()
            }
        }

        override fun onOutputBufferAvailable(mc: MediaCodec, index: Int, info: MediaCodec.BufferInfo) {
            synchronized(lock) {
                if (codec !== mc) return
                // Hold decoded buffers here and release exactly one per display vsync from the renderer
                // (releaseNextFrame). That keeps SurfaceTexture single-frame in flight, in sequence, at
                // the panel cadence with no async drops/reordering.
                stats.decoded = stats.decoded + 1
                if (outCount >= 64) {
                    // Should never happen with small credit/in-flight caps; keep codec healthy if it does.
                    try { mc.releaseOutputBuffer(index, false) } catch (_: Throwable) {}
                } else {
                    val slot = (outHead + outCount) and 63
                    outIndexRing[slot] = index
                    outSeqRing[slot] = info.presentationTimeUs
                    outCount++
                    lock.notifyAll()
                }
            }
        }

        override fun onError(mc: MediaCodec, e: MediaCodec.CodecException) {
            Log.e(TAG, "codec error: $e")
            synchronized(lock) {
                if (codec === mc) {
                    stats.lastError = e.toString()
                    pendingReset = true
                    stats.awaitKey = true
                    recyclePendingLocked()
                    stats.resets = stats.resets + 1
                    lock.notifyAll()
                }
            }
            onNeedIdr(2)
        }

        override fun onOutputFormatChanged(mc: MediaCodec, format: MediaFormat) {
            Log.i(TAG, "output format: $format")
            try {
                val w = format.getInteger(MediaFormat.KEY_WIDTH)
                val h = format.getInteger(MediaFormat.KEY_HEIGHT)
                if (w > 0 && h > 0) {
                    stats.width = w
                    stats.height = h
                }
            } catch (_: Throwable) {
            }
        }
    }

    /** Called from the video socket thread. Blocks (backpressure) when the decoder falls behind. */
    fun submit(frame: Frame) {
        synchronized(lock) {
            if (stopped) {
                releaseFrame(frame)
                return
            }
            if (pendingReset) {
                // codec failed in a callback thread: release it here on the video thread before re-initializing
                pendingReset = false
                releaseCodecLocked()
                configDirty = configData != null
                stats.awaitKey = true
            }
            stats.lastSeq = frame.seq
            val isHdr = (frame.flags and Proto.FLAG_HDR10) != 0 && frame.codec != 2
            if (codec != null && isHdr != codecHdr10) {
                Log.i(TAG, "HDR mode changed $codecHdr10 -> $isHdr; resetting decoder")
                releaseCodecLocked()
                recyclePendingLocked()
                configDirty = configData != null
                stats.awaitKey = true
            }
            if (codec == null) {
                if (!initCodecLocked(frame, isHdr)) {
                    releaseFrame(frame)
                    return
                }
            }
            if ((frame.flags and Proto.FLAG_CONFIG) != 0) {
                configData = frame.data.copyOf(frame.size)
                configDirty = true
                stats.bytesInWindow += frame.size.toLong()
                releaseFrame(frame)
                pumpLocked()
                return
            }
            stats.bytesInWindow += frame.size.toLong()
            var waitedMs = 0L
            while (pending.size >= QUEUE_CAP && !stopped && codec != null && waitedMs < 400) {
                val t0 = AppState.nowUs()
                lock.wait(2)
                waitedMs += (AppState.nowUs() - t0) / 1000
            }
            if (stopped || codec == null) {
                releaseFrame(frame)
                return
            }
            if (pending.size >= QUEUE_CAP) {
                // Real stall (> 400 ms without an input buffer): bounded recovery, request a fresh IDR.
                Log.w(TAG, "decoder stall: pending=${pending.size} resets=${stats.resets + 1} seq=${frame.seq}")
                stats.dropped = stats.dropped + pending.size + 1
                recyclePendingLocked()
                failLocked()
                stats.resets = stats.resets + 1
                releaseFrame(frame)
                onNeedIdr(1)
                return
            }
            pending.addLast(frame)
            pumpLocked()
            stats.queueDepth = pending.size
        }
    }

    private fun initCodecLocked(frame: Frame, isHdr: Boolean): Boolean {
        if (isHdr != AppState.hdrModeActive) {
            AppState.onHdrModeChange?.invoke(isHdr)
        }
        val nativeSurface = isHdr || AppState.testDirectSdr
        val deadline = AppState.nowUs() + 250_000L
        var targetSurface: Surface?
        do {
            targetSurface = if (nativeSurface) AppState.hdrSurface else AppState.surface
            if (targetSurface?.isValid == true) break
            if (stopped || AppState.nowUs() >= deadline) {
                Log.w(TAG, "Video surface not ready; awaiting IDR")
                onNeedIdr(1)
                return false
            }
            try { lock.wait(8) } catch (_: InterruptedException) { return false }
        } while (true)
        val mime = if (frame.codec == 2) "video/avc" else "video/hevc"
        // Hardware decoder entry points exposed by this HyperOS build (c2.qti.* names fail to initialize here).
        val preferred = if (frame.codec == 2) "OMX.qcom.video.decoder.avc" else "OMX.qcom.video.decoder.hevc"
        val c: MediaCodec = try {
            MediaCodec.createByCodecName(preferred)
        } catch (t: Throwable) {
            Log.w(TAG, "createByCodecName($preferred) failed: $t")
            try {
                MediaCodec.createDecoderByType(mime)
            } catch (t2: Throwable) {
                stats.lastError = "decoder create failed: $t2"
                return false
            }
        }
        val fmt = MediaFormat.createVideoFormat(mime, frame.width, frame.height)
        var ll = false
        try {
            fmt.setInteger(MediaFormat.KEY_LOW_LATENCY, 1)
            ll = true
            fmt.setInteger(MediaFormat.KEY_PRIORITY, 0)
            fmt.setInteger(MediaFormat.KEY_OPERATING_RATE, Int.MAX_VALUE)
            if (isHdr) {
                fmt.setInteger(MediaFormat.KEY_COLOR_STANDARD, MediaFormat.COLOR_STANDARD_BT2020)
                fmt.setInteger(MediaFormat.KEY_COLOR_TRANSFER, MediaFormat.COLOR_TRANSFER_ST2084)
                fmt.setInteger(MediaFormat.KEY_COLOR_RANGE, MediaFormat.COLOR_RANGE_LIMITED)
            }
        } catch (t: Throwable) {
            Log.w(TAG, "format keys: $t")
        }
        try {
            c.setCallback(callback, handler)
            c.configure(fmt, targetSurface, null, 0)
            c.start()
        } catch (t: Throwable) {
            Log.e(TAG, "configure/start failed: $t")
            stats.lastError = "decoder configure: $t"
            try {
                c.release()
            } catch (_: Throwable) {
            }
            return false
        }
        codec = c
        codecHdr10 = isHdr
        inputIdx = -1
        configDirty = configData != null
        stats.codecName = c.name
        stats.width = frame.width
        stats.height = frame.height
        stats.awaitKey = true
        stats.lastError = null
        Log.i(TAG, "decoder started ${c.name} ${frame.width}x${frame.height} mime=$mime hdr10=$isHdr nativeSurface=$nativeSurface lowLatency=$ll")
        return true
    }

    private fun pumpLocked() {
        if (pendingReset) return
        val c = codec ?: return
        if (inputIdx < 0) return
        if (configDirty) {
            val data = configData ?: return
            val idx = inputIdx
            inputIdx = -1
            try {
                val buf = c.getInputBuffer(idx)
                if (buf == null) {
                    inputIdx = idx
                    return
                }
                buf.clear()
                buf.put(data)
                c.queueInputBuffer(idx, 0, data.size, 0L, MediaCodec.BUFFER_FLAG_CODEC_CONFIG)
                configDirty = false
            } catch (t: Throwable) {
                Log.w(TAG, "queue config: $t")
                stats.lastError = "queue config: $t"
                deferResetLocked()
            }
            return
        }
        while (pending.isNotEmpty()) {
            if (inFlight >= MAX_IN_FLIGHT) break // small lookahead: low latency + jitter absorption
            val f = pending.first()
            if (stats.awaitKey && (f.flags and Proto.FLAG_KEY) == 0) {
                pending.removeFirst()
                releaseFrame(f)
                stats.dropped = stats.dropped + 1
                continue
            }
            pending.removeFirst()
            val idx = inputIdx
            inputIdx = -1
            try {
                val buf = c.getInputBuffer(idx)
                if (buf == null) {
                    pending.addFirst(f)
                    inputIdx = idx
                    return
                }
                buf.clear()
                buf.put(f.data, 0, f.size)
                val flags = if ((f.flags and Proto.FLAG_KEY) != 0) MediaCodec.BUFFER_FLAG_KEY_FRAME else 0
                val now = AppState.nowUs()
                if (stats.awaitKey) stats.awaitKey = false
                c.queueInputBuffer(idx, 0, f.size, f.seq, flags)
                inFlight++
                val slot = (f.seq and 63L).toInt()
                captureRing[slot] = f.captureUs
                captureSeq[slot] = f.seq
                queueTimeRing[slot] = now
                queueSeq[slot] = f.seq
                releaseFrame(f)
                synchronized(lock) { lock.notifyAll() }
            } catch (t: Throwable) {
                Log.w(TAG, "queue frame: $t")
                releaseFrame(f)
                stats.lastError = "queue frame: $t"
                deferResetLocked()
            }
            break
        }
        stats.queueDepth = pending.size
        synchronized(lock) { lock.notifyAll() }
    }

    private fun recyclePendingLocked() {
        while (pending.isNotEmpty()) releaseFrame(pending.removeFirst())
    }

    /** Marks the codec for reset; the actual release/stop happens on the video thread (submit). */
    private fun deferResetLocked() {
        Log.w(TAG, "codec reset deferred: pending=${pending.size} inputIdx=$inputIdx configDirty=$configDirty")
        pendingReset = true
        stats.awaitKey = true
        recyclePendingLocked()
        stats.resets = stats.resets + 1
        synchronized(lock) { lock.notifyAll() }
        onNeedIdr(2)
    }

    /** Releases the codec, keeps config for re-init, drops pending frames (caller accounts dropped). Video thread only. */
    private fun failLocked() {
        pendingReset = false
        releaseCodecLocked()
        stats.awaitKey = true
        configDirty = configData != null
        recyclePendingLocked()
        synchronized(lock) { lock.notifyAll() }
    }

    private fun releaseCodecLocked() {
        val c = codec
        codec = null
        inputIdx = -1
        outHead = 0
        outCount = 0
        inFlight = 0
        captureSeq.fill(Long.MIN_VALUE)
        queueSeq.fill(Long.MIN_VALUE)
        if (c != null) {
            try {
                c.stop()
            } catch (_: Throwable) {
            }
            try {
                c.release()
            } catch (_: Throwable) {
            }
        }
    }

    /** Release the latest decoded frame to the SurfaceTexture, draining any stale queued frames. Called once per display vsync. */
    fun releaseNextFrame(): Boolean {
        val mc: MediaCodec
        val obIndex: Int
        val obSeq: Long
        var needPump = false
        synchronized(lock) {
            if (stopped || pendingReset) return false
            mc = codec ?: return false
            if (outCount <= 0) return false
            obIndex = outIndexRing[outHead]
            obSeq = outSeqRing[outHead]
            outHead = (outHead + 1) and 63
            outCount--
            inFlight = (inFlight - 1).coerceAtLeast(0)
            needPump = pending.isNotEmpty() && inFlight < MAX_IN_FLIGHT && !pendingReset
        }
        try {
            mc.releaseOutputBuffer(obIndex, true)
        } catch (t: Throwable) {
            Log.w(TAG, "releaseOutputBuffer: $t")
            if (needPump) handler.post(pumpRunnable)
            return false
        }
        if (needPump) handler.post(pumpRunnable)
        val nowDev = AppState.nowUs()
        stats.presented = stats.presented + 1
        stats.lastPresentedUs = nowDev
        val seq = obSeq
        stats.renderedSeq = seq
        val slot = (seq and 63L).toInt()
        if (queueSeq[slot] == seq) {
            val q = queueTimeRing[slot]
            queueSeq[slot] = Long.MIN_VALUE
            val d = nowDev - q
            if (d in 0..5_000_000) {
                stats.decodeAvgUs = if (stats.decodeAvgUs == 0L) d else (stats.decodeAvgUs * 15 + d) / 16
            }
        }
        if (captureSeq[slot] == seq) {
            val captureUs = captureRing[slot]
            captureSeq[slot] = Long.MIN_VALUE
            if (captureUs > 0 && AppState.clockValid) {
                val lat = nowDev + AppState.clockOffsetUs - captureUs
                if (lat in 0..2_000_000) {
                    stats.e2eAvgUs = if (stats.e2eAvgUs == 0L) lat else (stats.e2eAvgUs * 15 + lat) / 16
                }
            }
        }
        // Wake the control stats thread immediately so the host credit limiter receives fresh
        // renderedSeq feedback (~120 Hz, one VStats packet per released frame) for low latency.
        try {
            AppState.onFrameRendered?.invoke()
        } catch (_: Throwable) {
        }
        return true
    }

    fun stop() {
        synchronized(lock) {
            stopped = true
            pendingReset = false
            releaseCodecLocked()
            recyclePendingLocked()
            lock.notifyAll()
        }
        thread.quitSafely()
    }

    companion object {
        private const val TAG = "LimitlessDec"
        private const val QUEUE_CAP = 3
        private const val MAX_IN_FLIGHT = 6
    }
}
