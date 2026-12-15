package dev.limitless.app.net

import android.content.Context
import android.media.AudioAttributes
import android.media.AudioDeviceInfo
import android.media.AudioFocusRequest
import android.media.AudioFormat
import android.media.AudioManager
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
import kotlin.math.roundToInt

/**
 * Audio channel (loopback port 44004): host pushes PC system audio (WASAPI loopback) to the tablet
 * speakers while the Island "TABLET AUDIO" route is active.
 *
 * Stream format: 16-byte config { u32 magic "AUDL"; u32 sampleRate; u16 channels=2;
 * u16 bits=16; u32 reserved } followed by raw little-endian stereo PCM16 bytes.
 */
class AudioServer(private val context: Context, private val port: Int, @Volatile var token: Int) {
    @Volatile private var stopped = false
    @Volatile private var server: ServerSocket? = null
    @Volatile private var activeSock: Socket? = null
    @Volatile private var activeTrack: AudioTrack? = null

    private val routeLock = Any()
    private var routeConns = 0
    private var focusRequest: AudioFocusRequest? = null
    private var focusListener: AudioManager.OnAudioFocusChangeListener? = null
    private var originalVolume = -1
    private var originalMuted = false
    private var targetVolume = -1
    private var adjustedVolume = false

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

    /**
     * Called once the first AudioTrack is ready. Requests media audio focus and makes sure the
     * tablet's media stream is actually audible - MIUI/Android can leave STREAM_MUSIC muted or at
     * zero while the tablet is used as a secondary screen, which otherwise makes the route silent
     * even though PCM frames are flowing. The original media volume/mute state is remembered and
     * restored when the route ends (unless the user changed it in the meantime).
     */
    private fun beginRouteAudio(audioManager: AudioManager?) {
        synchronized(routeLock) {
            routeConns++
            if (routeConns > 1) return
            if (audioManager == null) return
            val attrs = AudioAttributes.Builder()
                .setUsage(AudioAttributes.USAGE_MEDIA)
                .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC)
                .build()
            try {
                val listener = AudioManager.OnAudioFocusChangeListener { }
                focusListener = listener
                val req = AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN)
                    .setAudioAttributes(attrs)
                    .setAcceptsDelayedFocusGain(false)
                    .setWillPauseWhenDucked(false)
                    .setOnAudioFocusChangeListener(listener)
                    .build()
                focusRequest = req
                val res = audioManager.requestAudioFocus(req)
                Log.i(TAG, "audio focus requested result=$res")
            } catch (t: Throwable) {
                Log.w(TAG, "audio focus request failed: $t")
            }
            try {
                val stream = AudioManager.STREAM_MUSIC
                val maxVol = audioManager.getStreamMaxVolume(stream)
                originalVolume = audioManager.getStreamVolume(stream)
                originalMuted = audioManager.isStreamMute(stream)
                if (originalMuted || originalVolume <= 0) {
                    val desired = if (originalVolume > 0) originalVolume
                    else (maxVol * 0.6f).roundToInt().coerceIn(1, maxOf(1, maxVol))
                    targetVolume = desired
                    try {
                        audioManager.setStreamVolume(stream, desired, 0)
                    } catch (_: Throwable) {
                    }
                    if (audioManager.isStreamMute(stream)) {
                        try {
                            audioManager.adjustStreamVolume(stream, AudioManager.ADJUST_UNMUTE, 0)
                        } catch (_: Throwable) {
                        }
                    }
                    val nowVol = audioManager.getStreamVolume(stream)
                    val nowMuted = audioManager.isStreamMute(stream)
                    adjustedVolume = nowVol != originalVolume || nowMuted != originalMuted
                    Log.i(TAG, "media volume was muted=$originalMuted vol=$originalVolume/$maxVol -> raised to $nowVol muted=$nowMuted for tablet audio")
                } else {
                    adjustedVolume = false
                    Log.i(TAG, "media volume audible vol=$originalVolume/$maxVol")
                }
            } catch (t: Throwable) {
                Log.w(TAG, "media volume ensure failed: $t")
            }
        }
    }

    private fun endRouteAudio(audioManager: AudioManager?) {
        synchronized(routeLock) {
            if (routeConns > 0) routeConns--
            if (routeConns > 0) return
            if (audioManager != null) {
                try {
                    focusRequest?.let { audioManager.abandonAudioFocusRequest(it) }
                } catch (_: Throwable) {
                }
                if (adjustedVolume) {
                    try {
                        val stream = AudioManager.STREAM_MUSIC
                        val curVol = audioManager.getStreamVolume(stream)
                        val curMuted = audioManager.isStreamMute(stream)
                        if (curVol == targetVolume && !curMuted) {
                            if (originalVolume >= 0) {
                                try {
                                    audioManager.setStreamVolume(stream, originalVolume, 0)
                                } catch (_: Throwable) {
                                }
                            }
                            if (originalMuted) {
                                try {
                                    audioManager.adjustStreamVolume(stream, AudioManager.ADJUST_MUTE, 0)
                                } catch (_: Throwable) {
                                }
                            }
                            Log.i(TAG, "restored tablet media volume to vol=$originalVolume muted=$originalMuted")
                        } else {
                            Log.i(TAG, "tablet media volume changed during route (vol=$curVol muted=$curMuted); leaving user setting")
                        }
                    } catch (_: Throwable) {
                    }
                }
            }
            focusRequest = null
            focusListener = null
            adjustedVolume = false
            targetVolume = -1
            originalVolume = -1
            originalMuted = false
        }
    }

    private fun handleConn(sock: Socket) {
        var track: AudioTrack? = null
        val audioManager = try {
            context.getSystemService(Context.AUDIO_SERVICE) as? AudioManager
        } catch (_: Throwable) {
            null
        }
        var routeStarted = false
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
            // Force the PC audio stream to the tablet's built-in speakers even if Android has a
            // Bluetooth/USB/headset output connected/selected; the user asked TABLET AUDIO to
            // override Bluetooth devices rather than silently follow Android's BT routing.
            try {
                val speakers = audioManager?.getDevices(AudioManager.GET_DEVICES_OUTPUTS) ?: emptyArray()
                val builtIn = speakers.firstOrNull { it.type == AudioDeviceInfo.TYPE_BUILTIN_SPEAKER }
                if (builtIn != null) {
                    val ok = t.setPreferredDevice(builtIn)
                    Log.i(TAG, "audio output preferred device built-in speaker id=${builtIn.id} ok=$ok")
                } else {
                    Log.w(TAG, "no built-in speaker AudioDeviceInfo; using default media route")
                }
            } catch (ex: Throwable) {
                Log.w(TAG, "preferred speaker routing failed: $ex")
            }
            beginRouteAudio(audioManager)
            routeStarted = true
            t.play()
            Log.i(TAG, "tablet audio started rate=$sampleRate stereo PCM16 buf=$bufBytes")
            val chunk = ByteArray(chunkBytes)
            var sawSound = false
            while (!stopped) {
                if (!Net.readFully(input, chunk)) break
                if (!sawSound) {
                    var peak = 0
                    var i = 0
                    while (i + 1 < chunk.size) {
                        val s = ((chunk[i].toInt() and 0xFF) or (chunk[i + 1].toInt() shl 8)).toShort().toInt()
                        val a = if (s < 0) -s else s
                        if (a > peak) peak = a
                        i += 2
                    }
                    if (peak > 2048) {
                        sawSound = true
                        Log.i(TAG, "tablet audio first audible PCM received peak=$peak")
                    }
                }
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
            if (routeStarted) endRouteAudio(audioManager)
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
        val audioManager = try {
            context.getSystemService(Context.AUDIO_SERVICE) as? AudioManager
        } catch (_: Throwable) {
            null
        }
        endRouteAudio(audioManager)
    }

    companion object {
        private const val TAG = "LimitlessAudio"
    }
}
