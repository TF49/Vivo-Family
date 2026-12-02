package com.vivofamily.phone.core

import com.vivofamily.phone.protocol.NotifInfo
import com.vivofamily.phone.protocol.WatchCandidate
import com.vivofamily.phone.protocol.WatchChoice
import com.vivofamily.phone.protocol.WatchStatus
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update

/** 连接服务的状态（界面与常驻通知共用）。 */
sealed class LinkState {
    data object Stopped : LinkState()
    data object NoPermission : LinkState()
    data object BluetoothOff : LinkState()
    data object Paused : LinkState()
    data object Listening : LinkState()
    data class Connected(val pcName: String) : LinkState()
    data class Error(val message: String) : LinkState()
}

/** 通知监听器 → 连接会话 的事件。 */
sealed class NotifEvent {
    data class Posted(val info: NotifInfo, val alert: Boolean) : NotifEvent()
    data class Removed(val key: String) : NotifEvent()
}

/** 手表的界面信息（协议里的 [WatchStatus] 之外，只给界面用的部分）。 */
data class WatchDetail(
    /** 选择结果；null 表示还没评估（服务没运行、蓝牙关着或没有权限）。 */
    val choice: WatchChoice? = null,
    /** 已知设备（已配对 + 当前已有 GATT 连接），供选择器使用。 */
    val devices: List<WatchCandidate> = emptyList(),
    /** 当前使用的手表地址。 */
    val address: String? = null,
    /** 无法连接手表的原因（蓝牙关闭、缺少权限）；null 表示没有问题。 */
    val problem: String? = null,
    /** 发现服务后的 GATT 表文本；尚未发现为 null。 */
    val gattTable: String? = null,
    /** 是否有标准电池服务；尚未发现服务为 null。 */
    val hasBattery: Boolean? = null,
    /** 是否有标准心率服务；尚未发现服务为 null。 */
    val hasHeartRate: Boolean? = null,
    /** 当前是否订阅了心率通知（只在电脑连接时订阅）。 */
    val hrSubscribed: Boolean = false,
)

/**
 * 进程内的中转站：NotificationListenerService 与 RFCOMM 前台服务在同一进程，
 * 通过这里传递事件与状态，不走 Binder。
 */
object PhoneHub {
    private val _linkState = MutableStateFlow<LinkState>(LinkState.Stopped)
    val linkState: StateFlow<LinkState> = _linkState.asStateFlow()

    /** 通知监听器当前是否已连接（系统已绑定）。 */
    private val _listenerConnected = MutableStateFlow(false)
    val listenerConnected: StateFlow<Boolean> = _listenerConnected.asStateFlow()

    /** 手表状态（协议 §4.8），由 WatchLink 更新，会话发给电脑。 */
    private val _watchStatus = MutableStateFlow(WatchStatus.NONE)
    val watchStatus: StateFlow<WatchStatus> = _watchStatus.asStateFlow()

    private val _watchDetail = MutableStateFlow(WatchDetail())
    val watchDetail: StateFlow<WatchDetail> = _watchDetail.asStateFlow()

    /** 当前会话注册的通知事件接收者；没有连接电脑时为 null，事件直接丢弃。 */
    @Volatile
    var notifSink: ((NotifEvent) -> Unit)? = null

    fun setLinkState(state: LinkState) {
        _linkState.value = state
    }

    fun setListenerConnected(connected: Boolean) {
        _listenerConnected.value = connected
    }

    fun setWatchStatus(status: WatchStatus) {
        _watchStatus.value = status
    }

    fun updateWatchDetail(transform: (WatchDetail) -> WatchDetail) {
        _watchDetail.update(transform)
    }

    fun publish(event: NotifEvent) {
        notifSink?.invoke(event)
    }
}
