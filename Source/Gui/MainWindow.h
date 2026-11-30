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
#include "../Core/Buds.h"
#include "Base.h"
#include "DeviceBinding.h"
#include "Widget/Battery.h"
#include "Widget/CloseButton.h"
#include "Widget/DeviceScene.h"
#include "Widget/PopupReveal.h"
#include "Widget/SnapshotFade.h"
#include "Widget/Transition.h"
#include "Widget/SegmentedControl.h"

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

    constexpr static QSize _windowSize{320, 372};
    // How tall the card is for what it shows: everything with noise control; earbuds without a
    // reported noise mode; the bind button; just the picture while none is connected.
    constexpr static int _cardFullHeight = 372;
    constexpr static int _cardBatteriesHeight = 296;
    constexpr static int _cardButtonHeight = 288;
    constexpr static int _cardPictureHeight = 228;
    // Where the bands of content that arrive one by one begin, in the card.
    constexpr static qreal _revealBands[] = {84, 208, 272};
    constexpr static QSize _screenMargin{24, 24};
    constexpr static qreal _windowCornerRadius = 32.0;
    constexpr static int _deviceLabelMaximumPointSize = 17;
    constexpr static int _deviceLabelMinimumPointSize = 12;
    constexpr static int _titleFirstLineCentreY = 40;
    constexpr static int _titleMaximumWidth = 200;
    // Where the gauges' widgets start: the rings themselves begin `kRingHaloRoom` lower.
    constexpr static int _batteryTop = 212 - Widget::Battery::kRingHaloRoom;

    Ui::MainWindow _ui;

    std::unique_ptr<Widget::PopupReveal> _reveal = std::make_unique<Widget::PopupReveal>();
    QPixmap _revealSnapshot;
    // Smooth the changes inside the open popup; see `Animating`.
    Widget::Transition *_leftBatteryTransition{nullptr};
    Widget::Transition *_rightBatteryTransition{nullptr};
    Widget::Transition *_caseBatteryTransition{nullptr};
    Widget::Transition *_statusTransition{nullptr};
    Widget::Transition *_hintTransition{nullptr};
    Widget::Transition *_noiseTransition{nullptr};
    // The card height, eased towards `_cardTarget` while it is on screen.
    qreal _cardHeight{_cardFullHeight};
    int _cardTarget{_cardFullHeight};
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
    Widget::Battery *_leftBattery{nullptr};
    Widget::Battery *_rightBattery{nullptr};
    Widget::Battery *_caseBattery{nullptr};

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
    void UpdateBatteries(const MainWindowPresentation &presentation);
    void UpdateNoiseControl(const MainWindowPresentation &presentation);
    void ShowHint(const QString &text, HintTone tone, std::chrono::milliseconds duration);
    void ShowStandingHint();
    void ControlAutoHideTimer(bool start);
    void Repaint();
    // Whether changes are animated: only while the popup is on screen.
    bool Animating() const;
    void ApplyTheme();
    void FitDeviceLabelFont(const QString &text);

    static QString NoiseModeName(Core::Buds::NoiseMode mode);

    void OnAppStateChanged(Qt::ApplicationState state);
    void OnButtonClicked();
    void OnNoiseSegmentClicked(int index);
    void OnNoiseConfirmTimeout();

    void DoHide();
    void BeginShow();
    void Reveal(bool activate);
    int CardHeightFor(const MainWindowPresentation &presentation) const;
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
        for (int i = 0; i < _noiseControl->Count(); ++i) {
            _noiseControl->SetSegmentText(i, NoiseModeName(static_cast<Core::Buds::NoiseMode>(i)));
        }
        Repaint();
    });
};
} // namespace Gui
