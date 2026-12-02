package com.vivofamily.phone.protocol

/**
 * 从 StatusBarNotification 提取出的、与 Android 框架无关的通知信息。
 * flags 使用 android.app.Notification 的位定义（见 [NotifFlags]）。
 */
data class NotifInfo(
    val key: String,
    val pkg: String,
    val flags: Int,
    val title: String,
    val text: String,
    val postTime: Long,
)

/** android.app.Notification 中的相关标志位（数值固定，是公开 API）。 */
object NotifFlags {
    const val ONGOING_EVENT = 0x00000002
    const val ONLY_ALERT_ONCE = 0x00000008
    const val FOREGROUND_SERVICE = 0x00000040
    const val GROUP_SUMMARY = 0x00000200
}

enum class FilterResult {
    SEND,
    ONGOING,
    FOREGROUND_SERVICE,
    GROUP_SUMMARY,
    OWN_APP,
    APP_DISABLED,
    EMPTY,
}

/** 协议 §4.4 的"不发送"规则，纯函数。 */
object NotificationFilter {
    fun evaluate(info: NotifInfo, ownPackage: String, disabledPackages: Set<String>): FilterResult = when {
        info.pkg == ownPackage -> FilterResult.OWN_APP
        info.flags and NotifFlags.ONGOING_EVENT != 0 -> FilterResult.ONGOING
        info.flags and NotifFlags.FOREGROUND_SERVICE != 0 -> FilterResult.FOREGROUND_SERVICE
        info.flags and NotifFlags.GROUP_SUMMARY != 0 -> FilterResult.GROUP_SUMMARY
        info.title.isBlank() && info.text.isBlank() -> FilterResult.EMPTY
        info.pkg in disabledPackages -> FilterResult.APP_DISABLED
        else -> FilterResult.SEND
    }

    fun shouldSend(info: NotifInfo, ownPackage: String, disabledPackages: Set<String>): Boolean =
        evaluate(info, ownPackage, disabledPackages) == FilterResult.SEND
}

/** 通知正文选择：优先 EXTRA_BIG_TEXT，其次 EXTRA_TEXT，再截断到 2000 字符。 */
fun pickText(bigText: CharSequence?, text: CharSequence?): String {
    val big = bigText?.toString()
    val chosen = if (!big.isNullOrBlank()) big else text?.toString().orEmpty()
    return truncateText(chosen)
}

/**
 * 判定 `alert`（§4.4）：某个 key 第一次出现为 true；
 * 同一个 key 再次 posted（更新）时，若带 FLAG_ONLY_ALERT_ONCE 则为 false（静默更新），否则为 true。
 * key 被移除后再出现视为新通知。
 *
 * 跟随 NotificationListenerService 的生命周期（与是否连着电脑无关）。线程安全。
 */
class AlertTracker {
    private val active = HashSet<String>()

    @Synchronized
    fun onPosted(key: String, flags: Int): Boolean {
        val isNew = active.add(key)
        return isNew || (flags and NotifFlags.ONLY_ALERT_ONCE == 0)
    }

    @Synchronized
    fun onRemoved(key: String) {
        active.remove(key)
    }

    /** 监听器（重新）连接时，用当前通知栏内容初始化；这些通知以后的更新不算"新"。 */
    @Synchronized
    fun reset(currentKeys: Collection<String>) {
        active.clear()
        active.addAll(currentKeys)
    }
}

/**
 * status 合并节流（§4.2）：最多每 [minIntervalMs] 发一次，期间的多次变化合并为一条。
 * 调用方负责在返回的延迟后调用 [onTimerFired]。非线程安全，在会话线程里使用。
 */
class StatusThrottle(private val minIntervalMs: Long = Protocol.STATUS_MIN_INTERVAL_MS) {
    private var lastSentAt: Long = Long.MIN_VALUE / 2
    private var timerPending = false

    sealed class Decision {
        data object SendNow : Decision()
        data class Schedule(val delayMs: Long) : Decision()
        data object AlreadyScheduled : Decision()
    }

    fun onChange(nowMs: Long): Decision {
        if (timerPending) return Decision.AlreadyScheduled
        val wait = lastSentAt + minIntervalMs - nowMs
        return if (wait <= 0) {
            Decision.SendNow
        } else {
            timerPending = true
            Decision.Schedule(wait)
        }
    }

    fun onTimerFired() {
        timerPending = false
    }

    fun onSent(nowMs: Long) {
        lastSentAt = nowMs
    }
}

/**
 * 网络代际映射。参数是 TelephonyManager.NETWORK_TYPE_* 与
 * TelephonyDisplayInfo.OVERRIDE_NETWORK_TYPE_* 的数值（公开 API，数值固定）。
 */
object NetworkGeneration {
    // TelephonyDisplayInfo.OVERRIDE_NETWORK_TYPE_*
    private const val OVERRIDE_LTE_CA = 1
    private const val OVERRIDE_LTE_ADVANCED_PRO = 2
    private const val OVERRIDE_NR_NSA = 3
    private const val OVERRIDE_NR_NSA_MMWAVE = 4
    private const val OVERRIDE_NR_ADVANCED = 5

    fun fromOverride(overrideType: Int): String? = when (overrideType) {
        OVERRIDE_NR_NSA, OVERRIDE_NR_NSA_MMWAVE, OVERRIDE_NR_ADVANCED -> "5G"
        OVERRIDE_LTE_CA, OVERRIDE_LTE_ADVANCED_PRO -> "4G"
        else -> null
    }

    fun fromNetworkType(type: Int): String? = when (type) {
        20 /* NR */ -> "5G"
        13 /* LTE */, 19 /* LTE_CA */ -> "4G"
        3 /* UMTS */, 5 /* EVDO_0 */, 6 /* EVDO_A */, 8 /* HSDPA */, 9 /* HSUPA */,
        10 /* HSPA */, 12 /* EVDO_B */, 14 /* EHRPD */, 15 /* HSPAP */, 17 /* TD_SCDMA */ -> "3G"
        1 /* GPRS */, 2 /* EDGE */, 4 /* CDMA */, 7 /* 1xRTT */, 11 /* IDEN */, 16 /* GSM */ -> "2G"
        else -> null // UNKNOWN(0)、IWLAN(18) 等
    }

    /** 优先用显示覆盖类型（5G NSA 时底层类型是 LTE），否则用网络类型。 */
    fun resolve(overrideType: Int?, networkType: Int?): String? =
        overrideType?.let { fromOverride(it) } ?: networkType?.let { fromNetworkType(it) }
}
