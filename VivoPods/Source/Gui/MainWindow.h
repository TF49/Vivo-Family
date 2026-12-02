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

#include <atomic>
#include <chrono>
#include <memory>
#include <thread>

#include <QDialog>
#include <QGraphicsOpacityEffect>
#include <QPropertyAnimation>
#include <QTimer>

#include "ui_MainWindow.h"

#include "Utils.h"
#include "MainWindowPresentation.h"
#include "PopupPresentation.h"
#include "../Core/Buds.h"
#include "Base.h"
#include "DeviceBinding.h"
#include "Widget/Battery.h"
#include "Widget/CloseButton.h"
#include "Widget/DeviceScene.h"
#include "Widget/PhoneRow.h"
#include "Widget/PopupReveal.h"
#include "Widget/SnapshotFade.h"
#include "Widget/Transition.h"
#include "Widget/SegmentedControl.h"
#include "Widget/WatchRow.h"

namespace Gui {

class MainWindow : public QDialog
{
    Q_OBJECT

public:
    // How long the earbuds get to confirm a noise mode switch before the control reverts.
    static constexpr std::chrono::milliseconds kNoiseConfirmTimeout{2500};

    MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

    void Show();
    void ShowWithoutActivating();

    // The card on screen, in global coordinates: the window is as tall as the tallest card and
    // the card sits at its bottom, as tall as what it shows.
    QRect CardGeometry() const;

    void UpdateState(const Core::Buds::State &state);
    void Available();
    void Unavailable();
    void Disconnect();
    void Bind();
    void Unbind();
    // The bound phone, shown in a row at the bottom of the card.
    void UpdatePhone(const PhoneView &view);
    // The watch (through the phone, or connected directly), in a row under the phone's.
    void UpdateWatch(const WatchView &view);

Q_SIGNALS:
    void UpdateStateSafely(const Core::Buds::State &state);
    void AvailableSafely();
    void UnavailableSafely();
    void DisconnectSafely();
    void BindSafely();
    void UnbindSafely();
    void ShowWithoutActivatingSafely();
    void HideSafely();
    // The earbuds colours changed in the settings.
    void DeviceColorsChangedSafely();
    void NoiseModeRequested(Core::Buds::NoiseMode mode);

private:
    enum class HintTone { Normal, Success, Warning };

    // The window is as tall as the tallest card (`MaxPopupHeight`); the card sits at its bottom,
    // as tall as the modules it shows (`PopupLayout`).
    constexpr static QSize _screenMargin{24, 24};
    constexpr static int _deviceLabelMaximumPointSize = 17;
    constexpr static int _deviceLabelMinimumPointSize = 13;
    constexpr static int _ringDiameter = 46;

    Ui::MainWindow _ui;

    std::unique_ptr<Widget::PopupReveal> _reveal = std::make_unique<Widget::PopupReveal>();
    QPixmap _revealSnapshot;
    // Smooth the changes inside the open popup; see `Animating`.
    Widget::Transition *_phoneBatteryTransition{nullptr};
    Widget::Transition *_watchBatteryTransition{nullptr};
    Widget::Transition *_leftBatteryTransition{nullptr};
    Widget::Transition *_rightBatteryTransition{nullptr};
    Widget::Transition *_caseBatteryTransition{nullptr};
    Widget::Transition *_statusTransition{nullptr};
    Widget::Transition *_hintTransition{nullptr};
    Widget::Transition *_noiseTransition{nullptr};
    Widget::Transition *_noiseTitleTransition{nullptr};
    // The card height, eased towards `_cardTarget` while it is on screen.
    qreal _cardHeight{0};
    int _cardTarget{0};
    // Where the modules and their content sit for what is shown now.
    PopupLayout _layout;
    QVariantAnimation *_cardAnimation{nullptr};
    // The old theme dissolving into the new one.
    Widget::SnapshotFade *_themeFade{nullptr};
    QPixmap _themeSnapshot;
    QTimer *_autoHideTimer = new QTimer{this};
    QTimer *_noiseConfirmTimer = new QTimer{this};
    QTimer *_hintTimer = new QTimer{this};
    Widget::CloseButton *_closeButton;
    Widget::DeviceScene *_scene;
    Widget::SegmentedControl *_noiseControl;
    // The noise module's heading; a hint takes its place while there is one.
    QLabel *_noiseTitle{nullptr};
    Widget::Battery *_phoneBattery{nullptr};
    Widget::Battery *_watchBattery{nullptr};
    Widget::Battery *_leftBattery{nullptr};
    Widget::Battery *_rightBattery{nullptr};
    Widget::Battery *_caseBattery{nullptr};
    Widget::PhoneRow *_phoneRow{nullptr};
    Widget::Transition *_phoneTransition{nullptr};
    PhoneView _phoneView;
    Widget::WatchRow *_watchRow{nullptr};
    Widget::Transition *_watchTransition{nullptr};
    WatchView _watchView;
    // Ages the watch's heart rate while it is shown, until it is too old to show.
    QTimer *_watchClock = new QTimer{this};

    ButtonAction _buttonAction{ButtonAction::NoButton};
    MainWindowViewModel _viewModel;
    std::optional<MainWindowPresentation> _lastPresentation;
    std::optional<Core::Buds::NoiseMode> _pendingNoiseMode;
    // A short-lived message (switching, switched, no answer) shown over the standing hint.
    bool _transientHint{false};
    bool _isVisible{false};
    bool _autoHideRequested{false};
    bool _grabbingSnapshot{false};
    DeviceBinder *_binder = new DeviceBinder{this};

    void ChangeButtonAction(ButtonAction action);
    void UpdateStatusLine(const MainWindowPresentation &presentation);
    void UpdateScene(const MainWindowPresentation &presentation);
    void UpdateBatteries(const std::vector<DeviceRingPresentation> &rings);
    void UpdateNoiseControl(const MainWindowPresentation &presentation);
    void UpdateWatchRow(const WatchRowPresentation &presentation);
    void ShowHint(const QString &text, HintTone tone, std::chrono::milliseconds duration);
    void ShowStandingHint();
    void ControlAutoHideTimer(bool start);
    void Repaint();
    // Whether changes are animated: only while the popup is on screen.
    bool Animating() const;
    void ApplyTheme();
    void FitDeviceLabelFont(const QString &text);
    // Puts the widgets where `_layout` says.
    void ApplyLayout();
    QColor ModuleColor() const;

    static QString NoiseModeName(Core::Buds::NoiseMode mode);

    void OnAppStateChanged(Qt::ApplicationState state);
    void OnButtonClicked();
    void OnNoiseSegmentClicked(int index);
    void OnNoiseConfirmTimeout();

    void DoHide();
    void BeginShow();
    void Reveal(bool activate);
    void SetCardTarget(int height, bool animate);
    void ApplyCardHeight(qreal height);
    QRect CardRect() const;
    // The gauges fill up one after another as the card opens.
    void PlayBatteryIntro();
    // Where the bands of content begin, for a card as tall as it is now.
    QList<qreal> RevealBands() const;
    // The card as the reveal draws it, without the outline the reveal adds itself.
    QPixmap GrabSnapshot();
    QPoint TargetPosition() const;
    void paintEvent(QPaintEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

    UTILS_QT_DISABLE_ESC_QUIT(QDialog);
    UTILS_QT_REGISTER_LANGUAGECHANGE(QDialog, [this] {
        _ui.retranslateUi(this);
        _noiseTitle->setText(tr("Noise control"));
        for (int i = 0; i < _noiseControl->Count(); ++i) {
            _noiseControl->SetSegmentText(i, NoiseModeName(static_cast<Core::Buds::NoiseMode>(i)));
        }
        Repaint();
    });
};
} // namespace Gui
