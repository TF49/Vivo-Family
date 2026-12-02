package com.vivofamily.phone.service

import android.Manifest
import android.annotation.SuppressLint
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothServerSocket
import android.bluetooth.BluetoothSocket
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.PackageManager
import android.content.pm.ServiceInfo
import android.os.Build
import android.os.IBinder
import android.provider.Settings
import androidx.core.app.NotificationCompat
import androidx.core.app.ServiceCompat
import androidx.core.content.ContextCompat
import com.vivofamily.phone.BuildConfig
import com.vivofamily.phone.R
import com.vivofamily.phone.core.AppPrefs
import com.vivofamily.phone.core.EventLog
import com.vivofamily.phone.core.LinkState
import com.vivofamily.phone.core.PhoneHub
import com.vivofamily.phone.protocol.PhoneHello
import com.vivofamily.phone.protocol.Protocol
import com.vivofamily.phone.ui.MainActivity
import com.vivofamily.phone.watch.WatchLink
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.flow.drop
import kotlinx.coroutines.launch
import java.io.IOException
import java.util.UUID

/**
 * 前台服务（connectedDevice）：运行 RFCOMM 服务端 accept 循环。
 * 同一时间只服务一台电脑，新连接进来时关闭旧连接。
 */
class LinkService : Service(), Session.Callback {

    private val lock = Object()
    private var signalled = false

    @Volatile private var running = false
    @Volatile private var paused = false
    @Volatile private var serverSocket: BluetoothServerSocket? = null
    @Volatile private var session: Session? = null
    @Volatile private var idleState: LinkState = LinkState.Listening

    private var acceptThread: Thread? = null
    private lateinit var statusMonitor: StatusMonitor
    private lateinit var watchLink: WatchLink
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main)

    private val btReceiver = object : BroadcastReceiver() {
        override fun onReceive(context: Context, intent: Intent) {
            when (intent.getIntExtra(BluetoothAdapter.EXTRA_STATE, -1)) {
                BluetoothAdapter.STATE_TURNING_OFF, BluetoothAdapter.STATE_OFF -> {
                    EventLog.add("蓝牙已关闭")
                    closeServer()
                    session?.close("蓝牙已关闭")
                    if (::watchLink.isInitialized) watchLink.refresh()
                    wake()
                }
                BluetoothAdapter.STATE_ON -> {
                    EventLog.add("蓝牙已打开，重新开始监听")
                    if (::watchLink.isInitialized) watchLink.refresh()
                    wake()
                }
            }
        }
    }

    // ------------------------------------------------------------------ 生命周期

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onCreate() {
        super.onCreate()
        AppPrefs.init(this)
        createChannel()
        if (!enterForeground(PhoneHub.linkState.value)) return

        ContextCompat.registerReceiver(
            this, btReceiver, IntentFilter(BluetoothAdapter.ACTION_STATE_CHANGED), ContextCompat.RECEIVER_NOT_EXPORTED,
        )
        statusMonitor = StatusMonitor(this) { session?.onStatusChanged() }
        statusMonitor.start()
        AppPrefs.onSyncToggled = { enabled -> session?.onSyncToggled(enabled) }
        watchLink = WatchLink(this)
        watchLink.start()

        scope.launch {
            PhoneHub.linkState.collect {
                updateNotification(it)
                // 只在有电脑连接时订阅手表心率。
                watchLink.setPcConnected(it is LinkState.Connected)
            }
        }
        scope.launch {
            PhoneHub.watchStatus.collect { session?.onWatchChanged() }
        }
        scope.launch {
            // 在界面里换了手表（或选了不使用手表）。
            AppPrefs.watchAddress.drop(1).collect { watchLink.refresh() }
        }

        running = true
        acceptThread = Thread(::acceptLoop, "vf-accept").also { it.start() }
        EventLog.add("服务已启动")
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        // 每次 startForegroundService 之后都要再次 startForeground。
        if (!enterForeground(PhoneHub.linkState.value)) return START_NOT_STICKY
        when (intent?.action) {
            ACTION_DISCONNECT -> {
                paused = true
                closeServer()
                session?.close("已在手机上断开")
                EventLog.add("已断开电脑并暂停监听")
            }
            ACTION_RESUME -> {
                paused = false
                EventLog.add("恢复监听")
            }
            ACTION_REFRESH -> {
                if (::statusMonitor.isInitialized) statusMonitor.refresh()
                if (::watchLink.isInitialized) watchLink.refresh()
                NotifListener.requestRebindIfNeeded(this)
            }
            else -> NotifListener.requestRebindIfNeeded(this)
        }
        wake()
        return START_STICKY
    }

    override fun onDestroy() {
        running = false
        closeServer()
        session?.close("服务已停止")
        wake()
        try {
            unregisterReceiver(btReceiver)
        } catch (_: IllegalArgumentException) {
        }
        if (::statusMonitor.isInitialized) statusMonitor.stop()
        if (::watchLink.isInitialized) watchLink.stop()
        AppPrefs.onSyncToggled = null
        PhoneHub.notifSink = null
        scope.cancel()
        PhoneHub.setLinkState(LinkState.Stopped)
        EventLog.add("服务已停止")
        super.onDestroy()
    }

    // ------------------------------------------------------------------ accept 循环（后台线程）

    private fun acceptLoop() {
        while (running) {
            val adapter = getSystemService(BluetoothManager::class.java)?.adapter
            when {
                adapter == null -> { setIdle(LinkState.Error("本机没有蓝牙")); waitForWake(0) }
                !hasBluetoothPermission() -> { setIdle(LinkState.NoPermission); waitForWake(0) }
                !adapter.isEnabled -> { setIdle(LinkState.BluetoothOff); waitForWake(0) }
                paused -> { setIdle(LinkState.Paused); waitForWake(0) }
                else -> serve(adapter)
            }
        }
    }

    @SuppressLint("MissingPermission") // 已在 acceptLoop 中检查 BLUETOOTH_CONNECT
    private fun serve(adapter: BluetoothAdapter) {
        val server = try {
            adapter.listenUsingRfcommWithServiceRecord(Protocol.SERVICE_NAME, SERVICE_UUID)
        } catch (e: Exception) {
            EventLog.add("创建 RFCOMM 服务失败", e)
            setIdle(LinkState.Error("创建蓝牙服务失败，稍后重试"))
            waitForWake(RETRY_MS)
            return
        }
        serverSocket = server
        setIdle(LinkState.Listening)
        EventLog.add("开始监听 RFCOMM")
        try {
            while (running && !paused) {
                val socket = server.accept()
                onAccepted(socket)
            }
        } catch (e: IOException) {
            if (running && !paused && adapter.isEnabled) {
                EventLog.add("监听中断，稍后重试", e)
                waitForWake(RETRY_MS)
            }
        } finally {
            try {
                server.close()
            } catch (_: IOException) {
            }
            if (serverSocket === server) serverSocket = null
        }
    }

    @SuppressLint("MissingPermission")
    private fun onAccepted(socket: BluetoothSocket) {
        val device = socket.remoteDevice
        val label = try {
            device?.name?.takeIf { it.isNotBlank() }
        } catch (_: SecurityException) {
            null
        } ?: device?.address ?: "未知设备"

        val s = Session(this, socket, label, statusMonitor::current, { PhoneHub.watchStatus.value }, ::buildHello, this)
        val old = session
        session = s
        PhoneHub.notifSink = { s.onNotifEvent(it) }
        old?.close("被新的连接替换")
        EventLog.add("电脑 $label 已连接，等待 hello")
        publishState()
        s.start()
    }

    // ------------------------------------------------------------------ Session.Callback

    override fun onHandshake(session: Session, pcName: String) {
        if (this.session === session) publishState()
    }

    override fun onClosed(session: Session, reason: String) {
        if (this.session === session) {
            this.session = null
            PhoneHub.notifSink = null
        }
        EventLog.add("与 ${session.displayName} 的连接已断开：$reason")
        publishState()
    }

    // ------------------------------------------------------------------ 状态

    private fun setIdle(state: LinkState) {
        idleState = state
        publishState()
    }

    private fun publishState() {
        val s = session
        PhoneHub.setLinkState(if (s != null) LinkState.Connected(s.displayName) else idleState)
    }

    private fun closeServer() {
        try {
            serverSocket?.close()
        } catch (_: IOException) {
        }
    }

    private fun wake() = synchronized(lock) {
        signalled = true
        lock.notifyAll()
    }

    private fun waitForWake(timeoutMs: Long) = synchronized(lock) {
        if (!signalled && running) {
            try {
                lock.wait(timeoutMs)
            } catch (_: InterruptedException) {
            }
        }
        signalled = false
    }

    private fun hasBluetoothPermission(): Boolean =
        Build.VERSION.SDK_INT < Build.VERSION_CODES.S ||
            ContextCompat.checkSelfPermission(this, Manifest.permission.BLUETOOTH_CONNECT) == PackageManager.PERMISSION_GRANTED

    @SuppressLint("MissingPermission")
    private fun buildHello(): PhoneHello {
        val btName = if (hasBluetoothPermission()) {
            try {
                getSystemService(BluetoothManager::class.java)?.adapter?.name
            } catch (_: SecurityException) {
                null
            }
        } else {
            null
        }
        val name = btName?.takeIf { it.isNotBlank() }
            ?: Settings.Global.getString(contentResolver, Settings.Global.DEVICE_NAME)?.takeIf { it.isNotBlank() }
            ?: Build.MODEL
        val features = buildList {
            add(Protocol.FEATURE_STATUS)
            if (NotifListener.isAccessGranted(this@LinkService)) add(Protocol.FEATURE_NOTIFY)
            add(Protocol.FEATURE_WATCH)
        }
        return PhoneHello(name = name, model = Build.MODEL, app = "VivoPhone ${BuildConfig.VERSION_NAME}", features = features)
    }

    // ------------------------------------------------------------------ 常驻通知

    private fun createChannel() {
        val nm = getSystemService(NotificationManager::class.java)
        val channel = NotificationChannel(CHANNEL_ID, "连接状态", NotificationManager.IMPORTANCE_LOW).apply {
            description = "显示与电脑的蓝牙连接状态"
            setShowBadge(false)
        }
        nm.createNotificationChannel(channel)
    }

    private fun buildNotification(state: LinkState): Notification {
        val text = when (state) {
            is LinkState.Connected -> "已连接到 ${state.pcName}"
            LinkState.Listening, LinkState.Stopped -> "等待电脑连接"
            LinkState.BluetoothOff -> "蓝牙已关闭，打开蓝牙后自动等待电脑连接"
            LinkState.NoPermission -> "缺少蓝牙权限，请打开应用授权"
            LinkState.Paused -> "已断开电脑，打开应用可恢复"
            is LinkState.Error -> state.message
        }
        val pi = PendingIntent.getActivity(
            this, 0, Intent(this, MainActivity::class.java).addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP),
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT,
        )
        return NotificationCompat.Builder(this, CHANNEL_ID)
            .setSmallIcon(R.drawable.ic_stat_link)
            .setContentTitle(getString(R.string.app_name))
            .setContentText(text)
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .setSilent(true)
            .setShowWhen(false)
            .setCategory(NotificationCompat.CATEGORY_SERVICE)
            .setPriority(NotificationCompat.PRIORITY_LOW)
            .setForegroundServiceBehavior(NotificationCompat.FOREGROUND_SERVICE_IMMEDIATE)
            .setContentIntent(pi)
            .build()
    }

    private fun enterForeground(state: LinkState): Boolean = try {
        ServiceCompat.startForeground(
            this, NOTIFICATION_ID, buildNotification(state), ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE,
        )
        true
    } catch (e: Exception) {
        EventLog.add("无法进入前台服务", e)
        stopSelf()
        false
    }

    @SuppressLint("MissingPermission") // 没有 POST_NOTIFICATIONS 时系统直接不显示，不会抛异常
    private fun updateNotification(state: LinkState) {
        try {
            getSystemService(NotificationManager::class.java).notify(NOTIFICATION_ID, buildNotification(state))
        } catch (e: Exception) {
            EventLog.add("更新常驻通知失败", e)
        }
    }

    companion object {
        private const val CHANNEL_ID = "link"
        private const val NOTIFICATION_ID = 1
        private const val RETRY_MS = 3000L
        private val SERVICE_UUID: UUID = UUID.fromString(Protocol.SERVICE_UUID)

        const val ACTION_START = "com.vivofamily.phone.action.START"
        const val ACTION_REFRESH = "com.vivofamily.phone.action.REFRESH"
        const val ACTION_DISCONNECT = "com.vivofamily.phone.action.DISCONNECT"
        const val ACTION_RESUME = "com.vivofamily.phone.action.RESUME"

        fun start(context: Context, action: String = ACTION_START) {
            val intent = Intent(context, LinkService::class.java).setAction(action)
            try {
                ContextCompat.startForegroundService(context, intent)
            } catch (e: Exception) {
                EventLog.add("启动服务失败", e)
            }
        }
    }
}
