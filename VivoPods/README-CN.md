<h1 align="center">
    <img src="/Source/Resource/Image/Device/TWS_5e.svg" alt="vivo TWS 5e" width="200">
    <br>
    VivoPodsDesktop
</h1>
<p align="center">vivo TWS 5e 耳机的 Windows 桌面伴侣</p>
<p align="center">
    <a href="/LICENSE">
        <img src="https://img.shields.io/badge/license-GPLv3-yellow.svg"/>
    </a>
</p>
<p align="center">🌎 <a href="/README.md">English</a> | 🌏 简体中文 | 🌏 <a href="/README-TW.md">繁體中文</a></p>

VivoPodsDesktop 基于 [AirPodsDesktop](https://github.com/SpriteOvO/AirPodsDesktop) 改造，通过 vivo
的私有控制通道（经典蓝牙 RFCOMM）与耳机通信，不再使用 Apple 的 BLE 广播。本项目为非官方项目，与 vivo 无关。

## ✨ 特性

* 🔋 在弹窗、托盘和任务栏显示左耳、右耳与充电盒的电量和充电状态。
* 🎧 在弹窗或托盘菜单中切换降噪、关闭、通透。
* 👂 自动入耳检测：摘下耳机暂停播放，戴回后继续播放。
* 🪟 耳机连接时自动弹出窗口；支持浅色、深色或跟随系统主题。
* 🚀 低延迟音频模式。

## 💻 系统要求

Windows 10 1809 以上或 Windows 11，x64。请先在 Windows 蓝牙设置中配对耳机，手机可以同时保持连接。

## 🛠️ 构建与测试

Windows 环境要求、构建命令与测试方式请参阅[构建说明](/Docs/Build.md)。

## 🤝 贡献

更新项目文档时，请保持 `README.md`、`README-CN.md` 与 `README-TW.md` 的章节顺序、功能、命令、链接及致谢内容一致。

## 💎 第三方依赖项

* [Qt 6.8.3](https://www.qt.io/download-qt-installer) ([LGPLv3 License](https://doc.qt.io/qt-6/lgpl.html))
* [spdlog](https://github.com/gabime/spdlog) ([MIT License](https://github.com/gabime/spdlog/blob/v1.x/LICENSE))
* [cxxopts](https://github.com/jarro2783/cxxopts) ([MIT License](https://github.com/jarro2783/cxxopts/blob/master/LICENSE))
* [SingleApplication](https://github.com/itay-grudev/SingleApplication) ([MIT License](https://github.com/itay-grudev/SingleApplication/blob/master/LICENSE))
* [pfr](https://github.com/boostorg/pfr) ([BSL-1.0 License](https://github.com/boostorg/pfr/blob/develop/LICENSE_1_0.txt))
* [magic_enum](https://github.com/Neargye/magic_enum) ([MIT License](https://github.com/Neargye/magic_enum/blob/master/LICENSE))
* [stacktrace](https://github.com/boostorg/stacktrace) ([BSL-1.0 License](https://www.boost.org/LICENSE_1_0.txt))
* [Inter](/Source/Resource/Font/Inter/LICENSE.txt) (SIL Open Font License 1.1)
* [Noto Sans TC](/Source/Resource/Font/NotoSansTC/LICENSE.txt) (SIL Open Font License 1.1)

## 🍺 致谢

* [AirPodsDesktop](https://github.com/SpriteOvO/AirPodsDesktop)，本项目的基础
* [TWS-Pods-PC](https://github.com/Zhaoyi-ya/TWS-Pods-PC)，vivo 协议资料
* [vivo-tws-watch-control](https://github.com/hdzw1155/vivo-tws-watch-control)
* [TwsController](https://github.com/qimlisky/TwsController)
