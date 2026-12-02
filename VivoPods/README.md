<h1 align="center">
    <img src="/Source/Resource/Image/Device/TWS_5e.svg" alt="vivo TWS 5e" width="200">
    <br>
    VivoPodsDesktop
</h1>
<p align="center">A Windows companion for the vivo TWS 5e earbuds</p>
<p align="center">
    <a href="/LICENSE">
        <img src="https://img.shields.io/badge/license-GPLv3-yellow.svg"/>
    </a>
</p>
<p align="center">🌎 English | 🌏 <a href="/README-CN.md">简体中文</a> | 🌏 <a href="/README-TW.md">繁體中文</a></p>

VivoPodsDesktop is based on [AirPodsDesktop](https://github.com/SpriteOvO/AirPodsDesktop). It talks to
the earbuds over vivo's private control channel (classic Bluetooth RFCOMM) instead of Apple's BLE
advertisements. It is an unofficial project and not affiliated with vivo.

## ✨ Features

* 🔋 Left, right and case battery with charging state, in the popup, the tray and the taskbar.
* 🎧 Switch between noise cancelling, off and transparency from the popup or the tray menu.
* 👂 Automatic ear detection: media pauses when you take an earbud out and resumes when you put it back.
* 🪟 The popup shows up when the earbuds connect; light, dark or system theme.
* 🚀 Low audio latency mode.

## 💻 System requirements

Windows 10 1809 or later, or Windows 11, x64. Pair the earbuds in Windows Bluetooth settings first.
The phone may stay connected at the same time.

## 🛠️ Build and test

See the [build instructions](/Docs/Build.md) for the Windows environment, build commands and tests.

## 🤝 Contribute

When updating the project documentation, keep `README.md`, `README-CN.md` and `README-TW.md` in
sync: section order, features, commands, links and credits.

## 💎 Third-party dependencies

* [Qt 6.8.3](https://www.qt.io/download-qt-installer) ([LGPLv3 License](https://doc.qt.io/qt-6/lgpl.html))
* [spdlog](https://github.com/gabime/spdlog) ([MIT License](https://github.com/gabime/spdlog/blob/v1.x/LICENSE))
* [cxxopts](https://github.com/jarro2783/cxxopts) ([MIT License](https://github.com/jarro2783/cxxopts/blob/master/LICENSE))
* [SingleApplication](https://github.com/itay-grudev/SingleApplication) ([MIT License](https://github.com/itay-grudev/SingleApplication/blob/master/LICENSE))
* [pfr](https://github.com/boostorg/pfr) ([BSL-1.0 License](https://github.com/boostorg/pfr/blob/develop/LICENSE_1_0.txt))
* [magic_enum](https://github.com/Neargye/magic_enum) ([MIT License](https://github.com/Neargye/magic_enum/blob/master/LICENSE))
* [stacktrace](https://github.com/boostorg/stacktrace) ([BSL-1.0 License](https://www.boost.org/LICENSE_1_0.txt))
* [Inter](/Source/Resource/Font/Inter/LICENSE.txt) (SIL Open Font License 1.1)
* [Noto Sans TC](/Source/Resource/Font/NotoSansTC/LICENSE.txt) (SIL Open Font License 1.1)

## 🍺 Credits

* [AirPodsDesktop](https://github.com/SpriteOvO/AirPodsDesktop), the project this one is built on
* [TWS-Pods-PC](https://github.com/Zhaoyi-ya/TWS-Pods-PC), the vivo protocol notes
* [vivo-tws-watch-control](https://github.com/hdzw1155/vivo-tws-watch-control)
* [TwsController](https://github.com/qimlisky/TwsController)
