package dev.limitless.app.ui

import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF

/** Custom ultra-light line icon set drawn on a 24-unit grid. No icon fonts. */
object Icons {
    const val TASK = 1
    const val SHOT = 2
    const val FOLDER = 3
    const val YOUTUBE = 4
    const val SPOTIFY = 5
    const val DISCORD = 6
    const val CURSOR_LOCK = 7
    const val MOVE_WINDOW = 8
    const val GAUGE = 9
    const val LEAF = 10
    const val MOON = 11
    const val POWER = 12
    const val PAUSE = 13
    const val NEXT = 14
    const val PREV = 15
    const val VOL_DOWN = 16
    const val VOL_UP = 17
    const val MUTE = 18
    const val CLOSE = 19
    const val TABLET_AUDIO = 20
    const val COMBINED_SHOT = 21
    const val CAMERA = 22
    const val SPEAKER = 23
    const val BRIGHTNESS = 24
    const val MIXER = 25
    const val TELEPORT = 26
    const val IMMERSIVE = 27
    const val VOLUME = 28
    const val MONITOR = 29
    const val CHEVRON = 30
    const val SPARK = 31
    const val LOCK = 32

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
            TASK -> {
                val p = Path()
                p.moveTo(2.5f, 12f); p.lineTo(6.8f, 12f); p.lineTo(9.4f, 5.4f)
                p.lineTo(14.2f, 18.6f); p.lineTo(16.8f, 12f); p.lineTo(21.5f, 12f)
                c.drawPath(p, st)
            }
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
            FOLDER -> {
                val p = Path()
                p.moveTo(3f, 7.6f); p.quadTo(3f, 5.6f, 5f, 5.6f); p.lineTo(9f, 5.6f); p.lineTo(10.9f, 7.8f)
                p.lineTo(19f, 7.8f); p.quadTo(21f, 7.8f, 21f, 9.8f); p.lineTo(21f, 17f)
                p.quadTo(21f, 19f, 19f, 19f); p.lineTo(5f, 19f); p.quadTo(3f, 19f, 3f, 17f); p.close()
                c.drawPath(p, st)
            }
            YOUTUBE -> {
                c.drawRoundRect(RectF(2.5f, 5f, 21.5f, 19f), 4.6f, 4.6f, st)
                val t = Path()
                t.moveTo(10f, 8.7f); t.lineTo(15.6f, 12f); t.lineTo(10f, 15.3f); t.close()
                c.drawPath(t, fl)
            }
            SPOTIFY -> {
                c.drawCircle(12f, 12f, 9.2f, st)
                val p = Path()
                p.moveTo(6.6f, 9.2f); p.cubicTo(9.6f, 7.2f, 14.4f, 7.4f, 17.6f, 9.6f)
                p.moveTo(7.5f, 12.4f); p.cubicTo(9.8f, 11.0f, 13.6f, 11.2f, 16.4f, 13.0f)
                p.moveTo(8.3f, 15.4f); p.cubicTo(10.1f, 14.4f, 12.5f, 14.6f, 14.9f, 16.0f)
                c.drawPath(p, st)
            }
            DISCORD -> {
                c.drawRoundRect(RectF(3.5f, 4.6f, 20.5f, 18.4f), 4.0f, 4.0f, st)
                c.drawCircle(9f, 11.5f, 1.15f, fl)
                c.drawCircle(15f, 11.5f, 1.15f, fl)
            }
            CURSOR_LOCK -> {
                c.drawCircle(12f, 12f, 6.2f, st)
                c.drawLine(12f, 2.6f, 12f, 5.8f, st)
                c.drawLine(12f, 18.2f, 12f, 21.4f, st)
                c.drawLine(2.6f, 12f, 5.8f, 12f, st)
                c.drawLine(18.2f, 12f, 21.4f, 12f, st)
                c.drawCircle(12f, 12f, 1.3f, fl)
            }
            MOVE_WINDOW -> {
                c.drawRoundRect(RectF(3f, 5.5f, 13.5f, 14.5f), 1.8f, 1.8f, st)
                c.drawRoundRect(RectF(10.5f, 9.5f, 21f, 18.5f), 1.8f, 1.8f, st)
            }
            GAUGE -> {
                c.drawArc(RectF(3.6f, 4.4f, 20.4f, 21.2f), 150f, 240f, false, st)
                c.drawLine(12f, 13.6f, 16.6f, 9.0f, st)
                c.drawCircle(12f, 13.6f, 1.2f, fl)
            }
            LEAF -> {
                val p = Path()
                p.moveTo(19.5f, 4.5f); p.cubicTo(11.0f, 4.5f, 5.0f, 8.6f, 5.0f, 15.0f)
                p.cubicTo(5.0f, 17.3f, 6.7f, 19.0f, 8.9f, 19.0f)
                p.cubicTo(15.3f, 19.0f, 19.5f, 13.2f, 19.5f, 4.5f); p.close()
                c.drawPath(p, st)
                val stem = Path()
                stem.moveTo(5.4f, 18.6f); stem.cubicTo(8.4f, 14.4f, 11.8f, 11.0f, 16.2f, 8.2f)
                c.drawPath(stem, st)
            }
            MOON -> {
                val a = Path()
                a.addCircle(11.4f, 12f, 8.4f, Path.Direction.CW)
                val b = Path()
                b.addCircle(15.8f, 9.4f, 7.6f, Path.Direction.CW)
                val ok = a.op(b, Path.Op.DIFFERENCE)
                if (ok) c.drawPath(a, fl) else c.drawCircle(11.4f, 12f, 8.4f, st)
            }
            POWER -> {
                c.drawArc(RectF(4.4f, 5.2f, 19.6f, 20.4f), -52f, 284f, false, st)
                c.drawLine(12f, 3.0f, 12f, 11.2f, st)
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
            VOL_DOWN, VOL_UP, MUTE -> {
                val sp = Path()
                sp.moveTo(3f, 9.4f); sp.lineTo(6.6f, 9.4f); sp.lineTo(11f, 5.4f)
                sp.lineTo(11f, 18.6f); sp.lineTo(6.6f, 14.6f); sp.lineTo(3f, 14.6f); sp.close()
                c.drawPath(sp, st)
                val wave = Path()
                wave.moveTo(14.2f, 9.2f); wave.cubicTo(15.9f, 10.5f, 15.9f, 13.5f, 14.2f, 14.8f)
                c.drawPath(wave, st)
                if (kind == VOL_DOWN) {
                    c.drawLine(17.6f, 12f, 21.4f, 12f, st)
                } else if (kind == VOL_UP) {
                    c.drawLine(17.6f, 12f, 21.4f, 12f, st)
                    c.drawLine(19.5f, 10.1f, 19.5f, 13.9f, st)
                } else {
                    c.drawLine(16.2f, 9.4f, 21.0f, 14.6f, st)
                    c.drawLine(21.0f, 9.4f, 16.2f, 14.6f, st)
                }
            }
            CLOSE -> {
                c.drawCircle(12f, 12f, 8.6f, st)
                c.drawLine(8.9f, 8.9f, 15.1f, 15.1f, st)
                c.drawLine(15.1f, 8.9f, 8.9f, 15.1f, st)
            }
            TABLET_AUDIO -> {
                // tablet screen with speaker + waves
                c.drawRoundRect(RectF(2.4f, 4.2f, 15.2f, 19.8f), 2.2f, 2.2f, st)
                c.drawCircle(8.8f, 17.2f, 0.75f, fl)
                val sp = Path()
                sp.moveTo(5.8f, 10.7f); sp.lineTo(7.7f, 10.7f); sp.lineTo(10.1f, 8.6f)
                sp.lineTo(10.1f, 15.2f); sp.lineTo(7.7f, 13.1f); sp.lineTo(5.8f, 13.1f); sp.close()
                c.drawPath(sp, fl)
                val w1 = Path()
                w1.moveTo(16.8f, 9.2f); w1.cubicTo(18.3f, 10.5f, 18.3f, 13.5f, 16.8f, 14.8f)
                c.drawPath(w1, st)
                val w2 = Path()
                w2.moveTo(19.2f, 7.2f); w2.cubicTo(22.0f, 9.5f, 22.0f, 14.5f, 19.2f, 16.8f)
                c.drawPath(w2, st)
            }
            COMBINED_SHOT -> {
                // two displays combined into one capture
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
            LOCK -> {
                c.drawRoundRect(RectF(5.2f, 10.4f, 18.8f, 20.2f), 2.4f, 2.4f, st)
                val sh = Path()
                sh.moveTo(8.2f, 10.4f); sh.lineTo(8.2f, 8.0f)
                sh.cubicTo(8.2f, 4.2f, 15.8f, 4.2f, 15.8f, 8.0f); sh.lineTo(15.8f, 10.4f)
                c.drawPath(sh, st)
                c.drawCircle(12f, 15.2f, 1.3f, fl)
            }
        }
        c.restore()
    }
}
