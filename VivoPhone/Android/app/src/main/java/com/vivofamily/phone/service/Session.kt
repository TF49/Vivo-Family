package com.vivofamily.phone.service

import android.bluetooth.BluetoothSocket
import android.content.Context
import android.os.SystemClock
import com.vivofamily.phone.core.AppPrefs
import com.vivofamily.phone.core.EventLog
import com.vivofamily.phone.core.NotifEvent
import com.vivofamily.phone.protocol.Incoming
import com.vivofamily.phone.protocol.LineDecoder
import com.vivofamily.phone.protocol.MessageCodec
import com.vivofamily.phone.protocol.NotifInfo
import com.vivofamily.phone.protocol.NotificationFilter
import com.vivofamily.phone.protocol.OutgoingNotification
import com.vivofamily.phone.protocol.PhoneHello
import com.vivofamily.phone.protocol.PhoneStatus
import com.vivofamily.phone.protocol.Protocol
import com.vivofamily.phone.protocol.StatusThrottle
import com.vivofamily.phone.protocol.WatchStatus
import java.io.IOException
import java.util.concurrent.Executors
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.RejectedExecutionException
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicInteger

/**
 * 一条与电脑的 RFCOMM 连接。
 *
 * 线程模型：
 * - 读线程：阻塞读 socket，切行后把每行投递到会话线程；
 * - 会话线程（单线程调度器）：所有协议状态都只在这里读写（握手、图标缓存、已发送 key、status / watch 节流）；
 * - 写线程：从队列取出编码好的行写入 socket，避免调用方被慢速链路阻塞。
 */
class Session(
    private val context: Context,
    private val socket: BluetoothSocket,
    /** 握手前用来显示的名字（蓝牙设备名或地址）。 */
    val remoteLabel: String,
    private val statusProvider: () -> PhoneStatus,
    private val watchProvider: () -> WatchStatus,
    private val helloProvider: () -> PhoneHello,
    private val callback: Callback,
) {
    interface Callback {
        fun onHandshake(session: Session, pcName: String)
        fun onClosed(session: Session, reason: String)
    }

    val id: Int = counter.incrementAndGet()

    /** 电脑在 hello 里报的名字；握手前为 null。 */
    @Volatile
    var pcName: String? = null
        private set

    val displayName: String get() = pcName ?: remoteLabel

    private val closed = AtomicBoolean(false)
    private val exec = Executors.newSingleThreadScheduledExecutor { r -> Thread(r, "vf-session-$id") }
    private val outQueue = LinkedBlockingQueue<ByteArray>(MAX_QUEUED)

    // ---- 以下字段只在会话线程访问 ----
    private var handshaken = false
    private val iconSentPkgs = HashSet<String>()
    private val sentKeys = HashSet<String>()
    private val throttle = StatusThrottle()
    private var lastStatus: PhoneStatus? = null
    private val watchThrottle = StatusThrottle()
    private var lastWatch: WatchStatus? = null

    fun start() {
        Thread(::readLoop, "vf-read-$id").start()
        Thread(::writeLoop, "vf-write-$id").start()
    }

    // ------------------------------------------------------------------ 外部事件入口（任意线程）

    fun onNotifEvent(event: NotifEvent) = post {
        if (!handshaken || !AppPrefs.syncEnabled.value) return@post
        when (event) {
            is NotifEvent.Posted -> handlePosted(event.info, event.alert, snapshot = false)
            is NotifEvent.Removed -> if (sentKeys.remove(event.key)) send(MessageCodec.encodeNotifRemoved(event.key))
        }
    }

    fun onStatusChanged() = post {
        if (!handshaken) return@post
        if (statusProvider() == lastStatus) return@post
        when (val d = throttle.onChange(now())) {
            StatusThrottle.Decision.SendNow -> sendStatus()
            is StatusThrottle.Decision.Schedule -> schedule(d.delayMs) {
                throttle.onTimerFired()
                if (statusProvider() != lastStatus) sendStatus()
            }
            StatusThrottle.Decision.AlreadyScheduled -> Unit
        }
    }

    /** 手表状态变化（§4.8）：与 status 相同的节流，最多每秒一条。 */
    fun onWatchChanged() = post {
        if (!handshaken) return@post
        if (watchProvider() == lastWatch) return@post
        when (val d = watchThrottle.onChange(now())) {
            StatusThrottle.Decision.SendNow -> sendWatch()
            is StatusThrottle.Decision.Schedule -> schedule(d.delayMs) {
                watchThrottle.onTimerFired()
                if (watchProvider() != lastWatch) sendWatch()
            }
            StatusThrottle.Decision.AlreadyScheduled -> Unit
        }
    }

    /** "同步通知"主开关被重新打开时补发一次快照。 */
    fun onSyncToggled(enabled: Boolean) = post {
        if (handshaken && enabled) sendSnapshot()
    }

    fun close(reason: String) {
        if (!closed.compareAndSet(false, true)) return
        try {
            socket.close()
        } catch (_: IOException) {
        }
        outQueue.clear()
        outQueue.offer(POISON)
        exec.shutdownNow()
        callback.onClosed(this, reason)
    }

    // ------------------------------------------------------------------ 读写线程

    private fun readLoop() {
        val decoder = LineDecoder()
        val buf = ByteArray(8192)
        try {
            val input = socket.inputStream
            while (!closed.get()) {
                val n = input.read(buf)
                if (n < 0) {
                    close("电脑关闭了连接")
                    return
                }
                for (line in decoder.feed(buf, 0, n)) post { handleLine(line) }
            }
        } catch (e: IOException) {
            close("连接中断（${e.message ?: "读取失败"}）")
        }
    }

    private fun writeLoop() {
        try {
            val out = socket.outputStream
            while (true) {
                val bytes = outQueue.take()
                if (bytes === POISON || closed.get()) return
                out.write(bytes)
                out.flush()
            }
        } catch (e: IOException) {
            close("发送失败（${e.message ?: "写入错误"}）")
        } catch (_: InterruptedException) {
        }
    }

    // ------------------------------------------------------------------ 协议处理（会话线程）

    private fun handleLine(line: String) {
        val msg = MessageCodec.decode(line) ?: return // 解析失败：丢弃，不断开
        if (msg is Incoming.Hello) {
            onHello(msg)
            return
        }
        if (!handshaken) return // 收到 hello 之前不响应任何消息
        when (msg) {
            Incoming.Ping -> send(MessageCodec.encodePong())
            Incoming.StatusGet -> sendStatus()
            Incoming.WatchGet -> sendWatch()
            is Incoming.Dismiss -> NotifListener.dismiss(msg.key)
            is Incoming.Unknown, is Incoming.Hello -> Unit // 未知类型忽略
        }
    }

    private fun onHello(msg: Incoming.Hello) {
        if (msg.version != Protocol.VERSION) {
            EventLog.add("电脑协议版本 v${msg.version} 与手机 v${Protocol.VERSION} 不同")
        }
        val name = msg.name?.takeIf { it.isNotBlank() } ?: remoteLabel
        val again = handshaken
        pcName = name
        handshaken = true
        // 电脑重新握手时视为新会话：图标重新发送。
        iconSentPkgs.clear()
        sentKeys.clear()

        send(MessageCodec.encodeHello(helloProvider()))
        sendStatus()
        sendWatch()
        sendSnapshot()
        EventLog.add(if (again) "电脑 $name 重新握手" else "已与 $name 握手（${msg.app ?: "未知版本"}）")
        callback.onHandshake(this, name)
    }

    private fun sendStatus() {
        val s = statusProvider()
        send(MessageCodec.encodeStatus(s))
        lastStatus = s
        throttle.onSent(now())
    }

    private fun sendWatch() {
        val w = watchProvider()
        send(MessageCodec.encodeWatch(w))
        lastWatch = w
        watchThrottle.onSent(now())
    }

    private fun sendSnapshot() {
        if (!AppPrefs.syncEnabled.value) return
        val list = NotifListener.snapshot()
        var sent = 0
        for (info in list) if (handlePosted(info, alert = false, snapshot = true)) sent++
        if (list.isNotEmpty()) EventLog.add("已发送通知快照 $sent 条")
    }

    /** @return 是否发送了 notif.posted */
    private fun handlePosted(info: NotifInfo, alert: Boolean, snapshot: Boolean): Boolean {
        if (!NotificationFilter.shouldSend(info, context.packageName, AppPrefs.disabledPackages.value)) {
            // 之前发过、现在不该再显示（例如变成了持续通知或应用被关闭同步）：告诉电脑移除。
            if (sentKeys.remove(info.key)) send(MessageCodec.encodeNotifRemoved(info.key))
            return false
        }
        val icon = if (info.pkg in iconSentPkgs) null else AppInfoCache.iconBase64(context, info.pkg)
        val msg = OutgoingNotification(
            key = info.key,
            pkg = info.pkg,
            appName = AppInfoCache.label(context, info.pkg),
            title = info.title,
            text = info.text,
            time = info.postTime,
            alert = alert,
            snapshot = snapshot,
            icon = icon,
        )
        if (!send(MessageCodec.encodeNotifPosted(msg))) return false
        if (icon != null) iconSentPkgs.add(info.pkg)
        sentKeys.add(info.key)
        return true
    }

    private fun send(line: String): Boolean {
        if (closed.get()) return false
        if (!MessageCodec.fitsLimit(line)) {
            EventLog.add("消息超过 256 KiB，已丢弃：${line.take(40)}")
            return false
        }
        if (!outQueue.offer((line + "\n").toByteArray(Charsets.UTF_8))) {
            close("发送队列已满，电脑可能没有读取数据")
            return false
        }
        return true
    }

    // ------------------------------------------------------------------ 工具

    private fun post(block: () -> Unit) {
        if (closed.get()) return
        try {
            exec.execute {
                try {
                    block()
                } catch (e: Exception) {
                    EventLog.add("会话处理出错", e)
                }
            }
        } catch (_: RejectedExecutionException) {
        }
    }

    private fun schedule(delayMs: Long, block: () -> Unit) {
        try {
            exec.schedule({
                try {
                    block()
                } catch (e: Exception) {
                    EventLog.add("会话处理出错", e)
                }
            }, delayMs, TimeUnit.MILLISECONDS)
        } catch (_: RejectedExecutionException) {
        }
    }

    private fun now() = SystemClock.elapsedRealtime()

    private companion object {
        const val MAX_QUEUED = 2000
        val POISON = ByteArray(0)
        val counter = AtomicInteger()
    }
}
