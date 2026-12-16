package dev.limitless.app.ui

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF

/** Snapshot of everything the Violet Glass Island panel content needs (built on the UI thread). */
data class VioletQuickData(val icon: Int, val label: String, val sub: String, val active: Boolean)

data class VioletMixerData(
    val name: String, val icon: String?, val vol: Int,
    val muted: Boolean, val active: Boolean, val pressed: Boolean
)

data class VioletPanelData(
    val mode: Int,
    val quick: List<VioletQuickData>,
    val masterVal: Int, val masterKnown: Boolean, val masterMuted: Boolean, val masterPressed: Boolean,
    val brightVal: Int, val brightPressed: Boolean,
    val mixerBtnActive: Boolean,
    val includeMixer: Boolean,
    val apps: List<VioletMixerData>, val mixerTotal: Int,
    val u: Float, val panelLeft: Float, val panelTop: Float, val panelWidth: Float, val panelHeight: Float,
    val sig: Long
)

/** Offscreen layout mirroring IslandView.Geo for design coords (background renderer safe). */
class VioletLayout(val u: Float, val p: RectF) {
    val pad = 24f * u
    val innerL = p.left + pad
    val innerR = p.right - pad
    val innerW = innerR - innerL
    val headerCy = p.top + 32f * u
    val tabR = RectF(innerL, p.top + 50f * u, innerR, p.top + 90f * u)
    val cardGap = 12f * u
    val cardW = (innerW - cardGap) / 2f
    val cardTop = p.top + 100f * u
    val cardBottom = p.top + 186f * u
    val masterCard = RectF(innerL, cardTop, innerL + cardW, cardBottom)
    val brightCard = RectF(innerR - cardW, cardTop, innerR, cardBottom)
    val masterTrack = RectF(masterCard.left + 18f * u, masterCard.top + 45f * u, masterCard.right - 18f * u, masterCard.top + 79f * u)
    val brightTrack = RectF(brightCard.left + 18f * u, brightCard.top + 45f * u, brightCard.right - 18f * u, brightCard.top + 79f * u)
    val muteCx = masterCard.left + 112f * u
    val muteCy = masterCard.top + 25f * u
    val muteR = 14f * u
    val mixerBtn = RectF(masterCard.left + 134f * u, masterCard.top + 12f * u, masterCard.left + 198f * u, masterCard.top + 38f * u)
    val quickGap = 10f * u
    val quickW = (innerW - 4 * quickGap) / 5f
    val quickTop = p.top + 198f * u
    val quickH = 80f * u
    val dividerY = p.top + 294f * u
    val mixerHeaderCy = p.top + 314f * u
    val gridTop = p.top + 330f * u
    val cellGapX = 12f * u
    val cellGapY = 10f * u
    val cellW = (innerW - cellGapX) / 2f
    val cellH = 62f * u

    fun quickRect(i: Int): RectF {
        val l = innerL + i * (quickW + quickGap)
        return RectF(l, quickTop, l + quickW, quickTop + quickH)
    }

    fun appCellRect(i: Int): RectF {
        val col = i % 2
        val row = i / 2
        val l = innerL + col * (cellW + cellGapX)
        val t = gridTop + row * (cellH + cellGapY)
        return RectF(l, t, l + cellW, t + cellH)
    }

    fun appTrack(cell: RectF): RectF =
        RectF(cell.left + 16f * u, cell.top + 38f * u, cell.right - 16f * u, cell.top + 54f * u)
}

/** Renders the Violet Glass content into an ARGB bitmap (called on the Island render worker thread). */
object VioletRender {
    private val iconClip = ThreadLocal.withInitial { Path() }
    private val iconPaint = ThreadLocal.withInitial { Paint(Paint.ANTI_ALIAS_FLAG or Paint.FILTER_BITMAP_FLAG) }
    private val glass = VioletGlassRenderer()

    fun renderPanel(c: Canvas, d: VioletPanelData) {
        val u = d.u
        val g = VioletLayout(u, RectF(d.panelLeft, d.panelTop, d.panelLeft + d.panelWidth, d.panelTop + d.panelHeight))

        // Header brand (live status drawn separately by the view on top)
        Art.mark(c, g.innerL, g.headerCy - 9f * u, 18f * u, VioletGlass.ICE, 2.0f * u)
        Art.textC(c, "LIMITLESS", g.innerL + 26f * u, g.headerCy, 15.5f * u, VioletGlass.TEXT, Fonts.semi, spacing = 0.12f)

        // Mode switch
        glass.panel(c, g.tabR, g.tabR.height() / 2f, u, 1f, false, false)
        val vals = intArrayOf(0, 2)
        val labels = arrayOf("DISPLAY", "DECK")
        val segW = g.tabR.width() / 2f
        for (i in 0..1) {
            val r = RectF(g.tabR.left + i * segW + 3f * u, g.tabR.top + 3f * u,
                g.tabR.left + (i + 1) * segW - 3f * u, g.tabR.bottom - 3f * u)
            val selected = vals[i] == d.mode
            if (selected) glass.pill(c, r, u, true, false)
            Art.textC(c, labels[i], r.centerX(), r.centerY(), 12.1f * u,
                if (selected) VioletGlass.ICON_DARK else VioletGlass.TEXT_DIM,
                if (selected) Fonts.medium else Fonts.regular, Paint.Align.CENTER, 0.07f)
        }

        // Master slider card
        drawSliderCard(c, g.masterCard, u, "MASTER", if (d.masterKnown) "${d.masterVal}%" else "--%",
            if (d.masterMuted) Icons.MUTE else Icons.VOLUME, g.masterTrack,
            if (d.masterKnown) d.masterVal / 100f else 0f, d.masterMuted, d.masterPressed)

        // Master mute orb
        val mStyle = if (d.masterMuted) VioletGlass.ORB_PINK else VioletGlass.ORB_BRIGHT
        glass.orb(c, g.muteCx, g.muteCy, g.muteR, u, mStyle, false)
        Icons.draw(c, if (d.masterMuted) Icons.MUTE else Icons.VOLUME, g.muteCx, g.muteCy, 13f * u, glass.orbInk(mStyle), 1.7f * u)

        // Mixer pill toggle
        glass.pill(c, g.mixerBtn, u, d.mixerBtnActive, false)
        val mfg = if (d.mixerBtnActive) VioletGlass.ICON_DARK else VioletGlass.TEXT_DIM
        Art.textC(c, "MIX", g.mixerBtn.left + 15f * u, g.mixerBtn.centerY(), 10.0f * u, mfg, Fonts.medium, spacing = 0.06f)
        val chevCx = g.mixerBtn.right - 14f * u
        c.save()
        c.rotate(if (d.mixerBtnActive) 180f else 0f, chevCx, g.mixerBtn.centerY())
        Icons.draw(c, Icons.CHEVRON, chevCx, g.mixerBtn.centerY(), 12f * u, mfg, 1.9f * u)
        c.restore()

        // Brightness card
        drawSliderCard(c, g.brightCard, u, "BRIGHTNESS", "${d.brightVal}%", Icons.BRIGHTNESS, g.brightTrack,
            d.brightVal / 100f, false, d.brightPressed)

        // Quick tiles
        for ((i, q) in d.quick.withIndex()) {
            val r = g.quickRect(i)
            glass.panel(c, r, 28f * u, u, 1f, false, q.active)
            val style = if (q.active) VioletGlass.ORB_PINK else VioletGlass.ORB_BRIGHT
            val ocx = r.centerX()
            val ocy = r.top + 28f * u
            glass.orb(c, ocx, ocy, 15.6f * u, u, style, false)
            val ink = glass.orbInk(style)
            Icons.draw(c, q.icon, ocx, ocy, 19f * u, ink, 1.8f * u)
            Art.textC(c, q.label, r.centerX(), r.top + 58f * u, 9.4f * u,
                if (q.active) 0xFFFFFFFF.toInt() else VioletGlass.TEXT, Fonts.medium, Paint.Align.CENTER, 0.03f)
            val sub = Art.fit(q.sub, 7.7f * u, Fonts.mono, 0.06f, r.width() - 12f * u)
            val subCol = if (q.active) 0xFFFFE8FB.toInt() else VioletGlass.TEXT_DIM
            Art.textC(c, sub, r.centerX(), r.top + 70f * u, 7.7f * u, subCol, Fonts.mono, Paint.Align.CENTER, 0.06f)
        }

        // Expandable app audio mixer
        if (d.includeMixer) {
            glass.divider(c, g.innerL, g.innerR, g.dividerY, u)
            Art.textC(c, "APP AUDIO", g.innerL + 4f * u, g.mixerHeaderCy, 10.6f * u, VioletGlass.TEXT_DIM, Fonts.medium, spacing = 0.07f)
            val info = when {
                d.mixerTotal <= 0 -> "NO ACTIVE APPS"
                d.mixerTotal > 4 -> "${d.mixerTotal} APPS  +${d.mixerTotal - 4} MORE"
                else -> "${d.mixerTotal} APPS"
            }
            Art.textC(c, info, g.innerR - 4f * u, g.mixerHeaderCy, 9.0f * u, VioletGlass.TEXT_FAINT, Fonts.mono, Paint.Align.RIGHT, 0.1f)
            if (d.apps.isEmpty()) {
                val areaTop = g.gridTop
                val areaBottom = g.p.top + (IslandViewBase.BASE_H + IslandViewBase.MIXER_H - 16f) * u
                glass.panel(c, RectF(g.innerL, areaTop, g.innerR, areaBottom), 22f * u, u, 1f, false, true)
                Art.textC(c, "NO ACTIVE AUDIO APPS", g.innerL + g.innerW / 2f, (areaTop + areaBottom) / 2f - 8f * u,
                    12.5f * u, VioletGlass.TEXT_DIM, Fonts.medium, Paint.Align.CENTER, 0.04f)
                Art.textC(c, "PLAY AUDIO ON THE PC", g.innerL + g.innerW / 2f, (areaTop + areaBottom) / 2f + 12f * u,
                    9.0f * u, VioletGlass.TEXT_FAINT, Fonts.mono, Paint.Align.CENTER, 0.1f)
            } else {
                for ((idx, app) in d.apps.withIndex()) {
                    drawMixerCell(c, g, g.appCellRect(idx), app, u)
                }
            }
        }
    }

    private fun drawSliderCard(
        c: Canvas, card: RectF, u: Float, label: String, value: String, icon: Int,
        track: RectF, frac: Float, dim: Boolean, pressed: Boolean
    ) {
        glass.panel(c, card, 28f * u, u, 1f, false, false)
        Art.textC(c, label, card.left + 24f * u, card.top + 25f * u, 10.0f * u, VioletGlass.TEXT_DIM, Fonts.medium, spacing = 0.08f)
        Art.textC(c, value, card.right - 20f * u, card.top + 26f * u, 23f * u,
            if (dim) VioletGlass.TEXT_DIM else VioletGlass.TEXT, Fonts.semi, Paint.Align.RIGHT, -0.02f)
        glass.slider(c, track, frac, u, dim = dim, icon = icon, pressed = pressed)
    }

    private fun drawMixerCell(c: Canvas, g: VioletLayout, cell: RectF, app: VioletMixerData, u: Float) {
        glass.panel(c, cell, 24f * u, u, 1f, false, false)
        drawAppIcon(c, cell.left + 26f * u, cell.top + 20f * u, 26f * u, app, u)
        val nameMax = cell.width() - 48f * u - 92f * u
        val name = Art.fit(app.name, 12f * u, Fonts.medium, 0f, nameMax)
        Art.textC(c, name, cell.left + 46f * u, cell.top + 19f * u, 12f * u, VioletGlass.TEXT, Fonts.medium)
        if (app.active) Art.dot(c, cell.left + 40f * u, cell.top + 19f * u, 2.4f * u, VioletGlass.CYAN)
        val mcx = cell.right - 24f * u
        val mcy = cell.top + 19f * u
        val mr = 12.5f * u
        val style = if (app.muted) VioletGlass.ORB_PINK else VioletGlass.ORB_BRIGHT
        glass.orb(c, mcx, mcy, mr, u, style, false)
        Icons.draw(c, if (app.muted) Icons.MUTE else Icons.VOLUME, mcx, mcy, 12.5f * u,
            glass.orbInk(style), 1.55f * u)
        Art.textC(c, "${app.vol}%", cell.right - 42f * u, cell.top + 19f * u, 10.2f * u,
            if (app.muted) VioletGlass.TEXT_FAINT else VioletGlass.TEXT_DIM, Fonts.monoMedium, Paint.Align.RIGHT, 0.03f)
        glass.slider(c, g.appTrack(cell), app.vol / 100f, u, dim = app.muted, icon = 0, pressed = app.pressed)
    }

    private fun drawAppIcon(c: Canvas, cx: Float, cy: Float, size: Float, app: VioletMixerData, u: Float) {
        val r = size / 2f
        glass.orb(c, cx, cy, r, u, VioletGlass.ORB_DARK, false)
        val bmp: Bitmap? = AppIcons.bitmapFor(app.icon)
        if (bmp != null) {
            val hr = r * 0.74f
            val dst = RectF(cx - hr, cy - hr, cx + hr, cy + hr)
            val cp = iconClip.get()!!
            cp.reset()
            cp.addCircle(cx, cy, hr, Path.Direction.CW)
            c.save()
            c.clipPath(cp)
            c.drawBitmap(bmp, null, dst, iconPaint.get()!!)
            c.restore()
        } else {
            val ch = (app.name.firstOrNull() ?: '?').uppercaseChar().toString()
            Art.textC(c, ch, cx, cy, 11f * u, VioletGlass.TEXT, Fonts.semi, Paint.Align.CENTER)
        }
    }
}

/** Layout constants shared with the offscreen renderer. */
internal object IslandViewBase {
    const val BASE_H = 312f
    const val MIXER_H = 174f
}

/** Background render job request for the violet shell cache. */
data class VioletShellRequest(val cur: RectF, val rad: Float, val u: Float, val phase: Float, val gen: Long)
