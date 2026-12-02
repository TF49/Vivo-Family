package com.vivofamily.phone.core

import android.util.Log
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

data class LogEntry(val time: Long, val message: String) {
    val timeText: String
        get() = SimpleDateFormat("HH:mm:ss", Locale.US).format(Date(time))
}

/** 应用内调试日志，保留最近 50 条，同时写 logcat（tag: VivoFamily）。 */
object EventLog {
    private const val MAX = 50
    private const val TAG = "VivoFamily"

    private val _entries = MutableStateFlow<List<LogEntry>>(emptyList())
    val entries: StateFlow<List<LogEntry>> = _entries.asStateFlow()

    fun add(message: String, error: Throwable? = null) {
        val text = if (error != null) "$message：${error.javaClass.simpleName} ${error.message.orEmpty()}" else message
        if (error != null) Log.w(TAG, message, error) else Log.i(TAG, message)
        val entry = LogEntry(System.currentTimeMillis(), text)
        _entries.update { (listOf(entry) + it).take(MAX) }
    }
}
