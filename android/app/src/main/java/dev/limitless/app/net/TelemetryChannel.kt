package dev.limitless.app.net

import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.os.BatteryManager
import android.util.Log
import dev.limitless.app.core.AppState
import dev.limitless.app.core.Net
import dev.limitless.app.core.PcTelemetryStore
import dev.limitless.app.core.Proto
import org.json.JSONObject
import java.io.BufferedInputStream
import java.io.ByteArrayOutputStream
import java.io.OutputStream
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.ServerSocket
import java.net.Socket
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.concurrent.thread

/** Telemetry channel: JSON snapshots every 1 s on 127.0.0.1:44003 (duplex). */
class TelemetryChannel(private val port: Int, @Volatile var token: Int, private val context: Context) {
    @Volatile private var current: Socket? = null
    @Volatile private var out: OutputStream? = null
    @Volatile private var server: ServerSocket? = null
    private val writeLock = Any()

    fun start() {
        thread(name = "LimitlessTelemetry", isDaemon = true) { acceptLoop() }
    }

    private fun acceptLoop() {
        try {
            val s = ServerSocket()
            s.reuseAddress = true
            s.bind(InetSocketAddress(InetAddress.getByName("127.0.0.1"), port))
            server = s
            while (true) {
                val sock = try {
                    s.accept()
                } catch (t: Throwable) {
                    break
                }
                Thread({
                    try {
                        sock.soTimeout = 3000
                        if (!Net.serverHandshake(sock, Proto.CH_TELEMETRY, token)) {
                            sock.close()
                            return@Thread
                        }
                        sock.soTimeout = 0
                    } catch (t: Throwable) {
                        try {
                            sock.close()
                        } catch (_: Throwable) {
                        }
                        return@Thread
                    }
                    handle(sock)
                }, "LimitlessTelemetryConn").apply {
                    isDaemon = true
                    start()
                }
            }
        } catch (t: Throwable) {
            Log.e(TAG, "telemetry server failed: $t")
        }
    }

    private fun handle(s: Socket) {
        val prev = current
        val o = s.getOutputStream()
        current = s
        out = o
        if (prev != null && prev !== s) {
            try {
                prev.close()
            } catch (_: Throwable) {
            }
        }
        thread(name = "LimitlessTelemetryTx", isDaemon = true) { txLoop(s, o) }
        try {
            val input = BufferedInputStream(s.getInputStream(), 8192)
            while (true) {
                val msg = Net.readMsg(input) ?: break
                if (msg.type == Proto.T_PC_TELEMETRY) {
                    val json = String(msg.payload, Charsets.UTF_8)
                    AppState.lastPcTelemetry = json
                    PcTelemetryStore.update(json)
                }
            }
        } catch (t: Throwable) {
            Log.d(TAG, "telemetry conn ended: $t")
        }
        if (current === s) {
            current = null
            out = null
        }
        try {
            s.close()
        } catch (_: Throwable) {
        }
    }

    private fun txLoop(s: Socket, o: OutputStream) {
        while (current === s) {
            try {
                val json = buildTelemetry().toString().toByteArray(Charsets.UTF_8)
                val bb = ByteBuffer.allocate(8 + json.size).order(ByteOrder.LITTLE_ENDIAN)
                bb.putShort(Proto.T_TABLET_TELEMETRY.toShort())
                bb.putShort(0)
                bb.putInt(json.size)
                bb.put(json)
                synchronized(writeLock) {
                    o.write(bb.array())
                    o.flush()
                }
            } catch (t: Throwable) {
                Log.d(TAG, "telemetry tx: $t")
            }
            Thread.sleep(1000)
        }
    }

    private fun buildTelemetry(): JSONObject {
        val root = JSONObject()
        val bm = context.getSystemService(Context.BATTERY_SERVICE) as? BatteryManager
        val battery = JSONObject()
        try {
            val intent: Intent? = context.registerReceiver(null, IntentFilter(Intent.ACTION_BATTERY_CHANGED))
            if (intent != null) {
                val level = intent.getIntExtra(BatteryManager.EXTRA_LEVEL, -1)
                val scale = intent.getIntExtra(BatteryManager.EXTRA_SCALE, 100)
                val status = intent.getIntExtra(BatteryManager.EXTRA_STATUS, -1)
                val tempTenths = intent.getIntExtra(BatteryManager.EXTRA_TEMPERATURE, Int.MIN_VALUE)
                val voltageMv = intent.getIntExtra(BatteryManager.EXTRA_VOLTAGE, -1)
                val pct = if (scale > 0) level * 100 / scale else level
                battery.put("percent", pct)
                AppState.tabletBatteryPct = pct
                AppState.tabletCharging = status == BatteryManager.BATTERY_STATUS_CHARGING || status == BatteryManager.BATTERY_STATUS_FULL
                battery.put("status", when (status) {
                    BatteryManager.BATTERY_STATUS_CHARGING -> "charging"
                    BatteryManager.BATTERY_STATUS_FULL -> "full"
                    BatteryManager.BATTERY_STATUS_DISCHARGING -> "discharging"
                    BatteryManager.BATTERY_STATUS_NOT_CHARGING -> "not_charging"
                    else -> "unknown"
                })
                if (tempTenths != Int.MIN_VALUE) {
                    battery.put("tempC", tempTenths / 10.0)
                    AppState.tabletTempC = tempTenths / 10f
                }
                if (voltageMv > 0) battery.put("voltageMv", voltageMv)
            }
            if (bm != null) {
                val curUa = bm.getIntProperty(BatteryManager.BATTERY_PROPERTY_CURRENT_NOW)
                val counterUah = bm.getIntProperty(BatteryManager.BATTERY_PROPERTY_CHARGE_COUNTER)
                if (curUa != Int.MIN_VALUE && curUa != 0) {
                    battery.put("currentUa", curUa)
                    AppState.tabletCurrentUa = curUa
                }
                if (counterUah != Int.MIN_VALUE) {
                    battery.put("chargeCounterUah", counterUah)
                    AppState.tabletChargeCounterUah = counterUah
                }
            }
        } catch (t: Throwable) {
            Log.d(TAG, "battery telemetry: $t")
        }
        root.put("ts", AppState.nowUs())
        root.put("battery", battery)
        val st = AppState.stats
        val stream = JSONObject()
        stream.put("width", st.width)
        stream.put("height", st.height)
        stream.put("refreshHz", AppState.refreshHz)
        stream.put("decoder", st.codecName)
        stream.put("presentedFps", st.fpsPresented)
        stream.put("e2eMs", st.e2eAvgUs / 1000.0)
        stream.put("decodeMs", st.decodeAvgUs / 1000.0)
        stream.put("drops", st.dropped)
        stream.put("resets", st.resets)
        root.put("stream", stream)
        val ui = JSONObject()
        ui.put("mode", when (AppState.mode) {
            Proto.MODE_SIXEYES -> "SixEyes"
            Proto.MODE_DECK -> "ControlDeck"
            Proto.MODE_HYBRID -> "Hybrid"
            else -> "SecondaryDisplay"
        })
        root.put("ui", ui)
        root.put("app", JSONObject().put("version", Proto.VERSION_NAME))
        return root
    }

    fun stop() {
        try {
            server?.close()
        } catch (_: Throwable) {
        }
        try {
            current?.close()
        } catch (_: Throwable) {
        }
    }

    companion object {
        private const val TAG = "LimitlessTelemetry"
    }
}
