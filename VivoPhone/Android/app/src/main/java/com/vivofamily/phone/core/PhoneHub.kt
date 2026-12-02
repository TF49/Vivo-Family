package com.vivofamily.phone.core

import com.vivofamily.phone.protocol.NotifInfo
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow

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

    /** 当前会话注册的通知事件接收者；没有连接电脑时为 null，事件直接丢弃。 */
    @Volatile
    var notifSink: ((NotifEvent) -> Unit)? = null

    fun setLinkState(state: LinkState) {
        _linkState.value = state
    }

    fun setListenerConnected(connected: Boolean) {
        _listenerConnected.value = connected
    }

    fun publish(event: NotifEvent) {
        notifSink?.invoke(event)
    }
}
