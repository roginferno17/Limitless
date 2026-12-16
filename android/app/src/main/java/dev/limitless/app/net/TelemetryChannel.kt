package dev.limitless.app.net

import android.util.Log
import dev.limitless.app.core.Net
import dev.limitless.app.core.PcTelemetryStore
import dev.limitless.app.core.Proto
import java.io.BufferedInputStream
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.ServerSocket
import java.net.Socket
import kotlin.concurrent.thread

/** Telemetry channel: receives host PC telemetry JSON snapshots on 127.0.0.1:44003. */
class TelemetryChannel(private val port: Int, @Volatile var token: Int) {
    @Volatile private var current: Socket? = null
    @Volatile private var server: ServerSocket? = null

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
        current = s
        if (prev != null && prev !== s) {
            try {
                prev.close()
            } catch (_: Throwable) {
            }
        }
        try {
            val input = BufferedInputStream(s.getInputStream(), 4096)
            while (true) {
                val msg = Net.readMsg(input) ?: break
                if (msg.type == Proto.T_PC_TELEMETRY) {
                    PcTelemetryStore.update(String(msg.payload, Charsets.UTF_8))
                }
            }
        } catch (t: Throwable) {
            Log.d(TAG, "telemetry conn ended: $t")
        }
        if (current === s) current = null
        try {
            s.close()
        } catch (_: Throwable) {
        }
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
