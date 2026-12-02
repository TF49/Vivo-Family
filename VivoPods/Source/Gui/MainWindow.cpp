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

#include "MainWindow.h"

#include <array>

#include <QCloseEvent>
#include <QCursor>
#include <QDateTime>
#include <QPainterPath>
#include <QFontMetrics>
#include <QMessageBox>
#include <QPainter>
#include <QScreen>

#include <Config.h>
#include "../Helper.h"
#include "../Error.h"
#include "../Core/Settings.h"
#include "Motion.h"
#include "Theme.h"

using namespace std::chrono_literals;

namespace Gui {

MainWindow::MainWindow(QWidget *parent) : QDialog{parent}
{
    qRegisterMetaType<Core::Buds::State>("Core::Buds::State");
    qRegisterMetaType<Core::Buds::NoiseMode>("Core::Buds::NoiseMode");

    _closeButton = new Widget::CloseButton{this};

    _ui.setupUi(this);

    setFixedSize(PopupMetrics::kWidth, MaxPopupHeight());
    _ui.content->resize(size());
    _cardHeight = _cardTarget = height();
    _layout = LayoutPopup({});
    setWindowFlags(windowFlags() | Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);

    // A translucent backing store retains fractional edge alpha. Native window regions and
    // QBitmap masks are binary and produce visibly stepped corners, especially above 100% DPI.
    setAttribute(Qt::WA_TranslucentBackground);
    setAutoFillBackground(false);
    setProperty(Theme::Manager::kSkipDwmProperty, true);

    _ui.pushButton->setProperty("cssClass", "accent");
    _ui.pushButton->setProperty("shape", "capsule");
    _ui.pushButton->setCursor(Qt::PointingHandCursor);

    auto titleFont = _ui.deviceLabel->font();
    titleFont.setWeight(QFont::Bold);
    _ui.deviceLabel->setFont(titleFont);
    _ui.deviceLabel->setTextFormat(Qt::PlainText);
    _ui.deviceLabel->setWordWrap(false);
    _ui.deviceLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    _ui.deviceLabel->setProperty("fontRole", "display");

    for (auto *label : {_ui.statusLabel, _ui.hintLabel}) {
        auto font = label->font();
        font.setPointSizeF(label == _ui.statusLabel ? 9.0 : 8.5);
        label->setFont(font);
        label->setTextFormat(Qt::PlainText);
        label->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    }

    _scene = new Widget::DeviceScene{_ui.sceneContainer};
    _scene->move(0, 0);

    _cardAnimation = new QVariantAnimation{this};
    _cardAnimation->setDuration(Motion::kGentle);
    _cardAnimation->setEasingCurve(Motion::Enter());
    connect(_cardAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        ApplyCardHeight(v.toReal());
    });
    _themeFade = new Widget::SnapshotFade{this};

    _noiseControl = new Widget::SegmentedControl{_ui.noiseContainer};
    _noiseControl->SetStyle(Widget::SegmentedControl::Style::Round);
    _noiseControl->AddSegment(
        Widget::SegmentedControl::Icon::NoiseCancelling,
        NoiseModeName(Core::Buds::NoiseMode::NoiseCancelling));
    _noiseControl->AddSegment(
        Widget::SegmentedControl::Icon::Off, NoiseModeName(Core::Buds::NoiseMode::Off));
    _noiseControl->AddSegment(
        Widget::SegmentedControl::Icon::Transparency,
        NoiseModeName(Core::Buds::NoiseMode::Transparency));

    _noiseTitle = new QLabel{tr("Noise control"), _ui.content};
    {
        auto font = _noiseTitle->font();
        font.setPointSizeF(9.0);
        font.setWeight(QFont::DemiBold);
        _noiseTitle->setFont(font);
        _noiseTitle->setTextFormat(Qt::PlainText);
        _noiseTitle->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    }

    // The batteries module: the iOS Batteries widget's rings, each with its device inside.
    _phoneBattery = new Widget::Battery{_ui.content};
    _watchBattery = new Widget::Battery{_ui.content};
    _leftBattery = new Widget::Battery{_ui.content};
    _rightBattery = new Widget::Battery{_ui.content};
    _caseBattery = new Widget::Battery{_ui.content};
    for (auto *battery : {_phoneBattery, _watchBattery, _leftBattery, _rightBattery, _caseBattery})
    {
        battery->setShape(Widget::Battery::Shape::Ring);
        battery->setTextPadding(6);
        battery->setBatterySize(_ringDiameter, _ringDiameter);
        battery->setAnimated(true);
    }
    _phoneBattery->setGlyph(Widget::Battery::Glyph::Phone);
    _watchBattery->setGlyph(Widget::Battery::Glyph::Watch);
    _leftBattery->setGlyph(Widget::Battery::Glyph::LeftEarbud);
    _leftBattery->setBadge(Widget::Battery::Badge::Left);
    _rightBattery->setGlyph(Widget::Battery::Glyph::RightEarbud);
    _rightBattery->setBadge(Widget::Battery::Badge::Right);
    _caseBattery->setGlyph(Widget::Battery::Glyph::Case);
    _ui.layoutClose->addWidget(_closeButton);

    _phoneBatteryTransition = new Widget::Transition{_phoneBattery};
    _phoneBatteryTransition->SetShown(false, false);
    _watchBatteryTransition = new Widget::Transition{_watchBattery};
    _watchBatteryTransition->SetShown(false, false);
    _leftBatteryTransition = new Widget::Transition{_leftBattery};
    _rightBatteryTransition = new Widget::Transition{_rightBattery};
    _caseBatteryTransition = new Widget::Transition{_caseBattery};
    _statusTransition = new Widget::Transition{_ui.statusLabel};
    _statusTransition->SetRise(6);
    _hintTransition = new Widget::Transition{_ui.hintLabel};
    _hintTransition->SetRise(6);
    _noiseTransition = new Widget::Transition{_ui.noiseContainer};
    _noiseTitleTransition = new Widget::Transition{_noiseTitle};
    _noiseTitleTransition->SetRise(6);
    _noiseTitleTransition->SetShown(false, false);

    _phoneRow = new Widget::PhoneRow{_ui.content};
    _phoneTransition = new Widget::Transition{_phoneRow};
    _phoneTransition->SetShown(false, false);

    _watchRow = new Widget::WatchRow{_ui.content};
    _watchTransition = new Widget::Transition{_watchRow};
    _watchTransition->SetShown(false, false);

    ApplyTheme();
    connect(&Theme::Manager::Instance(), &Theme::Manager::AboutToChange, this, [this] {
        // Picture the card in its old colours, to dissolve them into the new ones.
        _themeSnapshot = Animating() ? grab(CardRect()) : QPixmap{};
    });
    connect(&Theme::Manager::Instance(), &Theme::Manager::Changed, this, [this] {
        ApplyTheme();
        if (!_themeSnapshot.isNull()) {
            _themeFade->Play(_themeSnapshot, CardRect(), Motion::kGentle);
            _themeSnapshot = {};
        }
    });

    connect(qApp, &QGuiApplication::applicationStateChanged, this, &MainWindow::OnAppStateChanged);
    connect(_ui.pushButton, &QPushButton::clicked, this, &MainWindow::OnButtonClicked);
    connect(_closeButton, &Widget::CloseButton::clicked, this, &MainWindow::DoHide);
    connect(
        _noiseControl, &Widget::SegmentedControl::SegmentClicked, this,
        &MainWindow::OnNoiseSegmentClicked);

    connect(this, &MainWindow::UpdateStateSafely, this, &MainWindow::UpdateState);
    connect(this, &MainWindow::AvailableSafely, this, &MainWindow::Available);
    connect(this, &MainWindow::UnavailableSafely, this, &MainWindow::Unavailable);
    connect(this, &MainWindow::DisconnectSafely, this, &MainWindow::Disconnect);
    connect(this, &MainWindow::BindSafely, this, &MainWindow::Bind);
    connect(this, &MainWindow::UnbindSafely, this, &MainWindow::Unbind);
    connect(
        this, &MainWindow::ShowWithoutActivatingSafely, this, &MainWindow::ShowWithoutActivating);
    connect(this, &MainWindow::HideSafely, this, &MainWindow::DoHide);
    connect(this, &MainWindow::DeviceColorsChangedSafely, this, &MainWindow::Repaint);

    _autoHideTimer->setObjectName("autoHideTimer");
    _autoHideTimer->callOnTimeout([this] { DoHide(); });
    _noiseConfirmTimer->setSingleShot(true);
    _noiseConfirmTimer->callOnTimeout(this, &MainWindow::OnNoiseConfirmTimeout);
    _watchClock->setObjectName("watchClock");
    _watchClock->setInterval(15s);
    _watchClock->callOnTimeout([this] {
        UpdateWatchRow(PresentWatchRow(_watchView, QDateTime::currentMSecsSinceEpoch()));
    });
    _hintTimer->setSingleShot(true);
    _hintTimer->callOnTimeout([this] {
        _transientHint = false;
        ShowStandingHint();
    });

    Repaint();
}

MainWindow::~MainWindow() = default;

void MainWindow::UpdateState(const Core::Buds::State &state)
{
    LOG(Trace, "MainWindow::UpdateState");

    _viewModel.UpdateState(state);
    Repaint();
}

void MainWindow::Available()
{
    LOG(Info, "MainWindow::Available");

    _viewModel.Available();
    Repaint();
}

void MainWindow::Unavailable()
{
    LOG(Info, "MainWindow::Unavailable");

    _viewModel.Unavailable();
    Repaint();
}

void MainWindow::Disconnect()
{
    LOG(Info, "MainWindow::Disconnect");

    _viewModel.Disconnect();
    Repaint();
}

void MainWindow::Bind()
{
    LOG(Info, "MainWindow::Bind");

    _viewModel.Bind();
    Repaint();
}

void MainWindow::Unbind()
{
    LOG(Info, "MainWindow::Unbind");

    _viewModel.Unbind();
    Repaint();
}

void MainWindow::UpdatePhone(const PhoneView &view)
{
    if (view == _phoneView) {
        return;
    }
    _phoneView = view;
    Repaint();
}

void MainWindow::UpdateWatch(const WatchView &view)
{
    if (view == _watchView) {
        return;
    }
    _watchView = view;
    Repaint();
}

void MainWindow::UpdateWatchRow(const WatchRowPresentation &presentation)
{
    _watchRow->SetPresentation(presentation);
    // A heart rate on show is aged once in a while, until it is too old to show.
    if (presentation.heartRate.isEmpty()) {
        _watchClock->stop();
    }
    else if (!_watchClock->isActive()) {
        _watchClock->start();
    }
}

QString MainWindow::NoiseModeName(Core::Buds::NoiseMode mode)
{
    switch (mode) {
    case Core::Buds::NoiseMode::NoiseCancelling:
        return tr("Noise cancelling");
    case Core::Buds::NoiseMode::Off:
        return tr("Off");
    case Core::Buds::NoiseMode::Transparency:
        return tr("Transparency");
    }
    return {};
}

void MainWindow::ChangeButtonAction(ButtonAction action)
{
    _buttonAction = action;

    switch (action) {
    case ButtonAction::NoButton:
        _ui.pushButton->setText("");
        _ui.pushButton->hide();
        return;

    case ButtonAction::Bind:
        _ui.pushButton->setText(tr("Bind to vivo earbuds"));
        break;

    default:
        FatalError(std::format("Unhandled ButtonAction: '{}'", Helper::ToUnderlying(action)), true);
    }

    _ui.pushButton->show();
}

void MainWindow::Repaint()
{
    const auto presentation = _viewModel.Present();
    const bool hadDevice =
        _lastPresentation.has_value() && _lastPresentation->deviceModel.has_value();
    // Changes are animated while the popup is on screen; earbuds that just connected come out of
    // the case they were drawn in.
    const bool animate =
        Animating() && _lastPresentation.has_value() && presentation.deviceModel.has_value();
    _lastPresentation = presentation;

    const auto rings = PresentDeviceRings(presentation, _phoneView, _watchView);
    const auto phone = PresentPhoneRow(_phoneView);
    const auto watch = PresentWatchRow(_watchView, QDateTime::currentMSecsSinceEpoch());
    _layout = LayoutPopup({
        .bindButton = presentation.buttonAction != ButtonAction::NoButton,
        .batteries = !rings.empty(),
        .noise = presentation.deviceModel.has_value() && presentation.noiseMode.has_value(),
        .phone = phone.visible,
        // Also without a phone: this computer may know the watch itself.
        .watch = watch.visible,
    });
    ApplyLayout();
    SetCardTarget(_layout.cardHeight, Animating());

    FitDeviceLabelFont(presentation.title);
    ChangeButtonAction(presentation.buttonAction);
    UpdateStatusLine(presentation);

    // Drawn in the colour picked for these earbuds; the dimmed hint keeps the last one.
    if (presentation.deviceModel.has_value()) {
        _scene->SetColor(
            Core::Buds::ColorOf(
                Core::Settings::GetCurrent().device_colors, presentation.deviceAddress),
            Animating());
    }

    // The scene stays as a drained, floating hint of the earbuds while none is connected, and
    // lights up when they connect.
    _scene->SetDormant(!presentation.deviceModel.has_value(), Animating());
    if (presentation.deviceModel.has_value() && presentation.wear != WearSummary::Unknown) {
        const auto &scene = presentation.scene;
        _scene->SetPlacement(
            {scene.leftInCase, scene.rightInCase, scene.leftInEar, scene.rightInEar}, animate);
    }
    else if (presentation.deviceModel.has_value()) {
        _scene->SetPlacement({false, false, true, true}, animate);
    }
    else {
        // Earbuds that disconnect in view are put back into the case as it drains.
        _scene->SetPlacement({true, true, false, false}, Animating() && hadDevice);
    }

    UpdateBatteries(rings);
    UpdateNoiseControl(presentation);
    _phoneRow->SetPresentation(phone);
    _phoneTransition->SetShown(phone.visible, Animating());
    UpdateWatchRow(watch);
    _watchTransition->SetShown(_layout.watch.has_value(), Animating());
    update();
}

bool MainWindow::Animating() const
{
    return _isVisible && isVisible() && Motion::Enabled();
}

void MainWindow::ApplyLayout()
{
    // Moved without animation, so the content stays on the module cards drawn underneath.
    _statusTransition->MoveTo(_layout.status.topLeft(), false);
    _ui.statusLabel->resize(_layout.status.size());
    _ui.closeContainer->setGeometry(_layout.close);
    _ui.sceneContainer->setGeometry(_layout.scene);
    if (_layout.bindButton.has_value()) {
        _ui.pushButton->setGeometry(*_layout.bindButton);
    }
    if (_layout.noise.has_value()) {
        _noiseTransition->MoveTo(_layout.noiseControl.topLeft(), false);
        _ui.noiseContainer->resize(_layout.noiseControl.size());
        _noiseControl->setGeometry(QRect{QPoint{}, _layout.noiseControl.size()});
        _noiseTitleTransition->MoveTo(_layout.noiseTitle.topLeft(), false);
        _noiseTitle->resize(_layout.noiseTitle.size());
        _hintTransition->MoveTo(_layout.noiseTitle.topLeft(), false);
        _ui.hintLabel->resize(_layout.noiseTitle.size());
    }
    if (_layout.phone.has_value()) {
        _phoneTransition->MoveTo(_layout.phone->topLeft(), false);
        _phoneRow->resize(_layout.phone->size());
    }
    if (_layout.watch.has_value()) {
        _watchTransition->MoveTo(_layout.watch->topLeft(), false);
        _watchRow->resize(_layout.watch->size());
    }
}

QColor MainWindow::ModuleColor() const
{
    // One step off the panel, like the modules of Control Center.
    const auto &colors = Theme::Manager::Instance().Colors();
    return colors.dark ? colors.mainSurface.lighter(150) : colors.mainSurface.darker(105);
}

void MainWindow::SetCardTarget(int height, bool animate)
{
    const bool running = _cardAnimation->state() == QAbstractAnimation::Running;
    if (height == _cardTarget && (running || qFuzzyCompare(_cardHeight, height))) {
        return;
    }
    _cardTarget = height;
    _cardAnimation->stop();
    if (!animate) {
        ApplyCardHeight(height);
        // Still opening: the growing card follows to its new size.
        if (_isVisible && !isVisible() && _reveal->IsExpanding()) {
            _reveal->SetBands(RevealBands());
            _reveal->Retarget(CardGeometry());
        }
        return;
    }
    _cardAnimation->setStartValue(_cardHeight);
    _cardAnimation->setEndValue(static_cast<qreal>(height));
    _cardAnimation->start();
}

void MainWindow::ApplyCardHeight(qreal height)
{
    // The card keeps its bottom edge and grows upwards, so the content rides on its top.
    _cardHeight = height;
    _ui.content->move(0, qRound(this->height() - height));
    update();
}

QRect MainWindow::CardRect() const
{
    const int top = qRound(height() - _cardHeight);
    return {0, top, width(), height() - top};
}

QRect MainWindow::CardGeometry() const
{
    const int height = _cardTarget;
    return {pos() + QPoint{0, this->height() - height}, QSize{width(), height}};
}

QList<qreal> MainWindow::RevealBands() const
{
    // The modules arrive one by one, top to bottom.
    QList<qreal> bands;
    for (const auto &module : _layout.Modules()) {
        if (module.top() < _cardHeight) {
            bands.append(module.top());
        }
    }
    return bands;
}

void MainWindow::PlayBatteryIntro()
{
    // After the card has mostly grown, left to right.
    int delay = 160;
    for (auto *battery : {_phoneBattery, _watchBattery, _leftBattery, _rightBattery, _caseBattery})
    {
        if (!battery->isHidden()) {
            battery->playIntro(delay);
            delay += 70;
        }
    }
}

void MainWindow::UpdateStatusLine(const MainWindowPresentation &presentation)
{
    QString text;
    if (presentation.deviceModel.has_value()) {
        switch (presentation.wear) {
        case WearSummary::BothInEar:
            text = tr("Both earbuds in use");
            break;
        case WearSummary::LeftInEar:
            text = tr("Left earbud in use");
            break;
        case WearSummary::RightInEar:
            text = tr("Right earbud in use");
            break;
        case WearSummary::InCase:
            text = tr("In the charging case");
            break;
        case WearSummary::OutOfCase:
            text = tr("Out of the case");
            break;
        case WearSummary::Unknown:
            text = tr("Connected");
            break;
        }
    }
    else {
        switch (presentation.status) {
        case Status::Disconnected:
            text = tr("Connect your earbuds to this PC to see their status");
            break;
        case Status::Unbind:
            text = tr("Bind your earbuds to get started");
            break;
        case Status::Unavailable:
            text = tr("Bluetooth is not available");
            break;
        default:
            break;
        }
    }
    if (text != _ui.statusLabel->text() && !text.isEmpty()) {
        _ui.statusLabel->setText(text);
        _statusTransition->Refresh(Animating());
    }
    _statusTransition->SetShown(!text.isEmpty(), Animating());
}

void MainWindow::UpdateBatteries(const std::vector<DeviceRingPresentation> &rings)
{
    const bool animate = Animating();
    // In the order of `DeviceGlyph`.
    const std::array<std::pair<Widget::Battery *, Widget::Transition *>, 5> widgets{{
        {_phoneBattery, _phoneBatteryTransition},
        {_watchBattery, _watchBatteryTransition},
        {_leftBattery, _leftBatteryTransition},
        {_rightBattery, _rightBatteryTransition},
        {_caseBattery, _caseBatteryTransition},
    }};
    std::array<const DeviceRingPresentation *, 5> byGlyph{};
    for (const auto &ring : rings) {
        byGlyph[static_cast<size_t>(ring.glyph)] = &ring;
    }

    std::vector<std::pair<Widget::Battery *, Widget::Transition *>> shown;
    for (size_t i = 0; i < widgets.size(); ++i) {
        const auto &[widget, transition] = widgets[i];
        const auto *ring = byGlyph[i];
        if (ring == nullptr) {
            transition->SetShown(false, animate);
            continue;
        }
        const bool appearing = widget->isHidden();
        widget->setCharging(ring->charging);
        widget->setValue(ring->value);
        // A ring that turns up in view (the case reports in) fills like the others did.
        if (appearing && animate) {
            widget->playIntro(Widget::Transition::kFadeDuration / 2);
        }
        shown.emplace_back(widget, transition);
    }
    if (!_layout.batteries.has_value()) {
        return;
    }

    // One centred row with the rings an equal step apart.
    const QRect module = *_layout.batteries;
    const int count = static_cast<int>(shown.size());
    const int step = (std::min)(76, module.width() / (std::max)(count, 1));
    const qreal firstCenter = module.left() + module.width() / 2.0 - step * (count - 1) / 2.0;
    for (int i = 0; i < count; ++i) {
        const auto &[widget, transition] = shown[i];
        const int centerX = qRound(firstCenter + step * i);
        // A ring that appears takes its place first and fades in there; the others glide over.
        transition->MoveTo({centerX - widget->width() / 2, module.top() + 8}, animate);
        transition->SetShown(true, animate);
    }
}

void MainWindow::UpdateNoiseControl(const MainWindowPresentation &presentation)
{
    const bool visible = presentation.deviceModel.has_value() && presentation.noiseMode.has_value();
    _noiseTransition->SetShown(visible, Animating());

    if (!visible) {
        _pendingNoiseMode.reset();
        _noiseConfirmTimer->stop();
        _noiseControl->SetPending(false);
        _hintTimer->stop();
        _transientHint = false;
        _hintTransition->SetShown(false, Animating());
        _noiseTitleTransition->SetShown(false, Animating());
        return;
    }

    const auto actual = static_cast<int>(*presentation.noiseMode);
    _noiseControl->setEnabled(presentation.noiseControlEnabled);

    if (_pendingNoiseMode.has_value()) {
        if (presentation.noiseMode == _pendingNoiseMode) {
            LOG(Info, "Noise mode switch confirmed.");
            _pendingNoiseMode.reset();
            _noiseConfirmTimer->stop();
            _noiseControl->SetPending(false);
            _noiseControl->SetSelected(actual);
            _noiseControl->PlayConfirm(actual);
            ShowHint(
                tr("Switched to %1").arg(NoiseModeName(*presentation.noiseMode)), HintTone::Success,
                2s);
            return;
        }
        if (!presentation.noiseControlEnabled) {
            // Both earbuds were taken off before the switch was confirmed.
            _pendingNoiseMode.reset();
            _noiseConfirmTimer->stop();
            _noiseControl->SetPending(false);
            _noiseControl->SetSelected(actual);
            _hintTimer->stop();
            _transientHint = false;
        }
        else {
            return; // keep the pill on the requested mode until the earbuds answer
        }
    }
    else {
        _noiseControl->SetSelected(actual);
    }

    if (!_transientHint) {
        ShowStandingHint();
    }
}

void MainWindow::ShowHint(const QString &text, HintTone tone, std::chrono::milliseconds duration)
{
    const auto &colors = Theme::Manager::Instance().Colors();
    QColor color;
    switch (tone) {
    case HintTone::Normal:
        color = colors.mainTextSecondary;
        break;
    case HintTone::Success:
        color = colors.dark ? QColor{"#30D158"} : QColor{"#248A3D"};
        break;
    case HintTone::Warning:
        color = colors.dark ? QColor{"#FF9F0A"} : QColor{"#C93400"};
        break;
    }
    if (text.isEmpty()) {
        // Faded out with its last words.
        _hintTransition->SetShown(false, Animating());
    }
    else {
        const bool changed = text != _ui.hintLabel->text() || _ui.hintLabel->isHidden();
        Utils::Qt::SetPaletteColor(_ui.hintLabel, QPalette::WindowText, color);
        _ui.hintLabel->setText(text);
        if (changed && _hintTransition->IsShown() && !_ui.hintLabel->isHidden()) {
            _hintTransition->Refresh(Animating());
        }
        _hintTransition->SetShown(true, Animating());
    }

    // A hint takes the module heading's place while it is shown.
    _noiseTitleTransition->SetShown(text.isEmpty() && _noiseTransition->IsShown(), Animating());

    _transientHint = duration > 0ms;
    if (_transientHint) {
        _hintTimer->start(duration);
    }
    else {
        _hintTimer->stop();
    }
}

void MainWindow::ShowStandingHint()
{
    const bool needsWearing = _lastPresentation.has_value() &&
                              _lastPresentation->noiseMode.has_value() &&
                              !_lastPresentation->noiseControlEnabled;
    ShowHint(
        needsWearing ? tr("Wear an earbud to switch noise control") : QString{}, HintTone::Normal,
        0ms);
}

void MainWindow::OnNoiseSegmentClicked(int index)
{
    if (!_lastPresentation.has_value() || !_lastPresentation->noiseMode.has_value()) {
        return;
    }

    const auto mode = static_cast<Core::Buds::NoiseMode>(index);
    if (!_lastPresentation->noiseControlEnabled) {
        ShowHint(tr("Wear an earbud to switch noise control"), HintTone::Warning, 3s);
        return;
    }
    if (!_pendingNoiseMode.has_value() && _lastPresentation->noiseMode == mode) {
        return;
    }

    LOG(Info, "User selected noise mode '{}'", Helper::ToString(mode));
    _pendingNoiseMode = mode;
    _noiseControl->SetSelected(index);
    _noiseControl->SetPending(true);
    _noiseConfirmTimer->start(kNoiseConfirmTimeout);
    ShowHint(
        tr("Switching to %1...").arg(NoiseModeName(mode)), HintTone::Normal,
        kNoiseConfirmTimeout + 1s);

    emit NoiseModeRequested(mode);
    ControlAutoHideTimer(_autoHideRequested);
}

void MainWindow::OnNoiseConfirmTimeout()
{
    if (!_pendingNoiseMode.has_value()) {
        return;
    }

    LOG(Warn, "The earbuds did not confirm the noise mode switch.");
    _pendingNoiseMode.reset();
    _noiseControl->SetPending(false);
    if (_lastPresentation.has_value() && _lastPresentation->noiseMode.has_value()) {
        _noiseControl->SetSelected(static_cast<int>(*_lastPresentation->noiseMode));
    }
    ShowHint(tr("No response from the earbuds. Wear them and try again."), HintTone::Warning, 4s);
}

void MainWindow::ControlAutoHideTimer(bool start)
{
    LOG(Trace, "ControlAutoHideTimer: start == '{}', _isVisible == '{}'", start, _isVisible);

    _autoHideRequested = start;

    if (start && _isVisible) {
        _autoHideTimer->start(10s);
    }
    else {
        _autoHideTimer->stop();
    }
}

void MainWindow::ApplyTheme()
{
    const auto &colors = Theme::Manager::Instance().Colors();

    Utils::Qt::SetPaletteColor(this, QPalette::Window, colors.mainSurface);
    Utils::Qt::SetPaletteColor(_ui.deviceLabel, QPalette::WindowText, colors.mainText);
    Utils::Qt::SetPaletteColor(_ui.statusLabel, QPalette::WindowText, colors.mainTextSecondary);
    Utils::Qt::SetPaletteColor(_noiseTitle, QPalette::WindowText, colors.mainTextSecondary);
    _phoneRow->update();
    _watchRow->update();

    for (auto *battery : {_phoneBattery, _watchBattery, _leftBattery, _rightBattery, _caseBattery})
    {
        battery->setNormalColor(colors.batteryNormal);
        battery->setAlarmColor(colors.batteryAlarm);
        battery->setBorderColor(colors.batteryBorder);
        battery->setChargingIconColor(colors.mainText);
        battery->setBorderRadius(4);
        battery->setBackgroundRadius(2.5);
        battery->setHeadRadius(1.5);
        Utils::Qt::SetPaletteColor(battery, QPalette::WindowText, colors.mainText);
    }

    // Round buttons one step off their module.
    const auto module = ModuleColor();
    const auto track = colors.dark ? module.lighter(160) : module.darker(110);
    _noiseControl->SetColors({
        .track = track,
        .pill = colors.accent,
        .text = colors.mainText,
        .selectedText = colors.accentText,
        .hover = colors.dark ? track.lighter(125) : track.darker(106),
    });

    // Restyling can put back the title's font from before it was fitted; fit it again.
    FitDeviceLabelFont(_ui.deviceLabel->accessibleName());
    if (!_transientHint) {
        ShowStandingHint();
    }

    _closeButton->update();
    update();
}

void MainWindow::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);

    QPainter painter{this};
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF card{CardRect()};
    // The reveal outlines its own growing shape; a snapshot with the outline baked in would show
    // a second, smaller one while it is scaled up inside that shape.
    Theme::PaintCardSurface(painter, card, PopupMetrics::kPanelRadius, !_grabbingSnapshot);

    // The module cards ride on the content, which keeps to the card's top.
    QPainterPath clip;
    clip.addRoundedRect(card, PopupMetrics::kPanelRadius, PopupMetrics::kPanelRadius);
    painter.setClipPath(clip);
    painter.setPen(Qt::NoPen);
    painter.setBrush(ModuleColor());
    const QPoint offset = _ui.content->pos();
    for (const auto &module : _layout.Modules()) {
        painter.drawRoundedRect(
            QRectF{module.translated(offset)}, PopupMetrics::kModuleRadius,
            PopupMetrics::kModuleRadius);
    }
}

void MainWindow::FitDeviceLabelFont(const QString &text)
{
    // One line at the top left, shrinking before it is cut short.
    const QRect area = _layout.title;
    auto font = _ui.deviceLabel->font();
    QString displayText = text;
    for (int size = _deviceLabelMaximumPointSize;; --size) {
        font.setPointSize(size);
        const QFontMetrics metrics{font};
        if (metrics.horizontalAdvance(text) <= area.width()) {
            break;
        }
        if (size <= _deviceLabelMinimumPointSize) {
            displayText = metrics.elidedText(text, Qt::ElideRight, area.width());
            break;
        }
    }

    _ui.deviceLabel->setFont(font);
    _ui.deviceLabel->setGeometry(area);
    _ui.deviceLabel->setText(displayText);
    _ui.deviceLabel->setAccessibleName(text);
    _ui.deviceLabel->setToolTip(displayText == text ? QString{} : text);
}

void MainWindow::OnAppStateChanged(Qt::ApplicationState state)
{
    LOG(Trace, "OnAppStateChanged: '{}'", Helper::ToString(state));
    ControlAutoHideTimer(_isVisible && state != Qt::ApplicationActive);
}

void MainWindow::OnButtonClicked()
{
    switch (_buttonAction) {
    case ButtonAction::Bind:
        LOG(Info, "User clicked 'Bind'");
        _binder->AddDevice();
        break;

    default:
        FatalError(
            std::format("Unhandled ButtonAction: '{}'", Helper::ToUnderlying(_buttonAction)), true);
    }
}

QPoint MainWindow::TargetPosition() const
{
    auto *targetScreen = QGuiApplication::screenAt(QCursor::pos());
    if (targetScreen == nullptr) {
        targetScreen = screen();
    }
    return PopupPosition(targetScreen->availableGeometry(), size(), _screenMargin);
}

void MainWindow::Reveal(bool activate)
{
    LOG(Trace, "MainWindow: Reveal");

    // The card grows out of a capsule in a window of its own; this window shows once it is whole.
    const auto target = TargetPosition();
    move(target);
    ensurePolished();
    ApplyTheme();
    // Opened at the size of what it shows, without growing into it.
    SetCardTarget(_cardTarget, false);
    ApplyCardHeight(_cardTarget);

    _isVisible = true;
    const auto showCard = [this, activate] {
        setAttribute(Qt::WA_ShowWithoutActivating, !activate);
        QDialog::show();
        setAttribute(Qt::WA_ShowWithoutActivating, false);
        if (activate) {
            raise();
            activateWindow();
        }
    };
    if (!Motion::Enabled()) {
        _reveal->Stop();
        showCard();
        return;
    }

    _revealSnapshot = GrabSnapshot();
    _reveal->SetBands(RevealBands());
    _reveal->SetLiveSource([this] { return GrabSnapshot(); });
    PlayBatteryIntro();
    _reveal->Play(_revealSnapshot, CardGeometry(), PopupMetrics::kPanelRadius, true, [this, showCard] {
        if (!_isVisible) {
            return;
        }
        showCard();
        // Handed over once the real card is on screen, so there is never a blank frame.
        QTimer::singleShot(40, _reveal.get(), [this] {
            if (isVisible()) {
                _reveal->hide();
            }
        });
    });
}

QPixmap MainWindow::GrabSnapshot()
{
    _grabbingSnapshot = true;
    auto snapshot = grab(CardRect());
    _grabbingSnapshot = false;
    return snapshot;
}

void MainWindow::DoHide()
{
    LOG(Trace, "MainWindow: Hide");

    if (!_isVisible) {
        return;
    }
    _isVisible = false;
    ControlAutoHideTimer(false);

    if (!Motion::Enabled()) {
        _reveal->Stop();
        hide();
        return;
    }

    // Closing while it still opens: the same card shrinks back from where it got to.
    if (!isVisible()) {
        _reveal->Play(_revealSnapshot, _reveal->geometry(), PopupMetrics::kPanelRadius, false, [this] {
            _reveal->hide();
        });
        return;
    }

    // Closed at the size it is heading to, so the picture and the shrinking card agree.
    _cardAnimation->stop();
    ApplyCardHeight(_cardTarget);
    _revealSnapshot = GrabSnapshot();
    const QRect geometry = CardGeometry();
    _themeFade->Stop();
    hide();
    _reveal->Play(
        _revealSnapshot, geometry, PopupMetrics::kPanelRadius, false, [this] { _reveal->hide(); });
}

void MainWindow::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    // The popup is created at startup but polished only when first shown, and that polish puts
    // back the title colour it had before any theme switch in between. Re-apply the current
    // colours now that polishing is done.
    ApplyTheme();
    BeginShow();
}

void MainWindow::Show()
{
    if (isVisible()) {
        BeginShow();
    }
    else if (!(_isVisible && _reveal->IsPlaying())) {
        Reveal(true);
    }
}

// Used when the popup opens by itself (the earbuds connected), so it doesn't pull focus away from
// the app in use, e.g. a full-screen game.
//
void MainWindow::ShowWithoutActivating()
{
    if (isVisible()) {
        BeginShow();
    }
    else if (!(_isVisible && _reveal->IsPlaying())) {
        Reveal(false);
    }
}

void MainWindow::BeginShow()
{
    LOG(Trace, "MainWindow: Show");

    // Follow the cursor to another screen when shown again there.
    const auto target = TargetPosition();
    if (pos() != target) {
        move(target);
    }
    _isVisible = true;
    ControlAutoHideTimer(true);
}

void MainWindow::hideEvent(QHideEvent *event)
{
    _isVisible = false;
    ControlAutoHideTimer(false);
    QDialog::hideEvent(event);
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    event->ignore();
    DoHide();
}
} // namespace Gui
