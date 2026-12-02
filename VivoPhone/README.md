# VivoPhone

Vivo Family 的手机端：一个 Android 伴侣应用，把 vivo 手机的电量、信号、网络、通知以及手表（vivo WATCH）的电量和心率通过蓝牙同步到电脑上的 VivoPods。

- 协议：[`docs/protocol.md`](docs/protocol.md)（v1，蓝牙 RFCOMM + NDJSON）
- 电脑端实现：`../VivoPods/Source/Core/Phone.{h,cpp}`、`PhoneProtocol.{h,cpp}`

## 构建

需要 JDK 17 和 Android SDK 35（路径写在 `Android/local.properties`）。

```powershell
cd Android
.\gradlew.bat assembleDebug testDebugUnitTest
```

APK 输出到 `Android/app/build/outputs/apk/debug/app-debug.apk`。

## 安装与首次设置

1. 电脑和手机先在系统蓝牙设置里完成配对。
2. 安装 APK：`adb install -r app-debug.apk`，或把 APK 拷到手机上直接安装。
3. 打开 Vivo Family，按「授权清单」逐项开启：
   - **蓝牙连接**（必需）
   - **通知使用权**（必需）。Android 13 及以上侧载的应用可能提示“受限制的设置”：先到 应用详情页 → 右上角 ⋮ → 允许受限制的设置，再回来开启。
   - **忽略电池优化**（强烈建议）
   - 通知权限、电话状态（可选，后者用来区分 5G/4G）
4. vivo / OriginOS 后台设置：
   - 设置 → 电池 → 后台耗电管理 → Vivo Family → 允许后台高耗电
   - 允许自启动
   - 在最近任务里锁定本应用
5. 电脑上：VivoPods 托盘右键 → 手机 → 选择这台手机（只配对了一台手机时会自动选上）。

连接成功后，手机常驻通知显示「已连接到 <电脑名>」，电脑托盘菜单顶部显示手机电量和网络。

## 手表

手机 App 读取手表（vivo WATCH GT2 等 BLE 手表）的标准电池服务（0x180F）和心率服务（0x180D），经协议 §4.8 的 `watch` 消息发给电脑。

- **前提**：手表已经用 vivo 健康连上这台手机（系统里能看到已配对的手表），并授予了「蓝牙连接」权限。不需要定位或扫描权限。
- **共用 vivo 健康的连接**：App 对手表调用 `connectGatt(autoConnect = true, TRANSPORT_LE)`，只是在同一条 BLE 链路上多挂一个 GATT 客户端；
  不取消配对、不抢连接，关闭时也只断开自己的客户端。手表离开后会自动等它回来，连接失败按 5 s 起翻倍、最长 60 s 重试。
- **选择手表**：已配对设备里名字含 “WATCH” 的只有一块时自动使用；有多块或一块都没有时，在「手表」卡片里选择（也可以显示全部已配对设备，或选「不使用手表」）。选择保存在设置里。
- **心率**只在有电脑连接时订阅，电脑断开后取消订阅，省手表电。电池电量连上后读一次并订阅变化。
- **GATT 表**：每次连上手表后，完整的服务 / 特征表（含属性 READ、WRITE、NOTIFY 等）写进「事件日志」，「手表」卡片里的「复制 GATT 表」可复制到剪贴板。
  手表没有标准电池或心率服务时，日志会写「手表没有标准电池服务（0x180F）」等，界面显示「无标准电池服务」。

## 代码结构

```
app/src/main/java/com/vivofamily/phone/
  protocol/   与 Android 无关的纯逻辑：消息编解码、行切分、通知过滤、alert 判定、status 节流、网络代际；
              WatchLogic.kt：心率 / 电量解析、手表选择、手表状态归约、GATT 表格式化、GATT 操作队列、重连退避
  core/       进程内单例：设置（AppPrefs）、事件日志、服务与界面共享的状态（PhoneHub，含手表状态）
  service/    LinkService（前台服务，RFCOMM 服务端）、Session（单条连接）、NotifListener、StatusMonitor、开机自启
  watch/      WatchLink：与 vivo 健康共用连接的手表 GATT 客户端（发现服务、读电量、按需订阅心率、退避重连）
  ui/         Compose 界面：连接状态、手表、授权清单、vivo 后台提示、通知开关、事件日志
app/src/test/ JVM 单元测试（protocol 包）
```

## 排查

- 界面底部的「事件日志」和 `adb logcat -s VivoFamily` 记录了监听、连接、握手和断开原因，以及手表的连接、GATT 表和订阅情况。
- 电脑日志：`%APPDATA%\VivoPodsDesktop\VivoPodsDesktop.log`，搜索 `Phone`。电脑端连接失败报 `10049` 说明手机上的服务没在监听（应用没运行或蓝牙关着）。
