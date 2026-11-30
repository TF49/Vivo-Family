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
#include <QMenu>
#include <QAction>
#include <QActionGroup>

#include "../Core/Buds.h"
#include "../Core/QuickConnect.h"
#include "Base.h"
#include "DeviceBinding.h"
#include "MainWindowPresentation.h"
#include "TrayActivation.h"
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

Q_SIGNALS:
    void OnTrayIconBatteryChangedSafely(Core::Settings::TrayIconBatteryBehavior value);
    void OnLowAudioLatencyChangedSafely(bool enabled);
    void ShowMainWindowRequested();
    void NoiseModeRequested(Core::Buds::NoiseMode mode);
    void SwitchDeviceRequested(uint64_t address);
    void ToolTipChanged(const QString &text);

private:
    struct IconRenderState {
        std::optional<QString> text;
        // The badge turns to the alarm colour only for a low battery.
        bool low{false};

        bool operator==(const IconRenderState &rhs) const = default;
    };

    QSystemTrayIcon *_tray = new QSystemTrayIcon{this};
    QMenu *_menu = new QMenu{this};
    QMenu *_menuDevices = new QMenu{tr("Earbuds"), this};
    QAction *_actionAddDevice = new QAction{tr("Add earbuds..."), this};
    QList<Core::Buds::DeviceSummary> _devices;
    LowBatteryMonitor _lowBattery;
    DeviceBinder *_binder = new DeviceBinder{this};
    QMenu *_menuNoise = new QMenu{tr("Noise control"), this};
    QActionGroup *_noiseActions = new QActionGroup{this};
    QAction *_actionNoiseHint = new QAction{tr("Wear an earbud to switch noise control"), this};
    QAction *_noiseHintSeparator{nullptr};
    QAction *_actionNoiseCancelling = new QAction{tr("Noise cancelling"), this};
    QAction *_actionNoiseOff = new QAction{tr("Off"), this};
    QAction *_actionTransparency = new QAction{tr("Transparency"), this};
    QAction *_actionLowAudioLatency = new QAction{tr("Low audio latency (may cause hiss)"), this};
    QAction *_actionSettings = new QAction{tr("Settings"), this};
    QAction *_actionAbout = new QAction{tr("About"), this};
    QAction *_actionQuit = new QAction{tr("Quit"), this};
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

    void RetranslateMenu();
    void RebuildDeviceMenu();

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
        RetranslateMenu();
        Repaint();
    });
};
} // namespace Gui
