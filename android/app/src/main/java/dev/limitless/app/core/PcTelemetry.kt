package dev.limitless.app.core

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

data class PcTelemetry(
    val sendFps: Double?,
    val streamLatencyMs: Double?,
    val activeApp: String?,
    val streamLive: Boolean = false,
    val mixer: List<MixerApp> = emptyList(),
    val gpuTempC: Int? = null,
    val cpuTempC: Int? = null,
    val gpuFanPct: Int? = null,
    val gpuUtil: Int? = null,
    val cpuUtil: Int? = null,
    val weatherTempC: Int? = null,
    val weatherCode: Int? = null,
    val weatherDesc: String? = null,
    val weatherCity: String? = null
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
            val hw = o.optJSONObject("hw")
            val weather = o.optJSONObject("weather")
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

            latest = PcTelemetry(
                sendFps = if (live) stream?.num("sendFps") else null,
                streamLatencyMs = if (live) stream?.num("latencyMs") else null,
                activeApp = o.str("activeApp"),
                streamLive = live,
                mixer = mixer,
                gpuTempC = hw?.int("gpuTempC"),
                cpuTempC = hw?.int("cpuTempC"),
                gpuFanPct = hw?.int("gpuFanPct"),
                gpuUtil = hw?.int("gpuUtil"),
                cpuUtil = hw?.int("cpuUtil"),
                weatherTempC = weather?.int("tempC"),
                weatherCode = weather?.int("code"),
                weatherDesc = weather?.str("desc"),
                weatherCity = weather?.str("city")
            )
            if (audioMaster != null) {
                AppState.masterVolume = audioMaster.coerceIn(0, 100)
                AppState.masterKnown = true
            }
            if (audioMuted != null) AppState.masterMuted = audioMuted
            AppState.immersive = immersive
            AppState.displayLockActive = lockActive
            AppState.displayLockTarget = lockTarget.orEmpty()
        } catch (_: Throwable) {
            latest = null // never keep silently stale telemetry on malformed input
        }
    }
}
