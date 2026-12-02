package com.vivofamily.phone.protocol

import org.json.JSONArray
import org.json.JSONException
import org.json.JSONObject
import org.json.JSONTokener

/** 协议常量（见 docs/protocol.md）。 */
object Protocol {
    const val VERSION = 1
    const val SERVICE_UUID = "7c3e9a52-4b1d-4f8e-9d6a-2e5b8c1f0a47"
    const val SERVICE_NAME = "Vivo Family"
    const val MAX_MESSAGE_BYTES = 256 * 1024
    const val MAX_TEXT_CHARS = 2000
    const val STATUS_MIN_INTERVAL_MS = 1000L

    const val FEATURE_STATUS = "status"
    const val FEATURE_NOTIFY = "notify"
    const val FEATURE_WATCH = "watch"
}

/** 手机状态（§4.2）。signal/network/carrier 可空。 */
data class PhoneStatus(
    val battery: Int,
    val charging: Boolean,
    val signal: Int?,
    val network: String?,
    val carrier: String?,
)

/**
 * 手表状态（§4.8）。[name] 为 null 表示没有选定手表，此时其余字段不发送。
 * battery / hr / hrTime 可空：没有标准服务、尚未读到或未连接。
 */
data class WatchStatus(
    val name: String?,
    val connected: Boolean = false,
    val battery: Int? = null,
    val hr: Int? = null,
    /** hr 的测量（收到）时间，Unix 毫秒。 */
    val hrTime: Long? = null,
    /** 手表蓝牙地址（大写 XX:XX:…），电脑用来在手机不持有手表时直连；未知为 null，不发送。 */
    val address: String? = null,
) {
    companion object {
        val NONE = WatchStatus(name = null)
    }
}

data class PhoneHello(
    val name: String,
    val model: String,
    val app: String,
    val features: List<String>,
)

/** 一条要发给电脑的通知（§4.4），已完成过滤与截断。 */
data class OutgoingNotification(
    val key: String,
    val pkg: String,
    val appName: String,
    val title: String,
    val text: String,
    val time: Long,
    val alert: Boolean,
    val snapshot: Boolean,
    /** 64×64 PNG 的 base64（NO_WRAP）；null 表示省略该字段。 */
    val icon: String?,
)

/** 电脑发来的消息。未知类型归为 [Unknown]，调用方直接忽略。 */
sealed class Incoming {
    data class Hello(val version: Int, val role: String?, val name: String?, val app: String?) : Incoming()
    data object StatusGet : Incoming()
    data object WatchGet : Incoming()
    data object Ping : Incoming()
    data class Dismiss(val key: String) : Incoming()
    data class Unknown(val type: String) : Incoming()
}

/** 消息编解码。只依赖 org.json，不依赖 Android 框架类型，方便 JVM 单元测试。 */
object MessageCodec {

    fun encodeHello(h: PhoneHello): String = JSONObject()
        .put("t", "hello")
        .put("v", Protocol.VERSION)
        .put("role", "phone")
        .put("name", h.name)
        .put("model", h.model)
        .put("app", h.app)
        .put("features", JSONArray(h.features))
        .toString()

    fun encodeStatus(s: PhoneStatus): String = JSONObject()
        .put("t", "status")
        .put("battery", s.battery.coerceIn(0, 100))
        .put("charging", s.charging)
        .put("signal", s.signal?.coerceIn(0, 4) ?: JSONObject.NULL)
        .put("network", s.network ?: JSONObject.NULL)
        .put("carrier", s.carrier ?: JSONObject.NULL)
        .toString()

    /** §4.8：没有选定手表时只发 `{"t":"watch","name":null}`；其余可空字段发 JSON null。 */
    fun encodeWatch(w: WatchStatus): String {
        val o = JSONObject().put("t", "watch")
        if (w.name == null) return o.put("name", JSONObject.NULL).toString()
        o.put("name", w.name)
        if (w.address != null) o.put("address", w.address.uppercase())
        return o.put("connected", w.connected)
            .put("battery", w.battery?.coerceIn(0, 100) ?: JSONObject.NULL)
            .put("hr", w.hr ?: JSONObject.NULL)
            .put("hrTime", w.hrTime ?: JSONObject.NULL)
            .toString()
    }

    fun encodeNotifPosted(n: OutgoingNotification): String {
        val o = JSONObject()
            .put("t", "notif.posted")
            .put("key", n.key)
            .put("pkg", n.pkg)
            .put("appName", n.appName)
            .put("title", n.title)
            .put("text", n.text)
            .put("time", n.time)
            .put("alert", n.alert)
            .put("snapshot", n.snapshot)
        if (n.icon != null) o.put("icon", n.icon)
        return o.toString()
    }

    fun encodeNotifRemoved(key: String): String =
        JSONObject().put("t", "notif.removed").put("key", key).toString()

    fun encodePong(): String = JSONObject().put("t", "pong").toString()

    /**
     * 解析一行。不是 JSON 对象、或没有字符串字段 `t` 的行返回 null（调用方丢弃）。
     * 未知字段一律忽略。
     */
    fun decode(line: String): Incoming? {
        val obj = try {
            val tokener = JSONTokener(line)
            val value = tokener.nextValue() as? JSONObject ?: return null
            if (tokener.nextClean() != 0.toChar()) return null // 对象后面还有多余内容
            value
        } catch (e: JSONException) {
            return null
        } catch (e: RuntimeException) {
            return null
        }
        val t = obj.opt("t") as? String ?: return null
        return when (t) {
            "hello" -> {
                val v = when (val raw = obj.opt("v")) {
                    is Number -> raw.toInt()
                    else -> return null
                }
                Incoming.Hello(
                    version = v,
                    role = obj.opt("role") as? String,
                    name = obj.opt("name") as? String,
                    app = obj.opt("app") as? String,
                )
            }
            "status.get" -> Incoming.StatusGet
            "watch.get" -> Incoming.WatchGet
            "ping" -> Incoming.Ping
            "notif.dismiss" -> {
                val key = obj.opt("key") as? String ?: return null
                Incoming.Dismiss(key)
            }
            else -> Incoming.Unknown(t)
        }
    }

    /** 编码后的字节数（含换行）是否在协议上限内。 */
    fun fitsLimit(line: String): Boolean =
        line.toByteArray(Charsets.UTF_8).size + 1 <= Protocol.MAX_MESSAGE_BYTES
}

/** 文本截断到最多 [max] 个 UTF-16 字符，不拆开代理对。 */
fun truncateText(s: String, max: Int = Protocol.MAX_TEXT_CHARS): String {
    if (s.length <= max) return s
    var end = max
    if (end > 0 && Character.isHighSurrogate(s[end - 1])) end--
    return s.substring(0, end)
}
