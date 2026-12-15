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

/**
 * RGB video output path. MediaCodec renders into a SurfaceTexture; this GLSurfaceView draws it as a
 * single textured quad and swaps through the GPU. Unlike a NV12 SurfaceView video overlay (which the
 * Qualcomm HWC latched at only 60-90 fps on this panel), the RGB GPU surface follows the app window
 * frame rate and can present at 120 Hz.
 */
class VideoGlView(context: Context) : GLSurfaceView(context) {
    private val renderer = VideoRenderer()

    init {
        setEGLContextClientVersion(2)
        preserveEGLContextOnPause = true
        setRenderer(renderer)
        renderMode = RENDERMODE_WHEN_DIRTY
    }

    private inner class VideoRenderer : Renderer, SurfaceTexture.OnFrameAvailableListener {
        private var textureId = 0
        private var surfaceTexture: SurfaceTexture? = null
        private var outputSurface: Surface? = null
        private var program = 0
        private var aPosition = 0
        private var aTexCoord = 0
        private var uSTMatrix = 0
        private var uTexture = 0
        private val stMatrix = FloatArray(16)
        private var bufferWidth = 1920
        private var bufferHeight = 1200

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

        override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) {
            GLES20.glClearColor(0f, 0f, 0f, 1f)
            textureId = createExternalTexture()
            val st = SurfaceTexture(textureId)
            st.setDefaultBufferSize(bufferWidth, bufferHeight)
            st.setOnFrameAvailableListener(this)
            surfaceTexture = st
            outputSurface = Surface(st)
            program = buildProgram()
            aPosition = GLES20.glGetAttribLocation(program, "aPosition")
            aTexCoord = GLES20.glGetAttribLocation(program, "aTexCoord")
            uSTMatrix = GLES20.glGetUniformLocation(program, "uSTMatrix")
            uTexture = GLES20.glGetUniformLocation(program, "sTexture")
            AppState.surface = outputSurface
        }

        override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) {
            GLES20.glViewport(0, 0, width, height)
        }

        override fun onDrawFrame(gl: GL10?) {
            val st = surfaceTexture ?: return
            st.updateTexImage()
            st.getTransformMatrix(stMatrix)
            GLES20.glClear(GLES20.GL_COLOR_BUFFER_BIT)
            GLES20.glUseProgram(program)
            GLES20.glActiveTexture(GLES20.GL_TEXTURE0)
            GLES20.glBindTexture(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, textureId)
            GLES20.glUniform1i(uTexture, 0)
            GLES20.glUniformMatrix4fv(uSTMatrix, 1, false, stMatrix, 0)
            quad.position(0)
            GLES20.glVertexAttribPointer(aPosition, 2, GLES20.GL_FLOAT, false, 16, quad)
            GLES20.glEnableVertexAttribArray(aPosition)
            quad.position(2)
            GLES20.glVertexAttribPointer(aTexCoord, 2, GLES20.GL_FLOAT, false, 16, quad)
            GLES20.glEnableVertexAttribArray(aTexCoord)
            GLES20.glDrawArrays(GLES20.GL_TRIANGLE_STRIP, 0, 4)
            GLES20.glDisableVertexAttribArray(aPosition)
            GLES20.glDisableVertexAttribArray(aTexCoord)
        }

        override fun onFrameAvailable(st: SurfaceTexture?) {
            requestRender()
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
