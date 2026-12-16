package dev.limitless.app.core

import org.json.JSONObject

data class GpuInfo(
    val name: String,
    val util: Int?,
    val tempC: Int?,
    val clockMhz: Int?,
    val powerW: Double?,
    val memUsedMb: Int?,
    val memTotalMb: Int?,
    val fanRpm: Int?
)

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
    val gameFps: Double?,
    val avgFps: Double?,
    val low1Fps: Double?,
    val cpuUtil: Double?,
    val cpuTempC: Int?,
    val cpuClockMhz: Int?,
    val gpu: GpuInfo?,
    val ramUsedMb: Int?,
    val ramTotalMb: Int?,
    val laptopBattery: Int?,
    val laptopAc: Boolean?,
    val pingMs: Double?,
    val bitrateMbps: Double?,
    val targetMbps: Double? = null,
    val presetMbps: Double? = null,
    val captureFps: Double?,
    val encodeFps: Double?,
    val sendFps: Double?,
    val streamLatencyMs: Double?,
    val streamDrops: Int?,
    val inFlight: Int?,
    val encoder: String?,
    val activeApp: String?,
    val streamLive: Boolean = false,
    val targetFps: Int? = null,
    val acOnline: Boolean? = null,
    val syncMode: String? = null,
    val audioMaster: Int? = null,
    val audioMuted: Boolean? = null,
    val mixer: List<MixerApp> = emptyList(),
    val immersive: Boolean = false,
    val lockActive: Boolean = false,
    val lockTarget: String? = null,
    val teleportKey: String? = null
)

object PcTelemetryStore {
    @Volatile var latest: PcTelemetry? = null
        private set
    @Volatile var lastUpdateMs: Long = 0
        private set

    /** Drops stale telemetry when the PC link goes away so the UI shows N/A instead of old values. */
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
            val fps = o.optJSONObject("fps")
            val cpu = o.optJSONObject("cpu")
            val ram = o.optJSONObject("ram")
            val bat = o.optJSONObject("battery")
            val ping = o.optJSONObject("ping")
            val stream = o.optJSONObject("stream")
            val audio = o.optJSONObject("audio")
            val lock = o.optJSONObject("displayLock")
            var gpuInfo: GpuInfo? = null
            val arr = o.optJSONArray("gpu")
            if (arr != null && arr.length() > 0) {
                val g = arr.optJSONObject(0)
                if (g != null) {
                    gpuInfo = GpuInfo(
                        g.str("name") ?: "GPU",
                        g.int("util"), g.int("tempC"), g.int("clockMhz"), g.num("powerW"),
                        g.int("memUsedMb"), g.int("memTotalMb"), g.int("fanRpm")
                    )
                }
            }
            val live = stream?.optBoolean("live", false) ?: false
            val power = o.optJSONObject("power")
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
            latest = PcTelemetry(
                gameFps = fps?.num("game"), avgFps = fps?.num("avg"), low1Fps = fps?.num("low1"),
                cpuUtil = cpu?.num("util"), cpuTempC = cpu?.int("tempC"), cpuClockMhz = cpu?.int("clockMhz"),
                gpu = gpuInfo,
                ramUsedMb = ram?.int("usedMb"), ramTotalMb = ram?.int("totalMb"),
                laptopBattery = bat?.int("percent"), laptopAc = bat?.bool("ac"),
                pingMs = ping?.num("ms"),
                bitrateMbps = if (live) stream?.num("bitrateMbps") else null,
                targetMbps = if (live) stream?.num("targetMbps") else null,
                presetMbps = if (live) stream?.num("presetMbps") else null,
                captureFps = if (live) stream?.num("captureFps") else null,
                encodeFps = if (live) stream?.num("encodeFps") else null,
                sendFps = if (live) stream?.num("sendFps") else null,
                streamLatencyMs = if (live) stream?.num("latencyMs") else null,
                streamDrops = if (live) stream?.int("dropped") else null,
                inFlight = if (live) stream?.int("inFlight") else null,
                encoder = if (live) stream?.str("encoder") else null,
                activeApp = o.str("activeApp"),
                streamLive = live,
                targetFps = power?.int("targetFps"),
                acOnline = power?.bool("ac"),
                syncMode = power?.str("syncMode"),
                audioMaster = audioMaster,
                audioMuted = audioMuted,
                mixer = mixer,
                immersive = immersive,
                lockActive = lockActive,
                lockTarget = lockTarget,
                teleportKey = teleportKey
            )
            // Keep shared app state in sync for UI components that do not hold a telemetry object.
            if (audioMaster != null) {
                AppState.masterVolume = audioMaster.coerceIn(0, 100)
                AppState.masterKnown = true
            }
            if (audioMuted != null) AppState.masterMuted = audioMuted
            AppState.immersive = immersive
            AppState.displayLockActive = lockActive
            AppState.displayLockTarget = lockTarget.orEmpty()
            if (!teleportKey.isNullOrEmpty()) AppState.teleportKey = teleportKey
            lastUpdateMs = System.currentTimeMillis()
        } catch (_: Throwable) {
            latest = null // never keep silently stale telemetry on malformed input
        }
    }
}
