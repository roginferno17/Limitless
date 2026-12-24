package dev.limitless.app.ui

import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF

/** Custom ultra-light line icon set drawn on a 24-unit grid. No icon fonts. */
object Icons {
    const val SHOT = 1
    const val CURSOR_LOCK = 2
    const val MUTE = 6
    const val COMBINED_SHOT = 7
    const val CAMERA = 8
    const val SPEAKER = 9
    const val BRIGHTNESS = 10
    const val IMMERSIVE = 13
    const val VOLUME = 14
    const val MONITOR = 15
    const val CHEVRON = 16
    const val SPARK = 17
    const val MOON = 18
    const val HAND = 19
    const val MIXER = 20
    const val THERMO = 21
    const val CHIP = 22
    const val WEATHER_SUN = 23
    const val WEATHER_CLOUD = 24
    const val WEATHER_PARTLY = 25
    const val WEATHER_RAIN = 26
    const val WEATHER_STORM = 27
    const val WEATHER_FOG = 28
    const val WEATHER_SNOW = 29

    private val st = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeCap = Paint.Cap.ROUND
        strokeJoin = Paint.Join.ROUND
    }
    private val fl = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }

    private fun roundRect(l: Float, t: Float, r: Float, b: Float, rad: Float): Path =
        Path().apply { addRoundRect(RectF(l, t, r, b), rad, rad, Path.Direction.CW) }

    // S24 prebuilt paths: zero Path/RectF allocations per draw frame.
    private val shotCorners = Path().apply {
        moveTo(3.5f, 8.5f); lineTo(3.5f, 5.5f); quadTo(3.5f, 3.5f, 5.5f, 3.5f); lineTo(8.5f, 3.5f)
        moveTo(15.5f, 3.5f); lineTo(18.5f, 3.5f); quadTo(20.5f, 3.5f, 20.5f, 5.5f); lineTo(20.5f, 8.5f)
        moveTo(20.5f, 15.5f); lineTo(20.5f, 18.5f); quadTo(20.5f, 20.5f, 18.5f, 20.5f); lineTo(15.5f, 20.5f)
        moveTo(8.5f, 20.5f); lineTo(5.5f, 20.5f); quadTo(3.5f, 20.5f, 3.5f, 18.5f); lineTo(3.5f, 15.5f)
    }
    private val muteSp = Path().apply {
        moveTo(3f, 9.4f); lineTo(6.6f, 9.4f); lineTo(11f, 5.4f)
        lineTo(11f, 18.6f); lineTo(6.6f, 14.6f); lineTo(3f, 14.6f); close()
    }
    private val muteWave = Path().apply {
        moveTo(14.2f, 9.2f); cubicTo(15.9f, 10.5f, 15.9f, 13.5f, 14.2f, 14.8f)
    }
    private val combinedBack = roundRect(2.4f, 4.8f, 13.8f, 14.8f, 1.8f)
    private val combinedFront = roundRect(9.6f, 9.2f, 21.0f, 19.2f, 1.8f)
    private val cameraBody = roundRect(2.8f, 6.8f, 21.2f, 18.2f, 2.4f)
    private val cameraTop = Path().apply {
        moveTo(7.6f, 6.8f); lineTo(9.2f, 4.2f); lineTo(14.8f, 4.2f); lineTo(16.4f, 6.8f)
    }
    private val speakerSp = Path().apply {
        moveTo(3.2f, 9.2f); lineTo(7.0f, 9.2f); lineTo(11.6f, 5.2f)
        lineTo(11.6f, 18.8f); lineTo(7.0f, 14.8f); lineTo(3.2f, 14.8f); close()
    }
    private val wave1 = Path().apply {
        moveTo(14.2f, 9.0f); cubicTo(16.0f, 10.4f, 16.0f, 13.6f, 14.2f, 15.0f)
    }
    private val wave2 = Path().apply {
        moveTo(17.0f, 6.8f); cubicTo(20.2f, 9.3f, 20.2f, 14.7f, 17.0f, 17.2f)
    }
    private val brightnessRays = Path().apply {
        for (i in 0 until 8) {
            val a = Math.toRadians((i * 45).toDouble())
            val cs = kotlin.math.cos(a).toFloat()
            val sn = kotlin.math.sin(a).toFloat()
            moveTo(12f + cs * 7.4f, 12f + sn * 7.4f)
            lineTo(12f + cs * 9.7f, 12f + sn * 9.7f)
        }
    }
    private val immersiveCorners = Path().apply {
        val s = 5.6f
        moveTo(3.2f, 3.2f + s); lineTo(3.2f, 3.2f); lineTo(3.2f + s, 3.2f)
        moveTo(20.8f - s, 3.2f); lineTo(20.8f, 3.2f); lineTo(20.8f, 3.2f + s)
        moveTo(20.8f, 20.8f - s); lineTo(20.8f, 20.8f); lineTo(20.8f - s, 20.8f)
        moveTo(3.2f + s, 20.8f); lineTo(3.2f, 20.8f); lineTo(3.2f, 20.8f - s)
    }
    private val monitorScreen = roundRect(2.8f, 4.4f, 21.2f, 16.2f, 2.2f)
    private val chevronPath = Path().apply {
        moveTo(6.4f, 9.2f); lineTo(12f, 14.8f); lineTo(17.6f, 9.2f)
    }
    private val sparkPath = Path().apply {
        moveTo(12f, 2.6f)
        quadTo(13.0f, 10.9f, 21.4f, 12f)
        quadTo(13.0f, 13.1f, 12f, 21.4f)
        quadTo(11.0f, 13.1f, 2.6f, 12f)
        quadTo(11.0f, 10.9f, 12f, 2.6f)
        close()
    }
    private val moonPath = Path().apply {
        moveTo(19.6f, 14.2f)
        cubicTo(18.0f, 18.2f, 13.7f, 20.6f, 9.3f, 19.6f)
        cubicTo(5.0f, 18.6f, 2.4f, 14.5f, 3.4f, 10.2f)
        cubicTo(4.2f, 6.7f, 7.2f, 4.1f, 10.8f, 3.6f)
        cubicTo(8.5f, 6.4f, 8.7f, 10.6f, 11.4f, 13.2f)
        cubicTo(13.6f, 15.3f, 16.9f, 15.7f, 19.6f, 14.2f)
        close()
    }
    private val handPath = Path().apply {
        // Stylized open palm + fingers for Touch Lock
        moveTo(6.2f, 14.5f)
        lineTo(4.5f, 11.8f)
        cubicTo(3.9f, 10.9f, 4.8f, 9.7f, 5.9f, 10.3f)
        lineTo(7.4f, 11.8f)
        lineTo(7.4f, 5.6f)
        cubicTo(7.4f, 4.4f, 9.2f, 4.4f, 9.2f, 5.6f)
        lineTo(9.2f, 10.6f)
        lineTo(10.6f, 4.0f)
        cubicTo(10.6f, 2.8f, 12.6f, 2.8f, 12.6f, 4.0f)
        lineTo(12.6f, 10.5f)
        lineTo(14.0f, 4.7f)
        cubicTo(14.0f, 3.5f, 16.0f, 3.5f, 16.0f, 4.7f)
        lineTo(16.0f, 11.1f)
        lineTo(17.4f, 6.8f)
        cubicTo(17.4f, 5.7f, 19.2f, 5.9f, 19.1f, 7.2f)
        lineTo(18.6f, 15.2f)
        cubicTo(18.3f, 18.8f, 15.4f, 21.0f, 11.8f, 21.0f)
        cubicTo(8.8f, 21.0f, 7.0f, 18.4f, 6.2f, 14.5f)
        close()
    }
    private val chipBody = roundRect(6.4f, 6.4f, 17.6f, 17.6f, 2.0f)
    private val chipCore = roundRect(9.4f, 9.4f, 14.6f, 14.6f, 1.0f)
    private val cloudPath = Path().apply {
        moveTo(7.2f, 18.2f)
        lineTo(17.4f, 18.2f)
        cubicTo(19.9f, 18.2f, 21.6f, 16.5f, 21.6f, 14.3f)
        cubicTo(21.6f, 12.3f, 20.1f, 10.7f, 18.1f, 10.4f)
        cubicTo(17.5f, 7.2f, 14.8f, 5.2f, 11.8f, 5.4f)
        cubicTo(8.9f, 5.6f, 6.8f, 7.9f, 6.4f, 10.8f)
        cubicTo(4.2f, 11.2f, 2.6f, 12.9f, 2.6f, 15.0f)
        cubicTo(2.6f, 16.9f, 4.4f, 18.2f, 7.2f, 18.2f)
        close()
    }
    private val stormBolt = Path().apply {
        moveTo(13.2f, 14.2f)
        lineTo(10.8f, 18.2f)
        lineTo(13.0f, 18.2f)
        lineTo(11.6f, 21.8f)
        lineTo(15.2f, 17.0f)
        lineTo(13.0f, 17.0f)
        close()
    }

    fun draw(c: Canvas, kind: Int, cx: Float, cy: Float, size: Float, color: Int, sw: Float = 2.2f) {
        val k = size / 24f
        c.save()
        c.translate(cx - size / 2f, cy - size / 2f)
        c.scale(k, k)
        st.color = color
        st.strokeWidth = (sw / k).coerceAtLeast(1.0f)
        fl.color = color
        when (kind) {
            SHOT -> {
                c.drawPath(shotCorners, st)
                c.drawCircle(12f, 12f, 3.4f, st)
                c.drawCircle(12f, 12f, 0.9f, fl)
            }
            CURSOR_LOCK -> {
                c.drawCircle(12f, 12f, 6.2f, st)
                c.drawLine(12f, 2.6f, 12f, 5.8f, st)
                c.drawLine(12f, 18.2f, 12f, 21.4f, st)
                c.drawLine(2.6f, 12f, 5.8f, 12f, st)
                c.drawLine(18.2f, 12f, 21.4f, 12f, st)
                c.drawCircle(12f, 12f, 1.3f, fl)
            }
            MUTE -> {
                c.drawPath(muteSp, st)
                c.drawPath(muteWave, st)
                c.drawLine(16.2f, 9.4f, 21.0f, 14.6f, st)
                c.drawLine(21.0f, 9.4f, 16.2f, 14.6f, st)
            }
            COMBINED_SHOT -> {
                c.drawPath(combinedBack, st)
                c.drawPath(combinedFront, st)
                c.drawLine(5.2f, 17.4f, 7.6f, 17.4f, st)
                c.drawCircle(11.7f, 11.8f, 0.9f, fl)
            }
            CAMERA -> {
                c.drawPath(cameraBody, st)
                c.drawPath(cameraTop, st)
                c.drawCircle(12f, 12.5f, 3.2f, st)
            }
            SPEAKER, VOLUME -> {
                c.drawPath(speakerSp, st)
                c.drawPath(wave1, st)
                c.drawPath(wave2, st)
            }
            BRIGHTNESS -> {
                c.drawCircle(12f, 12f, 4.0f, st)
                c.drawPath(brightnessRays, st)
            }
            IMMERSIVE -> {
                c.drawPath(immersiveCorners, st)
                c.drawCircle(12f, 12f, 2.6f, fl)
            }
            MONITOR -> {
                c.drawPath(monitorScreen, st)
                c.drawLine(12f, 16.2f, 12f, 19.6f, st)
                c.drawLine(8.2f, 19.6f, 15.8f, 19.6f, st)
            }
            CHEVRON -> c.drawPath(chevronPath, st)
            SPARK -> c.drawPath(sparkPath, fl)
            MOON -> c.drawPath(moonPath, st)
            HAND -> c.drawPath(handPath, st)
            MIXER -> {
                c.drawLine(6.2f, 4.2f, 6.2f, 19.8f, st)
                c.drawLine(12.0f, 4.2f, 12.0f, 19.8f, st)
                c.drawLine(17.8f, 4.2f, 17.8f, 19.8f, st)
                c.drawCircle(6.2f, 9.0f, 2.1f, fl)
                c.drawCircle(12.0f, 15.2f, 2.1f, fl)
                c.drawCircle(17.8f, 7.6f, 2.1f, fl)
            }
            THERMO -> {
                c.drawLine(12f, 4.2f, 12f, 13.8f, st)
                c.drawCircle(12f, 16.8f, 3.2f, st)
                c.drawCircle(12f, 16.8f, 1.4f, fl)
                c.drawLine(15.8f, 6.6f, 18.0f, 6.6f, st)
                c.drawLine(15.8f, 10.2f, 17.6f, 10.2f, st)
            }
            CHIP -> {
                c.drawPath(chipBody, st)
                c.drawPath(chipCore, fl)
                for (p in floatArrayOf(9.4f, 14.6f)) {
                    c.drawLine(p, 3.8f, p, 6.4f, st)
                    c.drawLine(p, 17.6f, p, 20.2f, st)
                    c.drawLine(3.8f, p, 6.4f, p, st)
                    c.drawLine(17.6f, p, 20.2f, p, st)
                }
            }
            WEATHER_SUN -> {
                c.drawCircle(12f, 12f, 4.4f, st)
                c.drawPath(brightnessRays, st)
            }
            WEATHER_CLOUD -> {
                c.drawPath(cloudPath, st)
            }
            WEATHER_PARTLY -> {
                c.drawCircle(7.4f, 8.0f, 3.0f, st)
                c.drawLine(7.4f, 2.8f, 7.4f, 4.0f, st)
                c.drawLine(2.4f, 8.0f, 3.6f, 8.0f, st)
                c.drawLine(3.9f, 4.5f, 4.9f, 5.5f, st)
                c.drawPath(cloudPath, st)
            }
            WEATHER_RAIN -> {
                c.drawPath(cloudPath, st)
                c.drawLine(8.2f, 19.6f, 7.2f, 22.0f, st)
                c.drawLine(12.2f, 19.6f, 11.2f, 22.0f, st)
                c.drawLine(16.2f, 19.6f, 15.2f, 22.0f, st)
            }
            WEATHER_STORM -> {
                c.drawPath(cloudPath, st)
                c.drawPath(stormBolt, fl)
            }
            WEATHER_FOG -> {
                c.drawLine(4.0f, 8.0f, 18.0f, 8.0f, st)
                c.drawLine(6.0f, 12.2f, 20.0f, 12.2f, st)
                c.drawLine(4.0f, 16.4f, 17.0f, 16.4f, st)
            }
            WEATHER_SNOW -> {
                c.drawPath(cloudPath, st)
                c.drawCircle(8.4f, 20.8f, 1.0f, fl)
                c.drawCircle(12.2f, 21.4f, 1.0f, fl)
                c.drawCircle(16.0f, 20.8f, 1.0f, fl)
            }
        }
        c.restore()
    }
}
