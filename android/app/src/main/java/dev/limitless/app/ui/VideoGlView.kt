package dev.limitless.app.ui

import android.content.Context
import android.graphics.SurfaceTexture
import android.opengl.GLES11Ext
import android.opengl.GLES20
import android.opengl.GLSurfaceView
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
        private var transformDirty = true
        private var transformUpload = true
        private var frameReleasedPrev = false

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
            transformDirty = true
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

        /** One-time GL state: program bound, texture unit bound, static vertex pointers enabled.
         *  Subsequent frames only need updateTexImage + (rare) matrix upload + draw. */
        private fun setupGlState() {
            GLES20.glDisable(GLES20.GL_DEPTH_TEST)
            GLES20.glDisable(GLES20.GL_BLEND)
            GLES20.glDisable(GLES20.GL_CULL_FACE)
            GLES20.glDisable(GLES20.GL_DITHER)
            GLES20.glClearColor(0f, 0f, 0f, 1f)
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
            transformDirty = true
            transformUpload = true
            viewportDirty = true
        }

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
            outputSurface = Surface(st)
            program = buildProgram()
            aPosition = GLES20.glGetAttribLocation(program, "aPosition")
            aTexCoord = GLES20.glGetAttribLocation(program, "aTexCoord")
            uSTMatrix = GLES20.glGetUniformLocation(program, "uSTMatrix")
            uTexture = GLES20.glGetUniformLocation(program, "sTexture")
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
                transformDirty = true
                updateViewport()
            }
            // If the decoder released a frame at the previous vsync, consume + draw it now. If no
            // frame was available then (host fps below panel refresh, e.g. 60 Hz modes or a static/
            // slow scene), skip updateTexImage + draw + buffer swap entirely and still release the
            // next decoded buffer for the following vsync. This preserves identical displayed-frame
            // timing while cutting GL work in low-fps modes and on empty vsyncs.
            if (!frameReleasedPrev) {
                frameReleasedPrev = AppState.releaseNextDecoded?.invoke() ?: false
                return
            }
            try {
                st.updateTexImage()
                if (transformDirty) {
                    st.getTransformMatrix(stMatrix)
                    transformDirty = false
                    transformUpload = true
                }
                hasFrame = true
            } catch (_: Throwable) {
            }
            // Queue the next decoded frame for the following vsync (ordered, no SurfaceTexture drops).
            frameReleasedPrev = AppState.releaseNextDecoded?.invoke() ?: false
            if (!hasFrame) return
            if (viewportDirty || letterboxed) {
                // Clear only when needed (letterbox bars) or after a viewport change; full-screen 16:10
                // streams skip both the clear and viewport calls every frame.
                GLES20.glViewport(0, 0, viewW, viewH)
                GLES20.glClear(GLES20.GL_COLOR_BUFFER_BIT)
                applyViewport()
            }
            if (transformUpload) {
                GLES20.glUniformMatrix4fv(uSTMatrix, 1, false, stMatrix, 0)
                transformUpload = false
            }
            GLES20.glDrawArrays(GLES20.GL_TRIANGLE_STRIP, 0, 4)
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
}
