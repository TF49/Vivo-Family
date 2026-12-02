package com.vivofamily.phone.ui

import android.Manifest
import android.content.ActivityNotFoundException
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
import android.os.PowerManager
import android.provider.Settings
import androidx.core.content.ContextCompat
import com.vivofamily.phone.core.EventLog
import com.vivofamily.phone.service.NotifListener

/** 运行所需的各项授权，界面每次回到前台时重新读取。 */
data class Checks(
    val bluetooth: Boolean,
    val postNotifications: Boolean,
    val notificationAccess: Boolean,
    val batteryUnrestricted: Boolean,
    val phoneState: Boolean,
) {
    companion object {
        fun read(context: Context): Checks {
            fun granted(permission: String) =
                ContextCompat.checkSelfPermission(context, permission) == PackageManager.PERMISSION_GRANTED

            val power = context.getSystemService(PowerManager::class.java)
            return Checks(
                bluetooth = Build.VERSION.SDK_INT < Build.VERSION_CODES.S || granted(Manifest.permission.BLUETOOTH_CONNECT),
                postNotifications = Build.VERSION.SDK_INT < Build.VERSION_CODES.TIRAMISU ||
                    granted(Manifest.permission.POST_NOTIFICATIONS),
                notificationAccess = NotifListener.isAccessGranted(context),
                batteryUnrestricted = power?.isIgnoringBatteryOptimizations(context.packageName) == true,
                phoneState = granted(Manifest.permission.READ_PHONE_STATE),
            )
        }
    }
}

/** 打开各种系统设置页；失败时依次退回到更通用的页面。 */
object SystemPages {

    fun notificationAccess(context: Context) {
        val detail = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            Intent(Settings.ACTION_NOTIFICATION_LISTENER_DETAIL_SETTINGS).putExtra(
                Settings.EXTRA_NOTIFICATION_LISTENER_COMPONENT_NAME,
                ComponentName(context, NotifListener::class.java).flattenToString(),
            )
        } else {
            null
        }
        open(context, listOfNotNull(detail, Intent(Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS)))
    }

    fun batteryOptimization(context: Context) {
        open(
            context,
            listOf(
                Intent(Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS, packageUri(context)),
                Intent(Settings.ACTION_IGNORE_BATTERY_OPTIMIZATION_SETTINGS),
            ),
        )
    }

    /** vivo / iQOO 的自启动与后台管理页（各版本系统位置不同，挨个尝试）。 */
    fun vivoBackground(context: Context) {
        open(
            context,
            listOf(
                component("com.vivo.permissionmanager", "com.vivo.permissionmanager.activity.BgStartUpManagerActivity"),
                component("com.iqoo.secure", "com.iqoo.secure.ui.phoneoptimize.BgStartUpManager"),
                component("com.iqoo.secure", "com.iqoo.secure.ui.phoneoptimize.AddWhiteListActivity"),
                appDetails(context),
            ),
        )
    }

    fun appDetails(context: Context): Intent =
        Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, packageUri(context))

    fun openAppDetails(context: Context) = open(context, listOf(appDetails(context)))

    private fun component(pkg: String, cls: String) = Intent().setComponent(ComponentName(pkg, cls))

    private fun packageUri(context: Context) = Uri.parse("package:${context.packageName}")

    private fun open(context: Context, candidates: List<Intent>) {
        for (intent in candidates) {
            try {
                context.startActivity(intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
                return
            } catch (_: ActivityNotFoundException) {
            } catch (_: SecurityException) {
            }
        }
        EventLog.add("无法打开系统设置页")
    }
}
