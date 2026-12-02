# VivoPhone

Vivo Family 的手机端：一个 Android 伴侣应用，把 vivo 手机的电量、信号、网络和通知通过蓝牙同步到电脑上的 VivoPods。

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

## 代码结构

```
app/src/main/java/com/vivofamily/phone/
  protocol/   与 Android 无关的纯逻辑：消息编解码、行切分、通知过滤、alert 判定、status 节流、网络代际
  core/       进程内单例：设置（AppPrefs）、事件日志、服务与界面共享的状态（PhoneHub）
  service/    LinkService（前台服务，RFCOMM 服务端）、Session（单条连接）、NotifListener、StatusMonitor、开机自启
  ui/         Compose 界面：连接状态、授权清单、vivo 后台提示、通知开关、事件日志
app/src/test/ JVM 单元测试（protocol 包）
```

## 排查

- 界面底部的「事件日志」和 `adb logcat -s VivoFamily` 记录了监听、连接、握手和断开原因。
- 电脑日志：`%APPDATA%\VivoPodsDesktop\VivoPodsDesktop.log`，搜索 `Phone`。电脑端连接失败报 `10049` 说明手机上的服务没在监听（应用没运行或蓝牙关着）。
