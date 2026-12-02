package com.vivofamily.phone.protocol

import java.util.Locale
import java.util.UUID

/*
 * 手表（BLE）相关的纯逻辑：标准 GATT UUID、特征值解析、手表选择、状态归约、GATT 表格式化、
 * GATT 操作队列与重连退避。不依赖 Android 框架类型，方便 JVM 单元测试；
 * Android 侧的胶水代码在 watch/WatchLink.kt。
 */

/** 蓝牙 SIG 标准 UUID（16 位短码套在基础 UUID 0000xxxx-0000-1000-8000-00805f9b34fb 上）。 */
object GattUuids {
    private val BASE: UUID = UUID.fromString("00000000-0000-1000-8000-00805f9b34fb")
    private val BASE_MSB_LOW = BASE.mostSignificantBits // 0x0000_0000_0000_1000
    private val BASE_LSB = BASE.leastSignificantBits

    val BATTERY_SERVICE: UUID = sig(0x180F)
    val BATTERY_LEVEL: UUID = sig(0x2A19)
    val HEART_RATE_SERVICE: UUID = sig(0x180D)
    val HEART_RATE_MEASUREMENT: UUID = sig(0x2A37)
    val CCCD: UUID = sig(0x2902)

    fun sig(short: Int): UUID = UUID((short.toLong() and 0xFFFF) shl 32 or BASE_MSB_LOW, BASE_LSB)

    /** 标准 UUID 返回其 16 位短码，否则 null。 */
    fun shortOf(uuid: UUID): Int? {
        if (uuid.leastSignificantBits != BASE_LSB) return null
        val msb = uuid.mostSignificantBits
        if (msb and 0xFFFF_FFFFL != BASE_MSB_LOW) return null
        val value = msb ushr 32
        return if (value <= 0xFFFF) value.toInt() else null
    }
}

/** 心率测量（0x2A37）解析：flags 第 0 位为 0 时心率是 uint8，为 1 时是 uint16（小端）。 */
object HeartRateParser {
    /** @return 次/分；数据太短或心率为 0（未佩戴/未测到）时返回 null。 */
    fun parse(value: ByteArray?): Int? {
        if (value == null || value.size < 2) return null
        val flags = value[0].toInt() and 0xFF
        val bpm = if (flags and 0x01 == 0) {
            value[1].toInt() and 0xFF
        } else {
            if (value.size < 3) return null
            (value[1].toInt() and 0xFF) or ((value[2].toInt() and 0xFF) shl 8)
        }
        return if (bpm == 0) null else bpm
    }
}

/** 电池电量（0x2A19）解析：一个字节 0–100。 */
object BatteryParser {
    fun parse(value: ByteArray?): Int? {
        if (value == null || value.isEmpty()) return null
        val level = value[0].toInt() and 0xFF
        return if (level in 0..100) level else null
    }
}

/** 一台已知的蓝牙设备（已配对，或当前已有 GATT 连接）。 */
data class WatchCandidate(val address: String, val name: String?) {
    val label: String get() = name?.takeIf { it.isNotBlank() } ?: address
}

/** 选择手表的结果。 */
sealed class WatchChoice {
    /** 使用这台设备；[auto] 为 true 表示没有保存的选择、只有一个候选而自动选上。 */
    data class Use(val device: WatchCandidate, val auto: Boolean) : WatchChoice()

    /** 用户在 App 里选了"不使用手表"。 */
    data object Disabled : WatchChoice()

    /** 没有可用的保存选择，且候选不是恰好一个：需要用户在界面里选（[candidates] 可能为空）。 */
    data class NeedsPick(val candidates: List<WatchCandidate>) : WatchChoice()
}

object WatchSelection {
    /** 保存在设置里表示"不使用手表"的值。 */
    const val NO_WATCH = "none"

    /** 名字里含 "WATCH"（不分大小写），例如 "vivo WATCH GT2"。 */
    fun isWatchName(name: String?): Boolean = name?.contains("WATCH", ignoreCase = true) == true

    fun candidates(devices: List<WatchCandidate>): List<WatchCandidate> = devices.filter { isWatchName(it.name) }

    /**
     * @param saved 设置里保存的地址；null 表示从没选过，[NO_WATCH] 表示不使用手表
     * @param devices 当前已知的设备（已配对 + 已连接），不只是候选
     */
    fun choose(saved: String?, devices: List<WatchCandidate>): WatchChoice {
        if (saved == NO_WATCH) return WatchChoice.Disabled
        if (saved != null) {
            devices.firstOrNull { it.address.equals(saved, ignoreCase = true) }?.let { return WatchChoice.Use(it, auto = false) }
            // 保存的手表已经取消配对：按没选过处理。
        }
        val candidates = candidates(devices)
        return if (candidates.size == 1) WatchChoice.Use(candidates[0], auto = true) else WatchChoice.NeedsPick(candidates)
    }
}

/** 手表状态的变化事件。 */
sealed class WatchEvent {
    /** 换了手表（或不再使用手表，name 为 null）。 */
    data class Selected(val name: String?, val address: String? = null) : WatchEvent()
    data object Connected : WatchEvent()
    data object Disconnected : WatchEvent()
    data class Battery(val level: Int?) : WatchEvent()
    data class HeartRate(val bpm: Int, val time: Long) : WatchEvent()
}

/** 手表状态归约：连上 / 断开都清空电量与心率（保留名字和地址）；没选手表或没连上时忽略读数。 */
object WatchReducer {
    fun reduce(s: WatchStatus, e: WatchEvent): WatchStatus = when (e) {
        is WatchEvent.Selected -> when {
            e.name == null -> WatchStatus.NONE
            e.name == s.name && e.address == s.address -> s
            else -> WatchStatus(e.name, address = e.address)
        }
        WatchEvent.Connected -> if (s.name == null) s else WatchStatus(s.name, connected = true, address = s.address)
        WatchEvent.Disconnected -> if (s.name == null) s else WatchStatus(s.name, connected = false, address = s.address)
        is WatchEvent.Battery -> if (s.name == null || !s.connected) s else s.copy(battery = e.level?.coerceIn(0, 100))
        is WatchEvent.HeartRate -> if (s.name == null || !s.connected) s else s.copy(hr = e.bpm, hrTime = e.time)
    }
}

/** BluetoothGattCharacteristic.PROPERTY_* 的数值（公开 API，数值固定）。 */
object GattProps {
    const val BROADCAST = 0x01
    const val READ = 0x02
    const val WRITE_NO_RESPONSE = 0x04
    const val WRITE = 0x08
    const val NOTIFY = 0x10
    const val INDICATE = 0x20
    const val SIGNED_WRITE = 0x40
    const val EXTENDED_PROPS = 0x80

    private val NAMES = listOf(
        BROADCAST to "BROADCAST",
        READ to "READ",
        WRITE to "WRITE",
        WRITE_NO_RESPONSE to "WRITE_NO_RESP",
        NOTIFY to "NOTIFY",
        INDICATE to "INDICATE",
        SIGNED_WRITE to "SIGNED_WRITE",
        EXTENDED_PROPS to "EXTENDED",
    )

    fun describe(props: Int): String = NAMES.filter { props and it.first != 0 }.joinToString(", ") { it.second }.ifEmpty { "-" }
}

data class GattCharInfo(val uuid: UUID, val properties: Int)
data class GattServiceInfo(val uuid: UUID, val characteristics: List<GattCharInfo>)

/** 把发现到的 GATT 服务表格式化成便于阅读、复制的文本。 */
object GattTableFormatter {
    private val SERVICE_NAMES = mapOf(
        0x1800 to "通用访问",
        0x1801 to "通用属性",
        0x180A to "设备信息",
        0x180D to "心率",
        0x180F to "电池",
        0x1805 to "当前时间",
        0x1812 to "HID",
    )

    private val CHAR_NAMES = mapOf(
        0x2A00 to "设备名称",
        0x2A01 to "外观",
        0x2A04 to "连接参数",
        0x2A05 to "服务已变更",
        0x2A19 to "电池电量",
        0x2A23 to "系统 ID",
        0x2A24 to "型号",
        0x2A25 to "序列号",
        0x2A26 to "固件版本",
        0x2A27 to "硬件版本",
        0x2A28 to "软件版本",
        0x2A29 to "制造商",
        0x2A2B to "当前时间",
        0x2A37 to "心率测量",
        0x2A38 to "传感器位置",
        0x2A39 to "心率控制点",
        0x2A50 to "PnP ID",
        0x2AA6 to "中心地址解析",
    )

    /** 标准 UUID 显示成 0x180F，其余显示完整 UUID。 */
    fun uuidText(uuid: UUID): String =
        GattUuids.shortOf(uuid)?.let { String.format(Locale.US, "0x%04X", it) } ?: uuid.toString()

    fun format(services: List<GattServiceInfo>): String = buildString {
        for ((i, s) in services.withIndex()) {
            if (i > 0) append('\n')
            append("服务 ").append(uuidText(s.uuid))
            nameOf(SERVICE_NAMES, s.uuid)?.let { append("（").append(it).append("）") }
            for (c in s.characteristics) {
                append("\n  特征 ").append(uuidText(c.uuid))
                nameOf(CHAR_NAMES, c.uuid)?.let { append("（").append(it).append("）") }
                append("：").append(GattProps.describe(c.properties))
            }
        }
    }

    private fun nameOf(map: Map<Int, String>, uuid: UUID): String? = GattUuids.shortOf(uuid)?.let { map[it] }
}

/**
 * GATT 操作串行队列：Android 的 BluetoothGatt 同一时间只能有一个未完成的操作。
 * [start] 发起操作并返回结果；返回 [Start.PENDING] 时等待回调里调用 [complete]。
 * 非线程安全，在手表线程里使用。
 */
class GattOpQueue<T>(private val start: (T) -> Start) {
    enum class Start {
        /** 已发起，等回调。 */
        PENDING,

        /** 同步完成（例如没有 CCCD，只改了本地注册）。 */
        DONE,

        /** 发起失败，跳过。 */
        FAILED,
    }

    private val pending = ArrayDeque<T>()

    var current: T? = null
        private set

    /** 每发起一个异步操作加一，调用方用来识别过期的超时。 */
    var generation: Int = 0
        private set

    val size: Int get() = pending.size + if (current != null) 1 else 0

    fun enqueue(op: T) {
        pending.addLast(op)
        if (current == null) pump()
    }

    /** 当前操作的回调到了（或超时）。 */
    fun complete() {
        current = null
        pump()
    }

    fun clear() {
        pending.clear()
        current = null
        generation++
    }

    private fun pump() {
        while (current == null && pending.isNotEmpty()) {
            val op = pending.removeFirst()
            current = op
            generation++
            if (start(op) != Start.PENDING) current = null
        }
    }
}

/** 重连退避：[initialMs] 起，每次翻倍，上限 [maxMs]；连接成功后 [reset]。 */
class Backoff(private val initialMs: Long = 5_000, private val maxMs: Long = 60_000) {
    private var nextMs = initialMs

    fun next(): Long {
        val d = nextMs
        nextMs = (nextMs * 2).coerceAtMost(maxMs)
        return d
    }

    fun reset() {
        nextMs = initialMs
    }
}

/** "刚刚" / "N 秒前" / "N 分钟前" / "N 小时前" / "N 天前"。 */
fun relativeTimeText(nowMs: Long, thenMs: Long): String {
    val sec = ((nowMs - thenMs) / 1000).coerceAtLeast(0)
    return when {
        sec < 10 -> "刚刚"
        sec < 60 -> "$sec 秒前"
        sec < 3600 -> "${sec / 60} 分钟前"
        sec < 86_400 -> "${sec / 3600} 小时前"
        else -> "${sec / 86_400} 天前"
    }
}
