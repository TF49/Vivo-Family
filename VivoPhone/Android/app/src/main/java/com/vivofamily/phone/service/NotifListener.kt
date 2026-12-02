package com.vivofamily.phone.service

import android.app.Notification
import android.content.ComponentName
import android.content.Context
import android.service.notification.NotificationListenerService
import android.service.notification.StatusBarNotification
import androidx.core.app.NotificationManagerCompat
import com.vivofamily.phone.core.AppPrefs
import com.vivofamily.phone.core.EventLog
import com.vivofamily.phone.core.NotifEvent
import com.vivofamily.phone.core.PhoneHub
import com.vivofamily.phone.protocol.AlertTracker
import com.vivofamily.phone.protocol.FilterResult
import com.vivofamily.phone.protocol.NotifInfo
import com.vivofamily.phone.protocol.NotificationFilter
import com.vivofamily.phone.protocol.pickText

/**
 * 通知使用权服务。与 [LinkService] 同进程，通过 [PhoneHub] 把事件交给当前连接会话。
 */
class NotifListener : NotificationListenerService() {

    override fun onCreate() {
        super.onCreate()
        AppPrefs.init(this)
    }

    override fun onListenerConnected() {
        instance = this
        AppInfoCache.clear()
        val keys = safeActive().map { it.key }
        alertTracker.reset(keys)
        PhoneHub.setListenerConnected(true)
        EventLog.add("通知监听已连接（当前 ${keys.size} 条通知）")
    }

    override fun onListenerDisconnected() {
        if (instance === this) instance = null
        PhoneHub.setListenerConnected(false)
        EventLog.add("通知监听已断开，请求系统重新绑定")
        requestRebind(ComponentName(this, NotifListener::class.java))
    }

    override fun onDestroy() {
        if (instance === this) instance = null
        PhoneHub.setListenerConnected(false)
        super.onDestroy()
    }

    override fun onNotificationPosted(sbn: StatusBarNotification) {
        val info = toInfo(sbn)
        val alert = alertTracker.onPosted(info.key, info.flags)
        // 记录"发过通知的应用"（不考虑按应用开关，否则关掉后就不在列表里了）。
        if (NotificationFilter.evaluate(info, packageName, emptySet()) == FilterResult.SEND &&
            AppPrefs.seenApps.value.none { it.pkg == info.pkg }
        ) {
            AppPrefs.recordSeenApp(info.pkg, AppInfoCache.label(this, info.pkg))
        }
        PhoneHub.publish(NotifEvent.Posted(info, alert))
    }

    override fun onNotificationRemoved(sbn: StatusBarNotification) {
        alertTracker.onRemoved(sbn.key)
        PhoneHub.publish(NotifEvent.Removed(sbn.key))
    }

    private fun safeActive(): List<StatusBarNotification> = try {
        activeNotifications?.toList().orEmpty()
    } catch (e: Exception) {
        EventLog.add("读取当前通知失败", e)
        emptyList()
    }

    companion object {
        @Volatile
        private var instance: NotifListener? = null

        private val alertTracker = AlertTracker()

        fun isAccessGranted(context: Context): Boolean =
            NotificationManagerCompat.getEnabledListenerPackages(context).contains(context.packageName)

        /** vivo 等系统有时会解绑监听器；已授权但没连上时请求重新绑定。 */
        fun requestRebindIfNeeded(context: Context) {
            if (instance == null && isAccessGranted(context)) {
                try {
                    requestRebind(ComponentName(context, NotifListener::class.java))
                } catch (e: Exception) {
                    EventLog.add("请求重新绑定通知监听失败", e)
                }
            }
        }

        /** 当前挂在通知栏里的通知（按时间先后）；监听器未连接时为空。 */
        fun snapshot(): List<NotifInfo> {
            val l = instance ?: return emptyList()
            return l.safeActive().map { toInfo(it) }.sortedBy { it.postTime }
        }

        fun dismiss(key: String): Boolean {
            val l = instance ?: return false
            return try {
                l.cancelNotification(key)
                true
            } catch (e: Exception) {
                EventLog.add("清除通知失败", e)
                false
            }
        }

        fun toInfo(sbn: StatusBarNotification): NotifInfo {
            val extras = sbn.notification.extras
            val title = extras?.getCharSequence(Notification.EXTRA_TITLE)?.toString().orEmpty()
            val text = pickText(
                extras?.getCharSequence(Notification.EXTRA_BIG_TEXT),
                extras?.getCharSequence(Notification.EXTRA_TEXT),
            )
            return NotifInfo(
                key = sbn.key,
                pkg = sbn.packageName,
                flags = sbn.notification.flags,
                title = title,
                text = text,
                postTime = sbn.postTime,
            )
        }
    }
}
