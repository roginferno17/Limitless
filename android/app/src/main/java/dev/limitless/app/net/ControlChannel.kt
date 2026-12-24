package dev.limitless.app.net

import android.os.Build
import android.util.Log
import dev.limitless.app.core.AppState
import dev.limitless.app.core.Net
import dev.limitless.app.core.PcTelemetryStore
import dev.limitless.app.core.Proto
import java.io.BufferedInputStream
import java.io.OutputStream
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.ServerSocket
import java.net.Socket
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.LinkedBlockingQueue
import kotlin.concurrent.thread

/** Implemented by MainActivity to receive control events on the Android UI thread. */
interface ControlListener {
    fun onSetMode(mode: Int) {}
    fun onCursor(x: Int, y: Int, visible: Boolean, shape: Int) {}
    fun onHostTouch(action: Int, x: Int, y: Int, deck: Boolean) {}
    fun onDeckResult(reqId: Int, ok: Boolean, msg: String) {}
    fun onHotkey(id: Int) {}
    fun onStreamProfile(selected: Int, lite: Boolean, available: Boolean, acknowledged: Boolean, width: Int, height: Int,
                        fps: Int, targetMbps: Int, measuredMbpsX100: Int) {}
    fun onDisplayInfo(width: Int, height: Int, refreshHz: Int) {}
    fun onIslandConfig(zoneCenterPermille: Int, zoneWidthPermille: Int, zoneHeightPx: Int, hoverMs: Int, dismissMs: Int, animMs: Int, keybind: Boolean, limitlessStyle: Boolean) {}
    fun onAudioState(active: Boolean) {}
    fun onCameraState(active: Boolean) {}
    fun onCameraPermissionRequest() {}
    fun onIslandDismiss() {}
    fun onAudioLevel(master: Int, muted: Boolean) {}
    fun onAudioFxState(enabled: Boolean, profile: Int, values: IntArray) {}
    fun onImmersiveState(active: Boolean) {}
    fun onIslandScroll(steps: Int) {}
    fun onPillImage(index: Int, pngBytes: ByteArray) {}
    fun onIslandGradient(active: Boolean, colors: IntArray) {}
    fun onIslandOverlay(x: Float, y: Float, w: Float, h: Float, pngBytes: ByteArray) {}
    fun onSpotifyMedia(
        active: Boolean,
        playbackState: Int,
        hasArt: Boolean,
        title: String,
        artist: String,
        posSec: Int,
        posTenths: Int,
        durSec: Int,
        artBytes: ByteArray
    ) {}
    fun onSpotifySpectrum(bass: Int, bands: ByteArray) {}
    fun onScreenOffWake() {}
    fun onControlDisconnected() {}
}

/** Control channel: duplex small messages on 127.0.0.1:44002. */
class ControlChannel(private val port: Int, @Volatile var token: Int) {
    @Volatile private var current: Socket? = null
    @Volatile private var out: OutputStream? = null
    @Volatile private var server: ServerSocket? = null
    private val writeLock = Any()
    private val sendQueue = LinkedBlockingQueue<ByteArray>()
    private val vstatsLock = java.util.concurrent.locks.ReentrantLock()
    private val vstatsCond = vstatsLock.newCondition()
    private var vstatsDirty = false
    @Volatile private var writerStarted = false
    // Reused 52-byte VStats packet (8-byte envelope + 44-byte payload); written under writeLock.
    private val vstatsPacket = ByteArray(8 + 44)
    private val vstatsBuf = ByteBuffer.wrap(vstatsPacket).order(ByteOrder.LITTLE_ENDIAN)
    private val spotifySpectrumBands = ByteArray(24)

    @Volatile var listener: ControlListener? = null

    fun start() {
        thread(name = "LimitlessCtl", isDaemon = true) { acceptLoop() }
        if (!writerStarted) {
            writerStarted = true
            thread(name = "LimitlessCtlTx", isDaemon = true) { writerLoop() }
        }
    }

    private fun writerLoop() {
        try {
            android.os.Process.setThreadPriority(android.os.Process.THREAD_PRIORITY_URGENT_DISPLAY)
        } catch (_: Throwable) {
        }
        while (true) {
            val pkt = try {
                sendQueue.take()
            } catch (e: InterruptedException) {
                break
            }
            val o = out ?: continue
            synchronized(writeLock) {
                try {
                    o.write(pkt)
                    o.flush()
                } catch (t: Throwable) {
                    Log.d(TAG, "send failed: $t")
                }
            }
        }
    }

    private fun acceptLoop() {
        try {
            val s = ServerSocket()
            s.reuseAddress = true
            s.bind(InetSocketAddress(InetAddress.getByName("127.0.0.1"), port))
            server = s
            while (true) {
                val sock = try {
                    s.accept()
                } catch (t: Throwable) {
                    break
                }
                Thread({
                    try {
                        sock.soTimeout = 3000
                        if (!Net.serverHandshake(sock, Proto.CH_CONTROL, token)) {
                            sock.close()
                            return@Thread
                        }
                        sock.soTimeout = 0
                    } catch (t: Throwable) {
                        try {
                            sock.close()
                        } catch (_: Throwable) {
                        }
                        return@Thread
                    }
                    handle(sock)
                }, "LimitlessCtlConn").apply {
                    isDaemon = true
                    start()
                }
            }
        } catch (t: Throwable) {
            Log.e(TAG, "control server failed: $t")
        }
    }

    private fun handle(s: Socket) {
        try {
            s.tcpNoDelay = true // control is latency-sensitive (touch/cursor/VStats); avoid Nagle+delayed-ACK stalls
        } catch (_: Throwable) {
        }
        try {
            android.os.Process.setThreadPriority(android.os.Process.THREAD_PRIORITY_URGENT_DISPLAY)
        } catch (_: Throwable) {
        }
        val prev = current
        current = s
        out = s.getOutputStream()
        if (prev != null && prev !== s) {
            try {
                prev.close()
            } catch (_: Throwable) {
            }
        }
        AppState.controlConnected = true
        val input = BufferedInputStream(s.getInputStream(), 4096)
        thread(name = "LimitlessCtlStat", isDaemon = true) { statsLoop(s) }
        sendAdvertised()
        sendCurrentMode()
        val hdr = ByteArray(8)
        val hdrBB = ByteBuffer.wrap(hdr).order(ByteOrder.LITTLE_ENDIAN)
        var p = ByteArray(256)
        var bb = ByteBuffer.wrap(p).order(ByteOrder.LITTLE_ENDIAN)
        try {
            while (true) {
                if (!Net.readFully(input, hdr)) break
                hdrBB.position(0)
                val type = hdrBB.short.toInt() and 0xFFFF
                hdrBB.short // flags
                val len = hdrBB.int
                if (len < 0 || len > 16 * 1024 * 1024) break
                if (p.size < len) {
                    p = ByteArray(len)
                    bb = ByteBuffer.wrap(p).order(ByteOrder.LITTLE_ENDIAN)
                }
                if (len > 0 && !Net.readFully(input, p, 0, len)) break
                when (type) {
                    Proto.T_PING -> onPing(p)
                    Proto.T_SET_MODE -> {
                        if (len > 0) {
                            var mode = p[0].toInt() and 0xFF
                            if (mode != Proto.MODE_DECK) mode = Proto.MODE_SECONDARY
                            AppState.mode = mode
                            listener?.onSetMode(mode)
                            sendModeChanged(mode)
                        }
                    }
                    Proto.T_REQUEST_STATS -> sendVStats()
                    Proto.T_CURSOR -> if (len >= 6) {
                        val x = bb.getShort(0).toInt()
                        val y = bb.getShort(2).toInt()
                        val vis = (bb.get(4).toInt() and 0xFF) != 0
                        val shape = bb.get(5).toInt() and 0xFF
                        listener?.onCursor(x, y, vis, shape)
                    }
                    Proto.T_TOUCH -> if (len >= 8) {
                        val action = bb.get(0).toInt() and 0xFF
                        val x = bb.getShort(4).toInt()
                        val y = bb.getShort(6).toInt()
                        listener?.onHostTouch(action, x, y, (bb.get(1).toInt() and 1) != 0)
                    }
                    Proto.T_ISLAND_CONFIG -> if (len >= 12) {
                        listener?.onIslandConfig(
                            bb.getShort(0).toInt() and 0xFFFF,
                            bb.getShort(2).toInt() and 0xFFFF,
                            bb.getShort(4).toInt() and 0xFFFF,
                            bb.getShort(6).toInt() and 0xFFFF,
                            bb.getShort(8).toInt() and 0xFFFF,
                            bb.getShort(10).toInt() and 0xFFFF,
                            len >= 13 && bb.get(12).toInt() == 1,
                            len >= 14 && bb.get(13).toInt() == 1
                        )
                    }
                    Proto.T_DECK_RESULT -> if (len >= 8) {
                        val reqId = bb.getInt(0)
                        val ok = (bb.get(4).toInt() and 0xFF) != 0
                        val msgLen0 = bb.getShort(6).toInt() and 0xFFFF
                        val msgLen = minOf(msgLen0, len - 8)
                        val msg = String(p, 8, msgLen, Charsets.UTF_8)
                        listener?.onDeckResult(reqId, ok, msg)
                    }
                    Proto.T_HOTKEY -> if (len >= 2) {
                        listener?.onHotkey(bb.getShort(0).toInt() and 0xFFFF)
                    }
                    Proto.T_DISPLAY_INFO -> if (len >= 12) {
                        val w = bb.getShort(0).toInt() and 0xFFFF
                        val h = bb.getShort(2).toInt() and 0xFFFF
                        val hz = bb.getShort(4).toInt() and 0xFFFF
                        if (hz == 60 || hz == 120) listener?.onDisplayInfo(w, h, hz)
                    }
                    Proto.T_STREAM_PROFILE -> if (len == 16) {
                        val selected = p[0].toInt()
                        if (selected in 0..2) {
                            listener?.onStreamProfile(selected, p[1].toInt() == 1, p[2].toInt() == 1, p[3].toInt() == 1,
                                bb.getShort(4).toInt() and 0xFFFF, bb.getShort(6).toInt() and 0xFFFF,
                                bb.getShort(8).toInt() and 0xFFFF, bb.getShort(10).toInt() and 0xFFFF,
                                bb.getInt(12))
                        }
                    }
                    Proto.T_AUDIO_STATE -> if (len > 0) {
                        listener?.onAudioState((p[0].toInt() and 0xFF) != 0)
                    }
                    Proto.T_CAMERA_STATE -> if (len > 0) {
                        listener?.onCameraState((p[0].toInt() and 0xFF) != 0)
                    }
                    Proto.T_CAMERA_REQ -> listener?.onCameraPermissionRequest()
                    Proto.T_ISLAND_DISMISS -> listener?.onIslandDismiss()
                    Proto.T_AUDIO_LEVEL -> if (len >= 2) {
                        val master = (p[0].toInt() and 0xFF).coerceIn(0, 100)
                        val muted = (p[1].toInt() and 0xFF) != 0
                        AppState.masterVolume = master
                        AppState.masterMuted = muted
                        AppState.masterKnown = true
                        listener?.onAudioLevel(master, muted)
                    }
                    Proto.T_IMMERSIVE_STATE -> if (len > 0) {
                        val active = (p[0].toInt() and 0xFF) != 0
                        AppState.immersive = active
                        listener?.onImmersiveState(active)
                    }
                    Proto.T_ISLAND_SCROLL -> if (len >= 2) {
                        listener?.onIslandScroll(bb.getShort(0).toInt())
                    }
                    Proto.T_AUDIO_FX_STATE -> if (len >= 8) {
                        val fxEnabled = (p[0].toInt() and 0xFF) != 0
                        val fxProfile = p[1].toInt() and 0xFF
                        val fxValues = IntArray(5) { i -> (p[2 + i].toInt() and 0xFF).coerceIn(0, 100) }
                        listener?.onAudioFxState(fxEnabled, fxProfile, fxValues)
                    }
                    Proto.T_PILL_IMAGE -> if (len >= 4) {
                        val idx = p[0].toInt() and 0xFF
                        val png = if (len > 4) p.copyOfRange(4, len) else ByteArray(0)
                        listener?.onPillImage(idx, png)
                    }
                    Proto.T_ISLAND_GRADIENT -> if (len >= 20) {
                        val active = (p[0].toInt() and 0xFF) != 0
                        val cols = IntArray(4) { i -> bb.getInt(4 + i * 4) }
                        listener?.onIslandGradient(active, cols)
                    }
                    Proto.T_ISLAND_OVERLAY -> if (len >= 16) {
                        val ox = bb.getFloat(0)
                        val oy = bb.getFloat(4)
                        val ow = bb.getFloat(8)
                        val oh = bb.getFloat(12)
                        val png = if (len > 16) p.copyOfRange(16, len) else ByteArray(0)
                        listener?.onIslandOverlay(ox, oy, ow, oh, png)
                    }
                    Proto.T_SPOTIFY_MEDIA -> if (len >= 16) {
                        val active = (p[0].toInt() and 0xFF) != 0
                        val hasArt = (p[1].toInt() and 0xFF) != 0
                        val tLen = bb.getShort(2).toInt() and 0xFFFF
                        val aLen = bb.getShort(4).toInt() and 0xFFFF
                        val rawState = p[6].toInt() and 0xFF
                        val playbackState = if (!active) 0 else if (rawState == 2) 2 else 1
                        val posTenths = (p[7].toInt() and 0xFF).coerceIn(0, 9)
                        val posSec = bb.getInt(8)
                        val durSec = bb.getInt(12)
                        var off = 16
                        val title = if (off + tLen <= len) String(p, off, tLen, Charsets.UTF_8) else ""
                        off += tLen
                        val artist = if (off + aLen <= len) String(p, off, aLen, Charsets.UTF_8) else ""
                        off += aLen
                        val artBytes = if (hasArt && off < len) p.copyOfRange(off, len) else ByteArray(0)
                        listener?.onSpotifyMedia(active, playbackState, hasArt, title, artist, posSec, posTenths, durSec, artBytes)
                    }
                    Proto.T_SPOTIFY_SPECTRUM -> if (len >= 25) {
                        val bass = p[0].toInt() and 0xFF
                        System.arraycopy(p, 1, spotifySpectrumBands, 0, 24)
                        listener?.onSpotifySpectrum(bass, spotifySpectrumBands)
                    }
                    Proto.T_SCREEN_OFF_WAKE -> listener?.onScreenOffWake()
                    else -> Log.d(TAG, "control msg type=$type len=$len")
                }
            }
        } catch (t: Throwable) {
            Log.d(TAG, "control conn ended: $t")
        }
        if (current === s) {
            current = null
            out = null
            sendQueue.clear()
            AppState.controlConnected = false
            PcTelemetryStore.clear()
            AppState.resetHostState()
            AppState.resetStats()
            listener?.onControlDisconnected()
        }
        try {
            s.close()
        } catch (_: Throwable) {
        }
    }

    /** Called from the GL thread when a decoded frame is handed to the display; wakes VStats immediately. */
    fun wakeVStats() {
        vstatsLock.lock()
        try {
            vstatsDirty = true
            vstatsCond.signalAll()
        } finally {
            vstatsLock.unlock()
        }
    }

    private fun statsLoop(s: Socket) {
        // VStats v1.1: 44 bytes written directly (no send-queue hop) as soon as each frame renders, so
        // the host's renderedSeq credit feedback arrives within ~1 frame (~8 ms) at 120 Hz. The 24 ms
        // fallback timeout still emits periodic stats if rendering pauses. Rate/bitrate windows stay
        // on a 250 ms cadence for stable displayed numbers.
        try {
            android.os.Process.setThreadPriority(android.os.Process.THREAD_PRIORITY_URGENT_DISPLAY)
        } catch (_: Throwable) {
        }
        var prevPresented = AppState.stats.presented
        var prevDecoded = AppState.stats.decoded
        var prevBytes = AppState.stats.bytesInWindow
        var prevTime = AppState.nowUs()
        // Presented/decoded rates are reported over a rolling 1 s window (four 250 ms buckets) so the
        // HUD reflects steady 120 Hz cadence instead of sampling quantization noise.
        val winDt = LongArray(4)
        val winPres = LongArray(4)
        val winDec = LongArray(4)
        var winIdx = 0
        var winN = 0
        while (current === s) {
            if (AppState.mode == Proto.MODE_SECONDARY) {
                vstatsLock.lock()
                try {
                    if (!vstatsDirty && current === s) vstatsCond.awaitNanos(24_000_000L)
                } catch (_: InterruptedException) {
                    break
                } finally {
                    vstatsDirty = false
                    vstatsLock.unlock()
                }
            } else {
                // Deck / native mode has no video stream; throttle VStats to 200 ms (~5 Hz).
                Thread.sleep(200)
            }
            if (current !== s) break
            val st = AppState.stats
            val now = AppState.nowUs()
            val dtUs = now - prevTime
            if (dtUs >= 250_000L) {
                val pres = st.presented
                val dec = st.decoded
                val bytes = st.bytesInWindow
                if (bytes < prevBytes) prevBytes = 0 // stream counters reset on a new video connection
                winDt[winIdx] = dtUs
                winPres[winIdx] = pres - prevPresented
                winDec[winIdx] = dec - prevDecoded
                winIdx = (winIdx + 1) % winDt.size
                if (winN < winDt.size) winN++
                var sumDt = 0L
                var sumPres = 0L
                var sumDec = 0L
                for (i in 0 until winN) {
                    sumDt += winDt[i]
                    sumPres += winPres[i]
                    sumDec += winDec[i]
                }
                val dt = sumDt.coerceAtLeast(1L) / 1_000_000.0
                st.fpsPresented = (sumPres / dt).toFloat().coerceAtLeast(0f)
                st.fpsDecoded = (sumDec / dt).toFloat().coerceAtLeast(0f)
                st.bitrateKbps = (((bytes - prevBytes) * 8L) / 1000.0 / (dtUs / 1_000_000.0)).toLong().coerceAtLeast(0L)
                prevPresented = pres
                prevDecoded = dec
                prevBytes = bytes
                prevTime = now
            }
            sendVStats()
        }
    }

    private fun onPing(payload: ByteArray) {
        if (payload.size < 8) return
        val bb = ByteBuffer.wrap(payload).order(ByteOrder.LITTLE_ENDIAN)
        val t0 = bb.long
        val t1 = AppState.nowUs()
        val t2 = AppState.nowUs()
        AppState.clockOffsetUs = t0 - ((t1 + t2) / 2)
        AppState.clockValid = true
        val out = ByteBuffer.allocate(24).order(ByteOrder.LITTLE_ENDIAN)
        out.putLong(t0)
        out.putLong(t1)
        out.putLong(t2)
        send(Proto.T_PONG, out.array())
    }

    fun sendVStats() {
        val st = AppState.stats
        val o = out ?: return
        // Called from the stats thread (and occasionally T_REQUEST_STATS): write directly so credit
        // feedback is not delayed by the send queue, reusing one packet buffer (no per-tick garbage).
        synchronized(writeLock) {
            try {
                val bb = vstatsBuf
                bb.clear()
                bb.putShort(Proto.T_VSTATS.toShort())
                bb.putShort(0)
                bb.putInt(44)
                bb.putInt(st.decoded.toInt())
                bb.putInt(st.presented.toInt())
                bb.putInt(st.dropped.toInt())
                bb.putInt(st.lastSeq.toInt())
                bb.putInt(st.queueDepth)
                bb.putInt(st.decodeAvgUs.toInt())
                bb.putInt(st.e2eAvgUs.toInt())
                bb.putInt((st.fpsPresented * 100f).toInt())
                bb.putLong(AppState.nowUs())
                bb.putInt(st.renderedSeq.toInt()) // v1.1: -1 (0xFFFFFFFF) = unknown until first render
                o.write(vstatsPacket, 0, vstatsPacket.size)
                o.flush()
            } catch (t: Throwable) {
                Log.d(TAG, "send failed: $t")
            }
        }
    }

    fun sendRequestIdr(reason: Int) {
        val bb = ByteBuffer.allocate(4).order(ByteOrder.LITTLE_ENDIAN)
        bb.putInt(reason)
        send(Proto.T_REQUEST_IDR, bb.array())
    }

    fun sendModeChanged(mode: Int) {
        send(Proto.T_MODE_CHANGED, byteArrayOf(mode.toByte(), 0, 0, 0))
    }

    private fun sendCurrentMode() {
        sendModeChanged(AppState.mode)
    }

    fun sendDeckExec(reqId: Int, op: String, argsJson: String) {
        val opB = op.toByteArray(Charsets.UTF_8)
        val argB = argsJson.toByteArray(Charsets.UTF_8)
        val bb = ByteBuffer.allocate(8 + opB.size + argB.size).order(ByteOrder.LITTLE_ENDIAN)
        bb.putInt(reqId)
        bb.putShort(opB.size.toShort())
        bb.putShort(argB.size.toShort())
        bb.put(opB)
        bb.put(argB)
        send(Proto.T_DECK_EXEC, bb.array())
    }

    /**
     * Atomic multi-pointer touch frame: header (event, changedId, count, reserved) + n * 12 byte entries.
     * Builds the wire packet in one buffer for the high-priority writer thread (TCP_NODELAY).
     */
    fun sendTouchFrame(event: Int, changedPointerId: Int, ids: IntArray, xs: IntArray, ys: IntArray, count: Int = ids.size) {
        val n = minOf(count, ids.size, xs.size, ys.size, 10).coerceAtLeast(0)
        val payloadLen = 4 + 12 * n
        val bb = ByteBuffer.allocate(8 + payloadLen).order(ByteOrder.LITTLE_ENDIAN)
        bb.putShort(Proto.T_TOUCH_FRAME.toShort())
        bb.putShort(0)
        bb.putInt(payloadLen)
        bb.put(event.toByte())
        bb.put(changedPointerId.toByte())
        bb.put(n.toByte())
        bb.put(0)
        for (i in 0 until n) {
            bb.put(ids[i].toByte())
            bb.put(0)
            bb.putShort(512)
            bb.putShort(xs[i].toShort())
            bb.putShort(ys[i].toShort())
            bb.putInt(0)
        }
        if (out != null) sendQueue.offer(bb.array())
    }

    fun sendIslandState(state: Int, x: Int, y: Int, w: Int, h: Int) {
        val bb = ByteBuffer.allocate(10).order(ByteOrder.LITTLE_ENDIAN)
        bb.put(state.toByte())
        bb.put(0)
        bb.putShort(x.toShort())
        bb.putShort(y.toShort())
        bb.putShort(w.toShort())
        bb.putShort(h.toShort())
        send(Proto.T_ISLAND_STATE, bb.array())
    }

    fun sendScreenOffState(off: Boolean) {
        send(Proto.T_SCREEN_OFF_STATE, byteArrayOf(if (off) 1 else 0, 0, 0, 0))
    }

    private fun sendAdvertised() {
        val bb = ByteBuffer.allocate(60).order(ByteOrder.LITTLE_ENDIAN)
        val model = Build.MODEL.toByteArray(Charsets.US_ASCII)
        val m = ByteArray(32)
        System.arraycopy(model, 0, m, 0, minOf(model.size, 32))
        bb.put(m)
        val rel = Build.VERSION.RELEASE.toByteArray(Charsets.US_ASCII)
        val r = ByteArray(16)
        System.arraycopy(rel, 0, r, 0, minOf(rel.size, 16))
        bb.put(r)
        bb.putShort(AppState.panelWidth.toShort())
        bb.putShort(AppState.panelHeight.toShort())
        bb.putShort(AppState.refreshHz.toInt().toShort())
        bb.putShort(0)
        bb.putInt(0x3)
        send(Proto.T_HELLO, bb.array())
        val d = ByteBuffer.allocate(12).order(ByteOrder.LITTLE_ENDIAN)
        d.putShort(AppState.panelWidth.toShort())
        d.putShort(AppState.panelHeight.toShort())
        d.putShort(AppState.refreshHz.toInt().toShort())
        d.putShort(0)
        d.putInt(0)
        send(Proto.T_DISPLAY_INFO, d.array())
        sendOrientation(AppState.orientationWidth, AppState.orientationHeight, AppState.orientationRotation)
    }

    fun sendOrientation(width: Int, height: Int, rotation: Int) {
        if (width <= 0 || height <= 0) return
        val bb = ByteBuffer.allocate(8).order(ByteOrder.LITTLE_ENDIAN)
        bb.putShort(width.toShort())
        bb.putShort(height.toShort())
        bb.putShort(rotation.toShort())
        bb.putShort(0)
        send(Proto.T_ORIENTATION, bb.array())
    }

    fun send(type: Int, payload: ByteArray) {
        // Always called from arbitrary threads (including the UI thread): enqueue for the writer thread.
        if (out == null) return
        sendQueue.offer(Net.encodeMsg(type, payload))
    }

    fun stop() {
        try {
            server?.close()
        } catch (_: Throwable) {
        }
        try {
            current?.close()
        } catch (_: Throwable) {
        }
    }

    companion object {
        private const val TAG = "LimitlessControl"
    }
}
