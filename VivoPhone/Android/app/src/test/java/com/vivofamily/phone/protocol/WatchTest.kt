package com.vivofamily.phone.protocol

import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.util.UUID

class WatchTest {

    // ------------------------------------------------------------------ 编解码（§4.8 / §4.9）

    @Test
    fun encodesFullWatch() {
        val o = JSONObject(MessageCodec.encodeWatch(WatchStatus("vivo WATCH GT2", true, 80, 72, 1764583200000L)))
        assertEquals("watch", o.getString("t"))
        assertEquals("vivo WATCH GT2", o.getString("name"))
        assertTrue(o.getBoolean("connected"))
        assertEquals(80, o.getInt("battery"))
        assertEquals(72, o.getInt("hr"))
        assertEquals(1764583200000L, o.getLong("hrTime"))
        assertEquals(6, o.length())
    }

    @Test
    fun encodesNoWatchAsNameNullOnly() {
        val none = JSONObject(MessageCodec.encodeWatch(WatchStatus.NONE))
        assertEquals("watch", none.getString("t"))
        assertEquals(2, none.length())
        assertTrue(none.has("name") && none.isNull("name"))
        // 即使其它字段有值，name 为 null 时也只发 name。
        val o = JSONObject(MessageCodec.encodeWatch(WatchStatus(null, true, 50, 60, 1L)))
        assertEquals(2, o.length())
        assertTrue(o.has("name") && o.isNull("name"))
    }

    @Test
    fun encodesAddressForPcDirectConnect() {
        val o = JSONObject(MessageCodec.encodeWatch(WatchStatus("GT2", true, address = "A4:C1:38:12:34:56")))
        assertEquals("A4:C1:38:12:34:56", o.getString("address"))
        // 地址未知时省略字段，而不是发 null。
        assertFalse(JSONObject(MessageCodec.encodeWatch(WatchStatus("GT2"))).has("address"))
    }

    @Test
    fun reducerKeepsAddressAcrossConnectAndDisconnect() {
        var s = WatchReducer.reduce(WatchStatus.NONE, WatchEvent.Selected("GT2", "A4:C1:38:12:34:56"))
        assertEquals("A4:C1:38:12:34:56", s.address)
        s = WatchReducer.reduce(s, WatchEvent.Connected)
        assertEquals("A4:C1:38:12:34:56", s.address)
        s = WatchReducer.reduce(s, WatchEvent.Disconnected)
        assertEquals("A4:C1:38:12:34:56", s.address)
        // 换了同名但地址不同的手表：视为新手表。
        assertEquals(WatchStatus("GT2", address = "11:22:33:44:55:66"), WatchReducer.reduce(s, WatchEvent.Selected("GT2", "11:22:33:44:55:66")))
    }

    @Test
    fun encodesNullFieldsAndClampsBattery() {
        val o = JSONObject(MessageCodec.encodeWatch(WatchStatus("GT2", connected = false)))
        assertFalse(o.getBoolean("connected"))
        // 字段必须在、值为 null（总是完整状态）。
        for (k in listOf("battery", "hr", "hrTime")) assertTrue(k, o.has(k) && o.isNull(k))

        assertEquals(100, JSONObject(MessageCodec.encodeWatch(WatchStatus("GT2", true, 130))).getInt("battery"))
        assertEquals(0, JSONObject(MessageCodec.encodeWatch(WatchStatus("GT2", true, -3))).getInt("battery"))
    }

    @Test
    fun decodesWatchGet() {
        assertEquals(Incoming.WatchGet, MessageCodec.decode("""{"t":"watch.get"}"""))
        assertEquals(Incoming.WatchGet, MessageCodec.decode("""{"extra":1,"t":"watch.get"}"""))
        assertEquals("watch", Protocol.FEATURE_WATCH)
    }

    // ------------------------------------------------------------------ 特征值解析

    @Test
    fun parsesHeartRateUint8AndUint16() {
        assertEquals(72, HeartRateParser.parse(byteArrayOf(0x00, 72)))
        // flags 其它位（接触检测、能量、RR 间期）不影响心率读取。
        assertEquals(200, HeartRateParser.parse(byteArrayOf(0x16, 200.toByte(), 0x10, 0x02)))
        // flags bit0 = 1：uint16 小端，0x012C = 300。
        assertEquals(300, HeartRateParser.parse(byteArrayOf(0x01, 0x2C, 0x01)))
        assertEquals(65, HeartRateParser.parse(byteArrayOf(0x01, 65, 0x00, 0x7F)))
    }

    @Test
    fun rejectsShortOrEmptyHeartRate() {
        assertNull(HeartRateParser.parse(null))
        assertNull(HeartRateParser.parse(byteArrayOf()))
        assertNull(HeartRateParser.parse(byteArrayOf(0x00)))
        assertNull(HeartRateParser.parse(byteArrayOf(0x01, 0x48))) // uint16 却只有一个字节
        assertNull(HeartRateParser.parse(byteArrayOf(0x00, 0x00))) // 0 表示没测到
    }

    @Test
    fun parsesBatteryLevel() {
        assertEquals(80, BatteryParser.parse(byteArrayOf(80)))
        assertEquals(0, BatteryParser.parse(byteArrayOf(0)))
        assertEquals(100, BatteryParser.parse(byteArrayOf(100)))
        assertNull(BatteryParser.parse(byteArrayOf(101)))
        assertNull(BatteryParser.parse(byteArrayOf(0xFF.toByte())))
        assertNull(BatteryParser.parse(byteArrayOf()))
        assertNull(BatteryParser.parse(null))
    }

    // ------------------------------------------------------------------ 选择手表

    private val gt2 = WatchCandidate("AA:BB:CC:DD:EE:01", "vivo WATCH GT2")
    private val watch3 = WatchCandidate("AA:BB:CC:DD:EE:02", "vivo Watch 3")
    private val pods = WatchCandidate("AA:BB:CC:DD:EE:03", "vivo TWS 5e")
    private val pc = WatchCandidate("AA:BB:CC:DD:EE:04", "DESKTOP-1")
    private val unnamed = WatchCandidate("AA:BB:CC:DD:EE:05", null)

    @Test
    fun matchesWatchNames() {
        assertTrue(WatchSelection.isWatchName("vivo WATCH GT2"))
        assertTrue(WatchSelection.isWatchName("vivo watch 3"))
        assertTrue(WatchSelection.isWatchName("SmartWatch"))
        assertFalse(WatchSelection.isWatchName("vivo TWS 5e"))
        assertFalse(WatchSelection.isWatchName(""))
        assertFalse(WatchSelection.isWatchName(null))
        assertEquals(listOf(gt2, watch3), WatchSelection.candidates(listOf(pods, gt2, pc, watch3, unnamed)))
    }

    @Test
    fun choosesSavedAddressWhenStillKnown() {
        val devices = listOf(gt2, watch3, pods)
        assertEquals(WatchChoice.Use(watch3, auto = false), WatchSelection.choose(watch3.address, devices))
        // 地址大小写不同也算同一台；保存的设备不必名字含 WATCH。
        assertEquals(WatchChoice.Use(pods, auto = false), WatchSelection.choose(pods.address.lowercase(), devices))
    }

    @Test
    fun autoPicksOnlyWhenExactlyOneCandidate() {
        assertEquals(WatchChoice.Use(gt2, auto = true), WatchSelection.choose(null, listOf(pods, gt2, pc)))
        // 保存的手表已取消配对：退回自动选择。
        assertEquals(WatchChoice.Use(gt2, auto = true), WatchSelection.choose("11:22:33:44:55:66", listOf(gt2, pc)))
        assertEquals(WatchChoice.NeedsPick(listOf(gt2, watch3)), WatchSelection.choose(null, listOf(gt2, pods, watch3)))
        assertEquals(WatchChoice.NeedsPick(emptyList()), WatchSelection.choose(null, listOf(pods, pc)))
        assertEquals(WatchChoice.NeedsPick(emptyList()), WatchSelection.choose(null, emptyList()))
    }

    @Test
    fun noWatchDisablesEvenWithCandidates() {
        assertEquals(WatchChoice.Disabled, WatchSelection.choose(WatchSelection.NO_WATCH, listOf(gt2)))
        assertEquals("AA:BB:CC:DD:EE:05", unnamed.label)
        assertEquals("vivo WATCH GT2", gt2.label)
    }

    // ------------------------------------------------------------------ 状态归约

    @Test
    fun reducerTracksConnectionAndReadings() {
        var s = WatchReducer.reduce(WatchStatus.NONE, WatchEvent.Selected("GT2"))
        assertEquals(WatchStatus("GT2"), s)

        // 没连上时忽略读数。
        assertEquals(s, WatchReducer.reduce(s, WatchEvent.Battery(50)))
        assertEquals(s, WatchReducer.reduce(s, WatchEvent.HeartRate(70, 1L)))

        s = WatchReducer.reduce(s, WatchEvent.Connected)
        s = WatchReducer.reduce(s, WatchEvent.Battery(80))
        s = WatchReducer.reduce(s, WatchEvent.HeartRate(72, 1000L))
        assertEquals(WatchStatus("GT2", true, 80, 72, 1000L), s)
        s = WatchReducer.reduce(s, WatchEvent.HeartRate(75, 2000L))
        assertEquals(75, s.hr)
        assertEquals(2000L, s.hrTime)
        assertEquals(100, WatchReducer.reduce(s, WatchEvent.Battery(150)).battery)

        // 同一块手表再次 Selected 不改变状态。
        assertEquals(s, WatchReducer.reduce(s, WatchEvent.Selected("GT2")))

        // 断开清空电量与心率。
        s = WatchReducer.reduce(s, WatchEvent.Disconnected)
        assertEquals(WatchStatus("GT2", false), s)

        // 重新连上也是干净的。
        s = WatchReducer.reduce(WatchReducer.reduce(s, WatchEvent.Connected), WatchEvent.Battery(60))
        assertEquals(WatchStatus("GT2", true, 60), s)
        assertEquals(WatchStatus("GT2", true), WatchReducer.reduce(s, WatchEvent.Connected))
    }

    @Test
    fun reducerHandlesSelectionChanges() {
        val connected = WatchStatus("GT2", true, 80, 72, 1L)
        assertEquals(WatchStatus("Watch 3"), WatchReducer.reduce(connected, WatchEvent.Selected("Watch 3")))
        assertEquals(WatchStatus.NONE, WatchReducer.reduce(connected, WatchEvent.Selected(null)))
        // 没选手表时连接事件和读数都不起作用。
        assertEquals(WatchStatus.NONE, WatchReducer.reduce(WatchStatus.NONE, WatchEvent.Connected))
        assertEquals(WatchStatus.NONE, WatchReducer.reduce(WatchStatus.NONE, WatchEvent.Battery(5)))
    }

    // ------------------------------------------------------------------ GATT 表

    @Test
    fun shortensSigUuidsOnly() {
        assertEquals(0x180F, GattUuids.shortOf(UUID.fromString("0000180f-0000-1000-8000-00805f9b34fb")))
        assertEquals(UUID.fromString("00002a37-0000-1000-8000-00805f9b34fb"), GattUuids.HEART_RATE_MEASUREMENT)
        assertEquals(UUID.fromString("00002902-0000-1000-8000-00805f9b34fb"), GattUuids.CCCD)
        assertNull(GattUuids.shortOf(UUID.fromString("6e400001-b5a3-f393-e0a9-e50e24dcca9e")))
        // 32 位 SIG UUID 不是 16 位短码。
        assertNull(GattUuids.shortOf(UUID.fromString("1234180f-0000-1000-8000-00805f9b34fb")))
        assertEquals("0x180F", GattTableFormatter.uuidText(GattUuids.BATTERY_SERVICE))
        assertEquals("0xFEE7", GattTableFormatter.uuidText(GattUuids.sig(0xFEE7)))
    }

    @Test
    fun formatsGattTable() {
        val vendor = UUID.fromString("6e400001-b5a3-f393-e0a9-e50e24dcca9e")
        val vendorTx = UUID.fromString("6e400002-b5a3-f393-e0a9-e50e24dcca9e")
        val text = GattTableFormatter.format(
            listOf(
                GattServiceInfo(
                    GattUuids.BATTERY_SERVICE,
                    listOf(GattCharInfo(GattUuids.BATTERY_LEVEL, GattProps.READ or GattProps.NOTIFY)),
                ),
                GattServiceInfo(
                    GattUuids.HEART_RATE_SERVICE,
                    listOf(
                        GattCharInfo(GattUuids.HEART_RATE_MEASUREMENT, GattProps.NOTIFY),
                        GattCharInfo(GattUuids.sig(0x2A38), GattProps.READ),
                    ),
                ),
                GattServiceInfo(
                    vendor,
                    listOf(
                        GattCharInfo(vendorTx, GattProps.WRITE or GattProps.WRITE_NO_RESPONSE),
                        GattCharInfo(GattUuids.sig(0xFF01), GattProps.INDICATE),
                        GattCharInfo(GattUuids.sig(0xFF02), 0),
                    ),
                ),
                GattServiceInfo(GattUuids.sig(0x180A), emptyList()),
            ),
        )
        val expected = """
            服务 0x180F（电池）
              特征 0x2A19（电池电量）：READ, NOTIFY
            服务 0x180D（心率）
              特征 0x2A37（心率测量）：NOTIFY
              特征 0x2A38（传感器位置）：READ
            服务 6e400001-b5a3-f393-e0a9-e50e24dcca9e
              特征 6e400002-b5a3-f393-e0a9-e50e24dcca9e：WRITE, WRITE_NO_RESP
              特征 0xFF01：INDICATE
              特征 0xFF02：-
            服务 0x180A（设备信息）
        """.trimIndent()
        assertEquals(expected, text)
        assertEquals("", GattTableFormatter.format(emptyList()))
    }

    // ------------------------------------------------------------------ 操作队列 / 退避 / 相对时间

    @Test
    fun opQueueRunsOneAtATime() {
        val started = ArrayList<String>()
        val results = mutableMapOf("sync" to GattOpQueue.Start.DONE, "bad" to GattOpQueue.Start.FAILED)
        val q = GattOpQueue<String> { op -> started.add(op); results[op] ?: GattOpQueue.Start.PENDING }

        q.enqueue("a")
        q.enqueue("b")
        assertEquals(listOf("a"), started)
        assertEquals("a", q.current)
        assertEquals(2, q.size)

        q.complete()
        assertEquals(listOf("a", "b"), started)
        // 同步完成和失败的操作不占位，直接执行下一个。
        q.enqueue("sync")
        q.enqueue("bad")
        q.enqueue("c")
        assertEquals(listOf("a", "b"), started)
        val genBefore = q.generation
        q.complete()
        assertEquals(listOf("a", "b", "sync", "bad", "c"), started)
        assertEquals("c", q.current)
        assertTrue(q.generation > genBefore)

        q.clear()
        assertNull(q.current)
        assertEquals(0, q.size)
        q.enqueue("d")
        assertEquals("d", q.current)
    }

    @Test
    fun backoffDoublesToMaxAndResets() {
        val b = Backoff(5_000, 60_000)
        assertEquals(listOf(5_000L, 10_000L, 20_000L, 40_000L, 60_000L, 60_000L), List(6) { b.next() })
        b.reset()
        assertEquals(5_000L, b.next())
    }

    @Test
    fun formatsRelativeTime() {
        val now = 10_000_000L
        assertEquals("刚刚", relativeTimeText(now, now - 3_000))
        assertEquals("刚刚", relativeTimeText(now, now + 5_000)) // 时钟回拨
        assertEquals("42 秒前", relativeTimeText(now, now - 42_000))
        assertEquals("5 分钟前", relativeTimeText(now, now - 5 * 60_000 - 1))
        assertEquals("2 小时前", relativeTimeText(now, now - 2 * 3_600_000))
        assertEquals("1 天前", relativeTimeText(now, now - 86_400_000))
    }
}
