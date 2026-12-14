package dev.limitless.app.ui

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.Typeface
import android.os.Handler
import android.os.Looper
import android.view.MotionEvent
import android.view.View
import dev.limitless.app.core.AppState
import dev.limitless.app.core.PcTelemetryStore
import java.util.ArrayDeque
import java.util.Locale

/**
 * Native Android UI for Six Eyes (mode 1), Control Deck (mode 2) and Hybrid (mode 3).
 * Nothing here is streamed from Windows; it is rendered with hardware-accelerated Canvas.
 */
class DashboardView(context: Context) : View(context) {
    interface Listener {
        fun onModeTab(mode: Int)
        fun onDeck(label: String, op: String, argsJson: String, destructive: Boolean)
    }

    var mode: Int = 1
    var listener: Listener? = null

    private data class DeckItem(val label: String, val sub: String, val op: String, val args: String, val color: Int, val destructive: Boolean = false)

    private val deck = listOf(
        DeckItem("Task Manager", "task_manager", "task_manager", "{}", 0xFF5B7CFF.toInt()),
        DeckItem("Screenshot", "save PNG to Pictures", "screenshot", "{}", 0xFF3DDC97.toInt()),
        DeckItem("Explorer", "open_folder", "open_folder", "{\"path\":\"%USERPROFILE%\"}", 0xFFFFB84D.toInt()),
        DeckItem("YouTube", "open_url", "open_url", "{\"url\":\"https://www.youtube.com\"}", 0xFFFF5C6C.toInt()),
        DeckItem("Spotify", "open_url", "open_url", "{\"url\":\"https://open.spotify.com\"}", 0xFF3DDC97.toInt()),
        DeckItem("Discord", "open_url", "open_url", "{\"url\":\"https://discord.com/app\"}", 0xFF8F6BFF.toInt()),
        DeckItem("Volume +", "volume", "volume", "{\"delta\":2}", 0xFF5B7CFF.toInt()),
        DeckItem("Volume -", "volume", "volume", "{\"delta\":-2}", 0xFF5B7CFF.toInt()),
        DeckItem("Mute", "toggle master mute", "mute_toggle", "{}", 0xFFFFB84D.toInt()),
        DeckItem("Play / Pause", "media", "media", "{\"key\":\"playpause\"}", 0xFF3DDC97.toInt()),
        DeckItem("Next Track", "media", "media", "{\"key\":\"next\"}", 0xFF3DDC97.toInt()),
        DeckItem("Prev Track", "media", "media", "{\"key\":\"prev\"}", 0xFF3DDC97.toInt()),
        DeckItem("Cursor Lock", "toggle tablet/primary", "cursor_lock", "{}", 0xFF8F6BFF.toInt()),
        DeckItem("Move Window", "active window -> primary", "move_window", "{}", 0xFF8F6BFF.toInt()),
        DeckItem("High Perf", "powercfg high", "power_profile", "{\"profile\":\"high\"}", 0xFFFF5C6C.toInt()),
        DeckItem("Power Saver", "powercfg saver", "power_profile", "{\"profile\":\"saver\"}", 0xFF3DDC97.toInt()),
        DeckItem("Sleep", "confirm required", "sleep", "{}", 0xFFFFB84D.toInt(), true),
        DeckItem("Shutdown", "confirm required", "shutdown", "{}", 0xFFFF5C6C.toInt(), true)
    )

    private val hybridDeck = listOf(
        deck[0], deck[1], deck[2], deck[6], deck[7], deck[9], deck[12], deck[13], deck[14]
    )

    private class Target(val kind: Int, val index: Int)

    private val tabRects = Array(4) { RectF() }
    private val deckRects = ArrayList<Pair<RectF, Int>>()
    private var downTarget: Target? = null

    private val streamHist = ArrayDeque<Float>()
    private val gameHist = ArrayDeque<Float>()
    private var lastSampleMs = 0L

    var lastResult: String = ""
    private var lastResultOk: Boolean = true

    private val fill = Paint(Paint.ANTI_ALIAS_FLAG)
    private val stroke = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.STROKE; strokeWidth = 2f }
    private val line = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.STROKE; strokeWidth = 4f; strokeCap = Paint.Cap.ROUND; strokeJoin = Paint.Join.ROUND }
    private val tp = Paint(Paint.ANTI_ALIAS_FLAG)

    private val handler = Handler(Looper.getMainLooper())
    private val ticker = object : Runnable {
        override fun run() {
            invalidate()
            handler.postDelayed(this, 250)
        }
    }

    fun setDeckResult(ok: Boolean, msg: String) {
        lastResultOk = ok
        lastResult = msg
        invalidate()
    }

    override fun onAttachedToWindow() {
        super.onAttachedToWindow()
        handler.post(ticker)
    }

    override fun onDetachedFromWindow() {
        handler.removeCallbacks(ticker)
        super.onDetachedFromWindow()
    }

    // ------------------------------------------------------------------ drawing helpers
    private fun text(c: Canvas, s: String, x: Float, y: Float, size: Float, color: Int, bold: Boolean = false, align: Paint.Align = Paint.Align.LEFT, spacing: Float = 0f) {
        tp.textSize = size
        tp.color = color
        tp.textAlign = align
        tp.letterSpacing = spacing
        tp.typeface = Typeface.create("sans-serif", if (bold) Typeface.BOLD else Typeface.NORMAL)
        c.drawText(s, x, y, tp)
    }

    private fun card(c: Canvas, r: RectF, radius: Float = 32f, bg: Int = 0xFF0C101C.toInt(), border: Int = 0xFF1B2438.toInt()) {
        fill.color = bg
        c.drawRoundRect(r, radius, radius, fill)
        stroke.color = border
        stroke.strokeWidth = 2f
        c.drawRoundRect(r, radius, radius, stroke)
    }

    private fun fmt(v: Double?, pattern: String, suffix: String = ""): String =
        if (v == null) "N/A" else String.format(Locale.US, pattern, v) + suffix

    // ------------------------------------------------------------------ top bar
    private fun drawTopBar(c: Canvas) {
        val w = width.toFloat()
        val u = w / 2560f
        val m = 72f * u
        val title = when (mode) { 1 -> "SIX EYES"; 2 -> "CONTROL DECK"; else -> "HYBRID MODE" }
        text(c, title, m, 108f * u, 52f * u, 0xFFEEF1FA.toInt(), bold = true, spacing = 0.14f)
        val labels = arrayOf("Display", "Six Eyes", "Deck", "Hybrid")
        val pillW = 205f * u
        val pillH = 64f * u
        val gap = 14f * u
        var x = w - m - 4 * pillW - 3 * gap
        val y = 38f * u
        for (i in 0 until 4) {
            val r = RectF(x, y, x + pillW, y + pillH)
            tabRects[i].set(r)
            val selected = i == mode
            val pressed = downTarget?.let { it.kind == 0 && it.index == i } == true
            fill.color = if (selected) 0xFF5B7CFF.toInt() else if (pressed) 0xFF1C2540.toInt() else 0xFF0F1422.toInt()
            c.drawRoundRect(r, pillH / 2f, pillH / 2f, fill)
            if (!selected) {
                stroke.color = 0xFF212C48.toInt()
                stroke.strokeWidth = 2f
                c.drawRoundRect(r, pillH / 2f, pillH / 2f, stroke)
            }
            text(c, labels[i], r.centerX(), r.centerY() + 10f * u, 26f * u, if (selected) Color.WHITE else 0xFFB7C2DC.toInt(), bold = selected, align = Paint.Align.CENTER)
            x += pillW + gap
        }
        line.color = 0xFF151D30.toInt()
        line.strokeWidth = 2f * u
        c.drawLine(m, 146f * u, w - m, 146f * u, line)
    }

    // ------------------------------------------------------------------ Six Eyes
    private fun sampleHistory(pc: dev.limitless.app.core.PcTelemetry?) {
        val now = System.currentTimeMillis()
        if (now - lastSampleMs < 240) return
        lastSampleMs = now
        val st = AppState.stats
        val stream = pc?.sendFps ?: st.fpsPresented.toDouble().takeIf { it > 0.5 }
        if (stream != null) {
            streamHist.addLast(stream.toFloat())
            while (streamHist.size > 150) streamHist.removeFirst()
        }
        val game = pc?.gameFps
        if (game != null) {
            gameHist.addLast(game.toFloat())
            while (gameHist.size > 150) gameHist.removeFirst()
        }
    }

    private fun drawSpark(c: Canvas, r: RectF, hist: ArrayDeque<Float>, color: Int, u: Float) {
        line.strokeWidth = 2f * u
        line.color = 0xFF18233A.toInt()
        for (i in 0..3) {
            val y = r.top + r.height() * i / 3f
            c.drawLine(r.left, y, r.right, y, line)
        }
        if (hist.size < 2) {
            text(c, "NO DATA YET", r.centerX(), r.centerY(), 26f * u, 0xFF5D6A86.toInt(), align = Paint.Align.CENTER, spacing = 0.1f)
            return
        }
        var mn = Float.MAX_VALUE
        var mx = -Float.MAX_VALUE
        for (v in hist) { if (v < mn) mn = v; if (v > mx) mx = v }
        if (mx - mn < 5f) { mn -= 5f; mx += 5f }
        val path = android.graphics.Path()
        val n = hist.size
        var i = 0
        for (v in hist) {
            val x = r.left + r.width() * i / (n - 1).coerceAtLeast(1)
            val y = r.bottom - (v - mn) / (mx - mn) * r.height()
            if (i == 0) path.moveTo(x, y) else path.lineTo(x, y)
            i++
        }
        line.strokeWidth = 4f * u
        line.color = color
        c.drawPath(path, line)
        val lastV = hist.last()
        val lx = r.right
        val ly = r.bottom - (lastV - mn) / (mx - mn) * r.height()
        fill.color = color
        c.drawCircle(lx, ly, 7f * u, fill)
        text(c, String.format(Locale.US, "%.0f", mx), r.left + 8f * u, r.top + 28f * u, 22f * u, 0xFF5D6A86.toInt())
        text(c, String.format(Locale.US, "%.0f", mn), r.left + 8f * u, r.bottom - 8f * u, 22f * u, 0xFF5D6A86.toInt())
    }

    private fun drawSixEyes(c: Canvas) {
        val w = width.toFloat()
        val u = w / 2560f
        val m = 72f * u
        val top = 190f * u
        val pc = PcTelemetryStore.latest
        sampleHistory(pc)

        // left card
        val lc = RectF(m, top, m + 900f * u, top + 900f * u)
        card(c, lc)
        text(c, "GAME FPS", lc.left + 44f * u, lc.top + 72f * u, 28f * u, 0xFF8792AD.toInt(), spacing = 0.12f)
        val game = pc?.gameFps
        text(c, game?.let { String.format(Locale.US, "%.0f", it) } ?: "N/A", lc.left + 40f * u, lc.top + 270f * u, 190f * u, 0xFFEEF1FA.toInt(), bold = true)
        text(c, "AVG ${fmt(pc?.avgFps, "%.1f")}     1% LOW ${fmt(pc?.low1Fps, "%.1f")}", lc.left + 44f * u, lc.top + 336f * u, 30f * u, 0xFFB7C2DC.toInt(), spacing = 0.04f)
        val usingGame = game != null
        val hist = if (usingGame) gameHist else streamHist
        text(c, if (usingGame) "GAME FPS HISTORY" else "STREAM FPS HISTORY", lc.left + 44f * u, lc.top + 432f * u, 24f * u, 0xFF5D6A86.toInt(), spacing = 0.1f)
        drawSpark(c, RectF(lc.left + 44f * u, lc.top + 462f * u, lc.right - 44f * u, lc.top + 836f * u), hist, if (usingGame) 0xFF3DDC97.toInt() else 0xFF5B7CFF.toInt(), u)
        text(c, "source: PresentMon ETW (N/A until Phase 6)", lc.left + 44f * u, lc.bottom - 30f * u, 21f * u, 0xFF4A5670.toInt())

        // tiles
        val st = AppState.stats
        val gpu = pc?.gpu
        val tiles = ArrayList<Pair<String, String>>()
        tiles.add("GPU UTIL" to (gpu?.util?.let { "$it%" } ?: "N/A"))
        tiles.add("GPU TEMP" to (gpu?.tempC?.let { "$it\u00B0C" } ?: "N/A"))
        tiles.add("GPU POWER" to fmt(gpu?.powerW, "%.0f W"))
        tiles.add("VRAM" to if (gpu?.memUsedMb != null && gpu.memTotalMb != null) String.format(Locale.US, "%.1f / %.1f GB", gpu.memUsedMb / 1024.0, gpu.memTotalMb / 1024.0) else "N/A")
        tiles.add("CPU UTIL" to fmt(pc?.cpuUtil, "%.0f%%"))
        tiles.add("CPU TEMP" to (pc?.cpuTempC?.let { "$it\u00B0C" } ?: "N/A"))
        tiles.add("RAM" to if (pc?.ramUsedMb != null && pc.ramTotalMb != null) String.format(Locale.US, "%.1f / %.1f GB", pc.ramUsedMb / 1024.0, pc.ramTotalMb / 1024.0) else "N/A")
        tiles.add("PING" to fmt(pc?.pingMs, "%.0f ms"))
        tiles.add("BITRATE" to (pc?.bitrateMbps?.let { String.format(Locale.US, "%.0f Mbps", it) } ?: if (st.bitrateKbps > 0) String.format(Locale.US, "%.0f Mbps", st.bitrateKbps / 1000.0) else "N/A"))
        tiles.add("STREAM FPS" to (pc?.sendFps?.let { String.format(Locale.US, "%.1f", it) } ?: if (st.fpsPresented > 0.5f) String.format(Locale.US, "%.1f", st.fpsPresented) else "N/A"))
        tiles.add("LATENCY" to (pc?.streamLatencyMs?.let { String.format(Locale.US, "%.1f ms", it) } ?: if (st.e2eAvgUs > 0) String.format(Locale.US, "%.1f ms", st.e2eAvgUs / 1000.0) else "N/A"))
        tiles.add("DROPS" to ((pc?.streamDrops ?: st.dropped.toInt()).toString()))
        tiles.add("CAPTURE FPS" to fmt(pc?.captureFps, "%.1f"))
        tiles.add("ENCODE FPS" to fmt(pc?.encodeFps, "%.1f"))
        tiles.add("IN FLIGHT" to ((pc?.inFlight ?: 0).toString()))
        tiles.add("TABLET BATT" to if (AppState.tabletBatteryPct >= 0) "${AppState.tabletBatteryPct}%" + (if (AppState.tabletCharging) " CHG" else "") else "N/A")

        val gx = lc.right + 36f * u
        val tw = (w - m - gx - 3 * 20f * u) / 4f
        val gap = 20f * u
        val th = 208f * u
        for ((idx, t) in tiles.withIndex()) {
            val col = idx % 4
            val row = idx / 4
            val r = RectF(gx + col * (tw + gap), top + row * (th + gap), gx + col * (tw + gap) + tw, top + row * (th + gap) + th)
            card(c, r, 28f * u)
            text(c, t.first, r.left + 28f * u, r.top + 50f * u, 23f * u, 0xFF8792AD.toInt(), spacing = 0.1f)
            val isNa = t.second == "N/A"
            text(c, t.second, r.left + 28f * u, r.top + 142f * u, if (t.second.length > 12) 42f * u else 54f * u, if (isNa) 0xFF4A5670.toInt() else 0xFFEEF1FA.toInt(), bold = true)
        }

        // footer strip
        val fy = top + 900f * u + 20f * u
        val fr = RectF(m, fy, w - m, fy + 150f * u)
        card(c, fr, 30f * u)
        val bits = ArrayList<String>()
        bits.add("ENCODER  ${pc?.encoder ?: "N/A"}")
        bits.add("ACTIVE APP  ${pc?.activeApp ?: "N/A"}")
        bits.add("LAPTOP  ${pc?.laptopBattery?.let { "$it%" } ?: "N/A"}${if (pc?.laptopAc == true) " AC" else ""}")
        bits.add("TABLET  ${AppState.tabletBatteryPct}%  ${if (AppState.tabletCharging) "CHG" else "BAT"}  ${String.format(Locale.US, "%.1f\u00B0C", AppState.tabletTempC)}")
        var bx = fr.left + 36f * u
        for (b in bits) {
            text(c, b, bx, fr.centerY() + 10f * u, 28f * u, 0xFF9AA6C4.toInt(), spacing = 0.04f)
            val wpx = tp.measureText(b) + 46f * u
            bx += wpx
        }
    }

    // ------------------------------------------------------------------ Control Deck
    private fun drawDeckGrid(c: Canvas, items: List<DeckItem>, x0: Float, y0: Float, x1: Float, cols: Int, rows: Int, th: Float, u: Float) {
        val gap = 24f * u
        val tw = (x1 - x0 - (cols - 1) * gap) / cols
        for ((idx, item) in items.withIndex()) {
            val col = idx % cols
            val row = idx / cols
            if (row >= rows) break
            val r = RectF(x0 + col * (tw + gap), y0 + row * (th + gap), x0 + col * (tw + gap) + tw, y0 + row * (th + gap) + th)
            deckRects.add(r to idx)
            val pressed = downTarget?.let { it.kind == 1 && it.index == idx } == true
            card(c, r, 34f * u, if (pressed) 0xFF18213A.toInt() else 0xFF0C101C.toInt(), if (pressed) item.color else 0xFF1B2438.toInt())
            fill.color = item.color
            c.drawRoundRect(RectF(r.left + 30f * u, r.top + 30f * u, r.left + 90f * u, r.top + 38f * u), 4f * u, 4f * u, fill)
            text(c, item.label, r.left + 30f * u, r.bottom - 78f * u, 40f * u, 0xFFEEF1FA.toInt(), bold = true)
            text(c, item.sub, r.left + 30f * u, r.bottom - 36f * u, 24f * u, 0xFF8792AD.toInt())
        }
    }

    private fun drawDeck(c: Canvas) {
        val w = width.toFloat()
        val u = w / 2560f
        val m = 72f * u
        deckRects.clear()
        drawDeckGrid(c, deck, m, 190f * u, w - m, 6, 3, 350f * u, u)
        val fy = 190f * u + 3 * 350f * u + 2 * 24f * u + 56f * u
        text(c, "Tap a tile to send the command over the ADB control channel.", m, fy, 26f * u, 0xFF5D6A86.toInt())
        if (lastResult.isNotEmpty()) {
            text(c, "LAST: $lastResult", m, fy + 44f * u, 27f * u, if (lastResultOk) 0xFF3DDC97.toInt() else 0xFFFF5C6C.toInt())
        }
    }

    // ------------------------------------------------------------------ Hybrid
    private fun drawHybrid(c: Canvas) {
        val w = width.toFloat()
        val u = w / 2560f
        val m = 72f * u
        val top = 190f * u
        val pc = PcTelemetryStore.latest
        sampleHistory(pc)
        val st = AppState.stats

        // left: compact Six Eyes
        val lc = RectF(m, top, m + 880f * u, 1500f * u)
        card(c, lc)
        text(c, "SIX EYES  /  LIVE", lc.left + 40f * u, lc.top + 58f * u, 24f * u, 0xFF8792AD.toInt(), spacing = 0.12f)
        val game = pc?.gameFps
        text(c, game?.let { String.format(Locale.US, "%.0f", it) } ?: (pc?.sendFps?.let { String.format(Locale.US, "%.0f", it) } ?: "N/A"), lc.left + 36f * u, lc.top + 210f * u, 150f * u, 0xFFEEF1FA.toInt(), bold = true)
        text(c, if (game != null) "GAME FPS" else "STREAM FPS", lc.left + 42f * u, lc.top + 256f * u, 26f * u, 0xFF5D6A86.toInt(), spacing = 0.1f)
        drawSpark(c, RectF(lc.left + 40f * u, lc.top + 292f * u, lc.right - 40f * u, lc.top + 560f * u), if (game != null) gameHist else streamHist, 0xFF5B7CFF.toInt(), u)
        val gpu = pc?.gpu
        val latencyStr = pc?.streamLatencyMs?.let { String.format(Locale.US, "%.1f ms", it) }
            ?: (if (st.e2eAvgUs > 0) String.format(Locale.US, "%.1f ms", st.e2eAvgUs / 1000.0) else "N/A")
        val tabletStr = if (AppState.tabletBatteryPct >= 0) "${AppState.tabletBatteryPct}%" + (if (AppState.tabletCharging) " CHG" else "") else "N/A"
        val mini = listOf(
            "GPU UTIL" to (gpu?.util?.let { "$it%" } ?: "N/A"),
            "GPU TEMP" to (gpu?.tempC?.let { "$it\u00B0C" } ?: "N/A"),
            "CPU UTIL" to fmt(pc?.cpuUtil, "%.0f%%"),
            "LATENCY" to latencyStr,
            "BITRATE" to fmt(pc?.bitrateMbps, "%.0f Mbps"),
            "TABLET" to tabletStr
        )
        val gx = lc.left + 40f * u
        val gy = lc.top + 600f * u
        val gap = 18f * u
        val tw = (lc.width() - 80f * u - gap) / 2f
        val th = 170f * u
        for ((idx, t) in mini.withIndex()) {
            val col = idx % 2
            val row = idx / 2
            val r = RectF(gx + col * (tw + gap), gy + row * (th + gap), gx + col * (tw + gap) + tw, gy + row * (th + gap) + th)
            card(c, r, 26f * u, 0xFF0A0E19.toInt())
            text(c, t.first, r.left + 26f * u, r.top + 46f * u, 22f * u, 0xFF8792AD.toInt(), spacing = 0.08f)
            text(c, t.second, r.left + 26f * u, r.top + 118f * u, 44f * u, if (t.second == "N/A") 0xFF4A5670.toInt() else 0xFFEEF1FA.toInt(), bold = true)
        }

        // right: quick deck
        deckRects.clear()
        val rx = lc.right + 36f * u
        drawDeckGrid(c, hybridDeck, rx, top, w - m, 3, 3, 310f * u, u)
        val fy = top + 3 * 310f * u + 2 * 24f * u + 54f * u
        text(c, "Hybrid: native telemetry + controls, zero video encoding.", rx, fy, 25f * u, 0xFF5D6A86.toInt())
        if (lastResult.isNotEmpty()) {
            text(c, "LAST: $lastResult", rx, fy + 42f * u, 26f * u, if (lastResultOk) 0xFF3DDC97.toInt() else 0xFFFF5C6C.toInt())
        }
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        if (width == 0) return
        when (mode) {
            1 -> drawSixEyes(canvas)
            2 -> drawDeck(canvas)
            3 -> drawHybrid(canvas)
            else -> {}
        }
        drawTopBar(canvas)
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                downTarget = hit(event.x, event.y)
                invalidate()
                return true
            }
            MotionEvent.ACTION_UP -> {
                val d = downTarget
                downTarget = null
                val up = hit(event.x, event.y)
                if (d != null && up != null && d.kind == up.kind && d.index == up.index) fire(up)
                invalidate()
                return true
            }
            MotionEvent.ACTION_CANCEL -> {
                downTarget = null
                return true
            }
        }
        return true
    }

    private fun hit(x: Float, y: Float): Target? {
        for (i in tabRects.indices) if (tabRects[i].contains(x, y)) return Target(0, i)
        for ((r, i) in deckRects) if (r.contains(x, y)) return Target(1, i)
        return null
    }

    private fun fire(t: Target) {
        if (t.kind == 0) {
            listener?.onModeTab(t.index)
            return
        }
        val item: DeckItem? = when (mode) {
            2 -> deck.getOrNull(t.index)
            3 -> hybridDeck.getOrNull(t.index)
            else -> null
        }
        if (item != null) listener?.onDeck(item.label, item.op, item.args, item.destructive)
    }
}
