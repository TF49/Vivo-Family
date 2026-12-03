//
// AirPodsDesktop - AirPods Desktop User Experience Enhancement Program.
// Copyright (C) 2021-2022 SpriteOvO
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program.  If not, see <https://www.gnu.org/licenses/>.
//

#include "Application.h"

#include <QGuiApplication>
#include <QMessageBox>
#include <QStyleFactory>
#if defined APD_OS_WIN
    #include <QWinEventNotifier>
    #include <Windows.h>
#endif

#include <Config.h>
#include "Logger.h"
#include "Error.h"
#include "Utils.h"
#include "Gui/Utils.h"
#include "Gui/AnimationDriver.h"
#include "Gui/DeviceBinding.h"
#include "Gui/MainWindow.h"
#include "Gui/TaskbarStatus.h"
#include "Gui/TrayIcon.h"
#include "Gui/Theme.h"
#include "Core/Buds.h"
#include "Core/Phone.h"
#include "Core/Watch.h"
#include "Core/AutoStart.h"
#include "Core/Bluetooth.h"
#include "Core/GlobalMedia.h"
#include "Core/LowAudioLatency.h"
#include "Core/QuickConnect.h"
#include "Core/PlaybackMonitor.h"
#if defined APD_OS_WIN
    #include "Core/QuickConnect_win.h"
#endif
#include "Core/Settings.h"

namespace {

Gui::Theme::Mode ToThemeMode(Core::Settings::AppearanceMode mode)
{
    switch (mode) {
    case Core::Settings::AppearanceMode::System:
        return Gui::Theme::Mode::System;
    case Core::Settings::AppearanceMode::Light:
        return Gui::Theme::Mode::Light;
    case Core::Settings::AppearanceMode::Dark:
        return Gui::Theme::Mode::Dark;
    }
    return Gui::Theme::Mode::System;
}

} // namespace

ApdApplication::~ApdApplication()
{
    Core::Settings::SetApplyObserver(nullptr);
    _quitRequestNotifier.reset();
#if defined APD_OS_WIN
    if (_quitRequestEvent != nullptr) {
        CloseHandle(_quitRequestEvent);
    }
#endif
    if (_translator) {
        removeTranslator(_translator.get());
    }
}

void ApdApplication::PreConstruction()
{
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(
        Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
}

void ApdApplication::InitSettings(Core::Settings::LoadResult loadResult)
{
    const auto result = loadResult;

    switch (result) {
    case Core::Settings::LoadResult::AbiIncompatible:
        QMessageBox::information(
            nullptr, Config::ProgramName,
            tr("Settings format has changed a bit and needs to be reconfigured."));
        [[fallthrough]];

    case Core::Settings::LoadResult::NoAbiField:
        FirstTimeUse();
        break;

    case Core::Settings::LoadResult::Successful:
        break;

    default:
        FatalError(std::format("Unhandled LoadResult: '{}'", Helper::ToUnderlying(result)), true);
    }

    // Earlier versions bound one pair of earbuds; carry it over into the list.
    {
        auto settings = Core::Settings::ModifiableAccess();
        if (settings->bound_devices.isEmpty() && settings->device_address != 0) {
            LOG(Info, "Migrate the bound device into the bound device list.");
            settings->bound_devices = Core::Buds::FormatBoundDevices({settings->device_address});
            settings->device_address = 0;
        }
    }

    Core::Settings::Apply();
}

void ApdApplication::FirstTimeUse()
{
    const auto &constMetaFields = Core::Settings::GetConstMetaFields();

    QMessageBox::information(
        nullptr, Config::ProgramName,
        tr("Hello, welcome to %1!\n"
           "\n"
           "This seems to be your first time using this program.\n"
           "Let's configure something together.")
            .arg(Config::ProgramName));

    auto current = Core::Settings::GetCurrent();

    // Auto run
    //
    current.auto_run =
        QMessageBox::question(
            nullptr, Config::ProgramName,
            tr("Do you want this program to launch automatically when Bluetooth turns on?\n"
               "\n"
               "It stays closed after the system starts, opens once Bluetooth is on and quits when "
               "Bluetooth turns off. If you frequently use your earbuds with this computer, it is "
               "recommended that you click \"Yes\"."),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes) == QMessageBox::Yes;

    // Low audio latency
    //
    current.low_audio_latency =
        QMessageBox::question(
            nullptr, Config::ProgramName,
            tr("Do you want to enable the \"low audio latency\" feature?\n"
               "\n%1")
                .arg(constMetaFields.low_audio_latency.Description()),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes;

    Core::Settings::Save(std::move(current));

    QMessageBox::information(
        nullptr, Config::ProgramName,
        tr("Great! Everything is ready!\n"
           "\n"
           "Enjoy it all."));

    _trayIcon->ShowMessage(
        tr("You can find me in the system tray"),
        tr("Click the icon to view battery information, right-click to "
           "customize settings or quit."));
}

ApdApplication::ApdApplication(int argc, char *argv[]) : SingleApplication{argc, argv} {}

bool ApdApplication::Prepare(int argc, char *argv[])
{
    Error::Initialize();

    const auto &opts = _launchOptsMgr.Parse(argc, argv);

    Logger::Initialize(opts.enableTrace);

    LOG(Info, "Launched. Version: '{}'", Config::Version::String);
#if defined APD_BUILD_GIT_HASH
    LOG(Info, "Build git hash: '{}'", APD_BUILD_GIT_HASH);
#endif
#if defined APD_DEBUG
    LOG(Info, "Build configuration: Debug");
#else
    LOG(Info, "Build configuration: Not Debug");
#endif

    LOG(Info, "Opts: {}", opts);

    Logger::CleanUpOldLogFiles();

    // Fusion is fully palette-driven, which is what makes light/dark theming and the Fluent
    // stylesheet consistent across every control. It must be set before any widget exists.
    setStyle(QStyleFactory::create("Fusion"));

    // Animations follow the refresh rate of the screen our windows are on (59.94, 144, 240 Hz…)
    // instead of Qt's fixed 60 Hz.
    (new Gui::AnimationDriver{this})->install();

    setFont(Gui::Theme::ApplicationFont(QLocale{}));
    setWindowIcon(QIcon{Config::QrcIconSvg});
    setQuitOnLastWindowClosed(false);

    connect(this, &ApdApplication::SetTranslatorSafely, this, &ApdApplication::SetTranslator);

#if defined APD_OS_WIN
    Core::OS::Windows::Winrt::Initialize();
#endif

    // pre-load for InitTranslator
    const auto settingsLoadResult = Core::Settings::Load();

    // Apply the saved appearance before constructing any visible widget. System mode keeps
    // following Windows changes; explicit light/dark modes only override the surface brightness.
    auto &theme = Gui::Theme::Manager::Instance();
    theme.SetMode(ToThemeMode(Core::Settings::GetCurrent().appearance_mode));
    theme.ApplyToApplication();

    InitTranslator();

#if defined APD_OS_WIN
    _quickConnectBackend = std::make_shared<Core::QuickConnect::WindowsBackend>();
#else
    _quickConnectBackend = std::make_shared<Core::QuickConnect::NullBackend>();
#endif
    _quickConnect = std::make_unique<Core::QuickConnect::Controller>(_quickConnectBackend);
    _playbackMonitor = std::make_unique<Core::GlobalMedia::PlaybackMonitor>();
    connect(
        _playbackMonitor.get(), &Core::GlobalMedia::PlaybackMonitor::PlaybackChanged,
        _quickConnect.get(), &Core::QuickConnect::Controller::OnPlaybackStateChanged);

    _trayIcon = std::make_unique<Gui::TrayIcon>(
        [this] { return GetCurrentLoadedLocaleIndex(); }, *_quickConnect);
    _taskbarStatus = std::make_unique<Gui::TaskbarStatus>();
    _mainWindow = std::make_unique<Gui::MainWindow>();
    _lowAudioLatencyController = std::make_unique<Core::LowAudioLatency::Controller>();
    _autoStartService = Core::AutoStart::CreateAutoStartService();
    _budsManager = std::make_unique<Core::Buds::Manager>(this);
    _phoneManager = std::make_unique<Core::Phone::Manager>(
        this, &Core::Rfcomm::CreateChannel, Core::Phone::SessionTimings{}, QString{},
        &Core::Phone::WatchBluetoothLink);
    _watchManager = std::make_unique<Core::Watch::Manager>(this);

    qRegisterMetaType<Core::Buds::State>("Core::Buds::State");
    qRegisterMetaType<Core::Buds::NoiseMode>("Core::Buds::NoiseMode");

    ConnectGuiComponents();
    ConnectBudsManager();
    ConnectPhoneManager();
    ConnectWatchManager();

    Core::Settings::SetApplyObserver(this);

    _mainWindow->Unavailable();
    _trayIcon->Unavailable();
    _taskbarStatus->Unavailable();

    ListenForQuitRequest();

    InitSettings(settingsLoadResult);

    return true;
}

void ApdApplication::ConnectBudsManager()
{
    auto *manager = _budsManager.get();
    auto *mainWindow = _mainWindow.get();

    connect(
        manager, &Core::Buds::Manager::DevicesChanged, _trayIcon.get(),
        &Gui::TrayIcon::UpdateDevices);
    connect(
        _trayIcon.get(), &Gui::TrayIcon::SwitchDeviceRequested, manager,
        [manager](uint64_t address) { manager->SwitchTo(address); });
    connect(
        manager, &Core::Buds::Manager::StateUpdated, mainWindow, &Gui::MainWindow::UpdateState);
    connect(
        manager, &Core::Buds::Manager::StateUpdated, _trayIcon.get(), &Gui::TrayIcon::UpdateState);
    connect(
        manager, &Core::Buds::Manager::StateUpdated, _taskbarStatus.get(),
        &Gui::TaskbarStatus::UpdateState);
    connect(manager, &Core::Buds::Manager::Disconnected, mainWindow, &Gui::MainWindow::Disconnect);
    connect(
        manager, &Core::Buds::Manager::Disconnected, _trayIcon.get(), &Gui::TrayIcon::Disconnect);
    connect(
        manager, &Core::Buds::Manager::Disconnected, _taskbarStatus.get(),
        &Gui::TaskbarStatus::Disconnect);
    connect(
        manager, &Core::Buds::Manager::AvailabilityChanged, mainWindow,
        [this, mainWindow](bool available) {
            if (available) {
                mainWindow->Available();
                _trayIcon->Disconnect();
                _taskbarStatus->Disconnect();
            }
            else {
                mainWindow->Unavailable();
                _trayIcon->Unavailable();
                _taskbarStatus->Unavailable();
            }
        });
    connect(
        manager, &Core::Buds::Manager::DeviceConnectionChanged, _lowAudioLatencyController.get(),
        &Core::LowAudioLatency::Controller::SetDeviceConnectedSafely);
    connect(manager, &Core::Buds::Manager::Connected, mainWindow, [mainWindow] {
        if (Core::Settings::GetCurrent().popup_on_connect) {
            mainWindow->ShowWithoutActivating();
        }
    });

    connect(mainWindow, &Gui::MainWindow::NoiseModeRequested, manager, [manager](auto mode) {
        manager->SetNoiseMode(mode);
    });
    connect(_trayIcon.get(), &Gui::TrayIcon::NoiseModeRequested, manager, [manager](auto mode) {
        manager->SetNoiseMode(mode);
    });
}

void ApdApplication::ConnectPhoneManager()
{
    auto *manager = _phoneManager.get();
    auto *tray = _trayIcon.get();

    connect(manager, &Core::Phone::Manager::Connected, tray, &Gui::TrayIcon::SetPhoneConnected);
    connect(
        manager, &Core::Phone::Manager::Disconnected, tray, &Gui::TrayIcon::SetPhoneDisconnected);
    connect(
        manager, &Core::Phone::Manager::StatusUpdated, tray, &Gui::TrayIcon::UpdatePhoneStatus);
    connect(
        manager, &Core::Phone::Manager::NotificationPosted, tray,
        &Gui::TrayIcon::ShowPhoneNotification);
    // Forgotten by the tray when the phone disconnects.
    connect(manager, &Core::Phone::Manager::WatchUpdated, tray, &Gui::TrayIcon::UpdateWatch);
    // The tray keeps what is known about the phone and its watch; the popup shows the same.
    connect(tray, &Gui::TrayIcon::PhoneViewChanged, _mainWindow.get(), &Gui::MainWindow::UpdatePhone);
    connect(
        tray, &Gui::TrayIcon::WatchViewChanged, _mainWindow.get(), &Gui::MainWindow::UpdateWatch);

    connect(
        tray, &Gui::TrayIcon::PairedPhonesRefreshRequested, manager,
        &Core::Phone::Manager::RefreshPairedPhones);
    connect(
        manager, &Core::Phone::Manager::PairedPhonesChanged, tray,
        [tray](const QList<Core::Phone::DeviceSummary> &phones) {
            tray->UpdatePairedPhones(phones);

            // Bind the phone by itself when there is no doubt which one it is.
            const auto current = Core::Settings::GetCurrent();
            if (current.phone_address == 0 && current.phone_auto_bind && phones.size() == 1) {
                LOG(Info, "Bind the only paired phone.");
                Core::Settings::ModifiableAccess()->phone_address = phones.front().address;
            }
        });
}

void ApdApplication::ConnectWatchManager()
{
    auto *watch = _watchManager.get();
    auto *phone = _phoneManager.get();

    connect(
        watch, &Core::Watch::Manager::DirectUpdated, _trayIcon.get(),
        &Gui::TrayIcon::UpdateDirectWatch);

    // The phone comes first: while its app is connected this computer never connects to the
    // watch, and once the phone reports a watch a direct connection is dropped at once.
    connect(phone, &Core::Phone::Manager::Connected, watch, [watch] {
        watch->SetPhoneLink(true, false);
    });
    connect(phone, &Core::Phone::Manager::Disconnected, watch, [watch] {
        watch->SetPhoneLink(false, false);
    });
    connect(
        phone, &Core::Phone::Manager::WatchUpdated, watch,
        [this, watch](const Core::Phone::Watch &reported) {
            // Only sent while the phone is connected.
            watch->SetPhoneLink(true, reported.present);
            // The phone names the watch by its address: the one to connect to when it can.
            if (reported.present && reported.address.has_value()) {
                UseWatch(*reported.address, reported.name);
            }
        });

    connect(
        watch, &Core::Watch::Manager::PairedWatchesChanged, this,
        [this](const QList<Core::Watch::PairedDevice> &watches) {
            const auto remembered = Core::Settings::GetCurrent().watch_address;
            if (remembered != 0) {
                for (const auto &paired : watches) {
                    if (paired.address == remembered) {
                        _watchManager->SetWatch(remembered, paired.name);
                    }
                }
                return;
            }
            // Only when there is no doubt which watch it is.
            if (const auto only = Core::Watch::PickPairedWatch(watches); only.has_value()) {
                LOG(Info, "Use the only paired watch.");
                UseWatch(only->address, only->name);
            }
        });
}

void ApdApplication::UseWatch(uint64_t address, const QString &name)
{
    if (Core::Settings::GetCurrent().watch_address != address) {
        LOG(Info, "Remember the watch to connect to directly.");
        Core::Settings::ModifiableAccess()->watch_address = address;
    }
    _watchManager->SetWatch(address, name);
}

void ApdApplication::ConnectGuiComponents()
{
    connect(
        _trayIcon.get(), &Gui::TrayIcon::ShowMainWindowRequested, _mainWindow.get(),
        &Gui::MainWindow::Show);
    connect(
        _trayIcon.get(), &Gui::TrayIcon::ToolTipChanged, _taskbarStatus.get(),
        &Gui::TaskbarStatus::SetToolTip);

    connect(
        _taskbarStatus.get(), &Gui::TaskbarStatus::ShowMainWindowRequested, _mainWindow.get(),
        &Gui::MainWindow::Show);
    connect(
        _taskbarStatus.get(), &Gui::TaskbarStatus::ShowTrayMenuRequested, _trayIcon.get(),
        &Gui::TrayIcon::ShowContextMenu);

}

void ApdApplication::ListenForQuitRequest()
{
#if defined APD_OS_WIN
    // Auto-reset, so one request quits once. Reset it in case a request was left behind while
    // no copy was running to receive it.
    _quitRequestEvent = CreateEventW(nullptr, FALSE, FALSE, Config::Launch::QuitRequestEvent);
    if (_quitRequestEvent == nullptr) {
        LOG(Warn, "Create the quit request event failed. Error: {}", GetLastError());
        return;
    }
    ResetEvent(_quitRequestEvent);

    _quitRequestNotifier = std::make_unique<QWinEventNotifier>(_quitRequestEvent);
    connect(_quitRequestNotifier.get(), &QWinEventNotifier::activated, this, [] {
        LOG(Info, "Bluetooth turned off, quitting at the watcher's request.");
        QuitSafely();
    });
#endif
}

int ApdApplication::Run()
{
    _budsManager->Start();
    _phoneManager->RefreshPairedPhones();
    _watchManager->SetWatch(Core::Settings::GetCurrent().watch_address);
    // Names the remembered watch, or finds the only paired one when none is remembered yet.
    _watchManager->RefreshPairedWatches();
    return exec();
}

void ApdApplication::SetTranslator(const QLocale &locale)
{
    const auto localeName = locale.name();

    LOG(Info, "SetTranslator() locale: {}", localeName);

    if (locale.language() == QLocale::C) {
        LOG(Warn, "Try to set a possibly invalid locale name '{}', ignore", localeName);
        return;
    }

    const auto &availableLocales = Utils::AvailableLocales();

    int index = -1;
    for (int i = 0; i < availableLocales.size(); ++i) {
        if (availableLocales.at(i).name() == localeName) {
            index = i;
            break;
        }
    }

    if (index == -1) {
        LOG(Warn, "Try to set a untranslated language. locale name '{}', ignore", localeName);
        return;
    }

    if (_currentLoadedLocaleIndex == index) {
        Gui::Theme::ApplyApplicationTypography(locale);
        LOG(Warn, "Try to set a same locale name '{}', ignore", localeName);
        return;
    }

    std::unique_ptr<QTranslator> translator;
    if (index != 0) {
        QDir translationFolder = QCoreApplication::applicationDirPath();
        translationFolder.cd("translations");

        translator = std::make_unique<QTranslator>();
        if (!translator->load(locale, "apd", "_", translationFolder.absolutePath())) {
            LOG(Warn, "Failed to load translation for locale '{}', keep current language",
                localeName);
            return;
        }
    }

    Gui::Theme::ApplyApplicationTypography(locale);

    if (_translator) {
        removeTranslator(_translator.get());
    }
    if (translator) {
        installTranslator(translator.get());
    }
    _translator = std::move(translator);

    _currentLoadedLocaleIndex = index;
}

void ApdApplication::InitTranslator()
{
    LOG(Info, "currentLocale: {}", QLocale{}.name());

    const auto &localeFromSettings = Core::Settings::GetCurrent().language_locale;

    LOG(Info, "Locale from settings: '{}'", localeFromSettings);

    SetTranslator(localeFromSettings.isEmpty() ? QLocale{} : QLocale{localeFromSettings});
}

void ApdApplication::QuitSafely()
{
    Utils::Qt::QuitApplicationSafely();
}

void ApdApplication::OnLanguageLocaleChanged(const QLocale &locale)
{
    emit SetTranslatorSafely(locale);
}

void ApdApplication::OnAppearanceModeChanged(Core::Settings::AppearanceMode mode)
{
    Gui::Theme::Manager::Instance().SetMode(ToThemeMode(mode));
}

void ApdApplication::OnAutoRunChanged(bool enable)
{
    _autoStartService->SetEnabled(enable);
}

void ApdApplication::OnLowAudioLatencyChanged(bool enable)
{
    _lowAudioLatencyController->ControlSafely(enable);
    _trayIcon->OnLowAudioLatencyChangedSafely(enable);
}

void ApdApplication::OnAutomaticEarDetectionChanged(bool enable)
{
    _budsManager->OnAutomaticEarDetectionChanged(enable);
}

void ApdApplication::OnBoundDevicesChanged(const QString &boundDevices)
{
    auto addresses = Core::Buds::ParseBoundDevices(boundDevices);

    // Only the step between none and some resets the popup: adding a second pair must not blank
    // out the one in use.
    const bool hasDevices = !addresses.empty();
    if (!_hasBoundDevices.has_value() || *_hasBoundDevices != hasDevices) {
        _hasBoundDevices = hasDevices;
        if (!hasDevices) {
            emit _mainWindow->UnbindSafely();
            _trayIcon->Unbind();
        }
        else {
            emit _mainWindow->BindSafely();
            _trayIcon->Disconnect();
            _taskbarStatus->Disconnect();
        }
    }

    // Queued rather than direct: this observer runs from `~ModifiableSafeAccessor`, which still
    // holds the settings mutex until it finishes. `OnBoundDevicesChanged` joins the device lookup
    // thread, and `request_stop()` cannot interrupt the WinRT enumeration it is blocked on, so
    // calling it here would hold the settings mutex for the length of that enumeration and stall
    // every other thread touching settings.
    QMetaObject::invokeMethod(
        _budsManager.get(),
        [manager = _budsManager.get(), addresses = std::move(addresses)]() mutable {
            manager->OnBoundDevicesChanged(std::move(addresses));
        },
        Qt::QueuedConnection);
}

void ApdApplication::OnDeviceColorsChanged(const QString &deviceColors)
{
    Q_UNUSED(deviceColors);
    // The popup reads the colours itself when it repaints.
    emit _mainWindow->DeviceColorsChangedSafely();
}

void ApdApplication::OnTrayIconBatteryChanged(Core::Settings::TrayIconBatteryBehavior behavior)
{
    emit _trayIcon->OnTrayIconBatteryChangedSafely(behavior);
}

void ApdApplication::OnTrayQuickConnectEnabledChanged(bool enable)
{
    _quickConnect->SetEnabled(enable);
}

void ApdApplication::OnTrayQuickConnectDeviceChanged(const QString &deviceId)
{
    _quickConnect->SetDeviceId(deviceId);
}

void ApdApplication::OnAudioAutoConnectEnabledChanged(bool enable)
{
    _quickConnect->SetAudioAutoConnectEnabled(enable);
    _playbackMonitor->SetEnabled(enable);
}

void ApdApplication::OnTaskbarBatteryChanged(Core::Settings::TaskbarStatusBehavior behavior)
{
    emit _taskbarStatus->OnSettingsChangedSafely(behavior);
}

void ApdApplication::OnPhoneAddressChanged(uint64_t address)
{
    // Queued: this runs under the settings mutex, possibly from inside a tray menu action that
    // rebuilding the phone menu would delete, and switching phones joins the session thread.
    QMetaObject::invokeMethod(
        this,
        [this, address] {
            _trayIcon->SetPhoneBound(address);
            _phoneManager->SetPhone(address);
        },
        Qt::QueuedConnection);
}
