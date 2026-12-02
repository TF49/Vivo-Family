package com.vivofamily.phone.service

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import com.vivofamily.phone.core.EventLog

/** 开机 / 应用更新后自动启动前台服务。 */
class BootReceiver : BroadcastReceiver() {
    override fun onReceive(context: Context, intent: Intent) {
        when (intent.action) {
            Intent.ACTION_BOOT_COMPLETED,
            Intent.ACTION_MY_PACKAGE_REPLACED,
            "android.intent.action.QUICKBOOT_POWERON",
            -> {
                EventLog.add("收到 ${intent.action}，启动服务")
                LinkService.start(context)
            }
        }
    }
}
