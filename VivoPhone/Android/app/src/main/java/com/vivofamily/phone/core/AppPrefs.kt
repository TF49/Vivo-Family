package com.vivofamily.phone.core

import android.content.Context
import android.content.SharedPreferences
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import org.json.JSONObject

/** 已经发过通知的应用（用于界面里的按应用开关列表）。 */
data class SeenApp(val pkg: String, val name: String)

/**
 * 用户设置（SharedPreferences），进程内单例。读取走内存缓存，可在任意线程调用。
 */
object AppPrefs {
    private const val FILE = "settings"
    private const val KEY_SYNC = "sync_notifications"
    private const val KEY_DISABLED = "disabled_packages"
    private const val KEY_SEEN = "seen_apps_json"
    private const val KEY_WATCH = "watch_address"

    private lateinit var sp: SharedPreferences

    private val _syncEnabled = MutableStateFlow(true)
    val syncEnabled: StateFlow<Boolean> = _syncEnabled.asStateFlow()

    private val _disabled = MutableStateFlow<Set<String>>(emptySet())
    val disabledPackages: StateFlow<Set<String>> = _disabled.asStateFlow()

    private val _seen = MutableStateFlow<List<SeenApp>>(emptyList())
    val seenApps: StateFlow<List<SeenApp>> = _seen.asStateFlow()

    /**
     * 选定的手表地址：null 表示没选过（只有一个候选时自动使用），
     * [com.vivofamily.phone.protocol.WatchSelection.NO_WATCH] 表示不使用手表。
     */
    private val _watchAddress = MutableStateFlow<String?>(null)
    val watchAddress: StateFlow<String?> = _watchAddress.asStateFlow()

    /** 主开关变化监听（会话用来在重新打开时补发快照）。 */
    @Volatile
    var onSyncToggled: ((Boolean) -> Unit)? = null

    @Synchronized
    fun init(context: Context) {
        if (::sp.isInitialized) return
        sp = context.applicationContext.getSharedPreferences(FILE, Context.MODE_PRIVATE)
        _syncEnabled.value = sp.getBoolean(KEY_SYNC, true)
        _disabled.value = sp.getStringSet(KEY_DISABLED, emptySet())!!.toSet()
        _seen.value = parseSeen(sp.getString(KEY_SEEN, null))
        _watchAddress.value = sp.getString(KEY_WATCH, null)
    }

    fun setSyncEnabled(enabled: Boolean) {
        if (_syncEnabled.value == enabled) return
        _syncEnabled.value = enabled
        sp.edit().putBoolean(KEY_SYNC, enabled).apply()
        onSyncToggled?.invoke(enabled)
    }

    fun setWatchAddress(address: String?) {
        if (_watchAddress.value == address) return
        _watchAddress.value = address
        sp.edit().apply { if (address == null) remove(KEY_WATCH) else putString(KEY_WATCH, address) }.apply()
    }

    @Synchronized
    fun setAppEnabled(pkg: String, enabled: Boolean) {
        val next = if (enabled) _disabled.value - pkg else _disabled.value + pkg
        _disabled.value = next
        sp.edit().putStringSet(KEY_DISABLED, HashSet(next)).apply()
    }

    @Synchronized
    fun recordSeenApp(pkg: String, name: String) {
        val current = _seen.value
        val existing = current.firstOrNull { it.pkg == pkg }
        if (existing != null && existing.name == name) return
        val next = (current.filter { it.pkg != pkg } + SeenApp(pkg, name)).sortedBy { it.name.lowercase() }
        _seen.value = next
        val json = JSONObject()
        next.forEach { json.put(it.pkg, it.name) }
        sp.edit().putString(KEY_SEEN, json.toString()).apply()
    }

    private fun parseSeen(raw: String?): List<SeenApp> {
        if (raw.isNullOrEmpty()) return emptyList()
        return try {
            val o = JSONObject(raw)
            o.keys().asSequence().map { SeenApp(it, o.optString(it, it)) }.sortedBy { it.name.lowercase() }.toList()
        } catch (e: Exception) {
            emptyList()
        }
    }
}
