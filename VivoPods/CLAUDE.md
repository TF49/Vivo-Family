# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

`AGENTS.md` holds the contributor-facing conventions (coding style, commit/PR guidelines). This file
adds the architecture and workflow detail that only emerges from reading across several files.

This repository started as AirPodsDesktop and was converted into **VivoPodsDesktop**, a Windows
companion for the **vivo TWS 5e** earbuds. All Apple support (BLE advertisement parsing, AirPods
models and animations, the GitHub updater) has been removed.

## Build & Test

Windows-only, **64-bit (x64)** build with Qt 6.8.3 and Visual Studio 2022 or 2026. For
prerequisites, configuration, build commands, and test commands, read `Docs/Build.md`.

```powershell
# Run a single Qt Test slot directly after building its executable.
./Build/Binary/BudsDomainTests.exe DecodesCapturedReplies

clang-format -i Source\Path\File.cpp
```

Binaries and deployed Qt files land in `Build/Binary/`.

With `APD_BUILD_TESTS=ON`, CTest registers `BudsDomainTests`, `QuickConnectTests`, `PopupTests`,
`WatcherPolicyTests`, `PhoneTests` and `WatchTests`;
`Tests/CMakeLists.txt` is the source of truth. Both use `QCoreApplication` and need no Bluetooth
radio: the control session is tested against scripted fake earbuds (`FakeChannel`).

| CMake option | Default | Effect |
|---|---|---|
| `APD_BUILD_TESTS` | OFF | Builds `Tests/` and enables CTest |
| `APD_ENABLE_CONSOLE` | OFF | Console subsystem + `APD_ENABLE_CONSOLE` define, for diagnostics |
| `APD_GENERATE_INSTALLER` | OFF | Runs CPack/NSIS post-build (needs NSIS installed) |
| `APD_QT_DEPLOY` | ON | Runs `windeployqt` post-build |
| `APD_BUILD_GIT_HASH` | — | Stamps the build hash into the log banner |

Compiler quirk baked into `CMakeLists.txt`: `CMAKE_CXX_STANDARD 20` is remapped to `/std:c++latest`
because MSVC's `<format>` is not available under `/std:c++20`. It is load-bearing — the code uses
`std::format`. Do not reintroduce the legacy `/await` option: MSVC 14.51 (Visual Studio 2026)
rejects it with error STL1011.

`Source/Config.h` is generated from `Config.h.in` into `${PROJECT_BINARY_DIR}/Source` and is included
as `<Config.h>` (angle brackets), not a relative path.

## Target Layering

```
apd_support ──▶ apd_domain ──┬──▶ apd_core ─────────┐
                             │                      ├──▶ apd_gui ──▶ VivoPodsDesktop (exe)
                             └──▶ apd_presentation ─┘
```

| Target | Contents | May depend on |
|---|---|---|
| `apd_support` | `Opts`, `Logger`, `Assert`, `Error` | Qt Core/Gui, spdlog, cxxopts, magic_enum, boost::stacktrace |
| `apd_domain` | `Core/Base.h` (state types), `VivoProtocol` — frame codec, report parsers, `StateReducer` | `apd_support` only |
| `apd_core` | `Buds::Manager`, `Rfcomm_win`, `Bluetooth_win` (paired device lookup), `Settings`, `LowAudioLatency`, `QuickConnect`, `GlobalMedia` | `apd_domain`, Qt Multimedia, boost::pfr, Ws2_32 |
| `apd_presentation` | `MainWindowPresentation` view model — plain state→struct mapping, no widgets | `apd_domain` only |
| `apd_gui` | `MainWindow`, `TrayIcon`, `TaskbarStatus`, `SelectWindow`, `SettingsWindow`, `Theme`, `Widget::Battery` | `apd_core` + `apd_presentation`, Qt Widgets/Svg |
| `VivoPodsDesktop` | `Main.cpp`, `Application.cpp`, resources | `apd_gui` + SingleApplication |
| `VivoPodsDesktopWatcher` | `Source/Watcher/` — Bluetooth watcher, see below | Win32 + C++/WinRT only, **no Qt** |

## Launch With Bluetooth

The "Launch when Bluetooth turns on" setting (`auto_run`) does not start the main program at
sign-in. `Core/AutoStart_win.cpp` writes `VivoPodsDesktopWatcher.exe` into the `HKCU\...\Run` value
named `VivoPodsDesktop` (the name earlier versions used for the main exe, so old entries are
replaced) and starts it; turning the setting off removes the value and signals the watcher's stop
event.

The watcher follows `Windows.Devices.Radios`, waits 1.5 s for the state to settle, and feeds it to
`Watcher::Policy` (`WatcherPolicy.h`, tested by `WatcherPolicyTests`). The two stay in strict sync:
while Bluetooth is on the watcher checks every 2 s and launches the main program whenever it is not
running (quit by the user, crashed or ended); when Bluetooth turns off it signals the main program's
quit-request event (`ApdApplication::ListenForQuitRequest`). A copy that keeps exiting right after
launch is retried with a growing delay (5 s doubling to 60 s), reset after 30 s of running.
Mutex and event names are in `Config::Launch` (`Config.h.in`). The watcher logs to
`%LOCALAPPDATA%\VivoPodsDesktop\VivoPodsDesktopWatcher.log`. The installer kills it before copying
files, and the uninstaller removes the `Run` value.

## Runtime Data Flow

1. The user binds a paired device (`device_address` setting). `Core::Buds::GetDevices()` lists paired
   devices with vivo's Bluetooth vendor id `0x02B0` (or "TWS" in the name), TWS 5e first.
2. `Buds::Manager` looks the device up and follows its classic-Bluetooth connection state. While it is
   connected, a session thread (`RunSession`) keeps an RFCOMM channel open to the private service
   `00000837-d102-11e1-9b23-00025b00a5a5` (`Rfcomm_win.cpp`: Winsock `AF_BTH` with `port = 0`, so
   Windows resolves the channel number via SDP — it is 13 on the TWS 5e).
3. The session sends the handshake, then queries battery, noise mode, wear and model, polls the
   battery every 30 s, answers the earbuds' time request, and reconnects with backoff (3 s → 30 s)
   when the channel drops. A handshake that does not answer within 4 s is retried.
4. `Vivo::FrameDecoder` reassembles frames; `Vivo::StateReducer` folds battery/wear/noise reports into
   a `Core::Buds::State`. Updates are only emitted after the first battery report.
5. `Manager` raises `StateUpdated`, `Connected` (once per Bluetooth connection — shows the popup when
   `popup_on_connect` is on), `Disconnected`, `DeviceConnectionChanged`, `BoundDeviceUnavailable`.
6. `ApdApplication::ConnectBudsManager()` is the single fan-out point to `MainWindow`, `TrayIcon` and
   `TaskbarStatus`, and routes their `NoiseModeRequested` back to `Manager::SetNoiseMode`.
7. Ear detection: a change of "both pods in ear" calls `Core::GlobalMedia::Play()` / `Pause()`.

### vivo protocol notes

`Source/Core/VivoProtocol.h` documents the framing. The parts that bite:

- Frame: `FF [ver] [flags] [len] [vendor:2] [cmd:2] [payload]`. Flags bit 1 makes the length two
  bytes — the earbuds use it for JSON telemetry (`0x8224`) right after the handshake.
- The earbuds stay **silent** on a wrong version: handshake and battery query are v4, setting the
  noise mode is v4 with suffix `03 01` (TWS 5 family), the other queries are v3.
- Battery `0x8207`: `[00][L][R][case][charging bits]`; a level above 100 (0xFF) means "not
  reported" — the case reports nothing while the pods are out of it.
- Wear `0x820D`: bit0/1 left/right in case, bit2/3 left/right in ear.
- `0x821C` on the 5e is a feature-id list, not a firmware version.
- The phone and the PC can hold the control channel at the same time (multipoint).

Captured replies from a real TWS 5e are the fixtures in `Tests/BudsDomainTests.cpp`.

## Settings System

`SETTINGS_FIELDS(callback)` in `Source/Core/Settings.h` is an X-macro and the single source of truth.
One line there generates both the `Fields` struct member and the `MetaFields` metadata entry
(name, `Impl::OnApply` callback, `Impl::Desc`, `Impl::Sensitive`, `Impl::Deprecated`). `boost::pfr`
iterates `MetaFields` for load, save, and apply.

Adding a setting:

1. Add one `callback(...)` line to `SETTINGS_FIELDS`.
2. If it has a side effect, declare and define `OnApply_<name>` in `Settings.h`/`.cpp`, add a method
   to `Core::Settings::ApplyObserver`, and implement it in `ApdApplication`.

Settings are stored under the program name (`VivoPodsDesktop`), separate from AirPodsDesktop's.
From now on, never delete an obsolete field — mark it `Impl::Deprecated()` — and bump
`kFieldsAbiVersion` when a key's name or type changes incompatibly.

`ModifiableAccess()` returns an RAII accessor holding the settings mutex; it saves and applies the
diff in its destructor, so mutate through it rather than calling `Save()` by hand.

## Presentation Layer

`Gui::MainWindowViewModel` consumes `Core::Buds::State` plus lifecycle calls
(`Available`/`Unavailable`/`Disconnect`/`Bind`/`Unbind`) and produces a comparable
`MainWindowPresentation`: title, device picture model, left/right/case battery rings and the noise
mode (the segmented control is hidden until the earbuds report one). The device picture is the
vector illustration `Source/Resource/Image/Device/TWS_5e.svg`.

## Motion & Popup Layout

- `Gui::Motion` (`Source/Gui/Motion.h`) holds the shared durations and curves and `Enabled()`,
  which follows Windows' "Animation effects" setting. Every animation checks it and jumps to its
  end state when off. `PopupTests` pins it with `Motion::SetOverride(true)`.
- The popup window is always as tall as the tallest card (`MaxPopupHeight()`); the card is painted
  at its bottom, as tall as its modules (`LayoutPopup` in `PopupPresentation.h`: earbuds,
  batteries, noise, phone, watch), and the `content` container rides on the card's top. Transparent
  pixels above the card are click-through. Use `MainWindow::CardGeometry()`, not the window
  geometry, for where the card is.
- The case status light is drawn by `DeviceScene`, not the artwork, so it can go dark and flash.
  `artwork-tools/make_artwork.py --install` writes the case art without it (`with_led=False`).
- Prefer animating a value inside `paintEvent` over `QGraphicsOpacityEffect`, which renders the
  widget off screen every frame.
- `Gui::AnimationDriver` (installed in `Application.cpp`) replaces Qt's fixed 16 ms animation timer.
  It ticks at the refresh rate of the screen our visible windows are on, read from the active
  display path (`QueryDisplayConfig`, so 59.94 ≠ 60), and checks again every 100 ms while
  animating. Above 240 Hz it uses a whole fraction of the rate (360 → 180), never a fixed cap,
  because a cap that does not divide the refresh rate makes motion judder.

## Phone & Watch

`Core::Phone::Manager` keeps an RFCOMM session to the companion app (contract:
`VivoPhone/docs/protocol.md`; parsing in `PhoneProtocol.cpp`). `ConnectPhoneManager()` routes its
signals to `TrayIcon`, which keeps the `PhoneView` and `WatchView` and re-emits them
(`PhoneViewChanged`/`WatchViewChanged`) to `MainWindow`. The phone's `watch` message (§4.8) is kept
only while the phone is connected: `TrayIcon` forgets it on connect and disconnect.

The watch (vivo WATCH GT2) is BLE-only and takes one central at a time, so this computer also
connects to it **directly** as a supplement: `Core::Watch::Manager` (`Watch.cpp`, WinRT in
`Watch_win.cpp` behind the `Link`/`AdvertisementWatch` seams, faked in `WatchTests`) runs a
`BluetoothLEAdvertisementWatcher` for the known address — the watch advertises only while the phone
does not hold it — then opens a `GattSession` (`MaintainConnection`), reads/subscribes Battery
0x2A19 and Heart Rate 0x2A37, logs the GATT service list, and on disconnect scans again (failures
back off 5 s → 60 s). **Release rule** (`Watch::Policy` in `WatchProtocol.h`): while the phone's
app is connected it never connects; once the phone reports a watch it drops its connection at once
(`MaintainConnection(false)`, unsubscribe, close services/session/device) so vivo Health gets it
back. Which watch: the `watch_address` setting, learned from the phone's `watch.address` or, when
unset, the only paired BLE device named "*WATCH*". `ConnectWatchManager()` feeds the phone's
`Connected`/`Disconnected`/`WatchUpdated` in and `DirectUpdated` to `TrayIcon`, which merges both
with `MergeWatchView` (phone first, then direct, then "not connected"); the row says "Via phone" or
"Direct".
`PresentWatchRow` takes the current time, so the heart rate ("♥ 72 · 3 min ago", hidden after 10
minutes) is testable; the popup re-presents it every 15 s while one is shown.

## Threading & Qt Conventions

The session thread, the device-lookup `std::jthread` and WinRT callbacks run off the GUI thread.
Signals emitted there reach GUI receivers queued. GUI classes expose `…Safely()` signals for worker
threads. **Never touch a widget directly from a worker thread.** Custom types crossing a queued
connection need `qRegisterMetaType` (`Core::Buds::State`, `Core::Buds::NoiseMode`).

`Manager` never takes `_mutex` on the session thread, so `StopSession()` may join it while the
WinRT connection callback holds `_mutex`. `_channelMutex` only guards the current channel pointer.

Logging is `LOG(Info, "fmt {}", args)`; `--trace` enables trace level, which logs every frame.

## Platform Abstraction

- `Foo.h` — public header; includes `Foo_win.h` under `#if defined APD_OS_WIN`.
- `Foo_abstract.h` — interface shared by all platforms.
- `Foo_win.h` / `Foo_win.cpp` — WinRT/Win32 implementation, guarded by `#error` if compiled elsewhere.

`Rfcomm.h` declares `Rfcomm::Channel` (an interface, so tests inject fakes) and
`Rfcomm_win.cpp` implements it with Winsock. `_win.cpp` files are only added inside `if (WIN32)` in
`CMakeLists.txt`.

## Translations

Locales are listed in `APD_TRANSLATION_LOCALES` in `CMakeLists.txt`; `.ts` files live in
`Source/Resource/Translation/`. The `APD_CREATE_UPDATE_TS` target runs `lupdate` on request;
normal builds only compile `.ts` to `.qm`. Strings added for the vivo conversion are translated in
`zh_CN` and `zh_TW`; other locales fall back to English for them.

## Supporting another vivo model

The TWS 3/4/5 families share the protocol, but differ in versions and the noise-mode suffix (see the
community notes in `VivoProtocol.h`). Add a `Model` value and its name match in
`ModelFromDeviceName` (`Core/Base.h`), make `MakeSetNoiseMode` pick the suffix per model, and give
it a picture in `DeviceImageResource`. Capture its replies first (handshake, battery, noise) and
add them as fixtures.
