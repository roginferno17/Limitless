package dev.limitless.app.ui

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.SurfaceTexture
import android.opengl.GLES11Ext
import android.opengl.GLES20
import android.opengl.GLSurfaceView
import android.opengl.GLUtils
import android.util.Log
import android.view.Surface
import dev.limitless.app.core.AppState
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.FloatBuffer
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.opengles.GL10
import kotlin.math.roundToInt

/**
 * RGB video output path with lockstep vsync presentation.
 *
 * MediaCodec renders into a SurfaceTexture; VideoDecoder holds decoded output buffers and releases
 * exactly one frame per display vsync (AppState.releaseNextDecoded). This GLSurfaceView runs in
 * continuous mode so it swaps a buffer on every panel vsync (120 Hz) — SurfaceFlinger never misses a
 * video-layer composition — while the external texture is refreshed in order, one decoded frame per
 * vsync, without the async SurfaceTexture drops/reordering that cause judder.
 */
class VideoGlView(context: Context) : GLSurfaceView(context) {
    private val renderer = VideoRenderer()

    // Cursor overlay state for the GL renderer (drawn in the video surface itself so it is lockstep
    // with the 120 Hz video frame instead of updating a separate HWUI window layer). Coordinates,
    // visibility and shape are updated from the control thread and sampled as one atomic snapshot
    // by the GL thread so a frame can never mix a new X with an old Y (cursor ghost/trail frames).
    @Volatile private var glCursorOverlayActive = false
    private val glCursorLock = Any()
    private var glCursorX = -100f
    private var glCursorY = -100f
    private var glCursorVisible = false
    private var glCursorShape = 0

    /** Enabled only while the video surface is the visible top layer (Display mode, Island closed). */
    fun setGlCursorOverlayActive(active: Boolean) {
        glCursorOverlayActive = active
    }

    /** Latest host-forwarded cursor in view pixels; read by the GL thread on every vsync. */
    fun updateGlCursor(x: Float, y: Float, visible: Boolean, shape: Int) {
        synchronized(glCursorLock) {
            glCursorX = x
            glCursorY = y
            glCursorVisible = visible
            glCursorShape = shape
        }
    }

    init {
        setEGLConfigChooser(false) // RGB888, no depth/stencil buffer needed for the fullscreen video quad
        setEGLContextClientVersion(2)
        preserveEGLContextOnPause = true
        setRenderer(renderer)
        renderMode = RENDERMODE_CONTINUOUSLY
    }

    /** Updates the SurfaceTexture buffer size when the host switches stream orientation. */
    fun setVideoSize(w: Int, h: Int) {
        if (w < 100 || h < 100) return
        queueEvent { renderer.setBufferSize(w, h) }
    }

    private inner class VideoRenderer : Renderer {
        private var textureId = 0
        private var surfaceTexture: SurfaceTexture? = null
        private var outputSurface: Surface? = null
        private var program = 0
        private var aPosition = 0
        private var aTexCoord = 0
        private var uSTMatrix = 0
        private var uTexture = 0
        private val stMatrix = FloatArray(16)
        private val fetchedMatrix = FloatArray(16)
        private var rejectedTransformLogged = false
        private var firstReleasedNs = 0L
        private var bufferWidth = AppState.streamWidth.coerceAtLeast(100)
        private var bufferHeight = AppState.streamHeight.coerceAtLeast(100)
        private var hasFrame = false
        private var viewW = 0
        private var viewH = 0
        private var viewportX = 0f
        private var viewportY = 0f
        private var viewportW = 0f
        private var viewportH = 0f
        private var viewportDirty = true
        private var letterboxed = false
        private val loggedTransform = FloatArray(16) { Float.NaN }
        private val cursorGlyph = CursorGlyph()
        private var cursorProgram = 0
        private var cursorPos = 0
        private var cursorTexCoord = 0
        private var cursorRectLoc = 0
        private var cursorSampler = 0
        private var cursorTexture = 0
        private var cursorTextureShape = -1
        private var cursorTextureU = -1f
        private val cursorQuad: FloatBuffer = ByteBuffer.allocateDirect(4 * 4 * 4)
            .order(ByteOrder.nativeOrder())
            .asFloatBuffer()
            .apply {
                put(floatArrayOf(
                    0f, 0f, 0f, 0f,
                    1f, 0f, 1f, 0f,
                    0f, 1f, 0f, 1f,
                    1f, 1f, 1f, 1f
                ))
                position(0)
            }
        /** Fit the stream inside the panel preserving aspect ratio (letterbox 16:9 1080p on the 16:10
         *  tablet; 16:10 streams fill the panel exactly as before). */
        private fun updateViewport() {
            if (viewW <= 0 || viewH <= 0 || bufferWidth <= 0 || bufferHeight <= 0) {
                viewportX = 0f; viewportY = 0f
                viewportW = viewW.toFloat(); viewportH = viewH.toFloat()
                letterboxed = false
                viewportDirty = true
                return
            }
            val viewAR = viewW.toFloat() / viewH.toFloat()
            val videoAR = bufferWidth.toFloat() / bufferHeight.toFloat()
            if (videoAR > viewAR) {
                viewportW = viewW.toFloat()
                viewportH = viewportW / videoAR
                viewportX = 0f
                viewportY = (viewH.toFloat() - viewportH) / 2f
            } else {
                viewportH = viewH.toFloat()
                viewportW = viewportH * videoAR
                viewportX = (viewW.toFloat() - viewportW) / 2f
                viewportY = 0f
            }
            letterboxed = viewportW < viewW - 0.5f || viewportH < viewH - 0.5f
            viewportDirty = true
        }

        fun setBufferSize(w: Int, h: Int) {
            if (w < 100 || h < 100) return
            if (bufferWidth == w && bufferHeight == h) return
            bufferWidth = w
            bufferHeight = h
            try {
                surfaceTexture?.setDefaultBufferSize(w, h)
            } catch (_: Throwable) {
            }
            updateViewport()
        }

        private val quad: FloatBuffer = ByteBuffer.allocateDirect(4 * 4 * 4)
            .order(ByteOrder.nativeOrder())
            .asFloatBuffer()
            .apply {
                put(floatArrayOf(
                    -1f, -1f, 0f, 0f,
                    1f, -1f, 1f, 0f,
                    -1f, 1f, 0f, 1f,
                    1f, 1f, 1f, 1f
                ))
                position(0)
            }

        private fun applyViewport() {
            val vx = viewportX.roundToInt()
            val vwPx = viewportW.roundToInt().coerceAtLeast(1)
            val vhPx = viewportH.roundToInt().coerceAtLeast(1)
            val vy = (viewH.toFloat() - viewportY - viewportH).roundToInt()
            GLES20.glViewport(vx, vy, vwPx, vhPx)
            viewportDirty = false
        }

        /**
         * Rejects an all-identity/degenerate SurfaceTexture matrix. Right after a decoder start,
         * reconnect or surface change the SurfaceTexture can report identity for the first latch;
         * committing that matrix flips the whole desktop upside down. Valid MediaCodec output on
         * this pipeline always carries a Y-flip (and crop/rotation) transform.
         */
        private fun isUsableTransform(m: FloatArray): Boolean {
            for (v in m) if (!v.isFinite()) return false
            val det = m[0] * m[5] - m[1] * m[4]
            if (kotlin.math.abs(det) < 0.25f) return false
            val identity = kotlin.math.abs(m[0] - 1f) < 1e-4f && kotlin.math.abs(m[5] - 1f) < 1e-4f &&
                kotlin.math.abs(m[10] - 1f) < 1e-4f && kotlin.math.abs(m[15] - 1f) < 1e-4f &&
                kotlin.math.abs(m[1]) < 1e-4f && kotlin.math.abs(m[2]) < 1e-4f && kotlin.math.abs(m[3]) < 1e-4f &&
                kotlin.math.abs(m[4]) < 1e-4f && kotlin.math.abs(m[6]) < 1e-4f && kotlin.math.abs(m[7]) < 1e-4f &&
                kotlin.math.abs(m[8]) < 1e-4f && kotlin.math.abs(m[9]) < 1e-4f && kotlin.math.abs(m[11]) < 1e-4f &&
                kotlin.math.abs(m[12]) < 1e-4f && kotlin.math.abs(m[13]) < 1e-4f && kotlin.math.abs(m[14]) < 1e-4f
            return !identity
        }

        /** Restores the video program/attributes after a cursor overlay pass. */
        private fun restoreVideoGlState() {
            GLES20.glDisable(GLES20.GL_BLEND)
            GLES20.glUseProgram(program)
            GLES20.glActiveTexture(GLES20.GL_TEXTURE0)
            GLES20.glBindTexture(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, textureId)
            GLES20.glUniform1i(uTexture, 0)
            quad.position(0)
            GLES20.glVertexAttribPointer(aPosition, 2, GLES20.GL_FLOAT, false, 16, quad)
            GLES20.glEnableVertexAttribArray(aPosition)
            quad.position(2)
            GLES20.glVertexAttribPointer(aTexCoord, 2, GLES20.GL_FLOAT, false, 16, quad)
            GLES20.glEnableVertexAttribArray(aTexCoord)
        }

        /** One-time GL state: program bound, texture unit bound, static vertex pointers enabled.
         *  Subsequent frames only need updateTexImage + (rare) matrix upload + draw. */
        private fun setupGlState() {
            GLES20.glDisable(GLES20.GL_DEPTH_TEST)
            GLES20.glDisable(GLES20.GL_BLEND)
            GLES20.glDisable(GLES20.GL_CULL_FACE)
            GLES20.glDisable(GLES20.GL_DITHER)
            GLES20.glClearColor(0f, 0f, 0f, 1f)
            restoreVideoGlState()
            viewportDirty = true
        }

        private fun ensureCursorTexture(shape: Int, u: Float) {
            if (cursorTexture != 0 && shape == cursorTextureShape && u == cursorTextureU) return
            if (cursorTexture == 0) {
                val ids = IntArray(1)
                GLES20.glGenTextures(1, ids, 0)
                cursorTexture = ids[0]
            }
            val bmp = Bitmap.createBitmap(CURSOR_BMP_W, CURSOR_BMP_H, Bitmap.Config.ARGB_8888)
            val cv = Canvas(bmp)
            cv.translate(CURSOR_HOT_X, CURSOR_HOT_Y)
            cursorGlyph.draw(cv, shape, 1.55f * u * CURSOR_SS)
            GLES20.glActiveTexture(GLES20.GL_TEXTURE1)
            GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, cursorTexture)
            GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_MIN_FILTER, GLES20.GL_LINEAR)
            GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_MAG_FILTER, GLES20.GL_LINEAR)
            GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_WRAP_S, GLES20.GL_CLAMP_TO_EDGE)
            GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_WRAP_T, GLES20.GL_CLAMP_TO_EDGE)
            GLUtils.texImage2D(GLES20.GL_TEXTURE_2D, 0, bmp, 0)
            bmp.recycle()
            cursorTextureShape = shape
            cursorTextureU = u
        }

        /** Draws the cursor into the same EGL buffer as the video frame, lockstep with the 120 Hz vsync. */
        private fun drawCursorOverlay() {
            if (!glCursorOverlayActive || viewW <= 0 || viewH <= 0) return
            val shape: Int
            val cx: Float
            val cy: Float
            val visible: Boolean
            synchronized(glCursorLock) {
                shape = glCursorShape
                cx = glCursorX
                cy = glCursorY
                visible = glCursorVisible
            }
            if (!visible) return
            val u = viewW / 2560f
            ensureCursorTexture(shape, u)
            GLES20.glViewport(0, 0, viewW, viewH)
            GLES20.glEnable(GLES20.GL_BLEND)
            GLES20.glBlendFunc(GLES20.GL_ONE, GLES20.GL_ONE_MINUS_SRC_ALPHA)
            GLES20.glUseProgram(cursorProgram)
            cursorQuad.position(0)
            GLES20.glVertexAttribPointer(cursorPos, 2, GLES20.GL_FLOAT, false, 16, cursorQuad)
            GLES20.glEnableVertexAttribArray(cursorPos)
            cursorQuad.position(2)
            GLES20.glVertexAttribPointer(cursorTexCoord, 2, GLES20.GL_FLOAT, false, 16, cursorQuad)
            GLES20.glEnableVertexAttribArray(cursorTexCoord)
            GLES20.glActiveTexture(GLES20.GL_TEXTURE1)
            GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, cursorTexture)
            GLES20.glUniform1i(cursorSampler, 1)
            val wPx = CURSOR_BMP_W / CURSOR_SS
            val hPx = CURSOR_BMP_H / CURSOR_SS
            val hotPx = CURSOR_HOT_X / CURSOR_SS
            val hotPy = CURSOR_HOT_Y / CURSOR_SS
            val leftNdc = (cx - hotPx) * 2f / viewW - 1f
            val topNdc = 1f - (cy - hotPy) * 2f / viewH
            val widthNdc = wPx * 2f / viewW
            val heightNdc = hPx * 2f / viewH
            GLES20.glUniform4f(cursorRectLoc, leftNdc, topNdc, widthNdc, heightNdc)
            GLES20.glDrawArrays(GLES20.GL_TRIANGLE_STRIP, 0, 4)
            GLES20.glDisableVertexAttribArray(cursorPos)
            GLES20.glDisableVertexAttribArray(cursorTexCoord)
            restoreVideoGlState()
        }

        private fun buildCursorProgram(): Int {
            val vs = compileShader(GLES20.GL_VERTEX_SHADER, """
                attribute vec2 aPos;
                attribute vec2 aTex;
                uniform vec4 uRect;
                varying vec2 vTex;
                void main() {
                    gl_Position = vec4(uRect.x + aPos.x * uRect.z, uRect.y - aPos.y * uRect.w, 0.0, 1.0);
                    vTex = aTex;
                }
            """.trimIndent())
            val fs = compileShader(GLES20.GL_FRAGMENT_SHADER, """
                precision mediump float;
                varying vec2 vTex;
                uniform sampler2D uTex;
                void main() {
                    gl_FragColor = texture2D(uTex, vTex);
                }
            """.trimIndent())
            val p = GLES20.glCreateProgram()
            GLES20.glAttachShader(p, vs)
            GLES20.glAttachShader(p, fs)
            GLES20.glLinkProgram(p)
            val status = IntArray(1)
            GLES20.glGetProgramiv(p, GLES20.GL_LINK_STATUS, status, 0)
            if (status[0] != GLES20.GL_TRUE) {
                throw RuntimeException("cursor GL program link failed: " + GLES20.glGetProgramInfoLog(p))
            }
            GLES20.glDeleteShader(vs)
            GLES20.glDeleteShader(fs)
            return p
        }

        private var lastLatchedTimestamp = Long.MIN_VALUE
        private var pendingLatchNs = 0L
        private var latchWindowNs = 0L
        private var latchCount = 0
        private var missedLatchCount = 0
        private val reportLatch = Log.isLoggable("LimitlessCadence", Log.DEBUG)

        override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) {
            try {
                android.os.Process.setThreadPriority(android.os.Process.THREAD_PRIORITY_URGENT_DISPLAY)
            } catch (_: Throwable) {
            }
            bufferWidth = AppState.streamWidth.coerceAtLeast(100)
            bufferHeight = AppState.streamHeight.coerceAtLeast(100)
            textureId = createExternalTexture()
            val st = SurfaceTexture(textureId)
            st.setDefaultBufferSize(bufferWidth, bufferHeight)
            surfaceTexture = st
            pendingLatchNs = 0L
            lastLatchedTimestamp = Long.MIN_VALUE
            firstReleasedNs = 0L
            latchCount = 0
            missedLatchCount = 0
            latchWindowNs = 0L
            outputSurface = Surface(st)
            program = buildProgram()
            aPosition = GLES20.glGetAttribLocation(program, "aPosition")
            aTexCoord = GLES20.glGetAttribLocation(program, "aTexCoord")
            uSTMatrix = GLES20.glGetUniformLocation(program, "uSTMatrix")
            uTexture = GLES20.glGetUniformLocation(program, "sTexture")
            cursorProgram = buildCursorProgram()
            cursorPos = GLES20.glGetAttribLocation(cursorProgram, "aPos")
            cursorTexCoord = GLES20.glGetAttribLocation(cursorProgram, "aTex")
            cursorRectLoc = GLES20.glGetUniformLocation(cursorProgram, "uRect")
            cursorSampler = GLES20.glGetUniformLocation(cursorProgram, "uTex")
            cursorTexture = 0
            cursorTextureShape = -1
            cursorTextureU = -1f
            setupGlState()
            AppState.surface = outputSurface
        }

        override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) {
            viewW = width
            viewH = height
            updateViewport()
            viewportDirty = true
        }

        override fun onDrawFrame(gl: GL10?) {
            val st = surfaceTexture ?: return
            val wantW = AppState.streamWidth
            val wantH = AppState.streamHeight
            if (wantW > 100 && wantH > 100 && (wantW != bufferWidth || wantH != bufferHeight)) {
                bufferWidth = wantW
                bufferHeight = wantH
                try {
                    st.setDefaultBufferSize(wantW, wantH)
                } catch (_: Throwable) {
                }
                updateViewport()
            }
            // Latch the previously released buffer before releasing its successor. A
            // same-tick release can be too late for updateTexImage, and releasing again
            // before latching allows SurfaceTexture to skip the earlier image.
            val drawNs = System.nanoTime()
            if (pendingLatchNs != 0L) {
                try {
                    st.updateTexImage()
                    val timestamp = st.timestamp
                    if (timestamp != 0L && timestamp != lastLatchedTimestamp) {
                        pendingLatchNs = 0L
                        lastLatchedTimestamp = timestamp
                        if (reportLatch) latchCount++
                        st.getTransformMatrix(fetchedMatrix)
                        val usable = isUsableTransform(fetchedMatrix)
                        if (!usable && !rejectedTransformLogged) {
                            rejectedTransformLogged = true
                            Log.i("LimitlessGl", "deferred unready transform: " + fetchedMatrix.joinToString(","))
                        }
                        if (usable || (!hasFrame && drawNs - firstReleasedNs > 750_000_000L)) {
                            if (!fetchedMatrix.contentEquals(loggedTransform)) {
                                fetchedMatrix.copyInto(stMatrix)
                                fetchedMatrix.copyInto(loggedTransform)
                                Log.i("LimitlessGl", "video transform: " + stMatrix.joinToString(","))
                            }
                            hasFrame = true
                        }
                    } else if (reportLatch) {
                        missedLatchCount++
                    }
                } catch (_: IllegalStateException) {
                    pendingLatchNs = 0L
                }
                // A codec reset or a destroyed producer can discard a queued buffer.
                if (pendingLatchNs != 0L && drawNs - pendingLatchNs >= 50_000_000L) pendingLatchNs = 0L
            }
            if (pendingLatchNs == 0L && AppState.releaseNextDecoded?.invoke() == true) {
                pendingLatchNs = drawNs
                if (firstReleasedNs == 0L) firstReleasedNs = drawNs
            }
            if (reportLatch) {
                if (latchWindowNs == 0L) latchWindowNs = drawNs
                if (drawNs - latchWindowNs >= 1_000_000_000L) {
                    val fps = latchCount * 1_000_000_000.0 / (drawNs - latchWindowNs)
                    Log.d("LimitlessCadence", "textureLatchFps=$fps missedLatchTicks=$missedLatchCount")
                    latchWindowNs = drawNs
                    latchCount = 0
                    missedLatchCount = 0
                }
            }
            if (hasFrame) {
                if (viewportDirty || letterboxed) {
                    // Clear only when needed (letterbox bars) or after a viewport change; full-screen 16:10
                    // streams skip both the clear and viewport calls every frame.
                    GLES20.glViewport(0, 0, viewW, viewH)
                    GLES20.glClear(GLES20.GL_COLOR_BUFFER_BIT)
                    applyViewport()
                }
                GLES20.glUniformMatrix4fv(uSTMatrix, 1, false, stMatrix, 0)
                GLES20.glDrawArrays(GLES20.GL_TRIANGLE_STRIP, 0, 4)
            } else if (viewportDirty || letterboxed) {
                GLES20.glViewport(0, 0, viewW, viewH)
                GLES20.glClear(GLES20.GL_COLOR_BUFFER_BIT)
                viewportDirty = false
            }
            drawCursorOverlay()
        }

        fun currentSurface(): Surface? = outputSurface

        fun release() {
            val old = outputSurface
            outputSurface = null
            try {
                old?.release()
            } catch (_: Throwable) {
            }
            if (AppState.surface === old) AppState.surface = null
            try {
                surfaceTexture?.release()
            } catch (_: Throwable) {
            }
            surfaceTexture = null
            // texture deletion must happen on the GL thread; the EGL context teardown does it for us here
            textureId = 0
            cursorTexture = 0
            cursorTextureShape = -1
            cursorTextureU = -1f
        }

        private fun createExternalTexture(): Int {
            val ids = IntArray(1)
            GLES20.glGenTextures(1, ids, 0)
            GLES20.glBindTexture(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, ids[0])
            GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_MIN_FILTER, GLES20.GL_LINEAR)
            GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_MAG_FILTER, GLES20.GL_LINEAR)
            GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_WRAP_S, GLES20.GL_CLAMP_TO_EDGE)
            GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_WRAP_T, GLES20.GL_CLAMP_TO_EDGE)
            return ids[0]
        }

        private fun buildProgram(): Int {
            val vs = compileShader(GLES20.GL_VERTEX_SHADER, """
                attribute vec4 aPosition;
                attribute vec2 aTexCoord;
                uniform mat4 uSTMatrix;
                varying vec2 vTexCoord;
                void main() {
                    gl_Position = aPosition;
                    vTexCoord = (uSTMatrix * vec4(aTexCoord, 0.0, 1.0)).xy;
                }
            """.trimIndent())
            val fs = compileShader(GLES20.GL_FRAGMENT_SHADER, """
                #extension GL_OES_EGL_image_external : require
                precision mediump float;
                varying vec2 vTexCoord;
                uniform samplerExternalOES sTexture;
                void main() {
                    gl_FragColor = texture2D(sTexture, vTexCoord);
                }
            """.trimIndent())
            val p = GLES20.glCreateProgram()
            GLES20.glAttachShader(p, vs)
            GLES20.glAttachShader(p, fs)
            GLES20.glLinkProgram(p)
            val status = IntArray(1)
            GLES20.glGetProgramiv(p, GLES20.GL_LINK_STATUS, status, 0)
            if (status[0] != GLES20.GL_TRUE) {
                throw RuntimeException("video GL program link failed: " + GLES20.glGetProgramInfoLog(p))
            }
            GLES20.glDeleteShader(vs)
            GLES20.glDeleteShader(fs)
            return p
        }

        private fun compileShader(type: Int, src: String): Int {
            val s = GLES20.glCreateShader(type)
            GLES20.glShaderSource(s, src)
            GLES20.glCompileShader(s)
            val status = IntArray(1)
            GLES20.glGetShaderiv(s, GLES20.GL_COMPILE_STATUS, status, 0)
            if (status[0] != GLES20.GL_TRUE) {
                throw RuntimeException("video GL shader compile failed: " + GLES20.glGetShaderInfoLog(s))
            }
            return s
        }
    }

    override fun onDetachedFromWindow() {
        // Detach the decoder surface immediately, but release SurfaceTexture on the GL thread.
        if (AppState.surface === renderer.currentSurface()) AppState.surface = null
        queueEvent { renderer.release() }
        super.onDetachedFromWindow()
    }

    companion object {
        private const val CURSOR_BMP_W = 160
        private const val CURSOR_BMP_H = 192
        private const val CURSOR_HOT_X = 64f
        private const val CURSOR_HOT_Y = 64f
        private const val CURSOR_SS = 2f // 2x supersampled shape texture, drawn at native 1x size
    }
}
