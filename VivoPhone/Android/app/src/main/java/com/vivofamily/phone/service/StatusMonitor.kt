package com.vivofamily.phone.service

import android.Manifest
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.PackageManager
import android.os.BatteryManager
import android.os.Build
import android.provider.Settings
import android.telephony.PhoneStateListener
import android.telephony.ServiceState
import android.telephony.SignalStrength
import android.telephony.SubscriptionManager
import android.telephony.TelephonyCallback
import android.telephony.TelephonyDisplayInfo
import android.telephony.TelephonyManager
import androidx.annotation.RequiresApi
import androidx.core.content.ContextCompat
import com.vivofamily.phone.core.EventLog
import com.vivofamily.phone.protocol.NetworkGeneration
import com.vivofamily.phone.protocol.PhoneStatus
import kotlin.math.roundToInt

/**
 * 采集电量 / 充电 / 信号 / 网络代际 / 运营商。
 *
 * - 电量：粘性广播 ACTION_BATTERY_CHANGED + 接收器。
 * - 蜂窝：默认数据卡的 TelephonyManager；API 31+ 用 TelephonyCallback，29–30 用 PhoneStateListener。
 *   每个回调单独注册并各自捕获 SecurityException，没有 READ_PHONE_STATE 时能拿多少拿多少，拿不到就是 null。
 *
 * 必须在主线程调用 start/stop/refresh。
 */
class StatusMonitor(private val context: Context, private val onChange: () -> Unit) {

    private companion object {
        // TelephonyManager 里的同名常量是隐藏 API，广播本身是公开的。
        const val ACTION_DEFAULT_DATA_SUBSCRIPTION_CHANGED = "android.intent.action.ACTION_DEFAULT_DATA_SUBSCRIPTION_CHANGED"
    }

    @Volatile private var battery = 0
    @Volatile private var charging = false
    @Volatile private var signalLevel: Int? = null
    @Volatile private var overrideNetworkType: Int? = null
    @Volatile private var displayNetworkType: Int? = null
    @Volatile private var dataNetworkType: Int? = null

    @Volatile private var tm: TelephonyManager? = null
    private val warned = HashSet<String>()
    private val registered = ArrayList<Any>()
    private var started = false

    private val batteryReceiver = object : BroadcastReceiver() {
        override fun onReceive(c: Context, intent: Intent) {
            parseBattery(intent)
            onChange()
        }
    }

    private val miscReceiver = object : BroadcastReceiver() {
        override fun onReceive(c: Context, intent: Intent) {
            if (intent.action == SubscriptionManager.ACTION_DEFAULT_SUBSCRIPTION_CHANGED ||
                intent.action == ACTION_DEFAULT_DATA_SUBSCRIPTION_CHANGED
            ) {
                registerTelephony()
            }
            onChange()
        }
    }

    fun start() {
        if (started) return
        started = true
        val sticky = ContextCompat.registerReceiver(
            context, batteryReceiver, IntentFilter(Intent.ACTION_BATTERY_CHANGED), ContextCompat.RECEIVER_NOT_EXPORTED,
        )
        sticky?.let { parseBattery(it) }
        val misc = IntentFilter().apply {
            addAction(Intent.ACTION_AIRPLANE_MODE_CHANGED)
            addAction(SubscriptionManager.ACTION_DEFAULT_SUBSCRIPTION_CHANGED)
            addAction(ACTION_DEFAULT_DATA_SUBSCRIPTION_CHANGED)
        }
        ContextCompat.registerReceiver(context, miscReceiver, misc, ContextCompat.RECEIVER_NOT_EXPORTED)
        registerTelephony()
    }

    fun stop() {
        if (!started) return
        started = false
        try {
            context.unregisterReceiver(batteryReceiver)
            context.unregisterReceiver(miscReceiver)
        } catch (_: IllegalArgumentException) {
        }
        unregisterTelephony()
    }

    /** 权限变化后（例如刚授予 READ_PHONE_STATE）重新注册。 */
    fun refresh() {
        if (!started) return
        registerTelephony()
        onChange()
    }

    fun current(): PhoneStatus {
        val t = tm
        val airplane = Settings.Global.getInt(context.contentResolver, Settings.Global.AIRPLANE_MODE_ON, 0) == 1
        val simReady = t != null && safe { t.simState } == TelephonyManager.SIM_STATE_READY
        val cellular = simReady && !airplane
        val signal = if (cellular) signalLevel ?: t?.let { safe { it.signalStrength?.level } } else null
        val network = if (cellular) {
            NetworkGeneration.resolve(overrideNetworkType, displayNetworkType ?: dataNetworkType ?: polledDataNetworkType())
        } else {
            null
        }
        val carrier = if (simReady) {
            t?.let { safe { it.networkOperatorName }?.takeIf { s -> s.isNotBlank() } ?: safe { it.simOperatorName } }
                ?.takeIf { it.isNotBlank() }
        } else {
            null
        }
        return PhoneStatus(battery, charging, signal?.coerceIn(0, 4), network, carrier)
    }

    // ------------------------------------------------------------------ 电量

    private fun parseBattery(intent: Intent) {
        val level = intent.getIntExtra(BatteryManager.EXTRA_LEVEL, -1)
        val scale = intent.getIntExtra(BatteryManager.EXTRA_SCALE, 100)
        if (level >= 0 && scale > 0) battery = (level * 100f / scale).roundToInt().coerceIn(0, 100)
        val status = intent.getIntExtra(BatteryManager.EXTRA_STATUS, -1)
        val plugged = intent.getIntExtra(BatteryManager.EXTRA_PLUGGED, 0)
        // 已充满但仍接电源也算 charging。
        charging = plugged != 0 || status == BatteryManager.BATTERY_STATUS_CHARGING
    }

    // ------------------------------------------------------------------ 蜂窝

    private fun hasPhoneStatePermission() =
        ContextCompat.checkSelfPermission(context, Manifest.permission.READ_PHONE_STATE) == PackageManager.PERMISSION_GRANTED

    private fun polledDataNetworkType(): Int? {
        if (!hasPhoneStatePermission()) return null
        return tm?.let { safe { it.dataNetworkType } }
    }

    private fun registerTelephony() {
        unregisterTelephony()
        val base = context.getSystemService(TelephonyManager::class.java) ?: return
        val subId = SubscriptionManager.getDefaultDataSubscriptionId()
        val t = if (subId != SubscriptionManager.INVALID_SUBSCRIPTION_ID) base.createForSubscriptionId(subId) else base
        tm = t
        signalLevel = null
        overrideNetworkType = null
        displayNetworkType = null
        dataNetworkType = null
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) registerCallbacks31(t) else registerListenerLegacy(t)
    }

    private fun unregisterTelephony() {
        val t = tm ?: return
        for (r in registered) {
            try {
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S && r is TelephonyCallback) {
                    t.unregisterTelephonyCallback(r)
                } else if (r is PhoneStateListener) {
                    @Suppress("DEPRECATION")
                    t.listen(r, PhoneStateListener.LISTEN_NONE)
                }
            } catch (_: Exception) {
            }
        }
        registered.clear()
        tm = null
    }

    @RequiresApi(Build.VERSION_CODES.S)
    private fun registerCallbacks31(t: TelephonyManager) {
        val exec = context.mainExecutor
        fun tryRegister(name: String, cb: TelephonyCallback) {
            try {
                t.registerTelephonyCallback(exec, cb)
                registered.add(cb)
            } catch (e: Exception) {
                if (warned.add(name)) EventLog.add("无法监听$name", e)
            }
        }
        tryRegister("信号强度", SignalCb { level -> signalLevel = level; onChange() })
        tryRegister("服务状态", ServiceStateCb { onChange() })
        tryRegister("数据连接", DataCb { type -> dataNetworkType = type; onChange() })
        tryRegister("网络显示类型", DisplayCb { info ->
            overrideNetworkType = info.overrideNetworkType
            displayNetworkType = info.networkType
            onChange()
        })
    }

    @RequiresApi(Build.VERSION_CODES.S)
    private class SignalCb(val f: (Int) -> Unit) : TelephonyCallback(), TelephonyCallback.SignalStrengthsListener {
        override fun onSignalStrengthsChanged(signalStrength: SignalStrength) = f(signalStrength.level)
    }

    @RequiresApi(Build.VERSION_CODES.S)
    private class ServiceStateCb(val f: () -> Unit) : TelephonyCallback(), TelephonyCallback.ServiceStateListener {
        override fun onServiceStateChanged(serviceState: ServiceState) = f()
    }

    @RequiresApi(Build.VERSION_CODES.S)
    private class DataCb(val f: (Int) -> Unit) : TelephonyCallback(), TelephonyCallback.DataConnectionStateListener {
        override fun onDataConnectionStateChanged(state: Int, networkType: Int) = f(networkType)
    }

    @RequiresApi(Build.VERSION_CODES.S)
    private class DisplayCb(val f: (TelephonyDisplayInfo) -> Unit) : TelephonyCallback(), TelephonyCallback.DisplayInfoListener {
        override fun onDisplayInfoChanged(telephonyDisplayInfo: TelephonyDisplayInfo) = f(telephonyDisplayInfo)
    }

    @Suppress("DEPRECATION")
    private fun registerListenerLegacy(t: TelephonyManager) {
        val listener = object : PhoneStateListener(context.mainExecutor) {
            override fun onSignalStrengthsChanged(signalStrength: SignalStrength?) {
                signalLevel = signalStrength?.level
                onChange()
            }

            override fun onServiceStateChanged(serviceState: ServiceState?) = onChange()

            override fun onDataConnectionStateChanged(state: Int, networkType: Int) {
                dataNetworkType = networkType
                onChange()
            }
        }
        try {
            t.listen(
                listener,
                PhoneStateListener.LISTEN_SIGNAL_STRENGTHS or PhoneStateListener.LISTEN_SERVICE_STATE or
                    PhoneStateListener.LISTEN_DATA_CONNECTION_STATE,
            )
            registered.add(listener)
        } catch (e: Exception) {
            EventLog.add("无法监听蜂窝状态", e)
        }
    }

    private inline fun <T> safe(block: () -> T): T? = try {
        block()
    } catch (_: Exception) {
        null
    }
}
