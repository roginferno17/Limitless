package dev.limitless.app.core

import java.io.InputStream
import java.io.OutputStream
import java.net.Socket
import java.nio.ByteBuffer
import java.nio.ByteOrder

/** Low-level wire helpers shared by all channels. */
object Net {
    class Msg(val type: Int, val flags: Int, val payload: ByteArray)

    fun readFully(input: InputStream, buf: ByteArray, off: Int = 0, len: Int = buf.size): Boolean {
        var read = 0
        while (read < len) {
            val n = input.read(buf, off + read, len - read)
            if (n < 0) return false
            read += n
        }
        return true
    }

    /** Reads + validates the host handshake and replies with a handshake ack. */
    fun serverHandshake(socket: Socket, channel: Int, expectedToken: Int): Boolean {
        socket.tcpNoDelay = true
        val input = socket.getInputStream()
        val output = socket.getOutputStream()
        val buf = ByteArray(Proto.HANDSHAKE_SIZE)
        if (!readFully(input, buf)) return false
        val bb = ByteBuffer.wrap(buf).order(ByteOrder.LITTLE_ENDIAN)
        val magic = bb.int
        val version = bb.short.toInt() and 0xFFFF
        val ch = bb.get().toInt() and 0xFF
        bb.get()
        val token = bb.int
        val ok = magic == Proto.MAGIC_HOST && version == Proto.VERSION && ch == channel &&
            (expectedToken == 0 || token == expectedToken)
        val ack = ByteBuffer.allocate(Proto.HANDSHAKE_ACK_SIZE).order(ByteOrder.LITTLE_ENDIAN)
        ack.putInt(Proto.MAGIC_DEV)
        ack.putShort(Proto.VERSION.toShort())
        ack.put(if (ok) 0 else 1)
        ack.put(0)
        ack.putInt(token)
        synchronized(output) {
            output.write(ack.array())
            output.flush()
        }
        return ok
    }

    fun readMsg(input: InputStream, header: ByteArray = ByteArray(8)): Msg? {
        if (!readFully(input, header)) return null
        val bb = ByteBuffer.wrap(header).order(ByteOrder.LITTLE_ENDIAN)
        val type = bb.short.toInt() and 0xFFFF
        val flags = bb.short.toInt() and 0xFFFF
        val len = bb.int
        if (len < 0 || len > 16 * 1024 * 1024) return null
        val payload = ByteArray(len)
        if (len > 0 && !readFully(input, payload)) return null
        return Msg(type, flags, payload)
    }

    fun encodeMsg(type: Int, payload: ByteArray, flags: Int = 0): ByteArray {
        val out = ByteArray(8 + payload.size)
        val bb = ByteBuffer.wrap(out).order(ByteOrder.LITTLE_ENDIAN)
        bb.putShort(type.toShort())
        bb.putShort(flags.toShort())
        bb.putInt(payload.size)
        bb.put(payload)
        return out
    }

    fun handshakeBytes(channel: Int, token: Int, versionName: String): ByteArray {
        val bb = ByteBuffer.allocate(Proto.HANDSHAKE_SIZE).order(ByteOrder.LITTLE_ENDIAN)
        bb.putInt(Proto.MAGIC_HOST)
        bb.putShort(Proto.VERSION.toShort())
        bb.put(channel.toByte())
        bb.put(0)
        bb.putInt(token)
        val v = versionName.toByteArray(Charsets.US_ASCII)
        val arr = ByteArray(16)
        System.arraycopy(v, 0, arr, 0, minOf(v.size, 16))
        bb.put(arr)
        return bb.array()
    }
}
