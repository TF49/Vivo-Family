package com.vivofamily.phone.watch

import android.Manifest
import android.annotation.SuppressLint
import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothGatt
import android.bluetooth.BluetoothGattCallback
import android.bluetooth.BluetoothGattCharacteristic
import android.bluetooth.BluetoothGattDescriptor
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothProfile
import android.bluetooth.BluetoothStatusCodes
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.PackageManager
import android.os.Build
import android.os.Handler
import android.os.HandlerThread
import android.os.Looper
import androidx.core.content.ContextCompat
import com.vivofamily.phone.core.AppPrefs
import com.vivofamily.phone.core.EventLog
import com.vivofamily.phone.core.PhoneHub
import com.vivofamily.phone.core.WatchDetail
import com.vivofamily.phone.protocol.Backoff
import com.vivofamily.phone.protocol.BatteryParser
import com.vivofamily.phone.protocol.GattCharInfo
import com.vivofamily.phone.protocol.GattOpQueue
import com.vivofamily.phone.protocol.GattProps
import com.vivofamily.phone.protocol.GattServiceInfo
import com.vivofamily.phone.protocol.GattTableFormatter
import com.vivofamily.phone.protocol.GattUuids
import com.vivofamily.phone.protocol.HeartRateParser
import com.vivofamily.phone.protocol.WatchCandidate
import com.vivofamily.phone.protocol.WatchChoice
import com.vivofamily.phone.protocol.WatchEvent
import com.vivofamily.phone.protocol.WatchReducer
import com.vivofamily.phone.protocol.WatchSelection
import com.vivofamily.phone.protocol.WatchStatus
import java.util.UUID

/**
 * 手表（BLE）的 GATT 客户端。
 *
 * - 借用 vivo 健康已经建立的连接：对已配对的手表 `connectGatt(autoConnect = true, TRANSPORT_LE)`，
 *   只是在同一条链路上多挂一个客户端；关闭 [BluetoothGatt] 只断开我们自己的客户端，不取消配对、不影响 vivo 健康。
 * - 连上后发现服务，把整张 GATT 表写进事件日志（界面可复制）；
 *   有标准电池服务就读一次并订阅变化；有标准心率服务时只在有电脑连接时订阅心率通知。
 * - 连接失败（如 status 133）关闭后按 5 s 起、翻倍、上限 60 s 退避重试，连上后复位。
 * - 蓝牙关闭或缺少 BLUETOOTH_CONNECT 时拆掉连接，[refresh] 时重新评估。
 *
 * 线程模型：所有状态只在自己的 HandlerThread（vf-watch）里读写，GATT 回调也投递到这里；
 * 公开方法可在任意线程调用。
 */
class WatchLink(private val context: Context) {

    private sealed class Op {
        data object Discover : Op() {
            override fun toString() = "发现服务"
        }
        data class Read(val c: BluetoothGattCharacteristic) : Op() {
            override fun toString() = "读取 ${GattTableFormatter.uuidText(c.uuid)}"
        }
        data class Notify(val c: BluetoothGattCharacteristic, val enable: Boolean) : Op() {
            override fun toString() = (if (enable) "订阅 " else "取消订阅 ") + GattTableFormatter.uuidText(c.uuid)
        }
    }

    private val thread = HandlerThread("vf-watch").also { it.start() }
    private val handler = Handler(thread.looper)

    // ---- 以下字段只在 vf-watch 线程访问 ----
    private var started = false
    private var stopping = false
    private var pcConnected = false
    private var target: WatchCandidate? = null
    private var gatt: BluetoothGatt? = null
    private var connected = false
    private var batteryChar: BluetoothGattCharacteristic? = null
    private var hrChar: BluetoothGattCharacteristic? = null
    /** 最近一次请求的心率订阅状态；null 表示未知（刚发现服务），下一次一定写一次。 */
    private var hrRequested: Boolean? = null
    private var hrLogged = false
    private var batteryLogged = false
    private var attemptLogged = false
    private var status = WatchStatus.NONE
    private val backoff = Backoff(RETRY_INITIAL_MS, RETRY_MAX_MS)
    private val queue = GattOpQueue(::startOp)
    private val retry = Runnable { onRetry() }

    private val bondReceiver = object : BroadcastReceiver() {
        override fun onReceive(c: Context, intent: Intent) = refresh()
    }

    // ------------------------------------------------------------------ 公开入口（任意线程）

    fun start() {
        ContextCompat.registerReceiver(
            context, bondReceiver, IntentFilter(BluetoothDevice.ACTION_BOND_STATE_CHANGED), ContextCompat.RECEIVER_NOT_EXPORTED,
        )
        handler.post {
            started = true
            evaluate()
        }
    }

    /** 停止：有电脑时订阅过心率的话，先尽量取消订阅（手表会为已配对设备记住订阅状态），再关闭。 */
    fun stop() {
        try {
            context.unregisterReceiver(bondReceiver)
        } catch (_: IllegalArgumentException) {
        }
        handler.post {
            started = false
            stopping = true
            handler.removeCallbacks(retry)
            val c = hrChar
            if (connected && c != null && hrRequested == true) {
                queue.enqueue(Op.Notify(c, false))
                handler.postDelayed(::finishStop, STOP_GRACE_MS)
            } else {
                finishStop()
            }
        }
    }

    /** 设置、权限、蓝牙开关或配对列表变化后重新评估。 */
    fun refresh() {
        handler.post { evaluate() }
    }

    /** 是否有电脑连着（决定是否订阅心率）。 */
    fun setPcConnected(value: Boolean) {
        handler.post {
            if (pcConnected == value) return@post
            pcConnected = value
            updateHrSubscription()
        }
    }

    // ------------------------------------------------------------------ 选择与连接（vf-watch 线程）

    private fun evaluate() {
        if (!started) return
        val manager = context.getSystemService(BluetoothManager::class.java)
        val adapter = manager?.adapter
        val problem = when {
            adapter == null -> "本机没有蓝牙"
            !hasPermission() -> "缺少蓝牙连接权限"
            !adapter.isEnabled -> "蓝牙已关闭"
            else -> null
        }
        if (problem != null || adapter == null) {
            if (gatt != null) EventLog.add("手表连接已关闭：$problem")
            handler.removeCallbacks(retry)
            closeGatt()
            PhoneHub.updateWatchDetail { it.copy(problem = problem, choice = null) }
            return
        }

        val devices = knownDevices(adapter, manager)
        val choice = WatchSelection.choose(AppPrefs.watchAddress.value, devices)
        val next = (choice as? WatchChoice.Use)?.device
        PhoneHub.updateWatchDetail { it.copy(problem = null, choice = choice, devices = devices) }

        val previous = target
        if (next?.address != previous?.address) {
            handler.removeCallbacks(retry)
            closeGatt()
            backoff.reset()
            target = next
            attemptLogged = false
            apply(WatchEvent.Selected(next?.label, next?.address))
            PhoneHub.updateWatchDetail {
                it.copy(address = next?.address, gattTable = null, hasBattery = null, hasHeartRate = null, hrSubscribed = false)
            }
            when {
                next != null -> {
                    EventLog.add(if ((choice as WatchChoice.Use).auto) "自动选择手表 ${next.label}" else "使用手表 ${next.label}")
                    connect(adapter)
                }
                previous != null -> EventLog.add("不再使用手表 ${previous.label}")
                choice is WatchChoice.NeedsPick && choice.candidates.size > 1 ->
                    EventLog.add("找到 ${choice.candidates.size} 块手表，请在应用里选择一块")
            }
        } else if (next != null) {
            if (next.label != status.name) {
                target = next
                status = status.copy(name = next.label)
                PhoneHub.setWatchStatus(status)
            }
            if (gatt == null && !handler.hasCallbacks(retry)) connect(adapter)
        }
    }

    /** 已配对设备 + 当前已有 GATT 连接的设备（vivo 健康连着但没在系统里配对时也能选到）。 */
    @SuppressLint("MissingPermission") // evaluate 已检查 BLUETOOTH_CONNECT
    private fun knownDevices(adapter: BluetoothAdapter, manager: BluetoothManager): List<WatchCandidate> {
        val all = LinkedHashMap<String, WatchCandidate>()
        fun add(d: BluetoothDevice) {
            val name = try {
                d.name
            } catch (_: SecurityException) {
                null
            }
            val existing = all[d.address]
            if (existing == null || existing.name.isNullOrBlank()) all[d.address] = WatchCandidate(d.address, name)
        }
        try {
            adapter.bondedDevices?.forEach(::add)
        } catch (e: SecurityException) {
            EventLog.add("无法读取已配对设备", e)
        }
        try {
            manager.getConnectedDevices(BluetoothProfile.GATT).forEach(::add)
        } catch (_: Exception) {
        }
        return all.values.sortedWith(compareBy({ !WatchSelection.isWatchName(it.name) }, { it.label.lowercase() }))
    }

    @SuppressLint("MissingPermission")
    private fun connect(adapter: BluetoothAdapter) {
        val t = target ?: return
        val device = try {
            adapter.getRemoteDevice(t.address)
        } catch (e: IllegalArgumentException) {
            EventLog.add("手表地址无效：${t.address}")
            return
        }
        if (!attemptLogged) {
            attemptLogged = true
            EventLog.add("正在连接手表 ${t.label}（与 vivo 健康共用连接）")
        }
        val g = try {
            device.connectGatt(context, true, callback, BluetoothDevice.TRANSPORT_LE, BluetoothDevice.PHY_LE_1M_MASK, handler)
        } catch (e: SecurityException) {
            EventLog.add("连接手表失败：缺少蓝牙权限", e)
            null
        }
        if (g == null) {
            scheduleRetry("connectGatt 失败")
            return
        }
        gatt = g
    }

    private fun onRetry() {
        if (!started || target == null || gatt != null) return
        val adapter = context.getSystemService(BluetoothManager::class.java)?.adapter ?: return
        if (!hasPermission() || !adapter.isEnabled) return
        connect(adapter)
    }

    private fun scheduleRetry(reason: String) {
        if (!started) return
        val delay = backoff.next()
        EventLog.add("$reason，${delay / 1000} 秒后重试连接手表")
        handler.removeCallbacks(retry)
        handler.postDelayed(retry, delay)
    }

    /** 关闭我们自己的 GATT 客户端（不影响 vivo 健康的连接），并清空与本次连接有关的状态。 */
    @SuppressLint("MissingPermission")
    private fun closeGatt() {
        queue.clear()
        val g = gatt
        gatt = null
        if (g != null) {
            try {
                g.disconnect()
            } catch (_: SecurityException) {
            }
            try {
                g.close()
            } catch (_: SecurityException) {
            }
        }
        connected = false
        batteryChar = null
        hrChar = null
        hrRequested = null
        hrLogged = false
        batteryLogged = false
        apply(WatchEvent.Disconnected)
        PhoneHub.updateWatchDetail { it.copy(hrSubscribed = false) }
    }

    private fun finishStop() {
        if (!stopping) return
        stopping = false
        closeGatt()
        target = null
        status = WatchStatus.NONE
        PhoneHub.setWatchStatus(WatchStatus.NONE)
        PhoneHub.updateWatchDetail { WatchDetail() }
        thread.quitSafely()
    }

    // ------------------------------------------------------------------ GATT 回调处理（vf-watch 线程）

    private fun onConnectionState(g: BluetoothGatt, statusCode: Int, newState: Int) {
        if (g !== gatt) {
            // 已经被替换或关闭的旧客户端。
            try {
                g.close()
            } catch (_: SecurityException) {
            }
            return
        }
        val label = target?.label ?: "手表"
        if (newState == BluetoothProfile.STATE_CONNECTED && statusCode == BluetoothGatt.GATT_SUCCESS) {
            connected = true
            backoff.reset()
            attemptLogged = false
            apply(WatchEvent.Connected)
            EventLog.add("已连接手表 $label")
            queue.clear()
            queue.enqueue(Op.Discover)
            return
        }
        if (newState == BluetoothProfile.STATE_DISCONNECTED || statusCode != BluetoothGatt.GATT_SUCCESS) {
            val wasConnected = connected
            closeGatt()
            if (stopping) return
            scheduleRetry(if (wasConnected) "手表已断开（status $statusCode）" else "连接手表失败（status $statusCode）")
        }
    }

    private fun handleServicesDiscovered(g: BluetoothGatt, statusCode: Int) {
        if (g !== gatt) return
        if (statusCode != BluetoothGatt.GATT_SUCCESS) {
            closeGatt()
            scheduleRetry("发现手表服务失败（status $statusCode）")
            return
        }
        val services = g.services.orEmpty()
        val table = GattTableFormatter.format(
            services.map { s -> GattServiceInfo(s.uuid, s.characteristics.orEmpty().map { GattCharInfo(it.uuid, it.properties) }) },
        )
        val label = target?.label ?: "手表"
        EventLog.add("手表 GATT 表（${services.size} 个服务）：\n$table")

        val battery = g.getService(GattUuids.BATTERY_SERVICE)?.getCharacteristic(GattUuids.BATTERY_LEVEL)
        val hr = g.getService(GattUuids.HEART_RATE_SERVICE)?.getCharacteristic(GattUuids.HEART_RATE_MEASUREMENT)
        batteryChar = battery
        hrChar = hr
        hrRequested = null
        PhoneHub.updateWatchDetail {
            it.copy(
                gattTable = "$label（${target?.address}）\n$table",
                hasBattery = battery != null,
                hasHeartRate = hr != null,
            )
        }

        if (battery == null) {
            EventLog.add("手表没有标准电池服务（0x180F），电量显示为未知")
        } else {
            if (battery.properties and GattProps.READ != 0) queue.enqueue(Op.Read(battery))
            if (battery.properties and (GattProps.NOTIFY or GattProps.INDICATE) != 0) queue.enqueue(Op.Notify(battery, true))
            if (battery.properties and (GattProps.READ or GattProps.NOTIFY or GattProps.INDICATE) == 0) {
                EventLog.add("手表的电池电量特征既不能读也不能订阅")
            }
        }
        if (hr == null) {
            EventLog.add("手表没有标准心率服务（0x180D）")
        } else {
            updateHrSubscription()
        }
        queue.complete() // Discover 完成，开始执行上面排队的操作
    }

    private fun onRead(g: BluetoothGatt, uuid: UUID, value: ByteArray?, statusCode: Int) {
        if (g !== gatt) return
        if (uuid == GattUuids.BATTERY_LEVEL) {
            if (statusCode == BluetoothGatt.GATT_SUCCESS) onBatteryValue(value) else EventLog.add("读取手表电量失败（status $statusCode）")
        }
        if (queue.current is Op.Read) queue.complete()
    }

    private fun onChanged(g: BluetoothGatt, uuid: UUID, value: ByteArray?) {
        if (g !== gatt) return
        when (uuid) {
            GattUuids.BATTERY_LEVEL -> onBatteryValue(value)
            GattUuids.HEART_RATE_MEASUREMENT -> {
                val bpm = HeartRateParser.parse(value) ?: return
                if (!hrLogged) {
                    hrLogged = true
                    EventLog.add("收到手表心率 $bpm 次/分")
                }
                apply(WatchEvent.HeartRate(bpm, System.currentTimeMillis()))
            }
        }
    }

    private fun handleDescriptorWrite(g: BluetoothGatt, d: BluetoothGattDescriptor, statusCode: Int) {
        if (g !== gatt) return
        val op = queue.current as? Op.Notify
        if (op != null && d.characteristic?.uuid == op.c.uuid) {
            onNotifyResult(op, statusCode == BluetoothGatt.GATT_SUCCESS, "status $statusCode")
        }
        queue.complete()
        if (stopping && queue.size == 0) finishStop()
    }

    private fun onBatteryValue(value: ByteArray?) {
        val level = BatteryParser.parse(value)
        if (level == null) {
            EventLog.add("手表电量数据无法解析：${value?.joinToString(" ") { "%02X".format(it) }}")
            return
        }
        if (!batteryLogged) {
            batteryLogged = true
            EventLog.add("手表电量 $level%")
        }
        apply(WatchEvent.Battery(level))
    }

    // ------------------------------------------------------------------ 心率订阅

    /**
     * 只在有电脑连接时订阅心率；没有电脑时取消订阅，省手表电。
     *
     * 手表的 CCCD 是整台手机共用的（不分应用）。刚发现服务时如果不需要心率，**不写**"关闭"——
     * vivo 健康若也在用标准心率，主动关闭会把它的订阅一起关掉。只取消我们自己打开过的订阅。
     */
    private fun updateHrSubscription() {
        val c = hrChar ?: return
        if (!connected || gatt == null || stopping) return
        val want = pcConnected
        if (hrRequested == want) return
        if (hrRequested == null && !want) {
            hrRequested = false
            return
        }
        hrRequested = want
        queue.enqueue(Op.Notify(c, want))
    }

    private fun onNotifyResult(op: Op.Notify, ok: Boolean, detail: String) {
        val isHr = op.c.uuid == GattUuids.HEART_RATE_MEASUREMENT
        if (!ok) {
            EventLog.add("手表${op}失败（$detail）")
            if (isHr) hrRequested = null // 下次状态变化时重试
            return
        }
        if (isHr) {
            PhoneHub.updateWatchDetail { it.copy(hrSubscribed = op.enable) }
            EventLog.add(if (op.enable) "已订阅手表心率（电脑已连接）" else "已取消订阅手表心率")
            if (op.enable) hrLogged = false
        }
    }

    // ------------------------------------------------------------------ GATT 操作

    @SuppressLint("MissingPermission")
    private fun startOp(op: Op): GattOpQueue.Start {
        val g = gatt ?: return GattOpQueue.Start.FAILED
        val result = try {
            when (op) {
                Op.Discover -> if (g.discoverServices()) {
                    GattOpQueue.Start.PENDING
                } else {
                    handler.post {
                        if (g === gatt) {
                            closeGatt()
                            scheduleRetry("无法开始发现手表服务")
                        }
                    }
                    GattOpQueue.Start.FAILED
                }
                is Op.Read -> if (g.readCharacteristic(op.c)) GattOpQueue.Start.PENDING else GattOpQueue.Start.FAILED
                is Op.Notify -> startNotify(g, op)
            }
        } catch (e: SecurityException) {
            EventLog.add("手表$op：缺少蓝牙权限", e)
            GattOpQueue.Start.FAILED
        }
        if (result == GattOpQueue.Start.PENDING) {
            val gen = queue.generation
            handler.postDelayed({
                if (queue.generation == gen && queue.current != null) {
                    EventLog.add("手表 GATT 操作超时：$op")
                    if (op is Op.Notify && op.c.uuid == GattUuids.HEART_RATE_MEASUREMENT) hrRequested = null
                    queue.complete()
                    if (stopping && queue.size == 0) finishStop()
                }
            }, OP_TIMEOUT_MS)
        } else if (result == GattOpQueue.Start.FAILED && op is Op.Read) {
            EventLog.add("手表$op 失败")
        }
        return result
    }

    @SuppressLint("MissingPermission")
    private fun startNotify(g: BluetoothGatt, op: Op.Notify): GattOpQueue.Start {
        if (!g.setCharacteristicNotification(op.c, op.enable)) {
            onNotifyResult(op, false, "setCharacteristicNotification")
            return GattOpQueue.Start.FAILED
        }
        val cccd = op.c.getDescriptor(GattUuids.CCCD)
        if (cccd == null) {
            // 没有 CCCD：只改本地注册就算完成。
            onNotifyResult(op, true, "")
            return GattOpQueue.Start.DONE
        }
        val value = when {
            !op.enable -> BluetoothGattDescriptor.DISABLE_NOTIFICATION_VALUE
            op.c.properties and GattProps.NOTIFY != 0 -> BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE
            else -> BluetoothGattDescriptor.ENABLE_INDICATION_VALUE
        }
        val ok = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            g.writeDescriptor(cccd, value) == BluetoothStatusCodes.SUCCESS
        } else {
            @Suppress("DEPRECATION")
            cccd.value = value
            @Suppress("DEPRECATION")
            g.writeDescriptor(cccd)
        }
        if (!ok) {
            onNotifyResult(op, false, "writeDescriptor")
            return GattOpQueue.Start.FAILED
        }
        return GattOpQueue.Start.PENDING
    }

    // ------------------------------------------------------------------ GATT 回调（转到 vf-watch 线程）

    private val callback = object : BluetoothGattCallback() {
        override fun onConnectionStateChange(g: BluetoothGatt, status: Int, newState: Int) =
            onThread { onConnectionState(g, status, newState) }

        override fun onServicesDiscovered(g: BluetoothGatt, status: Int) =
            onThread { handleServicesDiscovered(g, status) }

        // Android 13+：值直接作为参数传入。
        override fun onCharacteristicRead(g: BluetoothGatt, c: BluetoothGattCharacteristic, value: ByteArray, status: Int) =
            onThread { onRead(g, c.uuid, value, status) }

        // Android 12 及以下：值在 characteristic 里，必须立刻复制。
        @Deprecated("Android 13 起改用带 value 参数的重载")
        override fun onCharacteristicRead(g: BluetoothGatt, c: BluetoothGattCharacteristic, status: Int) {
            @Suppress("DEPRECATION")
            val value = c.value?.copyOf()
            onThread { onRead(g, c.uuid, value, status) }
        }

        override fun onCharacteristicChanged(g: BluetoothGatt, c: BluetoothGattCharacteristic, value: ByteArray) =
            onThread { onChanged(g, c.uuid, value) }

        @Deprecated("Android 13 起改用带 value 参数的重载")
        override fun onCharacteristicChanged(g: BluetoothGatt, c: BluetoothGattCharacteristic) {
            @Suppress("DEPRECATION")
            val value = c.value?.copyOf()
            onThread { onChanged(g, c.uuid, value) }
        }

        override fun onDescriptorWrite(g: BluetoothGatt, d: BluetoothGattDescriptor, status: Int) =
            onThread { handleDescriptorWrite(g, d, status) }
    }

    /** connectGatt 传了 handler，回调本来就在 vf-watch 线程；个别系统不遵守时再投递一次。 */
    private fun onThread(block: () -> Unit) {
        val wrapped = {
            try {
                block()
            } catch (e: Exception) {
                EventLog.add("手表处理出错", e)
            }
        }
        if (Looper.myLooper() == handler.looper) wrapped() else handler.post(wrapped)
    }

    // ------------------------------------------------------------------ 工具

    private fun apply(event: WatchEvent) {
        val next = WatchReducer.reduce(status, event)
        if (next == status) return
        status = next
        PhoneHub.setWatchStatus(next)
    }

    private fun hasPermission(): Boolean =
        Build.VERSION.SDK_INT < Build.VERSION_CODES.S ||
            ContextCompat.checkSelfPermission(context, Manifest.permission.BLUETOOTH_CONNECT) == PackageManager.PERMISSION_GRANTED

    private companion object {
        const val RETRY_INITIAL_MS = 5_000L
        const val RETRY_MAX_MS = 60_000L
        const val OP_TIMEOUT_MS = 10_000L
        const val STOP_GRACE_MS = 1_500L
    }
}
