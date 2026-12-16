package dev.limitless.app.ui

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.util.Base64

/** Decodes and caches tiny per-app icon PNGs sent by the host mixer telemetry (base64). */
object AppIcons {
    private val cache = HashMap<String, Bitmap?>()
    private val order = ArrayDeque<String>()

    fun bitmapFor(iconBase64: String?): Bitmap? {
        if (iconBase64.isNullOrEmpty()) return null
        val key = "${iconBase64.length}:${iconBase64.hashCode()}"
        synchronized(cache) {
            if (cache.containsKey(key)) return cache[key]
        }
        val bmp = try {
            val bytes = Base64.decode(iconBase64, Base64.DEFAULT)
            BitmapFactory.decodeByteArray(bytes, 0, bytes.size)
        } catch (_: Throwable) {
            null
        }
        synchronized(cache) {
            cache[key] = bmp
            order.addLast(key)
            while (order.size > 40) {
                val old = order.removeFirst()
                cache.remove(old)
            }
        }
        return bmp
    }
}
