package com.vivofamily.phone.protocol

import java.io.ByteArrayOutputStream

/**
 * NDJSON 行切分器（协议 §2）。
 *
 * - 以 `\n`（0x0A）分行，按 UTF-8 解码；行尾若有 `\r` 一并去掉，空行跳过。
 * - 单条消息（含结尾换行）最长 [maxMessageBytes]。超长的行整行丢弃，
 *   丢弃状态一直持续到下一个 `\n`，之后从头开始解析（重新同步）。
 * - 任意切块方式（一个字节一块、多条消息粘在一块）结果都相同。
 *
 * 非线程安全；每个连接一个实例，在读线程里使用。
 */
class LineDecoder(private val maxMessageBytes: Int = Protocol.MAX_MESSAGE_BYTES) {

    private val buffer = ByteArrayOutputStream()
    private var discarding = false

    /** 被丢弃的超长行数（调试用）。 */
    var droppedOverlong: Int = 0
        private set

    fun feed(data: ByteArray, offset: Int = 0, length: Int = data.size - offset): List<String> {
        require(offset >= 0 && length >= 0 && offset + length <= data.size)
        val lines = ArrayList<String>(2)
        var pos = offset
        val end = offset + length
        while (pos < end) {
            val nl = indexOf(data, NEWLINE, pos, end)
            val chunkEnd = if (nl < 0) end else nl
            val chunkLen = chunkEnd - pos

            if (!discarding) {
                // 行内容最多 maxMessageBytes - 1 字节（再加 1 字节换行）。
                if (buffer.size() + chunkLen > maxMessageBytes - 1) {
                    discarding = true
                    droppedOverlong++
                    buffer.reset()
                } else {
                    buffer.write(data, pos, chunkLen)
                }
            }

            if (nl < 0) break

            if (discarding) {
                discarding = false // 从下一个 \n 之后重新开始
            } else {
                emit(lines)
            }
            pos = nl + 1
        }
        return lines
    }

    private fun emit(out: MutableList<String>) {
        var bytes = buffer.toByteArray()
        buffer.reset()
        var len = bytes.size
        if (len > 0 && bytes[len - 1] == CR) len--
        if (len == 0) return
        if (len != bytes.size) bytes = bytes.copyOf(len)
        out.add(String(bytes, Charsets.UTF_8))
    }

    private fun indexOf(a: ByteArray, b: Byte, from: Int, to: Int): Int {
        for (i in from until to) if (a[i] == b) return i
        return -1
    }

    private companion object {
        const val NEWLINE: Byte = 0x0A
        const val CR: Byte = 0x0D
    }
}
