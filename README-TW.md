<h1 align="center">
    <img src="/Source/Resource/Image/Device/TWS_5e.svg" alt="vivo TWS 5e" width="200">
    <br>
    VivoPodsDesktop
</h1>
<p align="center">vivo TWS 5e 耳機的 Windows 桌面夥伴</p>
<p align="center">
    <a href="/LICENSE">
        <img src="https://img.shields.io/badge/license-GPLv3-yellow.svg"/>
    </a>
</p>
<p align="center">🌎 <a href="/README.md">English</a> | 🌏 <a href="/README-CN.md">简体中文</a> | 🌏 繁體中文</p>

VivoPodsDesktop 以 [AirPodsDesktop](https://github.com/SpriteOvO/AirPodsDesktop) 為基礎改造，透過 vivo
的私有控制通道（傳統藍牙 RFCOMM）與耳機通訊，不再使用 Apple 的 BLE 廣播。本專案為非官方專案，與 vivo 無關。

## ✨ 功能

* 🔋 在彈出視窗、系統匣與工作列顯示左耳、右耳與充電盒的電量及充電狀態。
* 🎧 在彈出視窗或系統匣選單中切換降噪、關閉、通透。
* 👂 自動入耳偵測：摘下耳機暫停播放，戴回後繼續播放。
* 🪟 耳機連線時自動彈出視窗；支援淺色、深色或跟隨系統主題。
* 🚀 低延遲音訊模式。

## 💻 系統需求

Windows 10 1809 以上或 Windows 11，x64。請先在 Windows 藍牙設定中配對耳機，手機可以同時保持連線。

## 🛠️ 建置與測試

Windows 環境需求、建置指令與測試方式請參閱[建置說明](/Docs/Build.md)。

## 🤝 貢獻

更新專案文件時，請保持 `README.md`、`README-CN.md` 與 `README-TW.md` 的章節順序、功能、指令、連結及銘謝內容一致。

## 💎 第三方相依項目

* [Qt 6.8.3](https://www.qt.io/download-qt-installer) ([LGPLv3 License](https://doc.qt.io/qt-6/lgpl.html))
* [spdlog](https://github.com/gabime/spdlog) ([MIT License](https://github.com/gabime/spdlog/blob/v1.x/LICENSE))
* [cxxopts](https://github.com/jarro2783/cxxopts) ([MIT License](https://github.com/jarro2783/cxxopts/blob/master/LICENSE))
* [SingleApplication](https://github.com/itay-grudev/SingleApplication) ([MIT License](https://github.com/itay-grudev/SingleApplication/blob/master/LICENSE))
* [pfr](https://github.com/boostorg/pfr) ([BSL-1.0 License](https://github.com/boostorg/pfr/blob/develop/LICENSE_1_0.txt))
* [magic_enum](https://github.com/Neargye/magic_enum) ([MIT License](https://github.com/Neargye/magic_enum/blob/master/LICENSE))
* [stacktrace](https://github.com/boostorg/stacktrace) ([BSL-1.0 License](https://www.boost.org/LICENSE_1_0.txt))
* [Inter](/Source/Resource/Font/Inter/LICENSE.txt) (SIL Open Font License 1.1)
* [Noto Sans TC](/Source/Resource/Font/NotoSansTC/LICENSE.txt) (SIL Open Font License 1.1)

## 🍺 銘謝

* [AirPodsDesktop](https://github.com/SpriteOvO/AirPodsDesktop)，本專案的基礎
* [TWS-Pods-PC](https://github.com/Zhaoyi-ya/TWS-Pods-PC)，vivo 協定資料
* [vivo-tws-watch-control](https://github.com/hdzw1155/vivo-tws-watch-control)
* [TwsController](https://github.com/qimlisky/TwsController)
