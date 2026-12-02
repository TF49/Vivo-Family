# Vivo Family 电脑 ↔ 手机协议（v1）

本文是 Windows 桌面端（`VivoPods`）与 Android 伴侣 App（`VivoPhone/Android`）之间的唯一约定。两端改协议时必须先改这里。

## 1. 传输

- **经典蓝牙 RFCOMM**，依赖 Windows 与手机已经完成系统配对（链路由蓝牙 SSP 认证并加密）。
- **手机是服务端**：`BluetoothAdapter.listenUsingRfcommWithServiceRecord("Vivo Family", UUID)`（secure 版本）。
- **电脑是客户端**：Winsock `AF_BTH`，`port = 0` 加下面的服务 UUID，由 Windows 通过 SDP 查找通道号（与耳机控制通道的连接方式一致）。
- 服务 UUID：**`7c3e9a52-4b1d-4f8e-9d6a-2e5b8c1f0a47`**
- 同一时间手机只服务一台电脑。新连接进来时，手机关闭旧连接、改用新连接。
- 以后的版本会在这条通道上协商"按需局域网通道"（大文件），v1 不实现。

## 2. 帧格式

- **NDJSON**：每条消息是一个 UTF-8 编码的 JSON 对象，以 `\n`（0x0A）结尾。JSON 内部不得出现未转义的换行（标准 JSON 编码器都会转义）。
- 单条消息最长 **256 KiB**（含结尾换行）。超长的行由接收方整行丢弃，并重新从下一个 `\n` 之后开始解析。
- 每条消息都有字符串字段 `t`（type）。**接收方必须忽略未知的 `t`，也必须忽略未知字段**，以便向前兼容。
- 解析失败的行直接丢弃，不断开连接。

## 3. 会话流程

```
电脑 (client)                               手机 (server)
   |---- RFCOMM connect ----------------------->|
   |---- hello ------------------------------->|
   |<--- hello --------------------------------|
   |<--- status -------------------------------|   握手后立即发送一次
   |<--- watch --------------------------------|   握手后立即发送一次（§4.8）
   |<--- notif.posted * N ----------------------|   当前仍挂在通知栏里的通知（快照）
   |                ...                         |
   |<--- status (变化时) -----------------------|
   |<--- notif.posted / notif.removed ---------|
   |---- ping (每 30 s) ---------------------->|
   |<--- pong ---------------------------------|
```

- 电脑连上后**先发** `hello`。手机收到 `hello` 之前不发送任何其它消息。
- 电脑在 **5 s** 内没收到手机的 `hello` 就断开并按退避重连。
- 电脑每 **30 s** 发一次 `ping`。**75 s** 内没收到手机发来的任何数据，视为连接已死，断开重连。
- 手机收到 `ping` 立刻回 `pong`。
- 电脑重连退避：5 s 起，每次翻倍，上限 60 s；握手成功后复位为 5 s。

## 4. 消息

### 4.1 `hello`（双向）

```json
{"t":"hello","v":1,"role":"pc","name":"DESKTOP-ABC","app":"VivoPods 0.8.0"}
{"t":"hello","v":1,"role":"phone","name":"涂夫的vivo S19 Pro","model":"V2415A","app":"VivoPhone 1.0","features":["status","notify"]}
```

| 字段 | 类型 | 说明 |
|---|---|---|
| `v` | int | 协议版本，当前为 1。主版本不同时，电脑端记日志并断开，不重试到下一次手机端更新前。 |
| `role` | string | `"pc"` 或 `"phone"` |
| `name` | string | 设备显示名（手机用蓝牙名） |
| `model` | string | 仅手机：`Build.MODEL` |
| `app` | string | 软件名与版本 |
| `features` | string[] | 仅手机：本端支持的功能，v1 为 `status`、`notify`、`watch`。`notify` 只在用户授予了通知使用权时出现；`watch` 表示手机会发送 §4.8 的 `watch` 消息。 |

### 4.2 `status`（手机 → 电脑）

握手后立即发送；之后任一字段变化时发送（同一秒内的多次变化合并为一条，最多每秒一条）；收到 `status.get` 时发送。**每次都发送完整状态**，不是增量。

```json
{"t":"status","battery":87,"charging":true,"signal":3,"network":"5G","carrier":"中国移动"}
```

| 字段 | 类型 | 说明 |
|---|---|---|
| `battery` | int 0–100 | 电量百分比 |
| `charging` | bool | 是否在充电（含已充满但仍接电源） |
| `signal` | int 0–4 或 `null` | 蜂窝信号格数（`SignalStrength.getLevel()`）；无 SIM、飞行模式或无权限时为 `null` |
| `network` | string 或 `null` | 蜂窝数据网络代际：`"5G"`、`"4G"`、`"3G"`、`"2G"`；未知或无权限时为 `null` |
| `carrier` | string 或 `null` | 运营商名称 |

### 4.3 `status.get`（电脑 → 手机）

```json
{"t":"status.get"}
```

手机回一条 `status`。

### 4.4 `notif.posted`（手机 → 电脑）

新通知或已有通知更新时发送。电脑端以 `key` 去重：同一 `key` 再次到来视为更新，**不再弹窗**（除非 `alert` 为 true）。

```json
{"t":"notif.posted","key":"0|com.tencent.mm|1234|null|10123","pkg":"com.tencent.mm","appName":"微信","title":"张三","text":"晚上一起吃饭吗？","time":1764583200000,"alert":true,"snapshot":false,"icon":"iVBORw0KGgo..."}
```

| 字段 | 类型 | 说明 |
|---|---|---|
| `key` | string | `StatusBarNotification.getKey()` |
| `pkg` | string | 包名 |
| `appName` | string | 应用显示名 |
| `title` | string | `EXTRA_TITLE`，可为空串 |
| `text` | string | 优先 `EXTRA_BIG_TEXT`，其次 `EXTRA_TEXT`；可为空串；最长 2000 字符，超出截断 |
| `time` | int64 | `postTime`，Unix 毫秒 |
| `alert` | bool | 这次是否应该提醒用户（新通知为 true；同 key 的静默更新，如 `FLAG_ONLY_ALERT_ONCE` 后的更新，为 false） |
| `snapshot` | bool | 握手后发送的"当前通知快照"为 true，电脑端只记录、不弹窗 |
| `icon` | string 或缺省 | 应用图标，**64×64 PNG 的 base64**（无换行）。同一 `pkg` 在一次连接中只在第一次发送，之后省略，电脑端按 `pkg` 缓存。 |

手机端**不发送**以下通知：
- 持续性通知（`FLAG_ONGOING_EVENT`、`FLAG_FOREGROUND_SERVICE`）
- 分组摘要（`FLAG_GROUP_SUMMARY`）
- 伴侣 App 自己的通知
- 用户在手机 App 里关闭了同步的应用
- `title` 与 `text` 都为空的通知

### 4.5 `notif.removed`（手机 → 电脑）

```json
{"t":"notif.removed","key":"0|com.tencent.mm|1234|null|10123"}
```

通知在手机上被清除或点开后发送。

### 4.6 `notif.dismiss`（电脑 → 手机）

```json
{"t":"notif.dismiss","key":"0|com.tencent.mm|1234|null|10123"}
```

手机调用 `cancelNotification(key)`。v1 电脑端暂不使用，但手机端需要实现。

### 4.7 `ping` / `pong`

```json
{"t":"ping"}
{"t":"pong"}
```

### 4.8 `watch`（手机 → 电脑）

手机所连手表（vivo WATCH GT2 等 BLE 手表）的状态。手机 App 借用系统里 vivo 健康已经建立的 BLE 连接，
以独立的 GATT 客户端读取手表的标准服务（电池 0x180F、心率 0x180D），不接管、不断开 vivo 健康的连接。

握手后立即发送一次；之后任一字段变化时发送（与 `status` 相同的节流：最多每秒一条）；收到 `watch.get` 时发送。
**每次都发送完整状态**。

```json
{"t":"watch","name":"vivo WATCH GT2","address":"A4:C1:38:12:34:56","connected":true,"battery":80,"hr":72,"hrTime":1764583200000}
{"t":"watch","name":null}
```

| 字段 | 类型 | 说明 |
|---|---|---|
| `name` | string 或 `null` | 手表蓝牙名。`null` 表示手机上没有选定手表，此时其余字段省略，电脑端隐藏手表 |
| `address` | string 或缺省 | 手表蓝牙地址，`XX:XX:XX:XX:XX:XX`（手机发大写；电脑端大小写都接受）。地址未知或旧版手机 App 时省略。电脑端记住它，在手机不持有手表时用来直连同一块手表 |
| `connected` | bool | 手机的 GATT 客户端当前是否连着手表 |
| `battery` | int 0–100 或 `null` | 手表电量（标准电池服务）。手表没有该服务、尚未读到或未连接时为 `null` |
| `hr` | int 或 `null` | 最近一次心率（次/分，标准心率服务）。从未收到或未连接时为 `null` |
| `hrTime` | int64 或 `null` | 手机收到 `hr` 的时间，Unix 毫秒（标准心率数据不带时间戳，以收到时间近似测量时间）。电脑端不显示超过 10 分钟的心率 |

- 手机只在**有电脑连接时**订阅心率通知，没有电脑时取消订阅，避免手表多耗电。
- 不支持本节的旧电脑会忽略未知的 `watch`；旧手机 App 不发送 `watch`，电脑端不显示手表。

### 4.9 `watch.get`（电脑 → 手机）

```json
{"t":"watch.get"}
```

手机回一条 `watch`。

## 5. 安全

- 只有与手机**已完成系统配对**的设备能连上 secure RFCOMM 服务，链路已加密，v1 不再额外加密。
- 手机 App 显示当前连接的电脑名称，可一键断开；开关"同步通知"关闭时不发送任何 `notif.*`。
