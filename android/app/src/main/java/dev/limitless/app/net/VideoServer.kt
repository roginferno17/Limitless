package dev.limitless.app.net

import android.util.Log
import dev.limitless.app.core.AppState
import dev.limitless.app.core.Net
import dev.limitless.app.core.Proto
import dev.limitless.app.stream.VideoDecoder
import java.io.BufferedInputStream
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.ServerSocket
import java.net.Socket
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.concurrent.thread

/** Video channel: TCP server on 127.0.0.1:44001; host connects and pushes VFrame packets. */
class VideoServer(private val port: Int, @Volatile var token: Int, private val onNeedIdr: (Int) -> Unit) {
    @Volatile private var server: ServerSocket? = null
    @Volatile private var decoder: VideoDecoder? = null
    @Volatile private var stopped = false
    private val bufPool = java.util.concurrent.ArrayBlockingQueue<ByteArray>(8)

    private fun obtainBuffer(n: Int): ByteArray {
        while (true) {
            val b = bufPool.poll() ?: break
            if (b.size >= n) return b
        }
        return ByteArray(maxOf(n, 131072))
    }

    private fun releaseBuffer(b: ByteArray) {
        if (b.size <= 4 * 1024 * 1024) bufPool.offer(b)
    }

    fun start() {
        thread(name = "LimitlessVideoServer", isDaemon = true) { acceptLoop() }
    }

    private fun acceptLoop() {
        try {
            val s = ServerSocket()
            s.reuseAddress = true
            s.bind(InetSocketAddress(InetAddress.getByName("127.0.0.1"), port))
            server = s
            while (!stopped) {
                val sock = try {
                    s.accept()
                } catch (t: Throwable) {
                    break
                }
                Thread({
                    try {
                        android.os.Process.setThreadPriority(android.os.Process.THREAD_PRIORITY_URGENT_DISPLAY)
                        try { sock.tcpNoDelay = true } catch (_: Throwable) {}
                        sock.soTimeout = 3000
                        if (!Net.serverHandshake(sock, Proto.CH_VIDEO, token)) {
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
                    handleConn(sock)
                }, "LimitlessVideoConn").apply {
                    isDaemon = true
                    start()
                }
            }
        } catch (t: Throwable) {
            Log.e(TAG, "video server failed: $t")
        }
    }

    private fun handleConn(sock: Socket) {
        var waited = 0
        while (AppState.surface == null && AppState.hdrSurface == null && waited < 10000) {
            Thread.sleep(20)
            waited += 20
        }
        if (AppState.surface == null && AppState.hdrSurface == null) {
            Log.e(TAG, "no surface available; closing video connection")
            try {
                sock.close()
            } catch (_: Throwable) {
            }
            return
        }
        AppState.resetStats()
        val dec = VideoDecoder(AppState.stats, onNeedIdr)
        val prev = decoder
        decoder = dec
        AppState.releaseNextDecoded = { dec.releaseNextFrame() }
        try {
            prev?.stop()
        } catch (_: Throwable) {
        }
        try {
            val input = BufferedInputStream(sock.getInputStream(), 1 shl 16)
            val hdrBytes = ByteArray(Proto.VFRAME_HEADER_SIZE)
            val hdrBB = ByteBuffer.wrap(hdrBytes).order(ByteOrder.LITTLE_ENDIAN)
            val recycler: (ByteArray) -> Unit = { b -> releaseBuffer(b) }
            while (!stopped) {
                if (!Net.readFully(input, hdrBytes)) break
                hdrBB.position(0)
                val bb = hdrBB
                val magic = bb.int
                if (magic != Proto.MAGIC_VFRAME) {
                    Log.w(TAG, "bad frame magic 0x${Integer.toHexString(magic)}")
                    break
                }
                val seq = bb.int.toLong() and 0xFFFFFFFFL
                val captureUs = bb.long
                bb.long // submitUs
                bb.long // sendUs
                val flags = bb.int
                val codec = bb.get().toInt() and 0xFF
                bb.get()
                val width = bb.short.toInt() and 0xFFFF
                val height = bb.short.toInt() and 0xFFFF
                bb.short
                bb.int // frameDurationUs
                val payloadSize = bb.int
                if (payloadSize < 0 || payloadSize > 8 * 1024 * 1024) break
                val payload = obtainBuffer(payloadSize)
                if (payloadSize > 0 && !Net.readFully(input, payload, 0, payloadSize)) {
                    releaseBuffer(payload)
                    break
                }
                if (payloadSize == 0) {
                    releaseBuffer(payload)
                    continue // keepalive
                }
                dec.submit(VideoDecoder.Frame(seq, captureUs, flags, width, height, codec, payload, payloadSize, recycler))
            }
        } catch (t: Throwable) {
            Log.d(TAG, "video conn ended: $t")
        }
        try {
            dec.stop()
        } catch (_: Throwable) {
        }
        if (decoder === dec) {
            decoder = null
            AppState.releaseNextDecoded = null
            AppState.stats.fpsPresented = 0f
            AppState.stats.fpsDecoded = 0f
            AppState.stats.queueDepth = 0
        }
        try {
            sock.close()
        } catch (_: Throwable) {
        }
    }

    fun stop() {
        stopped = true
        try {
            server?.close()
        } catch (_: Throwable) {
        }
        try {
            decoder?.stop()
        } catch (_: Throwable) {
        }
        AppState.releaseNextDecoded = null
    }

    companion object {
        private const val TAG = "LimitlessVideo"
    }
}
