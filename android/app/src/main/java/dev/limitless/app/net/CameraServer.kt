package dev.limitless.app.net

import android.Manifest
import android.content.Context
import android.content.pm.PackageManager
import android.graphics.ImageFormat
import android.hardware.camera2.CameraCaptureSession
import android.hardware.camera2.CameraCharacteristics
import android.hardware.camera2.CameraDevice
import android.hardware.camera2.CameraManager
import android.hardware.camera2.CaptureRequest
import android.media.ImageReader
import android.os.Handler
import android.os.HandlerThread
import android.util.Log
import android.view.Surface
import dev.limitless.app.core.AppState
import dev.limitless.app.core.Net
import dev.limitless.app.core.Proto
import java.io.BufferedInputStream
import java.io.BufferedOutputStream
import java.io.OutputStream
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.ServerSocket
import java.net.Socket
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.concurrent.thread
import kotlin.math.abs

/**
 * Camera channel (loopback port 44005): when the host Camera Override is enabled it connects here and
 * the tablet streams its front camera as JPEG frames (repeating Camera2 JPEG capture, 1280x720-ish).
 *
 * Stream format:
 *  16-byte config { u32 magic = 0x43414D47 ("CAMG"); u32 width; u32 height; u32 fps }
 *  repeated frames { u32 size; u32 width; u32 height; u32 flags; u64 timestampUs; u8 jpeg[size] }
 * The host decodes JPEG -> NV12 shared memory -> Media Foundation virtual camera.
 */
class CameraServer(private val port: Int, @Volatile var token: Int, private val context: Context) {
    @Volatile private var stopped = false
    @Volatile private var server: ServerSocket? = null
    @Volatile private var activeSock: Socket? = null
    @Volatile private var activeSession: CameraSession? = null

    fun start() {
        thread(name = "LimitlessCameraServer", isDaemon = true) { acceptLoop() }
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
                thread(name = "LimitlessCameraConn", isDaemon = true) { handleConn(sock) }
            }
        } catch (t: Throwable) {
            Log.e(TAG, "camera server failed: $t")
        }
    }

    private fun handleConn(sock: Socket) {
        var session: CameraSession? = null
        try {
            try { sock.tcpNoDelay = true } catch (_: Throwable) {}
            sock.soTimeout = 3000
            if (!Net.serverHandshake(sock, Proto.CH_CAMERA, token)) {
                sock.close()
                return
            }
            sock.soTimeout = 0
            activeSock = sock
            if (context.checkSelfPermission(Manifest.permission.CAMERA) != PackageManager.PERMISSION_GRANTED) {
                Log.w(TAG, "camera permission not granted; closing camera channel")
                sock.close()
                return
            }
            val s = CameraSession(context, sock)
            session = s
            activeSession = s
            s.start()
            // Detect host closing the channel (or camera failure closing the socket).
            val input = BufferedInputStream(sock.getInputStream())
            val tmp = ByteArray(64)
            while (!stopped && !sock.isClosed) {
                val n = try {
                    input.read(tmp)
                } catch (_: Throwable) {
                    -1
                }
                if (n < 0) break
            }
        } catch (t: Throwable) {
            Log.d(TAG, "camera conn ended: $t")
        } finally {
            try { session?.stop() } catch (_: Throwable) {}
            if (activeSession === session) activeSession = null
            try { sock.close() } catch (_: Throwable) {}
            if (activeSock === sock) activeSock = null
        }
    }

    fun stop() {
        stopped = true
        try { server?.close() } catch (_: Throwable) {}
        try { activeSession?.stop() } catch (_: Throwable) {}
        activeSession = null
        try { activeSock?.close() } catch (_: Throwable) {}
        activeSock = null
    }

    private class CameraSession(private val context: Context, private val sock: Socket) {
        private val manager = context.getSystemService(Context.CAMERA_SERVICE) as CameraManager
        private val thread = HandlerThread("LimitlessCameraCapture")
        private var handler: Handler? = null
        private var device: CameraDevice? = null
        private var session: CameraCaptureSession? = null
        private var reader: ImageReader? = null
        private var cameraId: String? = null
        private var out: OutputStream? = null
        private var jpegW = 1280
        private var jpegH = 720
        @Volatile private var stopped = false
        private var frames = 0L

        fun start() {
            out = BufferedOutputStream(sock.getOutputStream(), 1 shl 16)
            thread.start()
            handler = Handler(thread.looper)
            handler?.post { openCamera() }
        }

        private fun openCamera() {
            if (stopped) return
            try {
                var chosen: String? = null
                var fallback: String? = null
                for (id in manager.cameraIdList) {
                    val ch = manager.getCameraCharacteristics(id)
                    val facing = ch.get(CameraCharacteristics.LENS_FACING)
                    if (facing == CameraCharacteristics.LENS_FACING_FRONT) chosen = id
                    if (fallback == null) fallback = id
                }
                val id = chosen ?: fallback
                if (id == null) {
                    Log.w(TAG, "no camera device available")
                    closeSocket()
                    return
                }
                cameraId = id
                val ch = manager.getCameraCharacteristics(id)
                val map = ch.get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP)
                val sizes = map?.getOutputSizes(ImageFormat.JPEG) ?: emptyArray()
                var best: android.util.Size? = null
                var bestCost = Int.MAX_VALUE
                for (sz in sizes) {
                    if (sz.width < 640 || sz.height < 360 || sz.width > 1920 || sz.height > 1080) continue
                    val cost = abs(sz.width - 1280) + abs(sz.height - 720) + if (sz.width > sz.height) 0 else 200
                    if (cost < bestCost) { bestCost = cost; best = sz }
                }
                val picked = best ?: sizes.maxByOrNull { it.width.toLong() * it.height.toLong() } ?: android.util.Size(1280, 720)
                jpegW = picked.width
                jpegH = picked.height
                val facing = ch.get(CameraCharacteristics.LENS_FACING)
                val sensor = ch.get(CameraCharacteristics.SENSOR_ORIENTATION) ?: 0
                val front = facing == CameraCharacteristics.LENS_FACING_FRONT
                val rot = when (AppState.orientationRotation) {
                    Surface.ROTATION_90 -> 90
                    Surface.ROTATION_180 -> 180
                    Surface.ROTATION_270 -> 270
                    else -> 0
                }
                val orientation = ((sensor + (if (front) rot else -rot)) % 360 + 360) % 360
                @Suppress("MissingPermission")
                manager.openCamera(id, object : CameraDevice.StateCallback() {
                    override fun onOpened(cam: CameraDevice) {
                        if (stopped) { cam.close(); return }
                        device = cam
                        createSession(cam, ch, orientation)
                    }
                    override fun onDisconnected(cam: CameraDevice) {
                        Log.w(TAG, "camera disconnected")
                        cam.close()
                        closeSocket()
                    }
                    override fun onError(cam: CameraDevice, error: Int) {
                        Log.w(TAG, "camera error $error")
                        cam.close()
                        closeSocket()
                    }
                }, handler)
            } catch (t: Throwable) {
                Log.w(TAG, "openCamera failed: $t")
                closeSocket()
            }
        }

        private fun createSession(cam: CameraDevice, ch: CameraCharacteristics, orientation: Int) {
            try {
                val r = ImageReader.newInstance(jpegW, jpegH, ImageFormat.JPEG, 3)
                reader = r
                r.setOnImageAvailableListener({ ir ->
                    var img: android.media.Image? = null
                    try {
                        img = ir.acquireLatestImage()
                        if (img != null) sendJpeg(img)
                    } catch (t: Throwable) {
                        Log.d(TAG, "image listener ended: $t")
                        closeSocket()
                    } finally {
                        try { img?.close() } catch (_: Throwable) {}
                    }
                }, handler)
                val surface = r.surface
                val cb = object : CameraCaptureSession.StateCallback() {
                    override fun onConfigured(s: CameraCaptureSession) {
                        if (stopped) { s.close(); return }
                        session = s
                        try {
                            val req = cam.createCaptureRequest(CameraDevice.TEMPLATE_PREVIEW)
                            req.addTarget(surface)
                            req.set(CaptureRequest.CONTROL_MODE, CaptureRequest.CONTROL_MODE_AUTO)
                            req.set(CaptureRequest.CONTROL_AE_MODE, CaptureRequest.CONTROL_AE_MODE_ON)
                            val afModes = ch.get(CameraCharacteristics.CONTROL_AF_AVAILABLE_MODES)
                            if (afModes != null && afModes.contains(CaptureRequest.CONTROL_AF_MODE_CONTINUOUS_VIDEO)) {
                                req.set(CaptureRequest.CONTROL_AF_MODE, CaptureRequest.CONTROL_AF_MODE_CONTINUOUS_VIDEO)
                            }
                            req.set(CaptureRequest.JPEG_ORIENTATION, orientation)
                            req.set(CaptureRequest.JPEG_QUALITY, 82.toByte())
                            s.setRepeatingRequest(req.build(), null, handler)
                            val cfg = ByteBuffer.allocate(16).order(ByteOrder.LITTLE_ENDIAN)
                            cfg.putInt(Proto.CAMERA_MAGIC)
                            cfg.putInt(jpegW)
                            cfg.putInt(jpegH)
                            cfg.putInt(30)
                            synchronized(this@CameraSession) {
                                out?.write(cfg.array())
                                out?.flush()
                            }
                            Log.i(TAG, "tablet camera streaming ${jpegW}x${jpegH} orientation=$orientation id=$cameraId")
                        } catch (t: Throwable) {
                            Log.w(TAG, "camera repeating request failed: $t")
                            closeSocket()
                        }
                    }
                    override fun onConfigureFailed(s: CameraCaptureSession) {
                        Log.w(TAG, "camera session configure failed")
                        closeSocket()
                    }
                }
                cam.createCaptureSession(listOf(surface), cb, handler)
            } catch (t: Throwable) {
                Log.w(TAG, "createSession failed: $t")
                closeSocket()
            }
        }

        private fun sendJpeg(img: android.media.Image) {
            val buf = img.planes[0].buffer
            val len = buf.remaining()
            if (len <= 0 || len > 8 * 1024 * 1024) return
            val bytes = ByteArray(len)
            buf.get(bytes)
            val nowUs = AppState.nowUs()
            val hdr = ByteBuffer.allocate(24).order(ByteOrder.LITTLE_ENDIAN)
            hdr.putInt(len)
            hdr.putInt(jpegW)
            hdr.putInt(jpegH)
            hdr.putInt(0)
            hdr.putLong(nowUs)
            synchronized(this) {
                val o = out ?: return
                o.write(hdr.array())
                o.write(bytes)
                o.flush()
            }
            frames++
            if (frames == 1L || frames % 120L == 0L) {
                Log.i(TAG, "camera frames=$frames size=${jpegW}x${jpegH} jpeg=$len")
            }
        }

        private fun closeSocket() {
            try { sock.close() } catch (_: Throwable) {}
        }

        fun stop() {
            if (stopped) return
            stopped = true
            val h = handler
            if (h != null) {
                h.post {
                    try { session?.close() } catch (_: Throwable) {}
                    try { device?.close() } catch (_: Throwable) {}
                    try { reader?.close() } catch (_: Throwable) {}
                    session = null
                    device = null
                    reader = null
                    try { out?.close() } catch (_: Throwable) {}
                    thread.quitSafely()
                }
            } else {
                try { thread.quitSafely() } catch (_: Throwable) {}
            }
            closeSocket()
        }
    }

    companion object {
        private const val TAG = "LimitlessCamera"
    }
}
