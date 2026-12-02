package com.vivofamily.phone.service

import android.content.Context
import android.content.pm.PackageManager
import android.graphics.Bitmap
import android.util.Base64
import androidx.core.graphics.drawable.toBitmap
import com.vivofamily.phone.core.EventLog
import java.io.ByteArrayOutputStream
import java.util.concurrent.ConcurrentHashMap

/** 应用名与图标（64×64 PNG base64）缓存。 */
object AppInfoCache {
    private const val ICON_SIZE = 64

    private val labels = ConcurrentHashMap<String, String>()
    private val icons = object : LinkedHashMap<String, String>(32, 0.75f, true) {
        override fun removeEldestEntry(eldest: MutableMap.MutableEntry<String, String>?) = size > 64
    }
    private val iconFailures = ConcurrentHashMap.newKeySet<String>()

    fun label(context: Context, pkg: String): String = labels.getOrPut(pkg) {
        val pm = context.packageManager
        try {
            pm.getApplicationLabel(pm.getApplicationInfo(pkg, 0)).toString().ifBlank { pkg }
        } catch (e: PackageManager.NameNotFoundException) {
            pkg
        } catch (e: RuntimeException) {
            pkg
        }
    }

    /** 返回 base64（NO_WRAP）；取不到图标时返回 null。 */
    fun iconBase64(context: Context, pkg: String): String? {
        synchronized(icons) { icons[pkg]?.let { return it } }
        if (pkg in iconFailures) return null
        val encoded = try {
            val drawable = context.packageManager.getApplicationIcon(pkg)
            val bitmap = drawable.toBitmap(ICON_SIZE, ICON_SIZE, Bitmap.Config.ARGB_8888)
            val out = ByteArrayOutputStream()
            bitmap.compress(Bitmap.CompressFormat.PNG, 100, out)
            Base64.encodeToString(out.toByteArray(), Base64.NO_WRAP)
        } catch (e: Exception) {
            EventLog.add("读取图标失败 $pkg", e)
            iconFailures.add(pkg)
            return null
        }
        synchronized(icons) { icons[pkg] = encoded }
        return encoded
    }

    /** 应用安装/更新后清除缓存（简单起见，监听器重连时调用）。 */
    fun clear() {
        labels.clear()
        iconFailures.clear()
        synchronized(icons) { icons.clear() }
    }
}
