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

#include "TrayIcon.h"
#include "Theme.h"
#include "Utils.h"

#include <QFont>
#include <QApplication>
#include <QCursor>
#include <QDateTime>
#include <QPainter>
#include <QSvgRenderer>

#include <Config.h>
namespace Gui {

TrayIcon::TrayIcon(
    std::function<int()> getCurrentLocaleIndex, Core::QuickConnect::Controller &quickConnect)
    : _quickConnect{quickConnect}, _settingsWindow{std::move(getCurrentLocaleIndex), quickConnect}
{
    connect(_panel, &TrayPanel::SwitchDeviceRequested, this, &TrayIcon::SwitchDeviceRequested);
    connect(_panel, &TrayPanel::AddDeviceRequested, this, [this] { _binder->AddDevice(); });
    connect(_panel, &TrayPanel::NoiseModeRequested, this, &TrayIcon::NoiseModeRequested);
    connect(_panel, &TrayPanel::PhoneChosen, this, [](uint64_t address) {
        auto settings = Core::Settings::ModifiableAccess();
        settings->phone_address = address;
        // "Don't use a phone" is picked on purpose: don't bind the only paired phone again on
        // the next start.
        settings->phone_auto_bind = address != 0;
    });
    connect(_panel, &TrayPanel::PhoneChoicesRequested, this, &TrayIcon::PairedPhonesRefreshRequested);
    connect(_panel, &TrayPanel::PhoneNotificationsToggled, this, [this](bool enabled) {
        _phoneNotifications = enabled;
        Core::Settings::ModifiableAccess()->phone_notifications = enabled;
    });
    connect(_panel, &TrayPanel::LowAudioLatencyToggled, this, [](bool enabled) {
        Core::Settings::ModifiableAccess()->low_audio_latency = enabled;
    });
    connect(_panel, &TrayPanel::SettingsRequested, this, &TrayIcon::OnSettingsClicked);
    connect(_panel, &TrayPanel::AboutRequested, this, &TrayIcon::OnAboutClicked);
    connect(_panel, &TrayPanel::QuitRequested, this, [] { Utils::Qt::QuitApplicationSafely(); });
    connect(_tray, &QSystemTrayIcon::activated, this, &TrayIcon::OnIconClicked);
    connect(
        &_quickConnect, &Core::QuickConnect::Controller::OutcomeChanged, this,
        &TrayIcon::OnQuickConnectOutcome);

    connect(
        this, &TrayIcon::OnTrayIconBatteryChangedSafely, this, &TrayIcon::OnTrayIconBatteryChanged);
    connect(
        this, &TrayIcon::OnLowAudioLatencyChangedSafely, this, &TrayIcon::OnLowAudioLatencyChanged);

    _tray->setIcon(qApp->windowIcon());
    _tray->show();
    _phoneNotifications = Core::Settings::GetCurrent().phone_notifications;
    PublishPanel();
}

void TrayIcon::UpdateState(const Core::Buds::State &state)
{
    _status = Status::Updating;
    _budsState = state;
    Repaint();

    const auto alerts = _lowBattery.Update(state);
    if (alerts.empty() || !Core::Settings::GetCurrent().low_battery_alert) {
        return;
    }
    QStringList lines;
    for (const auto &alert : alerts) {
        const auto part = alert.part == BatteryBadge::Left    ? tr("Left earbud")
                          : alert.part == BatteryBadge::Right ? tr("Right earbud")
                                                              : tr("Charging case");
        lines.append(tr("%1: %2% left").arg(part).arg(alert.value));
    }
    ShowMessage(tr("Low battery"), lines.join(QChar{'\n'}), QSystemTrayIcon::Warning);
}

void TrayIcon::Unavailable()
{
    _status = Status::Unavailable;
    _budsState.reset();
    Repaint();
}

void TrayIcon::Disconnect()
{
    // No device is bound yet, so "Waiting for Binding" outranks "Disconnected". The scanner
    // reports itself available on every (re)start, and that must not overwrite this state.
    if (_status == Status::Unbind) {
        return;
    }

    _status = Status::Disconnected;
    _budsState.reset();
    Repaint();
}

void TrayIcon::Unbind()
{
    _status = Status::Unbind;
    _budsState.reset();
    Repaint();
}

void TrayIcon::ShowMainWindow()
{
    emit ShowMainWindowRequested();
}

void TrayIcon::ShowContextMenu(const QPoint &position)
{
    // The settings window may have changed it since.
    _phoneNotifications = Core::Settings::GetCurrent().phone_notifications;
    PublishPanel();
    _panel->Popup(position);
}

void TrayIcon::UpdateDevices(const QList<Core::Buds::DeviceSummary> &devices)
{
    _devices = devices;
    PublishPanel();
    _settingsWindow.UpdateDevices(devices);
}

void TrayIcon::Repaint()
{
    QString toolTipContent;
    Core::Buds::Battery minBattery;

    PublishPanel();

    switch (_status) {
    case Status::Unavailable:
    case Status::Disconnected:
    case Status::Unbind:
        toolTipContent = DisplayableStatus(_status);
        break;
    case Status::Updating: {
        if (!_budsState.has_value()) {
            break;
        }
        const auto &state = _budsState.value();

        toolTipContent += state.displayName;

        const auto strLeft{tr("Left")}, strRight{tr("Right")}, strCase{tr("Case")},
            strCharging{tr("charging")};

        const auto textCharging = QString{" (%1)"}.arg(strCharging),
                   textPlaceHolder = QString{"\n%1: %2%%3"};

        // clang-format off
        if (state.pods.left.battery.Available()) {
            const auto batteryValue = state.pods.left.battery.Value();

            toolTipContent += textPlaceHolder
                .arg(strLeft)
                .arg(batteryValue)
                .arg(state.pods.left.isCharging ? textCharging : QString{});

            minBattery = batteryValue;
        }

        if (state.pods.right.battery.Available()) {
            const auto batteryValue = state.pods.right.battery.Value();

            toolTipContent += textPlaceHolder
                .arg(strRight)
                .arg(batteryValue)
                .arg(state.pods.right.isCharging ? textCharging : QString{});

            if (minBattery.Available() && batteryValue < minBattery.Value() ||
                !minBattery.Available()) {
                minBattery = batteryValue;
            }
        }

        if (state.caseBox.battery.Available()) {
            toolTipContent += textPlaceHolder
                .arg(strCase)
                .arg(state.caseBox.battery.Value())
                .arg(state.caseBox.isCharging ? textCharging : QString{});
        }
        // clang-format on
        break;
    }
    default:
        APD_ASSERT(false);
    }

    const auto phoneLine = PhoneStatusLine(_phone);
    if (!phoneLine.isEmpty()) {
        toolTipContent = toolTipContent.trimmed() + '\n' + phoneLine;
    }

    const auto toolTip = QString{Config::ProgramName} + '\n' + toolTipContent.trimmed();
    _tray->setToolTip(toolTip);
    emit ToolTipChanged(toolTip);

    // RepaintIcon

    std::optional<QString> iconText;

    do {
        if (minBattery.Available()) {
            const auto drawBattery = [&] {
                switch (_trayIconBatteryBehavior) {
                case Core::Settings::TrayIconBatteryBehavior::Disable:
                    return false;
                case Core::Settings::TrayIconBatteryBehavior::WhenLowBattery:
                    return minBattery.IsLowBattery();
                case Core::Settings::TrayIconBatteryBehavior::Always:
                    return true;
                default:
                    return false;
                }
            }();

            if (drawBattery) {
                iconText = QString::number(minBattery.Value());
                break;
            }
        }

        iconText.reset();
    } while (false);

    const IconRenderState nextIconRenderState{
        .text = iconText,
        .low = minBattery.Available() && minBattery.IsLowBattery(),
    };

    if (_lastIconRenderState == nextIconRenderState) {
        return;
    }

    auto optIcon = GenerateIcon(64, nextIconRenderState.text, nextIconRenderState.low);
    if (optIcon.has_value()) {
        _tray->setIcon(QIcon{QPixmap::fromImage(optIcon.value())});
        _lastIconRenderState = nextIconRenderState;
    }
}

std::optional<QImage>
TrayIcon::GenerateIcon(int size, const std::optional<QString> &optText, bool low)
{
    QImage result{size, size, QImage::Format_ARGB32};
    QPainter painter{&result};

    result.fill(Qt::transparent);

    QSvgRenderer{QString{Config::QrcIconSvg}}.render(&painter);

    painter.setRenderHint(QPainter::Antialiasing);

    painter.save();
    do {
        if (!optText.has_value() || optText->isEmpty()) {
            break;
        }
        const auto &text = optText.value();

        static std::unordered_map<int, std::optional<QFont>> trayIconFonts;

        const auto &adjustFont = [](const QString &family,
                                    int desiredSize) -> std::optional<QFont> {
            int lastHeight = 0;

            for (int i = 1; i < 100; i++) {
                QFont font{family, i};
                font.setBold(true);

                int currentHeight = QFontMetrics{font}.height();
                if (currentHeight == desiredSize ||
                    lastHeight < desiredSize && currentHeight > desiredSize) [[unlikely]]
                {
                    LOG(Info,
                        "Found a suitable font for the tray icon. "
                        "Family: '{}', desiredSize: '{}', fontHeight: '{}', fontSize: '{}'",
                        family, desiredSize, currentHeight, i);
                    return font;
                }
                lastHeight = currentHeight;
            }

            LOG(Warn,
                "Cannot find a suitable font for the tray icon. Family: '{}', desiredSize: "
                "'{}'",
                family, desiredSize);

            return std::nullopt;
        };

        auto textHeight = size * 0.8;

        if (!trayIconFonts.contains(textHeight)) {
            trayIconFonts[textHeight] = adjustFont(qApp->font().family(), textHeight);
        }

        const auto &optFont = trayIconFonts[textHeight];
        if (!optFont.has_value()) {
            break;
        }
        const auto &font = optFont.value();
        const auto &fontMetrics = QFontMetrics{font};

        const auto textWidth = fontMetrics.horizontalAdvance(text);
        textHeight = fontMetrics.height();

        constexpr auto kMargin = QSizeF{2, 0};

        const auto textRect = QRectF{
            (double)size - textWidth - kMargin.width(), size - textHeight - kMargin.height(),
            (double)textWidth, textHeight};
        const auto bgRect = QRectF{
            textRect.left() - kMargin.width(), textRect.top() - kMargin.height(),
            textRect.width() + kMargin.width() * 2, textRect.height() + kMargin.height() * 2};

        // Red only when it is worth attention; a battery shown "always" sits on a quiet badge.
        const auto &colors = Theme::Manager::Instance().Colors();
        painter.setPen(Qt::NoPen);
        painter.setBrush(low ? colors.batteryAlarm : QColor{"#3A3A3C"});
        const qreal radius = bgRect.height() * 0.3;
        painter.drawRoundedRect(bgRect, radius, radius);

        painter.setPen(Qt::white);
        painter.setFont(font);
        painter.drawText(textRect, text);

    } while (false);
    painter.restore();

    return result;
}

void TrayIcon::OnSettingsClicked()
{
    if (!_settingsWindow.isVisible() ||
        _settingsWindow.GetTabCurrentIndex() == _settingsWindow.GetTabLastVisibleIndex())
    {
        _settingsWindow.SetTabIndex(0);
    }

    _settingsWindow.show();
    _settingsWindow.raise();
}

void TrayIcon::OnAboutClicked()
{
    _settingsWindow.SetTabIndex(_settingsWindow.GetTabLastVisibleIndex());
    _settingsWindow.show();
    _settingsWindow.raise();
}

void TrayIcon::OnIconClicked(QSystemTrayIcon::ActivationReason reason)
{
    if (reason == QSystemTrayIcon::Context) {
        ShowContextMenu(QCursor::pos());
        return;
    }
    ExecuteTrayActivation(GetTrayActivationAction(reason, _quickConnect.IsEnabled()));
}

void TrayIcon::ExecuteTrayActivation(TrayActivationAction action)
{
    if (action == TrayActivationAction::QuickConnect) {
        _quickConnect.Request();
        return;
    }

    if (action == TrayActivationAction::ShowMainWindow) {
        ShowMainWindow();
    }
}

void TrayIcon::OnQuickConnectOutcome(Core::QuickConnect::Outcome outcome, const QString &deviceName)
{
    QString text;
    QSystemTrayIcon::MessageIcon icon = QSystemTrayIcon::Information;

    switch (outcome) {
    case Core::QuickConnect::Outcome::Disabled:
        text = tr("Quick connection is disabled.");
        break;
    case Core::QuickConnect::Outcome::NoDevice:
        text = tr("Choose a Bluetooth audio device in Settings first.");
        icon = QSystemTrayIcon::Warning;
        break;
    case Core::QuickConnect::Outcome::DeviceUnavailable:
        text = tr("The selected device is not available. Turn it on or bring it into range.");
        icon = QSystemTrayIcon::Warning;
        break;
    case Core::QuickConnect::Outcome::AlreadyConnected:
    case Core::QuickConnect::Outcome::Connected:
        _notification->Dismiss();
        ShowMainWindow();
        return;
    case Core::QuickConnect::Outcome::RequestStarted:
        text = tr("Connecting to %1...").arg(deviceName);
        break;
    case Core::QuickConnect::Outcome::TimedOut:
        text = tr("Connection to %1 timed out.").arg(deviceName);
        icon = QSystemTrayIcon::Warning;
        break;
    case Core::QuickConnect::Outcome::Failed:
        text = tr("Windows could not connect to %1.").arg(deviceName);
        icon = QSystemTrayIcon::Warning;
        break;
    default:
        return;
    }

    _notification->Show(
        tr("Quick connect"), text, icon == QSystemTrayIcon::Warning,
        outcome == Core::QuickConnect::Outcome::RequestStarted, _tray->geometry());
}

void TrayIcon::ShowMessage(
    const QString &title, const QString &text, QSystemTrayIcon::MessageIcon icon)
{
    _notification->Show(
        title, text, icon == QSystemTrayIcon::Warning || icon == QSystemTrayIcon::Critical, false,
        _tray->geometry());
}

void TrayIcon::OnTrayIconBatteryChanged(Core::Settings::TrayIconBatteryBehavior value)
{
    _trayIconBatteryBehavior = value;
    Repaint();
}

void TrayIcon::OnLowAudioLatencyChanged(bool enabled)
{
    _lowAudioLatency = enabled;
    PublishPanel();
    _settingsWindow.SetLowAudioLatencyChecked(enabled);
}

//
// Phone
//

void TrayIcon::SetPhoneBound(uint64_t address)
{
    _phoneAddress = address;
    _phone = PhoneView{.bound = address != 0, .name = BoundPhoneName()};
    _phoneWatch = {};
    RefreshWatch();
    Repaint();
    emit PhoneViewChanged(_phone);
}

void TrayIcon::SetPhoneConnected(const QString &name)
{
    _phone.connected = true;
    _phone.name = name.isEmpty() ? BoundPhoneName() : name;
    _phone.status.reset();
    // The phone tells about its watch right after the hello.
    _phoneWatch = {};
    RefreshWatch();
    Repaint();
    emit PhoneViewChanged(_phone);
}

void TrayIcon::SetPhoneDisconnected()
{
    _phone.connected = false;
    _phone.status.reset();
    // The phone's report goes with it; this computer's own connection may take over.
    _phoneWatch = {};
    RefreshWatch();
    Repaint();
    emit PhoneViewChanged(_phone);
}

void TrayIcon::UpdatePhoneStatus(const Core::Phone::Status &status)
{
    if (!_phone.connected) {
        return;
    }
    _phone.status = status;
    Repaint();
    emit PhoneViewChanged(_phone);
}

void TrayIcon::UpdatePairedPhones(const QList<Core::Phone::DeviceSummary> &phones)
{
    _pairedPhones = phones;
    if (_phone.bound && !_phone.connected) {
        _phone.name = BoundPhoneName();
        Repaint();
        emit PhoneViewChanged(_phone);
    }
    PublishPanel();
}

void TrayIcon::UpdateWatch(const Core::Phone::Watch &watch)
{
    if (!_phone.connected) {
        return;
    }
    _phoneWatch = watch;
    RefreshWatch();
    PublishPanel();
}

void TrayIcon::UpdateDirectWatch(const Core::Watch::DirectState &state)
{
    _directWatch = state;
    RefreshWatch();
    PublishPanel();
}

void TrayIcon::RefreshWatch()
{
    const auto view = MergeWatchView(_phone.connected, _phoneWatch, _directWatch);
    if (view == _watch) {
        return;
    }
    _watch = view;
    emit WatchViewChanged(_watch);
}

QString TrayIcon::BoundPhoneName() const
{
    for (const auto &phone : _pairedPhones) {
        if (phone.address == _phoneAddress) {
            return phone.name;
        }
    }
    return {};
}

void TrayIcon::PublishPanel()
{
    TrayPanelInput input{
        .status = _status,
        .budsState = _budsState,
        .devices = _devices,
        .phone = _phone,
        .phoneAddress = _phoneAddress,
        .phoneNotifications = _phoneNotifications,
        .watch = _watch,
        .lowAudioLatency = _lowAudioLatency,
        .nowMs = QDateTime::currentMSecsSinceEpoch(),
    };
    for (const auto &phone : _pairedPhones) {
        input.pairedPhones.append({.address = phone.address, .name = phone.name});
    }
    _panel->SetPresentation(PresentTrayPanel(input));
}

void TrayIcon::ShowPhoneNotification(const Core::Phone::Notification &notification)
{
    // The snapshot after connecting is what already sits on the phone, and silent updates of a
    // notification were announced before.
    if (notification.snapshot || !notification.alert ||
        !Core::Settings::GetCurrent().phone_notifications)
    {
        return;
    }

    QIcon icon;
    if (!notification.iconPng.isEmpty()) {
        QPixmap pixmap;
        if (pixmap.loadFromData(notification.iconPng, "PNG")) {
            icon = QIcon{pixmap};
        }
    }
    if (icon.isNull()) {
        icon = qApp->windowIcon();
    }

    // Shell_NotifyIcon keeps 63 characters of the title and 255 of the text, and shows nothing
    // for an empty text.
    auto title = Core::Phone::DisplayTitle(notification);
    auto text = notification.text.trimmed();
    if (text.isEmpty()) {
        text = title;
        title = notification.appName;
    }
    if (title.size() > 63) {
        title = title.left(62) + QChar{0x2026};
    }
    if (text.size() > 255) {
        text = text.left(254) + QChar{0x2026};
    }
    _tray->showMessage(title, text, icon, 8000);
}

} // namespace Gui
