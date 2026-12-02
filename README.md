# Vivo Family

让 Windows 电脑和 vivo 设备像苹果全家桶一样协同工作。

| 目录 | 内容 | 状态 |
|---|---|---|
| [`VivoPods/`](VivoPods) | Windows 端托盘程序 VivoPodsDesktop（Qt 6 / C++20），全家桶在电脑上的中枢：耳机弹窗、托盘面板、手机连接 | 可用 |
| [`VivoPhone/`](VivoPhone) | 手机端伴侣 App（Kotlin / Compose）和电脑 ↔ 手机协议 | 第一阶段可用 |
| [`VivoWatch/`](VivoWatch) | 手表接入的调研记录与分阶段计划（代码在手机端和电脑端里） | 阶段 1 开发中 |

## 已支持的设备

- 耳机：vivo TWS 5e。电量、充电状态、降噪模式切换和弹窗动画。
- 手机：vivo S19 Pro（Android 10 及以上的手机理论上都可用）。电脑上可以看到手机的电量、信号和网络，手机通知会转发到电脑。
- 手表：vivo WATCH GT2，经手机转发。连接状态、电量和心率（取决于手表是否开放标准服务，待真机验证）。

## 构建

- 电脑端：见 [`VivoPods/README.md`](VivoPods/README.md)。
- 手机端：见 [`VivoPhone/README.md`](VivoPhone/README.md)。

## 许可

VivoPods 基于 [AirPodsDesktop](https://github.com/SpriteOvO/AirPodsDesktop)（GPL-3.0）修改，沿用 GPL-3.0。
