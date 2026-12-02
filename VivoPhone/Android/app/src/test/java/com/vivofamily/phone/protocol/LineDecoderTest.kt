package com.vivofamily.phone.protocol

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class LineDecoderTest {

    private fun LineDecoder.feed(s: String) = feed(s.toByteArray(Charsets.UTF_8))

    @Test
    fun splitsLinesAcrossReads() {
        val d = LineDecoder()
        assertEquals(emptyList<String>(), d.feed("""{"t":"pi"""))
        assertEquals(listOf("""{"t":"ping"}""", """{"t":"pong"}"""), d.feed("ng\"}\n\n{\"t\":\"pong\"}\r\n{\"t\""))
        assertEquals(listOf("""{"t":"ping"}"""), d.feed(":\"ping\"}\n"))
    }

    @Test
    fun handlesOneByteAtATimeAndMultibyteCharacters() {
        val d = LineDecoder()
        val out = ArrayList<String>()
        for (b in "{\"title\":\"你好😀\"}\n".toByteArray(Charsets.UTF_8)) out += d.feed(byteArrayOf(b))
        assertEquals(listOf("{\"title\":\"你好😀\"}"), out)
    }

    @Test
    fun dropsOverlongLinesAndResynchronizes() {
        val d = LineDecoder(maxMessageBytes = 16)
        assertEquals(emptyList<String>(), d.feed("x".repeat(10)))
        assertEquals(emptyList<String>(), d.feed("x".repeat(10)))
        assertEquals(listOf("ok"), d.feed("tail\nok\n"))
        assertEquals(1, d.droppedOverlong)

        // 15 字节内容 + 换行 = 16，正好在上限内。
        val exact = LineDecoder(maxMessageBytes = 16)
        assertEquals(listOf("y".repeat(15)), exact.feed("y".repeat(15) + "\n"))
        assertEquals(listOf<String>(), exact.feed("z".repeat(16) + "\n"))
        assertEquals(1, exact.droppedOverlong)
    }

    @Test
    fun respectsOffsetAndLength() {
        val bytes = "junk{\"t\":\"ping\"}\njunk".toByteArray()
        assertEquals(listOf("""{"t":"ping"}"""), LineDecoder().feed(bytes, 4, 13))
    }
}

class NotificationRulesTest {

    private val own = "com.vivofamily.phone"
    private fun info(pkg: String = "com.tencent.mm", flags: Int = 0, title: String = "张三", text: String = "在吗") =
        NotifInfo(key = "k", pkg = pkg, flags = flags, title = title, text = text, postTime = 0)

    @Test
    fun filtersWhatTheProtocolSaysNotToSend() {
        assertEquals(FilterResult.SEND, NotificationFilter.evaluate(info(), own, emptySet()))
        assertEquals(FilterResult.OWN_APP, NotificationFilter.evaluate(info(pkg = own), own, emptySet()))
        assertEquals(FilterResult.ONGOING, NotificationFilter.evaluate(info(flags = NotifFlags.ONGOING_EVENT), own, emptySet()))
        assertEquals(
            FilterResult.FOREGROUND_SERVICE,
            NotificationFilter.evaluate(info(flags = NotifFlags.FOREGROUND_SERVICE), own, emptySet()),
        )
        assertEquals(FilterResult.GROUP_SUMMARY, NotificationFilter.evaluate(info(flags = NotifFlags.GROUP_SUMMARY), own, emptySet()))
        assertEquals(FilterResult.EMPTY, NotificationFilter.evaluate(info(title = " ", text = ""), own, emptySet()))
        assertEquals(FilterResult.APP_DISABLED, NotificationFilter.evaluate(info(), own, setOf("com.tencent.mm")))
        // 只带"仅提醒一次"的普通通知照常发送。
        assertTrue(NotificationFilter.shouldSend(info(flags = NotifFlags.ONLY_ALERT_ONCE), own, emptySet()))
        assertTrue(NotificationFilter.shouldSend(info(title = ""), own, emptySet()))
    }

    @Test
    fun alertsOnNewKeysAndLoudUpdatesOnly() {
        val t = AlertTracker()
        assertTrue(t.onPosted("a", 0))
        assertTrue(t.onPosted("a", 0)) // 普通更新会再次提醒
        assertFalse(t.onPosted("a", NotifFlags.ONLY_ALERT_ONCE)) // 静默更新
        t.onRemoved("a")
        assertTrue(t.onPosted("a", NotifFlags.ONLY_ALERT_ONCE)) // 移除后再出现算新通知

        t.reset(listOf("old"))
        assertFalse(t.onPosted("old", NotifFlags.ONLY_ALERT_ONCE))
        assertTrue(t.onPosted("new", NotifFlags.ONLY_ALERT_ONCE))
    }

    @Test
    fun throttlesStatusToOnePerSecond() {
        val s = StatusThrottle(minIntervalMs = 1000)
        assertEquals(StatusThrottle.Decision.SendNow, s.onChange(0))
        s.onSent(0)
        assertEquals(StatusThrottle.Decision.Schedule(700), s.onChange(300))
        assertEquals(StatusThrottle.Decision.AlreadyScheduled, s.onChange(500))
        s.onTimerFired()
        s.onSent(1000)
        assertEquals(StatusThrottle.Decision.SendNow, s.onChange(2500))
    }

    @Test
    fun namesNetworkGenerations() {
        assertEquals("5G", NetworkGeneration.resolve(overrideType = 3, networkType = 13)) // 5G NSA 底层是 LTE
        assertEquals("5G", NetworkGeneration.resolve(null, 20))
        assertEquals("4G", NetworkGeneration.resolve(0, 13))
        assertEquals("4G", NetworkGeneration.resolve(1, 0)) // LTE CA
        assertEquals("3G", NetworkGeneration.resolve(null, 15))
        assertEquals("2G", NetworkGeneration.resolve(null, 16))
        assertNull(NetworkGeneration.resolve(null, 18)) // IWLAN
        assertNull(NetworkGeneration.resolve(null, null))
    }
}
