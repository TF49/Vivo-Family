package com.vivofamily.phone.protocol

import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class MessageCodecTest {

    @Test
    fun decodesTheLinesTheComputerSends() {
        // Qt 以紧凑格式、按键名排序输出；这些是 VivoPods 实际发出的行。
        val hello = MessageCodec.decode("""{"app":"VivoPods 1.0","name":"DESKTOP-1","role":"pc","t":"hello","v":1}""")
        assertEquals(Incoming.Hello(version = 1, role = "pc", name = "DESKTOP-1", app = "VivoPods 1.0"), hello)
        assertEquals(Incoming.StatusGet, MessageCodec.decode("""{"t":"status.get"}"""))
        assertEquals(Incoming.Ping, MessageCodec.decode("""{"t":"ping"}"""))
        assertEquals(Incoming.Dismiss("0|com.tencent.mm|1|null|10123"),
            MessageCodec.decode("""{"key":"0|com.tencent.mm|1|null|10123","t":"notif.dismiss"}"""))
    }

    @Test
    fun ignoresUnknownTypesAndFields() {
        assertEquals(Incoming.Unknown("lan.offer"), MessageCodec.decode("""{"t":"lan.offer","port":1}"""))
        assertEquals(Incoming.Ping, MessageCodec.decode("""{"t":"ping","extra":[1,{"a":2}]}"""))
        // 未来版本的 hello 也能读出版本号，由会话决定怎么处理。
        assertEquals(2, (MessageCodec.decode("""{"t":"hello","v":2}""") as Incoming.Hello).version)
    }

    @Test
    fun rejectsMalformedLines() {
        assertNull(MessageCodec.decode("not json"))
        assertNull(MessageCodec.decode("[1,2]"))
        assertNull(MessageCodec.decode("""{"no":"type"}"""))
        assertNull(MessageCodec.decode("""{"t":5}"""))
        assertNull(MessageCodec.decode("""{"t":"hello"}""")) // 没有版本号
        assertNull(MessageCodec.decode("""{"t":"hello","v":"1"}"""))
        assertNull(MessageCodec.decode("""{"t":"notif.dismiss"}""")) // 没有 key
        assertNull(MessageCodec.decode("""{"t":"ping"} trailing"""))
        assertNull(MessageCodec.decode(""))
    }

    @Test
    fun encodesHello() {
        val o = JSONObject(MessageCodec.encodeHello(PhoneHello("vivo S19 Pro", "V2415A", "VivoPhone 1.0", listOf("status", "notify"))))
        assertEquals("hello", o.getString("t"))
        assertEquals(Protocol.VERSION, o.getInt("v"))
        assertEquals("phone", o.getString("role"))
        assertEquals("vivo S19 Pro", o.getString("name"))
        assertEquals("V2415A", o.getString("model"))
        assertEquals("VivoPhone 1.0", o.getString("app"))
        assertEquals(listOf("status", "notify"), o.getJSONArray("features").let { a -> List(a.length()) { a.getString(it) } })
    }

    @Test
    fun encodesStatusWithNullsAndClamps() {
        val full = JSONObject(MessageCodec.encodeStatus(PhoneStatus(87, true, 3, "5G", "中国移动")))
        assertEquals("status", full.getString("t"))
        assertEquals(87, full.getInt("battery"))
        assertTrue(full.getBoolean("charging"))
        assertEquals(3, full.getInt("signal"))
        assertEquals("5G", full.getString("network"))
        assertEquals("中国移动", full.getString("carrier"))

        val sparse = JSONObject(MessageCodec.encodeStatus(PhoneStatus(130, false, 9, null, null)))
        assertEquals(100, sparse.getInt("battery"))
        assertEquals(4, sparse.getInt("signal"))
        // 字段必须在，值为 null（协议 §4.2：总是完整状态）。
        assertTrue(sparse.has("network") && sparse.isNull("network"))
        assertTrue(sparse.has("carrier") && sparse.isNull("carrier"))

        val noSim = JSONObject(MessageCodec.encodeStatus(PhoneStatus(5, false, null, null, null)))
        assertTrue(noSim.isNull("signal"))
    }

    @Test
    fun encodesNotifications() {
        val n = OutgoingNotification(
            key = "k1", pkg = "com.tencent.mm", appName = "微信", title = "张三", text = "今晚吃饭？\n7 点",
            time = 1764583200000, alert = true, snapshot = false, icon = "iVBORw0KGgo=",
        )
        val o = JSONObject(MessageCodec.encodeNotifPosted(n))
        assertEquals("notif.posted", o.getString("t"))
        assertEquals("k1", o.getString("key"))
        assertEquals("com.tencent.mm", o.getString("pkg"))
        assertEquals("微信", o.getString("appName"))
        assertEquals("今晚吃饭？\n7 点", o.getString("text"))
        assertEquals(1764583200000, o.getLong("time"))
        assertTrue(o.getBoolean("alert"))
        assertFalse(o.getBoolean("snapshot"))
        assertEquals("iVBORw0KGgo=", o.getString("icon"))

        assertFalse(JSONObject(MessageCodec.encodeNotifPosted(n.copy(icon = null))).has("icon"))

        val removed = JSONObject(MessageCodec.encodeNotifRemoved("k1"))
        assertEquals("notif.removed", removed.getString("t"))
        assertEquals("k1", removed.getString("key"))
        assertEquals("pong", JSONObject(MessageCodec.encodePong()).getString("t"))
    }

    @Test
    fun encodedLinesNeverContainARawNewline() {
        val n = OutgoingNotification("a\nb", "p", "A", "t\r\n", "x\ny", 0, false, false, null)
        for (line in listOf(MessageCodec.encodeNotifPosted(n), MessageCodec.encodeNotifRemoved("a\nb"))) {
            assertFalse(line.contains('\n'))
            assertFalse(line.contains('\r'))
        }
    }

    @Test
    fun checksTheSizeLimitInUtf8Bytes() {
        assertTrue(MessageCodec.fitsLimit("x".repeat(Protocol.MAX_MESSAGE_BYTES - 1)))
        assertFalse(MessageCodec.fitsLimit("x".repeat(Protocol.MAX_MESSAGE_BYTES)))
        // 汉字在 UTF-8 里占 3 字节：87381 个是 262143 字节，加换行正好到上限。
        assertTrue(MessageCodec.fitsLimit("汉".repeat(Protocol.MAX_MESSAGE_BYTES / 3)))
        assertFalse(MessageCodec.fitsLimit("汉".repeat(Protocol.MAX_MESSAGE_BYTES / 3 + 1)))
    }

    @Test
    fun truncatesWithoutSplittingSurrogatePairs() {
        assertEquals("abc", truncateText("abc", 5))
        assertEquals("abcde", truncateText("abcdefg", 5))
        val emoji = "😀" // 两个 UTF-16 单元
        assertEquals("abcd", truncateText("abcd$emoji", 5))
        assertEquals(Protocol.MAX_TEXT_CHARS, truncateText("x".repeat(5000)).length)
    }

    @Test
    fun prefersBigText() {
        assertEquals("长正文", pickText("长正文", "短"))
        assertEquals("短", pickText("  ", "短"))
        assertEquals("短", pickText(null, "短"))
        assertEquals("", pickText(null, null))
        assertEquals(Protocol.MAX_TEXT_CHARS, pickText("y".repeat(3000), null).length)
    }
}
