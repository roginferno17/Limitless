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
                Thread({ handleConn(sock) }, "LimitlessVideoConn").apply {
                    isDaemon = true
                    start()
                }
            }
        } catch (t: Throwable) {
            Log.e(TAG, "video server failed: $t")
        }
    }

    private fun handleConn(sock: Socket) {
        try {
            if (!Net.serverHandshake(sock, Proto.CH_VIDEO, token)) {
                sock.close()
                return
            }
        } catch (t: Throwable) {
            try {
                sock.close()
            } catch (_: Throwable) {
            }
            return
        }
        var waited = 0
        while (AppState.surface == null && waited < 10000) {
            Thread.sleep(20)
            waited += 20
        }
        val surface = AppState.surface
        if (surface == null) {
            Log.e(TAG, "no surface available; closing video connection")
            try {
                sock.close()
            } catch (_: Throwable) {
            }
            return
        }
        AppState.resetStats()
        val dec = VideoDecoder(surface, AppState.stats, onNeedIdr)
        val prev = decoder
        decoder = dec
        try {
            prev?.stop()
        } catch (_: Throwable) {
        }
        try {
            val input = BufferedInputStream(sock.getInputStream(), 1 shl 16)
            val hdrBytes = ByteArray(Proto.VFRAME_HEADER_SIZE)
            while (!stopped) {
                if (!Net.readFully(input, hdrBytes)) break
                val bb = ByteBuffer.wrap(hdrBytes).order(ByteOrder.LITTLE_ENDIAN)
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
                val payload = ByteArray(payloadSize)
                if (payloadSize > 0 && !Net.readFully(input, payload)) break
                if (payloadSize == 0) continue // keepalive
                dec.submit(VideoDecoder.Frame(seq, captureUs, flags, width, height, codec, payload))
            }
        } catch (t: Throwable) {
            Log.d(TAG, "video conn ended: $t")
        }
        try {
            dec.stop()
        } catch (_: Throwable) {
        }
        if (decoder === dec) decoder = null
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
    }

    companion object {
        private const val TAG = "LimitlessVideo"
    }
}
