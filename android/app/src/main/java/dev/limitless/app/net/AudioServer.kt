package dev.limitless.app.net

import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioTrack
import android.util.Log
import dev.limitless.app.core.Net
import dev.limitless.app.core.Proto
import java.io.BufferedInputStream
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.ServerSocket
import java.net.Socket
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.concurrent.thread

/**
 * Audio channel (loopback port 44004): host pushes PC system audio (WASAPI loopback) to the tablet
 * speakers while the Island "TABLET AUDIO" route is active.
 *
 * Stream format: 16-byte config { u32 magic "AUDL"; u32 sampleRate; u16 channels=2;
 * u16 bits=16; u32 reserved } followed by raw little-endian stereo PCM16 bytes.
 */
class AudioServer(private val port: Int, @Volatile var token: Int) {
    @Volatile private var stopped = false
    @Volatile private var server: ServerSocket? = null
    @Volatile private var activeSock: Socket? = null
    @Volatile private var activeTrack: AudioTrack? = null

    fun start() {
        thread(name = "LimitlessAudioServer", isDaemon = true) { acceptLoop() }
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
                } catch (_: Throwable) {
                    break
                }
                thread(name = "LimitlessAudioConn", isDaemon = true) { handleConn(sock) }
            }
        } catch (t: Throwable) {
            Log.e(TAG, "audio server failed: $t")
        }
    }

    private fun handleConn(sock: Socket) {
        var track: AudioTrack? = null
        try {
            android.os.Process.setThreadPriority(android.os.Process.THREAD_PRIORITY_URGENT_AUDIO)
            try { sock.tcpNoDelay = true } catch (_: Throwable) {}
            sock.soTimeout = 3000
            if (!Net.serverHandshake(sock, Proto.CH_AUDIO, token)) {
                sock.close()
                return
            }
            sock.soTimeout = 0
            activeSock = sock
            val input = BufferedInputStream(sock.getInputStream(), 1 shl 16)
            val cfg = ByteArray(16)
            if (!Net.readFully(input, cfg)) return
            val bb = ByteBuffer.wrap(cfg).order(ByteOrder.LITTLE_ENDIAN)
            val magic = bb.int
            val sampleRate = bb.int
            val channels = bb.short.toInt() and 0xFFFF
            val bits = bb.short.toInt() and 0xFFFF
            if (magic != Proto.AUDIO_MAGIC || channels != 2 || bits != 16 || sampleRate !in 8000..192000) {
                Log.w(TAG, "bad audio config magic=0x${Integer.toHexString(magic)} rate=$sampleRate ch=$channels bits=$bits")
                return
            }
            val minBuf = AudioTrack.getMinBufferSize(sampleRate, AudioFormat.CHANNEL_OUT_STEREO, AudioFormat.ENCODING_PCM_16BIT)
            if (minBuf <= 0) {
                Log.w(TAG, "AudioTrack min buffer unsupported for rate=$sampleRate")
                return
            }
            val chunkBytes = ((sampleRate / 50).coerceAtLeast(160)) * 4 // 20 ms stereo PCM16
            val bufBytes = maxOf(minBuf, chunkBytes * 2)
            val t = AudioTrack.Builder()
                .setAudioAttributes(
                    AudioAttributes.Builder()
                        .setUsage(AudioAttributes.USAGE_MEDIA)
                        .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC)
                        .build()
                )
                .setAudioFormat(
                    AudioFormat.Builder()
                        .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                        .setSampleRate(sampleRate)
                        .setChannelMask(AudioFormat.CHANNEL_OUT_STEREO)
                        .build()
                )
                .setBufferSizeInBytes(bufBytes)
                .setTransferMode(AudioTrack.MODE_STREAM)
                .setPerformanceMode(AudioTrack.PERFORMANCE_MODE_LOW_LATENCY)
                .build()
            if (t.state != AudioTrack.STATE_INITIALIZED) {
                Log.w(TAG, "AudioTrack init failed state=${t.state}")
                try { t.release() } catch (_: Throwable) {}
                return
            }
            track = t
            activeTrack = t
            t.play()
            Log.i(TAG, "tablet audio started rate=$sampleRate stereo PCM16 buf=$bufBytes")
            val chunk = ByteArray(chunkBytes)
            while (!stopped) {
                if (!Net.readFully(input, chunk)) break
                val w = try {
                    t.write(chunk, 0, chunk.size)
                } catch (_: Throwable) {
                    -1
                }
                if (w < 0) break
            }
        } catch (t: Throwable) {
            Log.d(TAG, "audio conn ended: $t")
        } finally {
            try { track?.pause() } catch (_: Throwable) {}
            try { track?.flush() } catch (_: Throwable) {}
            try { track?.release() } catch (_: Throwable) {}
            if (activeTrack === track) activeTrack = null
            if (activeSock === sock) activeSock = null
            try { sock.close() } catch (_: Throwable) {}
        }
    }

    fun stop() {
        stopped = true
        try { server?.close() } catch (_: Throwable) {}
        try { activeSock?.close() } catch (_: Throwable) {}
        try {
            activeTrack?.let {
                it.pause()
                it.flush()
                it.release()
            }
        } catch (_: Throwable) {}
        activeTrack = null
        activeSock = null
    }

    companion object {
        private const val TAG = "LimitlessAudio"
    }
}
