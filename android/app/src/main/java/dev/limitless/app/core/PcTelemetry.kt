package dev.limitless.app.core

import android.os.SystemClock
import org.json.JSONObject

data class MixerApp(
    val pid: Int,
    val app: String,
    val name: String,
    val vol: Int,
    val muted: Boolean,
    val active: Boolean,
    val icon: String?
)

data class MediaInfo(
    val title: String,
    val artist: String,
    val album: String,
    val source: String,
    val status: String,
    val positionMs: Long,
    val durationMs: Long,
    val canPlayPause: Boolean,
    val canNext: Boolean,
    val canPrev: Boolean,
    val canSeek: Boolean,
    val updatedAtMs: Long = SystemClock.uptimeMillis()
) {
    val playing: Boolean get() = status == "playing" || status == "changing"
}

data class PcTelemetry(
    val sendFps: Double?,
    val streamLatencyMs: Double?,
    val activeApp: String?,
    val streamLive: Boolean = false,
    val mixer: List<MixerApp> = emptyList(),
    val media: MediaInfo? = null
)

object PcTelemetryStore {
    @Volatile var latest: PcTelemetry? = null
        private set

    /** Drops stale telemetry when the PC link goes away so the UI shows stale-free state. */
    fun clear() {
        latest = null
    }

    /** Optimistically patches an app mixer row after a user slider/mute action (next telemetry reconciles). */
    fun patchMixer(pid: Int, vol: Int? = null, muted: Boolean? = null) {
        val cur = latest ?: return
        var changed = false
        val list = cur.mixer.map { m ->
            if (m.pid == pid) {
                changed = true
                m.copy(vol = vol ?: m.vol, muted = muted ?: m.muted)
            } else m
        }
        if (changed) latest = cur.copy(mixer = list)
    }

    private fun JSONObject.num(key: String): Double? {
        if (!has(key) || isNull(key)) return null
        val v = optDouble(key, Double.NaN)
        return if (v.isNaN()) null else v
    }

    private fun JSONObject.int(key: String): Int? {
        if (!has(key) || isNull(key)) return null
        val v = optDouble(key, Double.NaN)
        return if (v.isNaN()) null else v.toInt()
    }

    private fun JSONObject.str(key: String): String? {
        if (!has(key) || isNull(key)) return null
        return optString(key, "").ifEmpty { null }
    }

    private fun JSONObject.bool(key: String): Boolean? {
        if (!has(key) || isNull(key)) return null
        return optBoolean(key)
    }

    fun update(raw: String) {
        try {
            val o = JSONObject(raw)
            val stream = o.optJSONObject("stream")
            val audio = o.optJSONObject("audio")
            val lock = o.optJSONObject("displayLock")
            val live = stream?.optBoolean("live", false) ?: false
            val mixer = ArrayList<MixerApp>()
            val mixArr = audio?.optJSONArray("mixer")
            if (mixArr != null) {
                for (i in 0 until minOf(mixArr.length(), 12)) {
                    val m = mixArr.optJSONObject(i) ?: continue
                    val pid = m.int("pid") ?: continue
                    mixer.add(
                        MixerApp(
                            pid = pid,
                            app = m.str("app") ?: "",
                            name = m.str("name") ?: (m.str("app") ?: "App"),
                            vol = (m.int("vol") ?: 100).coerceIn(0, 100),
                            muted = m.bool("muted") ?: false,
                            active = m.bool("active") ?: false,
                            icon = m.str("icon")
                        )
                    )
                }
            }
            val audioMaster = audio?.int("master")
            val audioMuted = audio?.bool("muted")
            val immersive = o.bool("immersive") ?: false
            val lockActive = lock?.bool("active") ?: false
            val lockTarget = lock?.str("target")
            val teleportKey = o.str("teleportKey")
            val mediaObj = o.optJSONObject("media")
            val mediaStatus = mediaObj?.str("status") ?: "none"
            val media = if (mediaObj == null || mediaStatus == "none" || mediaStatus == "closed") null else MediaInfo(
                title = mediaObj.str("title") ?: "",
                artist = mediaObj.str("artist") ?: "",
                album = mediaObj.str("album") ?: "",
                source = mediaObj.str("source") ?: "",
                status = mediaStatus,
                positionMs = (mediaObj.num("positionMs") ?: 0.0).toLong().coerceAtLeast(0L),
                durationMs = (mediaObj.num("durationMs") ?: 0.0).toLong().coerceAtLeast(0L),
                canPlayPause = mediaObj.bool("canPlayPause") ?: true,
                canNext = mediaObj.bool("canNext") ?: false,
                canPrev = mediaObj.bool("canPrev") ?: false,
                canSeek = mediaObj.bool("canSeek") ?: false
            )
            latest = PcTelemetry(
                sendFps = if (live) stream?.num("sendFps") else null,
                streamLatencyMs = if (live) stream?.num("latencyMs") else null,
                activeApp = o.str("activeApp"),
                streamLive = live,
                mixer = mixer,
                media = media
            )
            if (audioMaster != null) {
                AppState.masterVolume = audioMaster.coerceIn(0, 100)
                AppState.masterKnown = true
            }
            if (audioMuted != null) AppState.masterMuted = audioMuted
            AppState.immersive = immersive
            AppState.displayLockActive = lockActive
            AppState.displayLockTarget = lockTarget.orEmpty()
            if (!teleportKey.isNullOrEmpty()) AppState.teleportKey = teleportKey
        } catch (_: Throwable) {
            latest = null // never keep silently stale telemetry on malformed input
        }
    }
}
