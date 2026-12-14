package dev.limitless.app.ui

import android.animation.ValueAnimator
import android.content.Context
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.RectF
import android.view.MotionEvent
import android.view.View
import android.view.animation.DecelerateInterpolator

/** Branded in-app confirmation sheet (replaces the stock system dialog). */
class ConfirmOverlay(context: Context) : View(context) {
    private var anim = 0f
    private var title = ""
    private var message = ""
    private var pending: ((Boolean) -> Unit)? = null
    private var dismissing = false
    private var downBtn = 0
    private var activeAnim: ValueAnimator? = null

    private val panel = RectF()
    private val cancelR = RectF()
    private val confirmR = RectF()
    private val fill = Paint(Paint.ANTI_ALIAS_FLAG)

    init {
        Fonts.init(context)
        visibility = View.GONE
    }

    fun ask(title: String, message: String, onResult: (Boolean) -> Unit) {
        this.title = title
        this.message = message
        pending = onResult
        dismissing = false
        downBtn = 0
        visibility = View.VISIBLE
        bringToFront()
        activeAnim?.cancel()
        activeAnim = ValueAnimator.ofFloat(0f, 1f).apply {
            duration = 190
            interpolator = DecelerateInterpolator(2.2f)
            addUpdateListener {
                anim = it.animatedValue as Float
                invalidate()
            }
            start()
        }
        invalidate()
    }

    private fun dismiss(confirmed: Boolean) {
        if (dismissing) return
        dismissing = true
        val cb = pending
        pending = null
        cb?.invoke(confirmed)
        activeAnim?.cancel()
        activeAnim = ValueAnimator.ofFloat(anim, 0f).apply {
            duration = 130
            addUpdateListener {
                anim = it.animatedValue as Float
                invalidate()
            }
            start()
        }
        postDelayed({ if (dismissing) { visibility = View.GONE; dismissing = false; downBtn = 0 } }, 150)
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        val w = width.toFloat()
        val h = height.toFloat()
        if (w == 0f) return
        val u = w / 2560f
        canvas.drawARGB((190 * anim).toInt().coerceIn(0, 255), 6, 6, 7)

        val pw = 940f * u
        val ph = 404f * u
        val left = (w - pw) / 2f
        val top = (h - ph) / 2f
        panel.set(left, top, left + pw, top + ph)

        canvas.save()
        val s = 0.965f + 0.035f * anim
        canvas.scale(s, s, w / 2f, h / 2f)
        canvas.saveLayerAlpha(panel, (anim * 255).toInt().coerceIn(0, 255), Canvas.ALL_SAVE_FLAG)
        Art.panel(canvas, panel, 36f * u, u)

        val x = panel.left + 58f * u
        val right = panel.right - 58f * u
        Art.dot(canvas, x + 5f * u, panel.top + 66f * u, 5f * u, Palette.ACCENT)
        Art.text(canvas, "CONFIRM ACTION", x + 22f * u, panel.top + 73f * u, 17f * u, Palette.ACCENT, Fonts.monoMedium, spacing = 0.18f)
        Art.text(canvas, Art.fit(title, 52f * u, Fonts.semi, -0.01f, right - x), x - 2f * u, panel.top + 158f * u, 52f * u, Palette.TEXT, Fonts.semi, spacing = -0.01f)
        Art.text(canvas, Art.fit(message, 24f * u, Fonts.regular, 0f, right - x), x, panel.top + 214f * u, 24f * u, Palette.TEXT_DIM, Fonts.regular)
        Art.hr(canvas, x, right, panel.bottom - 130f * u, Palette.LINE_SOFT, 1.2f * u)

        val btnH = 66f * u
        val btnY = panel.bottom - 58f * u - btnH
        confirmR.set(right - 268f * u, btnY, right, btnY + btnH)
        cancelR.set(confirmR.left - 18f * u - 196f * u, btnY, confirmR.left - 18f * u, btnY + btnH)

        // cancel = ghost pill
        fill.color = if (downBtn == 1) 0xFF1B1B1E.toInt() else 0xFF111113.toInt()
        canvas.drawRoundRect(cancelR, btnH / 2f, btnH / 2f, fill)
        Art.stroke.pathEffect = null
        Art.stroke.color = Palette.LINE
        Art.stroke.strokeWidth = 1.4f * u
        canvas.drawRoundRect(cancelR, btnH / 2f, btnH / 2f, Art.stroke)
        Art.textC(canvas, "CANCEL", cancelR.centerX(), cancelR.centerY(), 18f * u, Palette.TEXT, Fonts.monoMedium, Paint.Align.CENTER, 0.14f)

        // confirm = signal orange pill
        fill.color = if (downBtn == 2) 0xFFE6431A.toInt() else Palette.ACCENT
        canvas.drawRoundRect(confirmR, btnH / 2f, btnH / 2f, fill)
        Art.textC(canvas, "CONFIRM", confirmR.centerX(), confirmR.centerY(), 18f * u, Palette.BG, Fonts.monoMedium, Paint.Align.CENTER, 0.14f)

        canvas.restore()
        canvas.restore()
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        if (visibility != View.VISIBLE || dismissing) return true
        val x = event.x
        val y = event.y
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                downBtn = when {
                    confirmR.contains(x, y) -> 2
                    cancelR.contains(x, y) -> 1
                    else -> 0
                }
                invalidate()
            }
            MotionEvent.ACTION_UP -> {
                val d = downBtn
                downBtn = 0
                when (d) {
                    2 -> if (confirmR.contains(x, y)) dismiss(true)
                    1 -> if (cancelR.contains(x, y)) dismiss(false)
                    else -> if (!panel.contains(x, y)) dismiss(false)
                }
                invalidate()
            }
            MotionEvent.ACTION_CANCEL -> {
                downBtn = 0
                invalidate()
            }
        }
        return true
    }
}
