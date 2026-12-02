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

#pragma once

#include <functional>

#include <QSystemTrayIcon>

#include "../Core/Buds.h"
#include "../Core/Phone.h"
#include "../Core/WatchProtocol.h"
#include "../Core/QuickConnect.h"
#include "Base.h"
#include "DeviceBinding.h"
#include "MainWindowPresentation.h"
#include "PhonePresentation.h"
#include "WatchPresentation.h"
#include "TrayActivation.h"
#include "TrayPanel.h"
#include "SettingsWindow.h"
#include "NotificationWindow.h"

namespace Gui {

class TrayIcon : public QWidget
{
    Q_OBJECT

public:
    explicit TrayIcon(
        std::function<int()> getCurrentLocaleIndex, Core::QuickConnect::Controller &quickConnect);

    void ShowMessage(
        const QString &title, const QString &text,
        QSystemTrayIcon::MessageIcon icon = QSystemTrayIcon::Information);

    void UpdateState(const Core::Buds::State &state);
    void UpdateDevices(const QList<Core::Buds::DeviceSummary> &devices);
    void Unavailable();
    void Disconnect();
    void Unbind();
    void ShowContextMenu(const QPoint &position);

    // The phone. `address` 0 means none is bound.
    void SetPhoneBound(uint64_t address);
    void SetPhoneConnected(const QString &name);
    void SetPhoneDisconnected();
    void UpdatePhoneStatus(const Core::Phone::Status &status);
    void UpdatePairedPhones(const QList<Core::Phone::DeviceSummary> &phones);
    void ShowPhoneNotification(const Core::Phone::Notification &notification);
    // What the connected phone reports about its watch.
    void UpdateWatch(const Core::Phone::Watch &watch);
    // What this computer's own connection to the watch knows (`Core::Watch::Manager`).
    void UpdateDirectWatch(const Core::Watch::DirectState &state);

Q_SIGNALS:
    void OnTrayIconBatteryChangedSafely(Core::Settings::TrayIconBatteryBehavior value);
    void OnLowAudioLatencyChangedSafely(bool enabled);
    void ShowMainWindowRequested();
    void NoiseModeRequested(Core::Buds::NoiseMode mode);
    void SwitchDeviceRequested(uint64_t address);
    void ToolTipChanged(const QString &text);
    void PairedPhonesRefreshRequested();
    // What is known about the bound phone changed; the popup shows it too.
    void PhoneViewChanged(const Gui::PhoneView &view);
    // What is known about the watch changed; the popup shows it too.
    void WatchViewChanged(const Gui::WatchView &view);

private:
    struct IconRenderState {
        std::optional<QString> text;
        // The badge turns to the alarm colour only for a low battery.
        bool low{false};

        bool operator==(const IconRenderState &rhs) const = default;
    };

    QSystemTrayIcon *_tray = new QSystemTrayIcon{this};
    // Opens on a right click, in place of a context menu.
    TrayPanel *_panel = new TrayPanel{this};
    QList<Core::Buds::DeviceSummary> _devices;
    LowBatteryMonitor _lowBattery;
    DeviceBinder *_binder = new DeviceBinder{this};
    bool _lowAudioLatency{false};
    // Read when the panel opens: `PublishPanel` also runs from settings observers, which hold
    // the settings lock and must not take it again.
    bool _phoneNotifications{true};
    QList<Core::Phone::DeviceSummary> _pairedPhones;
    uint64_t _phoneAddress{0};
    PhoneView _phone;
    // What the phone reported, forgotten when it connects or disconnects.
    Core::Phone::Watch _phoneWatch;
    Core::Watch::DirectState _directWatch;
    // The two merged (`MergeWatchView`): what is shown.
    WatchView _watch;
    Core::Settings::TrayIconBatteryBehavior _trayIconBatteryBehavior{
        Core::Settings::TrayIconBatteryBehavior::Disable};
    Status _status{Status::Unavailable};
    std::optional<Core::Buds::State> _budsState;
    std::optional<QString> _displayName;
    std::optional<IconRenderState> _lastIconRenderState;
    Core::QuickConnect::Controller &_quickConnect;
    NotificationWindow *_notification = new NotificationWindow{this};

    void ShowMainWindow();
    void Repaint();
    void ExecuteTrayActivation(TrayActivationAction action);

    // Hands the panel what it shows now.
    void PublishPanel();
    QString BoundPhoneName() const;
    // Merges what the phone and this computer know about the watch into `_watch`.
    void RefreshWatch();

    static std::optional<QImage>
    GenerateIcon(int size, const std::optional<QString> &optText, bool low);

    void OnSettingsClicked();
    void OnAboutClicked();
    void OnIconClicked(QSystemTrayIcon::ActivationReason reason);
    void OnQuickConnectOutcome(Core::QuickConnect::Outcome outcome, const QString &deviceName);
    void OnTrayIconBatteryChanged(Core::Settings::TrayIconBatteryBehavior value);
    void OnLowAudioLatencyChanged(bool enabled);

protected:
    SettingsWindow _settingsWindow;

    UTILS_QT_REGISTER_LANGUAGECHANGE(QWidget, [this] {
        Repaint();
    });
};
} // namespace Gui
