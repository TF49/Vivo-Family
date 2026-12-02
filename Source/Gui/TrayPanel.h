//
// VivoPods - part of Vivo Family.
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//

#pragma once

#include <functional>
#include <optional>

#include <QPointer>
#include <QVBoxLayout>
#include <QWidget>

#include "TrayPanelPresentation.h"

namespace Gui {

namespace Widget {
class PanelRow;
class SegmentedControl;
} // namespace Widget

// The panel the tray icon opens on a right click, in place of a context menu. Laid out like the
// menu bar menus of macOS: sections of device rows, with the switches people reach for most
// right there instead of behind submenus. It closes like a menu: on a click outside or Esc,
// and after an action that leaves it (switching earbuds, opening the settings, ...).
class TrayPanel : public QWidget
{
    Q_OBJECT

public:
    static constexpr int kWidth = 300;

    explicit TrayPanel(QWidget *parent = nullptr);

    void SetPresentation(const TrayPanelPresentation &presentation);
    const TrayPanelPresentation &Presentation() const
    {
        return _presentation;
    }

    // Opens above `anchor` (where the tray icon was clicked), kept on that screen.
    void Popup(const QPoint &anchor);
    bool IsPhoneListExpanded() const
    {
        return _phoneExpanded;
    }

Q_SIGNALS:
    void SwitchDeviceRequested(uint64_t address);
    void AddDeviceRequested();
    void NoiseModeRequested(Core::Buds::NoiseMode mode);
    // 0 stops using a phone.
    void PhoneChosen(uint64_t address);
    // The phone list was opened; the paired phones are worth looking up again.
    void PhoneChoicesRequested();
    void PhoneNotificationsToggled(bool enabled);
    void LowAudioLatencyToggled(bool enabled);
    void SettingsRequested();
    void AboutRequested();
    void QuitRequested();

protected:
    void paintEvent(QPaintEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    QVBoxLayout *_layout;
    TrayPanelPresentation _presentation;
    bool _phoneExpanded{false};
    // The panel's bottom edge stays put while it grows or shrinks in place.
    std::optional<int> _bottom;
    QPointer<Widget::SegmentedControl> _noiseControl;

    void Rebuild();
    void FitToContent();
    Widget::PanelRow *AddRow(const QString &objectName);
    void AddSectionTitle(const QString &text);
    void AddSeparator();
    // Runs `action` after closing, the way a menu item does.
    void CloseThen(std::function<void()> action);
};

} // namespace Gui
