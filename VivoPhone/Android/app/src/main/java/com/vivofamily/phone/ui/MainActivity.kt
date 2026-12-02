package com.vivofamily.phone.ui

import android.Manifest
import android.content.ClipData
import android.content.ClipboardManager
import android.os.Build
import android.os.Bundle
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.clickable
import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.dynamicDarkColorScheme
import androidx.compose.material3.dynamicLightColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.vivofamily.phone.core.AppPrefs
import com.vivofamily.phone.core.EventLog
import com.vivofamily.phone.core.LinkState
import com.vivofamily.phone.core.PhoneHub
import com.vivofamily.phone.core.WatchDetail
import com.vivofamily.phone.protocol.WatchCandidate
import com.vivofamily.phone.protocol.WatchChoice
import com.vivofamily.phone.protocol.WatchSelection
import com.vivofamily.phone.protocol.WatchStatus
import com.vivofamily.phone.protocol.relativeTimeText
import com.vivofamily.phone.service.LinkService
import kotlinx.coroutines.delay

class MainActivity : ComponentActivity() {

    private val checks = mutableStateOf<Checks?>(null)

    override fun onCreate(savedInstanceState: Bundle?) {
        enableEdgeToEdge()
        super.onCreate(savedInstanceState)
        AppPrefs.init(this)
        LinkService.start(this)

        setContent {
            AppTheme {
                val current = checks.value ?: Checks.read(this)
                MainScreen(current, onChecksMayHaveChanged = ::recheck)
            }
        }
    }

    override fun onResume() {
        super.onResume()
        recheck()
    }

    /** 从设置页回来或授权之后：刷新清单，并让服务按新权限重新尝试。 */
    private fun recheck() {
        val next = Checks.read(this)
        if (next != checks.value) {
            checks.value = next
            LinkService.start(this, LinkService.ACTION_REFRESH)
        }
    }
}

@Composable
private fun AppTheme(content: @Composable () -> Unit) {
    val dark = isSystemInDarkTheme()
    val context = LocalContext.current
    val colors = when {
        Build.VERSION.SDK_INT >= Build.VERSION_CODES.S ->
            if (dark) dynamicDarkColorScheme(context) else dynamicLightColorScheme(context)
        dark -> darkColorScheme(primary = Color(0xFF7FB0FF))
        else -> lightColorScheme(primary = Color(0xFF1F6FEB))
    }
    MaterialTheme(colorScheme = colors, content = content)
}

@Composable
private fun MainScreen(checks: Checks, onChecksMayHaveChanged: () -> Unit) {
    val context = LocalContext.current
    val linkState by PhoneHub.linkState.collectAsState()
    val listenerConnected by PhoneHub.listenerConnected.collectAsState()
    val syncEnabled by AppPrefs.syncEnabled.collectAsState()
    val disabled by AppPrefs.disabledPackages.collectAsState()
    val seenApps by AppPrefs.seenApps.collectAsState()
    val log by EventLog.entries.collectAsState()
    val watch by PhoneHub.watchStatus.collectAsState()
    val watchDetail by PhoneHub.watchDetail.collectAsState()
    val savedWatch by AppPrefs.watchAddress.collectAsState()

    val permissionLauncher = rememberLauncherForActivityResult(
        ActivityResultContracts.RequestMultiplePermissions(),
    ) { result ->
        if (result.values.any { !it }) {
            // 被拒绝过一次以后系统不再弹窗，只能去应用详情页手动打开。
            EventLog.add("有权限未授予，可在应用详情页手动开启")
        }
        onChecksMayHaveChanged()
    }

    Scaffold { padding ->
        LazyColumn(
            modifier = Modifier.fillMaxSize(),
            contentPadding = PaddingValues(
                start = 16.dp,
                end = 16.dp,
                top = padding.calculateTopPadding() + 16.dp,
                bottom = padding.calculateBottomPadding() + 24.dp,
            ),
            verticalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            item {
                Text("Vivo Family", style = MaterialTheme.typography.headlineMedium, fontWeight = FontWeight.SemiBold)
                Text(
                    "把手机的电量、信号、通知和手表状态同步到电脑上的 VivoPods。",
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }

            item { StatusCard(linkState) }

            item { WatchCard(watch, watchDetail, savedWatch) }

            item {
                Section("授权清单") {
                    CheckRow(
                        title = "蓝牙连接",
                        detail = "让电脑通过蓝牙连上本机（必需）",
                        ok = checks.bluetooth,
                    ) {
                        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                            permissionLauncher.launch(arrayOf(Manifest.permission.BLUETOOTH_CONNECT))
                        }
                    }
                    CheckRow(
                        title = "通知使用权",
                        detail = if (checks.notificationAccess && !listenerConnected) {
                            "已授权，但系统还没启动监听；可关掉再打开一次"
                        } else {
                            "读取通知并转发到电脑（必需）。若提示“受限制的设置”，先在应用详情页右上角菜单里允许"
                        },
                        ok = checks.notificationAccess,
                    ) { SystemPages.notificationAccess(context) }
                    CheckRow(
                        title = "忽略电池优化",
                        detail = "防止系统在后台断开连接（强烈建议）",
                        ok = checks.batteryUnrestricted,
                    ) { SystemPages.batteryOptimization(context) }
                    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                        CheckRow(
                            title = "通知权限",
                            detail = "显示“已连接到电脑”的常驻通知",
                            ok = checks.postNotifications,
                        ) { permissionLauncher.launch(arrayOf(Manifest.permission.POST_NOTIFICATIONS)) }
                    }
                    CheckRow(
                        title = "电话状态（可选）",
                        detail = "读取 5G/4G 网络类型；不给也能用",
                        ok = checks.phoneState,
                    ) { permissionLauncher.launch(arrayOf(Manifest.permission.READ_PHONE_STATE)) }
                    TextButton(onClick = { SystemPages.openAppDetails(context) }) { Text("打开应用详情页") }
                }
            }

            item {
                Section("vivo 后台设置") {
                    Text(
                        "OriginOS 会清理后台应用。为了一直保持连接，请：\n" +
                            "1. 设置 → 电池 → 后台耗电管理 → Vivo Family → 允许后台高耗电\n" +
                            "2. 允许自启动（i 管家 → 应用管理 → 权限管理 → 自启动）\n" +
                            "3. 在最近任务里下拉本应用卡片将其锁定",
                        style = MaterialTheme.typography.bodyMedium,
                    )
                    Spacer(Modifier.padding(top = 4.dp))
                    OutlinedButton(onClick = { SystemPages.vivoBackground(context) }) { Text("打开自启动 / 后台管理") }
                }
            }

            item {
                Section("通知同步") {
                    SwitchRow(
                        title = "同步通知到电脑",
                        detail = "关闭后电脑不再收到新通知",
                        checked = syncEnabled,
                        onChange = AppPrefs::setSyncEnabled,
                    )
                    if (seenApps.isNotEmpty()) {
                        HorizontalDivider(Modifier.padding(vertical = 4.dp))
                        Text(
                            "按应用开关（发过通知的应用会出现在这里）",
                            style = MaterialTheme.typography.labelLarge,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                    }
                }
            }

            items(seenApps, key = { it.pkg }) { app ->
                Card(colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surfaceContainerLow)) {
                    SwitchRow(
                        title = app.name,
                        detail = app.pkg,
                        checked = syncEnabled && app.pkg !in disabled,
                        enabled = syncEnabled,
                        onChange = { AppPrefs.setAppEnabled(app.pkg, it) },
                        modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp),
                    )
                }
            }

            item {
                Text(
                    "事件日志",
                    style = MaterialTheme.typography.titleMedium,
                    modifier = Modifier.padding(top = 8.dp),
                )
            }
            if (log.isEmpty()) {
                item { Text("暂无", color = MaterialTheme.colorScheme.onSurfaceVariant) }
            }
            items(log) { entry ->
                Row {
                    Text(
                        entry.timeText,
                        fontFamily = FontFamily.Monospace,
                        fontSize = 12.sp,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                    Spacer(Modifier.width(8.dp))
                    Text(entry.message, fontSize = 13.sp)
                }
            }
        }
    }
}

@Composable
private fun StatusCard(state: LinkState) {
    val context = LocalContext.current
    val (title, detail) = when (state) {
        is LinkState.Connected -> "已连接到 ${state.pcName}" to "电量、信号和通知正在同步到电脑"
        LinkState.Listening -> "等待电脑连接" to "在电脑的 VivoPods 托盘菜单 → 手机 里选择本机；电脑需先与手机完成蓝牙配对"
        LinkState.Paused -> "已断开电脑" to "电脑暂时无法连接本机，点“恢复”重新开始"
        LinkState.BluetoothOff -> "蓝牙已关闭" to "打开蓝牙后会自动等待电脑连接"
        LinkState.NoPermission -> "缺少蓝牙权限" to "请在下方授权清单里允许“蓝牙连接”"
        LinkState.Stopped -> "服务未运行" to "正在启动…"
        is LinkState.Error -> "出错了" to state.message
    }
    val connected = state is LinkState.Connected
    Card(
        colors = CardDefaults.cardColors(
            containerColor = if (connected) MaterialTheme.colorScheme.primaryContainer else MaterialTheme.colorScheme.surfaceContainerHigh,
        ),
    ) {
        Column(Modifier.fillMaxWidth().padding(16.dp)) {
            Text(title, style = MaterialTheme.typography.titleLarge, fontWeight = FontWeight.SemiBold)
            Text(detail, style = MaterialTheme.typography.bodyMedium, modifier = Modifier.padding(top = 4.dp))
            Row(Modifier.padding(top = 12.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                when (state) {
                    LinkState.Paused -> Button(onClick = { LinkService.start(context, LinkService.ACTION_RESUME) }) {
                        Text("恢复")
                    }
                    is LinkState.Connected, LinkState.Listening -> OutlinedButton(
                        onClick = { LinkService.start(context, LinkService.ACTION_DISCONNECT) },
                    ) { Text(if (connected) "断开电脑" else "暂停") }
                    else -> OutlinedButton(onClick = { LinkService.start(context, LinkService.ACTION_REFRESH) }) {
                        Text("重试")
                    }
                }
            }
        }
    }
}

@Composable
private fun WatchCard(status: WatchStatus, detail: WatchDetail, savedAddress: String?) {
    val context = LocalContext.current
    var picking by remember { mutableStateOf(false) }
    var showAll by remember { mutableStateOf(false) }
    val now by produceState(System.currentTimeMillis()) {
        while (true) {
            delay(1_000)
            value = System.currentTimeMillis()
        }
    }
    val choice = detail.choice
    val needsPick = choice is WatchChoice.NeedsPick
    val name = status.name

    Section("手表") {
        when {
            detail.problem != null -> Text("${detail.problem}，暂时无法连接手表", style = MaterialTheme.typography.bodyMedium)
            name != null -> {
                Text(name, style = MaterialTheme.typography.bodyLarge, fontWeight = FontWeight.SemiBold)
                Text(
                    if (status.connected) "已连接（与 vivo 健康共用蓝牙连接）" else "未连接（手表在附近并连着 vivo 健康时会自动连上）",
                    style = MaterialTheme.typography.bodySmall,
                    color = if (status.connected) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
            choice == WatchChoice.Disabled -> Text("未使用手表", style = MaterialTheme.typography.bodyMedium)
            choice is WatchChoice.NeedsPick && choice.candidates.isEmpty() -> Text(
                "没有找到名字含 WATCH 的已配对设备。请先用 vivo 健康连接手表，或显示全部设备后手动选择。",
                style = MaterialTheme.typography.bodyMedium,
            )
            choice is WatchChoice.NeedsPick -> Text(
                "找到 ${choice.candidates.size} 块手表，请选择要使用的一块",
                style = MaterialTheme.typography.bodyMedium,
            )
            else -> Text("正在读取已配对设备…", style = MaterialTheme.typography.bodyMedium)
        }

        if (name != null && detail.problem == null) {
            val battery = when {
                status.battery != null -> "${status.battery}%"
                detail.hasBattery == false -> "无标准电池服务"
                else -> "未知"
            }
            val hrTime = status.hrTime
            val hr = when {
                status.hr != null && hrTime != null -> "${status.hr} 次/分 · ${relativeTimeText(now, hrTime)}"
                detail.hasHeartRate == false -> "无标准心率服务"
                !status.connected || detail.hasHeartRate == null -> "未知"
                !detail.hrSubscribed -> "电脑连接后开始订阅"
                else -> "等待手表发送数据"
            }
            InfoRow("电量", battery)
            InfoRow("心率", hr)
        }

        Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
            if (!needsPick) {
                TextButton(onClick = { picking = !picking }) {
                    Text(if (picking) "收起" else if (name != null) "更换手表" else "选择手表")
                }
            }
            OutlinedButton(
                enabled = detail.gattTable != null,
                onClick = {
                    val text = detail.gattTable ?: return@OutlinedButton
                    context.getSystemService(ClipboardManager::class.java)
                        ?.setPrimaryClip(ClipData.newPlainText("GATT 表", text))
                    // Android 13 起系统自己会提示已复制。
                    if (Build.VERSION.SDK_INT < Build.VERSION_CODES.TIRAMISU) {
                        Toast.makeText(context, "已复制 GATT 表", Toast.LENGTH_SHORT).show()
                    }
                },
            ) { Text("复制 GATT 表") }
        }

        if (picking || needsPick) {
            HorizontalDivider(Modifier.padding(vertical = 4.dp))
            val list: List<WatchCandidate> = if (showAll) detail.devices else WatchSelection.candidates(detail.devices)
            for (d in list) {
                PickRow(d.label, d.address, selected = savedAddress.equals(d.address, ignoreCase = true)) {
                    AppPrefs.setWatchAddress(d.address)
                    picking = false
                }
            }
            if (list.isEmpty()) {
                Text(
                    if (showAll) "没有已配对的蓝牙设备" else "没有名字含 WATCH 的设备",
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
            PickRow("自动选择", "只有一块手表时自动使用它", selected = savedAddress == null) {
                AppPrefs.setWatchAddress(null)
                picking = false
            }
            PickRow("不使用手表", "电脑上不显示手表", selected = savedAddress == WatchSelection.NO_WATCH) {
                AppPrefs.setWatchAddress(WatchSelection.NO_WATCH)
                picking = false
            }
            TextButton(onClick = { showAll = !showAll }) {
                Text(if (showAll) "只显示手表" else "显示全部已配对设备")
            }
        }
    }
}

@Composable
private fun InfoRow(label: String, value: String) {
    Row(Modifier.fillMaxWidth()) {
        Text(label, style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
        Spacer(Modifier.weight(1f))
        Text(value, style = MaterialTheme.typography.bodyMedium)
    }
}

@Composable
private fun PickRow(title: String, detail: String, selected: Boolean, onClick: () -> Unit) {
    Row(
        Modifier.fillMaxWidth().clickable(onClick = onClick).padding(vertical = 2.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        RadioButton(selected = selected, onClick = onClick)
        Column(Modifier.weight(1f)) {
            Text(title, style = MaterialTheme.typography.bodyLarge)
            Text(detail, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
    }
}

@Composable
private fun Section(title: String, content: @Composable () -> Unit) {
    Card(colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surfaceContainerLow)) {
        Column(Modifier.fillMaxWidth().padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Text(title, style = MaterialTheme.typography.titleMedium)
            content()
        }
    }
}

@Composable
private fun CheckRow(title: String, detail: String, ok: Boolean, onFix: () -> Unit) {
    Row(verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f)) {
            Text(
                (if (ok) "✓ " else "✗ ") + title,
                style = MaterialTheme.typography.bodyLarge,
                color = if (ok) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.error,
            )
            Text(detail, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
        if (!ok) {
            Spacer(Modifier.width(8.dp))
            Button(onClick = onFix) { Text("去开启") }
        }
    }
}

@Composable
private fun SwitchRow(
    title: String,
    detail: String,
    checked: Boolean,
    onChange: (Boolean) -> Unit,
    modifier: Modifier = Modifier,
    enabled: Boolean = true,
) {
    Row(modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f)) {
            Text(title, style = MaterialTheme.typography.bodyLarge)
            Text(detail, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
        Switch(checked = checked, onCheckedChange = onChange, enabled = enabled)
    }
}
