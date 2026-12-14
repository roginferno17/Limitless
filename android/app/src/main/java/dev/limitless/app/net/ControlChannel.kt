package dev.limitless.app.net

import android.os.Build
import android.util.Log
import dev.limitless.app.core.AppState
import dev.limitless.app.core.Net
import dev.limitless.app.core.Proto
import java.io.BufferedInputStream
import java.io.OutputStream
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.ServerSocket
import java.net.Socket
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.concurrent.thread

/** Control channel: duplex small messages on 127.0.0.1:44002. */
class ControlChannel(private val port: Int, @Volatile var token: Int) {
    @Volatile private var current: Socket? = null
    @Volatile private var out: OutputStream? = null
    @Volatile private var server: ServerSocket? = null
    private val writeLock = Any()

    fun start() {
        thread(name = "LimitlessControl", isDaemon = true) { acceptLoop() }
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
                try {
                    if (!Net.serverHandshake(sock, Proto.CH_CONTROL, token)) {
                        sock.close()
                        continue
                    }
                } catch (t: Throwable) {
                    try {
                        sock.close()
                    } catch (_: Throwable) {
                    }
                    continue
                }
                Thread({ handle(sock) }, "LimitlessControlConn").apply {
                    isDaemon = true
                    start()
                }
            }
        } catch (t: Throwable) {
            Log.e(TAG, "control server failed: $t")
        }
    }

    private fun handle(s: Socket) {
        current = s
        out = s.getOutputStream()
        AppState.controlConnected = true
        val input = BufferedInputStream(s.getInputStream(), 4096)
        thread(name = "LimitlessControlStats", isDaemon = true) { statsLoop(s) }
        sendAdvertised()
        try {
            while (true) {
                val msg = Net.readMsg(input) ?: break
                when (msg.type) {
                    Proto.T_PING -> onPing(msg.payload)
                    Proto.T_SET_MODE -> {
                        if (msg.payload.isNotEmpty()) {
                            AppState.mode = msg.payload[0].toInt() and 0xFF
                            sendModeChanged(AppState.mode)
                        }
                    }
                    Proto.T_REQUEST_STATS -> sendVStats()
                    Proto.T_CURSOR, Proto.T_TOUCH, Proto.T_KEY, Proto.T_ISLAND_CONFIG,
                    Proto.T_ISLAND_SUPPRESS, Proto.T_DECK_RESULT, Proto.T_HOTKEY,
                    Proto.T_DISPLAY_INFO, Proto.T_ACK -> { /* handled by later phases */ }
                    else -> Log.d(TAG, "control msg type=${msg.type} len=${msg.payload.size}")
                }
            }
        } catch (t: Throwable) {
            Log.d(TAG, "control conn ended: $t")
        }
        if (current === s) {
            current = null
            out = null
            AppState.controlConnected = false
        }
        try {
            s.close()
        } catch (_: Throwable) {
        }
    }

    private fun statsLoop(s: Socket) {
        var prevPresented = 0L
        var prevDecoded = 0L
        var prevBytes = 0L
        var prevTime = AppState.nowUs()
        prevPresented = AppState.stats.presented
        prevDecoded = AppState.stats.decoded
        prevBytes = AppState.stats.bytesInWindow
        while (current === s) {
            Thread.sleep(250)
            if (current !== s) break
            val st = AppState.stats
            val now = AppState.nowUs()
            val dt = (now - prevTime).coerceAtLeast(1L) / 1_000_000.0
            val pres = st.presented
            val dec = st.decoded
            val bytes = st.bytesInWindow
            st.fpsPresented = ((pres - prevPresented) / dt).toFloat().coerceAtLeast(0f)
            st.fpsDecoded = ((dec - prevDecoded) / dt).toFloat().coerceAtLeast(0f)
            st.bitrateKbps = (((bytes - prevBytes) * 8L) / 1000.0 / dt).toLong().coerceAtLeast(0L)
            prevPresented = pres
            prevDecoded = dec
            prevBytes = bytes
            prevTime = now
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
        val bb = ByteBuffer.allocate(40).order(ByteOrder.LITTLE_ENDIAN)
        bb.putInt(st.decoded.toInt())
        bb.putInt(st.presented.toInt())
        bb.putInt(st.dropped.toInt())
        bb.putInt(st.lastSeq.toInt())
        bb.putInt(st.queueDepth)
        bb.putInt(st.decodeAvgUs.toInt())
        bb.putInt(st.e2eAvgUs.toInt())
        bb.putInt((st.fpsPresented * 100f).toInt())
        bb.putLong(AppState.nowUs())
        send(Proto.T_VSTATS, bb.array())
    }

    fun sendRequestIdr(reason: Int) {
        val bb = ByteBuffer.allocate(4).order(ByteOrder.LITTLE_ENDIAN)
        bb.putInt(reason)
        send(Proto.T_REQUEST_IDR, bb.array())
    }

    private fun sendModeChanged(mode: Int) {
        send(Proto.T_MODE_CHANGED, byteArrayOf(mode.toByte(), 0, 0, 0))
    }

    private fun sendAdvertised() {
        // Hello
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
        bb.putInt(0x1) // features: hardware HEVC decode
        send(Proto.T_HELLO, bb.array())
        // Display info
        val d = ByteBuffer.allocate(12).order(ByteOrder.LITTLE_ENDIAN)
        d.putShort(AppState.panelWidth.toShort())
        d.putShort(AppState.panelHeight.toShort())
        d.putShort(AppState.refreshHz.toInt().toShort())
        d.putShort(0)
        d.putInt(0)
        send(Proto.T_DISPLAY_INFO, d.array())
    }

    fun send(type: Int, payload: ByteArray) {
        val o = out ?: return
        val packet = Net.encodeMsg(type, payload)
        synchronized(writeLock) {
            try {
                o.write(packet)
                o.flush()
            } catch (t: Throwable) {
                Log.d(TAG, "send failed: $t")
            }
        }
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
