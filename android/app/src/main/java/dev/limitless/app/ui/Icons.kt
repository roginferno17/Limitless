package dev.limitless.app.ui

import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF

/** Custom ultra-light line icon set drawn on a 24-unit grid. No icon fonts. */
object Icons {
    const val SHOT = 1
    const val CURSOR_LOCK = 2
    const val PAUSE = 3
    const val NEXT = 4
    const val PREV = 5
    const val MUTE = 6
    const val COMBINED_SHOT = 7
    const val CAMERA = 8
    const val SPEAKER = 9
    const val BRIGHTNESS = 10
    const val MIXER = 11
    const val TELEPORT = 12
    const val IMMERSIVE = 13
    const val VOLUME = 14
    const val MONITOR = 15
    const val CHEVRON = 16
    const val SPARK = 17

    private val st = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeCap = Paint.Cap.ROUND
        strokeJoin = Paint.Join.ROUND
    }
    private val fl = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }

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
                val p = Path()
                p.moveTo(3.5f, 8.5f); p.lineTo(3.5f, 5.5f); p.quadTo(3.5f, 3.5f, 5.5f, 3.5f); p.lineTo(8.5f, 3.5f)
                p.moveTo(15.5f, 3.5f); p.lineTo(18.5f, 3.5f); p.quadTo(20.5f, 3.5f, 20.5f, 5.5f); p.lineTo(20.5f, 8.5f)
                p.moveTo(20.5f, 15.5f); p.lineTo(20.5f, 18.5f); p.quadTo(20.5f, 20.5f, 18.5f, 20.5f); p.lineTo(15.5f, 20.5f)
                p.moveTo(8.5f, 20.5f); p.lineTo(5.5f, 20.5f); p.quadTo(3.5f, 20.5f, 3.5f, 18.5f); p.lineTo(3.5f, 15.5f)
                c.drawPath(p, st)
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
            PAUSE -> {
                c.drawLine(9f, 5.5f, 9f, 18.5f, st)
                c.drawLine(15f, 5.5f, 15f, 18.5f, st)
            }
            NEXT -> {
                val t = Path()
                t.moveTo(7f, 5.6f); t.lineTo(15.8f, 12f); t.lineTo(7f, 18.4f); t.close()
                c.drawPath(t, fl)
                c.drawLine(18f, 5.6f, 18f, 18.4f, st)
            }
            PREV -> {
                val t = Path()
                t.moveTo(17f, 5.6f); t.lineTo(8.2f, 12f); t.lineTo(17f, 18.4f); t.close()
                c.drawPath(t, fl)
                c.drawLine(6f, 5.6f, 6f, 18.4f, st)
            }
            MUTE -> {
                val sp = Path()
                sp.moveTo(3f, 9.4f); sp.lineTo(6.6f, 9.4f); sp.lineTo(11f, 5.4f)
                sp.lineTo(11f, 18.6f); sp.lineTo(6.6f, 14.6f); sp.lineTo(3f, 14.6f); sp.close()
                c.drawPath(sp, st)
                val wave = Path()
                wave.moveTo(14.2f, 9.2f); wave.cubicTo(15.9f, 10.5f, 15.9f, 13.5f, 14.2f, 14.8f)
                c.drawPath(wave, st)
                c.drawLine(16.2f, 9.4f, 21.0f, 14.6f, st)
                c.drawLine(21.0f, 9.4f, 16.2f, 14.6f, st)
            }
            COMBINED_SHOT -> {
                c.drawRoundRect(RectF(2.4f, 4.8f, 13.8f, 14.8f), 1.8f, 1.8f, st)
                c.drawRoundRect(RectF(9.6f, 9.2f, 21.0f, 19.2f), 1.8f, 1.8f, st)
                c.drawLine(5.2f, 17.4f, 7.6f, 17.4f, st)
                c.drawCircle(11.7f, 11.8f, 0.9f, fl)
            }
            CAMERA -> {
                c.drawRoundRect(RectF(2.8f, 6.8f, 21.2f, 18.2f), 2.4f, 2.4f, st)
                val p = Path()
                p.moveTo(7.6f, 6.8f); p.lineTo(9.2f, 4.2f); p.lineTo(14.8f, 4.2f); p.lineTo(16.4f, 6.8f)
                c.drawPath(p, st)
                c.drawCircle(12f, 12.5f, 3.2f, st)
            }
            SPEAKER, VOLUME -> {
                val sp = Path()
                sp.moveTo(3.2f, 9.2f); sp.lineTo(7.0f, 9.2f); sp.lineTo(11.6f, 5.2f)
                sp.lineTo(11.6f, 18.8f); sp.lineTo(7.0f, 14.8f); sp.lineTo(3.2f, 14.8f); sp.close()
                c.drawPath(sp, st)
                val w1 = Path()
                w1.moveTo(14.2f, 9.0f); w1.cubicTo(16.0f, 10.4f, 16.0f, 13.6f, 14.2f, 15.0f)
                c.drawPath(w1, st)
                val w2 = Path()
                w2.moveTo(17.0f, 6.8f); w2.cubicTo(20.2f, 9.3f, 20.2f, 14.7f, 17.0f, 17.2f)
                c.drawPath(w2, st)
            }
            BRIGHTNESS -> {
                c.drawCircle(12f, 12f, 4.0f, st)
                for (i in 0 until 8) {
                    val a = Math.toRadians((i * 45).toDouble())
                    val ox = 12f + kotlin.math.cos(a).toFloat() * 7.4f
                    val oy = 12f + kotlin.math.sin(a).toFloat() * 7.4f
                    val ix = 12f + kotlin.math.cos(a).toFloat() * 9.7f
                    val iy = 12f + kotlin.math.sin(a).toFloat() * 9.7f
                    c.drawLine(ox, oy, ix, iy, st)
                }
            }
            MIXER -> {
                val ys = floatArrayOf(6.5f, 12f, 17.5f)
                val ks = floatArrayOf(8.2f, 15.2f, 10.4f)
                for (i in 0..2) {
                    c.drawLine(3.2f, ys[i], 20.8f, ys[i], st)
                    c.drawCircle(ks[i], ys[i], 2.1f, fl)
                    c.drawCircle(ks[i], ys[i], 2.1f, st)
                }
            }
            TELEPORT -> {
                c.drawRoundRect(RectF(2.4f, 5.2f, 10.2f, 16.4f), 1.8f, 1.8f, st)
                c.drawRoundRect(RectF(13.8f, 7.6f, 21.6f, 18.8f), 1.8f, 1.8f, st)
                val p = Path()
                p.moveTo(8.4f, 12f); p.lineTo(15.8f, 12f)
                p.moveTo(13.4f, 9.6f); p.lineTo(15.8f, 12f); p.lineTo(13.4f, 14.4f)
                c.drawPath(p, st)
            }
            IMMERSIVE -> {
                val s = 5.6f
                val p = Path()
                p.moveTo(3.2f, 3.2f + s); p.lineTo(3.2f, 3.2f); p.lineTo(3.2f + s, 3.2f)
                p.moveTo(20.8f - s, 3.2f); p.lineTo(20.8f, 3.2f); p.lineTo(20.8f, 3.2f + s)
                p.moveTo(20.8f, 20.8f - s); p.lineTo(20.8f, 20.8f); p.lineTo(20.8f - s, 20.8f)
                p.moveTo(3.2f + s, 20.8f); p.lineTo(3.2f, 20.8f); p.lineTo(3.2f, 20.8f - s)
                c.drawPath(p, st)
                c.drawCircle(12f, 12f, 2.6f, fl)
            }
            MONITOR -> {
                c.drawRoundRect(RectF(2.8f, 4.4f, 21.2f, 16.2f), 2.2f, 2.2f, st)
                c.drawLine(12f, 16.2f, 12f, 19.6f, st)
                c.drawLine(8.2f, 19.6f, 15.8f, 19.6f, st)
            }
            CHEVRON -> {
                val p = Path()
                p.moveTo(6.4f, 9.2f); p.lineTo(12f, 14.8f); p.lineTo(17.6f, 9.2f)
                c.drawPath(p, st)
            }
            SPARK -> {
                val p = Path()
                p.moveTo(12f, 2.6f)
                p.quadTo(13.0f, 10.9f, 21.4f, 12f)
                p.quadTo(13.0f, 13.1f, 12f, 21.4f)
                p.quadTo(11.0f, 13.1f, 2.6f, 12f)
                p.quadTo(11.0f, 10.9f, 12f, 2.6f)
                p.close()
                c.drawPath(p, fl)
            }
        }
        c.restore()
    }
}
