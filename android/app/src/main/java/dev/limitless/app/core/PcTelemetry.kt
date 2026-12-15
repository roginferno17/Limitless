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
    val syncMode: String? = null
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
                syncMode = power?.str("syncMode")
            )
            lastUpdateMs = System.currentTimeMillis()
        } catch (_: Throwable) {
            latest = null // never keep silently stale telemetry on malformed input
        }
    }
}
