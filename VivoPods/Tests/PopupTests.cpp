#include <algorithm>
#include <memory>

#include <QtTest>
#include <QDir>
#include <QLabel>
#include <QPainter>
#include <QScrollArea>
#include <QScrollBar>
#include <QTranslator>

#include "Source/Core/Base.h"
#include "Source/Core/Settings.h"
#include "Source/Core/SettingsRepository.h"
#include "Source/Gui/AnimationDriver.h"
#include "Source/Core/QuickConnect.h"
#include "Source/Gui/MainWindow.h"
#include "Source/Gui/NotificationWindow.h"
#include "Source/Gui/SelectWindow.h"
#include "Source/Gui/SettingsWindow.h"
#include "Source/Gui/TrayPanel.h"
#include "Source/Gui/Widget/PanelRow.h"
#include "Source/Gui/Widget/CloseButton.h"
#include "Source/Gui/Widget/Battery.h"
#include "Source/Gui/Widget/ToggleSwitch.h"
#include "Source/Gui/Motion.h"
#include "Source/Gui/Theme.h"
#include "Source/Gui/Widget/DeviceScene.h"
#include "Source/Gui/Widget/PhoneRow.h"
#include "Source/Gui/Widget/PopupReveal.h"
#include "Source/Gui/Widget/SegmentedControl.h"
#include "Source/Gui/Widget/WatchRow.h"

namespace {

using Core::Buds::NoiseMode;

Core::Buds::State
MakeState(bool leftInEar, bool rightInEar, bool leftInCase, bool rightInCase, NoiseMode mode)
{
    Core::Buds::State state;
    state.model = Core::Buds::Model::TWS_5e;
    state.displayName = "vivo TWS 5e";
    state.pods.left.battery = Core::Buds::Battery{100};
    state.pods.right.battery = Core::Buds::Battery{86};
    state.pods.left.isInEar = leftInEar;
    state.pods.right.isInEar = rightInEar;
    state.pods.left.isInCase = leftInCase;
    state.pods.right.isInCase = rightInCase;
    state.caseBox.isBothPodsInCase = leftInCase && rightInCase;
    if (leftInCase || rightInCase) {
        state.caseBox.battery = Core::Buds::Battery{62};
        state.pods.left.isCharging = leftInCase;
        state.pods.right.isCharging = rightInCase;
    }
    state.wearReported = true;
    state.noiseMode = mode;
    return state;
}

Core::Buds::State Worn(NoiseMode mode = NoiseMode::Off)
{
    return MakeState(true, true, false, false, mode);
}

Core::Buds::State InCase(NoiseMode mode = NoiseMode::Off)
{
    return MakeState(false, false, true, true, mode);
}

Gui::PhoneView ConnectedPhone()
{
    return {
        .bound = true,
        .connected = true,
        .name = "vivo S19 Pro",
        .status = Core::Phone::Status{
            .battery = 76, .charging = true, .signal = 3, .network = "5G", .carrier = "China Telecom"},
    };
}

// A watch read a minute ago: battery and heart rate known.
Gui::WatchView ConnectedWatch()
{
    return {
        .present = true,
        .connected = true,
        .name = "vivo WATCH GT2",
        .battery = 80,
        .heartRate = 72,
        .heartRateTime = QDateTime::currentMSecsSinceEpoch() - 60'000,
    };
}

Gui::TrayPanelInput PanelInput()
{
    return {
        .status = Gui::Status::Updating,
        .budsState = MakeState(true, true, false, false, NoiseMode::NoiseCancelling),
        .devices =
            {
                {.address = 1, .name = "vivo TWS 5e", .connected = true, .active = true},
                {.address = 2, .name = "vivo TWS 3e"},
            },
        .phone = ConnectedPhone(),
        .phoneAddress = 7,
        .pairedPhones = {{.address = 7, .name = "vivo S19 Pro"}},
        .phoneNotifications = true,
        .watch = ConnectedWatch(),
        .nowMs = QDateTime::currentMSecsSinceEpoch(),
    };
}

// The row of that name the panel shows now. Rows of an earlier build lose their names.
Gui::Widget::PanelRow *PanelRowNamed(const Gui::TrayPanel &panel, const QString &name)
{
    return panel.findChild<Gui::Widget::PanelRow *>(name);
}

void ClickSegment(Gui::Widget::SegmentedControl *control, int index)
{
    const int width = control->width() / control->Count();
    QTest::mouseClick(
        control, Qt::LeftButton, {}, QPoint{width * index + width / 2, control->height() / 2});
}

} // namespace

class PopupTests : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();

    void DisablesNoiseControlWhileNotWorn();
    void ConfirmsANoiseSwitch();
    void RevertsAnUnconfirmedNoiseSwitch();
    void RendersPreviews();
    void DrawsTheEarbudsInTheirColor();
    void AnimatesAtTheDisplayRefreshRate();
    void LiftsAnEarbudOutOfTheCase();
    void FlowsThePillLikADrop();
    void GrowsTheCardOutOfACapsule();
    void OpensAndClosesThroughTheReveal();
    void JumpsWithoutMotion();
    void DimsADisabledPillNeutrally();
    void OutlinesTheCard();
    void FitsTheCardToItsContent();
    void ShowsTheWatchUnderThePhone();
    void DrainsTheSceneWhileDisconnected();
    void FillsTheGaugesAsTheCardOpens();
    void LaysOutTheOpenPopupAsStatesArrive();
    void PulsesOnceIntoLowBattery();
    void DrawsTheDeviceInsideTheRing();
    void DrawsRoundChoices();
    void PresentsTheTrayPanel();
    void DrivesTheTrayPanel();
    void PlaysTheConfirmedMode();
    void SlidesTheSwitch();
    void RendersSettingsAndNotificationPreviews();
    void FollowsTheCardWhileItOpens();
    void ForgetsHoverWhenHidden();
    void KeepsRoomForTheAlarmHalo();
    void NamesTheBindingButtons();

private:
    QTranslator _translator;
    // Installed for the whole run, like the application does at start.
    std::unique_ptr<Gui::AnimationDriver> _driver;

    static void RunToEnd(QAbstractAnimation &animation)
    {
        // A real event loop, like the application's: QTest::qWait sleeps 10 ms between polls,
        // which would cap the measured rate below 100 Hz.
        QEventLoop loop;
        QObject::connect(&animation, &QAbstractAnimation::finished, &loop, &QEventLoop::quit);
        QTimer::singleShot(3000, &loop, &QEventLoop::quit);
        animation.start();
        loop.exec();
    }
};

void PopupTests::initTestCase()
{
    // Never touch the real settings of the person running the tests.
    Core::Settings::SetRepository(std::make_unique<Core::Settings::MemoryRepository>());
    Core::Settings::Load();

    // Animate whatever Windows' "Animation effects" setting is on this machine.
    Gui::Motion::SetOverride(true);

    _driver = std::make_unique<Gui::AnimationDriver>();
    _driver->install();

    qRegisterMetaType<Core::Buds::State>("Core::Buds::State");
    QVERIFY(_translator.load(
        QLocale{"zh_CN"}, "apd", "_", QString{APD_BINARY_DIR} + "/Binary/translations"));
    qApp->installTranslator(&_translator);
    qApp->setFont(Gui::Theme::ApplicationFont(QLocale{"zh_CN"}));
}

void PopupTests::DisablesNoiseControlWhileNotWorn()
{
    Gui::MainWindow window;
    QSignalSpy requests{&window, &Gui::MainWindow::NoiseModeRequested};
    window.UpdateState(InCase());

    auto *control = window.findChild<Gui::Widget::SegmentedControl *>();
    auto *hint = window.findChild<QLabel *>("hintLabel");
    QVERIFY(control != nullptr && hint != nullptr);

    QVERIFY(!control->isEnabled());
    QVERIFY(!hint->isHidden());
    QCOMPARE(hint->text(), QString{"佩戴耳机后可切换降噪模式"});

    ClickSegment(control, static_cast<int>(NoiseMode::Transparency));
    QCOMPARE(requests.count(), 0);
    QCOMPARE(control->Selected(), std::optional{static_cast<int>(NoiseMode::Off)});

    // Putting one earbud on enables it and clears the hint.
    window.UpdateState(MakeState(true, false, false, true, NoiseMode::Off));
    QVERIFY(control->isEnabled());
    QVERIFY(hint->isHidden());
}

void PopupTests::ConfirmsANoiseSwitch()
{
    Gui::MainWindow window;
    QSignalSpy requests{&window, &Gui::MainWindow::NoiseModeRequested};
    window.UpdateState(Worn(NoiseMode::Off));

    auto *control = window.findChild<Gui::Widget::SegmentedControl *>();
    auto *hint = window.findChild<QLabel *>("hintLabel");

    ClickSegment(control, static_cast<int>(NoiseMode::Transparency));
    QCOMPARE(requests.count(), 1);
    QCOMPARE(requests.at(0).at(0).value<NoiseMode>(), NoiseMode::Transparency);
    QCOMPARE(control->Selected(), std::optional{static_cast<int>(NoiseMode::Transparency)});
    QCOMPARE(hint->text(), QString{"正在切换为通透..."});

    // A report of the old mode while waiting does not move the pill back.
    window.UpdateState(Worn(NoiseMode::Off));
    QCOMPARE(control->Selected(), std::optional{static_cast<int>(NoiseMode::Transparency)});

    window.UpdateState(Worn(NoiseMode::Transparency));
    QCOMPARE(hint->text(), QString{"已切换为通透"});
    QTRY_VERIFY_WITH_TIMEOUT(hint->isHidden(), 4000);
}

void PopupTests::RevertsAnUnconfirmedNoiseSwitch()
{
    Gui::MainWindow window;
    window.UpdateState(Worn(NoiseMode::Off));

    auto *control = window.findChild<Gui::Widget::SegmentedControl *>();
    auto *hint = window.findChild<QLabel *>("hintLabel");

    ClickSegment(control, static_cast<int>(NoiseMode::NoiseCancelling));
    QCOMPARE(control->Selected(), std::optional{static_cast<int>(NoiseMode::NoiseCancelling)});

    QTRY_COMPARE_WITH_TIMEOUT(
        control->Selected(), std::optional{static_cast<int>(NoiseMode::Off)}, 5000);
    QCOMPARE(hint->text(), QString{"耳机没有响应，请佩戴后再试"});
}

void PopupTests::RendersPreviews()
{
    const QString directory = QString{APD_BINARY_DIR} + "/Binary/popup-preview";
    QDir{}.mkpath(directory);

    struct Case {
        const char *name;
        std::function<void(Gui::MainWindow &)> setUp;
    };
    const std::vector<Case> cases{
        {"unbound", [](Gui::MainWindow &w) { w.Unbind(); }},
        {"disconnected",
         [](Gui::MainWindow &w) {
             w.Available();
             w.Bind();
         }},
        {"in-case", [](Gui::MainWindow &w) { w.UpdateState(InCase(NoiseMode::Off)); }},
        {"worn-anc", [](Gui::MainWindow &w) { w.UpdateState(Worn(NoiseMode::NoiseCancelling)); }},
        {"left-worn-right-in-case",
         [](Gui::MainWindow &w) {
             w.UpdateState(MakeState(true, false, false, true, NoiseMode::Transparency));
         }},
        {"one-held",
         [](Gui::MainWindow &w) {
             w.UpdateState(MakeState(true, false, false, false, NoiseMode::Off));
         }},
        {"worn-with-phone",
         [](Gui::MainWindow &w) {
             w.UpdateState(Worn(NoiseMode::NoiseCancelling));
             w.UpdatePhone(ConnectedPhone());
         }},
        {"in-case-with-phone",
         [](Gui::MainWindow &w) {
             w.UpdateState(InCase(NoiseMode::Off));
             w.UpdatePhone(ConnectedPhone());
         }},
        {"disconnected-with-phone",
         [](Gui::MainWindow &w) {
             w.Available();
             w.Bind();
             w.UpdatePhone(ConnectedPhone());
         }},
        {"phone-away",
         [](Gui::MainWindow &w) {
             w.Available();
             w.Bind();
             w.UpdatePhone({.bound = true, .name = "vivo S19 Pro"});
         }},
        {"worn-with-phone-and-watch",
         [](Gui::MainWindow &w) {
             w.UpdateState(MakeState(true, false, false, true, NoiseMode::NoiseCancelling));
             w.UpdatePhone(ConnectedPhone());
             w.UpdateWatch(ConnectedWatch());
         }},
        {"watch-away",
         [](Gui::MainWindow &w) {
             w.UpdateState(InCase(NoiseMode::Off));
             w.UpdatePhone(ConnectedPhone());
             w.UpdateWatch({.present = true, .name = "vivo WATCH GT2"});
         }},
    };

    for (const auto mode : {Gui::Theme::Mode::Dark, Gui::Theme::Mode::Light}) {
        auto &theme = Gui::Theme::Manager::Instance();
        theme.SetMode(mode);
        theme.ApplyToApplication();
        const char *themeName = mode == Gui::Theme::Mode::Dark ? "dark" : "light";

        for (const auto &testCase : cases) {
            Gui::MainWindow window;
            testCase.setUp(window);
            window.ensurePolished();
            const QImage image = window.grab().toImage();
            QVERIFY(!image.isNull());
            const auto path = QString{"%1/%2-%3.png"}.arg(directory, themeName, testCase.name);
            QVERIFY(image.save(path));
        }

        // The tray panel, and with the phone list open.
        Gui::TrayPanel panel;
        panel.SetPresentation(Gui::PresentTrayPanel(PanelInput()));
        panel.ensurePolished();
        QVERIFY(panel.grab().toImage().save(
            QString{"%1/%2-tray-panel.png"}.arg(directory, themeName)));
        PanelRowNamed(panel, "phone")->click();
        QVERIFY(panel.grab().toImage().save(
            QString{"%1/%2-tray-panel-phones.png"}.arg(directory, themeName)));
    }

    // Each colour, in the light theme, out of and in the case.
    auto &theme = Gui::Theme::Manager::Instance();
    theme.SetMode(Gui::Theme::Mode::Light);
    theme.ApplyToApplication();
    for (const auto color :
         {Core::Buds::DeviceColor::White, Core::Buds::DeviceColor::Black,
          Core::Buds::DeviceColor::SkyBlue})
    {
        for (const bool inCase : {false, true}) {
            auto state = inCase ? InCase(NoiseMode::Off) : Worn(NoiseMode::NoiseCancelling);
            state.address = 0xD096EAEBA88E;
            Core::Settings::ModifiableAccess()->device_colors =
                Core::Buds::WithColor({}, state.address, color);
            Gui::MainWindow window;
            window.UpdateState(state);
            window.ensurePolished();
            const auto path = QString{"%1/color-%2-%3.png"}.arg(
                directory, Core::Buds::ToSettingName(color), inCase ? "in-case" : "worn");
            QVERIFY(window.grab().toImage().save(path));
        }
    }
    Core::Settings::ModifiableAccess()->device_colors.clear();
}

void PopupTests::DrawsTheEarbudsInTheirColor()
{
    auto state = Worn(NoiseMode::Off);
    state.address = 0xD096EAEBA88E;

    Gui::MainWindow window;
    auto *scene = window.findChild<Gui::Widget::DeviceScene *>();
    QVERIFY(scene != nullptr);

    window.UpdateState(state);
    QCOMPARE(scene->GetColor(), Core::Buds::DeviceColor::White);

    Core::Settings::ModifiableAccess()->device_colors =
        Core::Buds::WithColor({}, state.address, Core::Buds::DeviceColor::SkyBlue);
    emit window.DeviceColorsChangedSafely();
    QCOMPARE(scene->GetColor(), Core::Buds::DeviceColor::SkyBlue);

    // Other earbuds keep their own colour.
    state.address = 0x70357B7744BC;
    window.UpdateState(state);
    QCOMPARE(scene->GetColor(), Core::Buds::DeviceColor::White);

    Core::Settings::ModifiableAccess()->device_colors.clear();
}

void PopupTests::AnimatesAtTheDisplayRefreshRate()
{
    using Gui::AnimationDriver;
    // The screen's own rate, also above 120 Hz and also fractional.
    QCOMPARE(AnimationDriver::FramesPerSecondFor(59.94), 59.94);
    QCOMPARE(AnimationDriver::FramesPerSecondFor(60.0), 60.0);
    QCOMPARE(AnimationDriver::FramesPerSecondFor(100.0), 100.0);
    QCOMPARE(AnimationDriver::FramesPerSecondFor(143.97), 143.97);
    QCOMPARE(AnimationDriver::FramesPerSecondFor(165.0), 165.0);
    QCOMPARE(AnimationDriver::FramesPerSecondFor(240.0), 240.0);
    // Ticks no faster than the screen shows them.
    QCOMPARE(AnimationDriver::FramesPerSecondFor(30.0), 30.0);
    // Above the cap, a whole fraction of the rate, so every tick still lands on a refresh.
    QCOMPARE(AnimationDriver::FramesPerSecondFor(360.0), 180.0);
    QCOMPARE(AnimationDriver::FramesPerSecondFor(480.0), 240.0);
    QCOMPARE(AnimationDriver::FramesPerSecondFor(500.0), 500.0 / 3);
    // Windows reports 0 or 1 for "hardware default".
    QCOMPARE(AnimationDriver::FramesPerSecondFor(0.0), 60.0);
    QCOMPARE(AnimationDriver::FramesPerSecondFor(1.0), 60.0);
    // Windows on several screens: the fastest of them.
    QCOMPARE(AnimationDriver::FramesPerSecondForScreens({59.94, 144.0}), 144.0);
    QCOMPARE(AnimationDriver::FramesPerSecondForScreens({}), 60.0);

    // Like the application: the driver was installed at start and sat idle for a while. Two
    // animations in a row must each play out in full; an `elapsed` counted from construction
    // made every animation after an idle period jump straight to its end.
    QTest::qWait(600);
    const int expected = qFloor(_driver->FramesPerSecond() * 0.2 * 0.75);
    for (int round = 0; round < 2; ++round) {
        QVariantAnimation animation;
        animation.setStartValue(0.0);
        animation.setEndValue(1.0);
        animation.setDuration(200);
        QList<qreal> values;
        connect(&animation, &QVariantAnimation::valueChanged, this, [&](const QVariant &value) {
            values.append(value.toReal());
        });
        RunToEnd(animation);

        QCOMPARE(animation.currentValue().toReal(), 1.0);
        qInfo(
            "round %d: %lld frames at a %.0f fps driver", round, values.size(),
            _driver->FramesPerSecond());
        QVERIFY2(
            values.size() >= expected,
            qPrintable(QString{"%1 < %2"}.arg(values.size()).arg(expected)));
        // It starts at the start, not at the end.
        QVERIFY(values.value(1, 1.0) < 0.3);
        QTest::qWait(300);
    }
}

void PopupTests::LiftsAnEarbudOutOfTheCase()
{
    QWidget host;
    auto *scene = new Gui::Widget::DeviceScene{&host};
    host.resize(scene->size());
    host.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host));
    QTest::qWait(400); // idle, as in the application

    scene->SetPlacement({true, true, false, false}, false);
    QCOMPARE(scene->LeftInCase(), 1.0);

    // Left earbud taken out and put on.
    scene->SetPlacement({false, true, true, false}, true);
    QVERIFY(scene->IsAnimating());
    QList<qreal> path;
    QTimer sampler;
    connect(&sampler, &QTimer::timeout, this, [&] { path.append(scene->LeftInCase()); });
    sampler.start(20);
    // A burst of updates with the same placement must not restart the move.
    QTimer::singleShot(60, this, [&] { scene->SetPlacement({false, true, true, false}, true); });
    QTimer::singleShot(120, this, [&] { scene->SetPlacement({false, true, true, false}, true); });
    QEventLoop loop;
    QTimer::singleShot(Gui::Widget::DeviceScene::kMoveDuration + 200, &loop, &QEventLoop::quit);
    loop.exec();
    sampler.stop();

    QCOMPARE(scene->LeftInCase(), 0.0);
    QCOMPARE(scene->RightInCase(), 1.0);
    // Seen in between on the way, and always moving out.
    const auto between =
        std::count_if(path.begin(), path.end(), [](qreal v) { return v > 0.02 && v < 0.98; });
    QVERIFY2(between >= 10, qPrintable(QString::number(between)));
    for (int i = 1; i < path.size(); ++i) {
        QVERIFY(path[i] <= path[i - 1] + 1e-9);
    }
}

void PopupTests::FlowsThePillLikADrop()
{
    using Gui::Widget::SegmentedControl;

    // The shape: a drop pulled from the first segment to the third.
    const QRectF from{0, 0, 90, 54}, to{180, 0, 90, 54};
    QCOMPARE(SegmentedControl::DropletRect(from, to, 0.0), from);
    QCOMPARE(SegmentedControl::DropletRect(from, to, 1.0), to);
    const auto middle = SegmentedControl::DropletRect(from, to, 0.45);
    QVERIFY(middle.width() > to.width() * 1.4); // stretched along the way
    QVERIFY(middle.height() < to.height());     // and thinner
    bool overshot = false;
    for (qreal p = 0.0; p <= 1.0; p += 0.02) {
        overshot = overshot || SegmentedControl::DropletRect(from, to, p).right() > to.right() + 1;
    }
    QVERIFY(overshot); // the leading edge runs past and springs back

    // Live: the pill moves over time and arrives whole.
    QWidget host;
    auto *control = new SegmentedControl{&host};
    for (int i = 0; i < 3; ++i) {
        control->AddSegment(SegmentedControl::Icon::Off, QString::number(i));
    }
    control->setGeometry(0, 0, 270, 54);
    host.resize(270, 54);
    host.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host));
    control->SetSelected(0, false);
    QTest::qWait(400);

    const qreal startX = control->PillRect().center().x();
    control->SetSelected(2);
    QVERIFY(control->IsSliding());
    qreal widest = 0;
    QList<QImage> frames;
    QTimer sampler;
    connect(&sampler, &QTimer::timeout, this, [&] {
        widest = (std::max)(widest, control->PillRect().width());
        frames.append(host.grab().toImage());
    });
    sampler.start(16);
    QEventLoop loop;
    QTimer::singleShot(SegmentedControl::kSlideDuration / 3, &loop, &QEventLoop::quit);
    loop.exec();
    const qreal midX = control->PillRect().center().x();
    QVERIFY(midX > startX + 20);
    QTRY_VERIFY_WITH_TIMEOUT(!control->IsSliding(), 2000);
    sampler.stop();
    QVERIFY(widest > 90 * 1.3);
    QCOMPARE(qRound(control->PillRect().center().x()), 225);

    // A strip of the motion for a look by eye.
    if (!frames.isEmpty()) {
        const int rows = (std::min)(10, static_cast<int>(frames.size()));
        QImage strip{frames.front().width(), frames.front().height() * rows, QImage::Format_ARGB32};
        strip.fill(Qt::black);
        QPainter painter{&strip};
        for (int i = 0; i < rows; ++i) {
            const auto &frame = frames.at(i * (frames.size() - 1) / (std::max)(1, rows - 1));
            painter.drawImage(0, i * frame.height(), frame);
        }
        painter.end();
        const QString directory = QString{APD_BINARY_DIR} + "/Binary/popup-preview";
        QDir{}.mkpath(directory);
        strip.save(directory + "/droplet-frames.png");
    }
}

void PopupTests::GrowsTheCardOutOfACapsule()
{
    using Gui::Widget::PopupReveal;
    const QSizeF size{320, 372};

    QCOMPARE(PopupReveal::CardRect(size, 1.0), (QRectF{0, 0, 320, 372}));
    const auto capsule = PopupReveal::CardRect(size, 0.0);
    QCOMPARE(capsule.center().x(), 160.0);
    QVERIFY(capsule.width() < 200 && capsule.height() < 60);
    QVERIFY(capsule.top() > size.height() / 2); // grows from near the bottom

    QCOMPARE(PopupReveal::ContentOpacity(0.0), 0.0);
    QCOMPARE(PopupReveal::ContentOpacity(1.0), 1.0);
    QVERIFY(PopupReveal::ContentOpacity(0.5) > 0.0 && PopupReveal::ContentOpacity(0.5) < 1.0);
}

void PopupTests::OpensAndClosesThroughTheReveal()
{
    Gui::MainWindow window;
    window.UpdateState(Worn(NoiseMode::Off));

    window.ShowWithoutActivating();
    // The real window waits for the card to finish growing.
    QVERIFY(!window.isVisible());
    QTRY_VERIFY_WITH_TIMEOUT(window.isVisible(), 2000);

    emit window.HideSafely();
    QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), 2000);
}

void PopupTests::JumpsWithoutMotion()
{
    Gui::Motion::SetOverride(false);
    const auto restore = qScopeGuard([] { Gui::Motion::SetOverride(true); });

    Gui::MainWindow window;
    window.UpdateState(InCase(NoiseMode::Off));

    // No capsule to grow out of: the card is there at once, and gone at once.
    window.ShowWithoutActivating();
    QVERIFY(window.isVisible());

    auto *scene = window.findChild<Gui::Widget::DeviceScene *>();
    auto *control = window.findChild<Gui::Widget::SegmentedControl *>();
    QVERIFY(scene != nullptr && control != nullptr);

    window.UpdateState(Worn(NoiseMode::Transparency));
    QVERIFY(!scene->IsAnimating());
    QCOMPARE(scene->LeftInCase(), 0.0);
    QVERIFY(!control->IsSliding());
    QCOMPARE(control->Selected(), std::optional{static_cast<int>(NoiseMode::Transparency)});

    emit window.HideSafely();
    QVERIFY(!window.isVisible());
}

void PopupTests::DimsADisabledPillNeutrally()
{
    const QColor pill{"#0A84FF"}, neutral{"#48484A"};

    Gui::Widget::SegmentedControl control;
    control.setFixedSize(270, 60);
    control.SetColors({
        .track = QColor{"#2C2C2E"},
        .pill = pill,
        .text = Qt::white,
        .selectedText = Qt::white,
        .hover = neutral,
    });
    for (int i = 0; i < 3; ++i) {
        control.AddSegment(Gui::Widget::SegmentedControl::Icon::Off, QString::number(i));
    }
    control.SetSelected(0, false);

    // Left of the icon and the label, on the pill itself.
    const auto pillRect = control.PillRect();
    const QPoint probe{qRound(pillRect.left() + 10), qRound(pillRect.center().y())};
    const auto colorAt = [&] { return control.grab().toImage().pixelColor(probe); };

    QCOMPARE(colorAt().rgb(), pill.rgb());
    control.setEnabled(false);
    // Not a translucent accent mixed into the track.
    QCOMPARE(colorAt().rgb(), neutral.rgb());
}

void PopupTests::OutlinesTheCard()
{
    auto &theme = Gui::Theme::Manager::Instance();
    for (const auto mode : {Gui::Theme::Mode::Light, Gui::Theme::Mode::Dark}) {
        theme.SetMode(mode);
        const auto surface = theme.Colors().mainSurface;

        QImage image{120, 120, QImage::Format_ARGB32_Premultiplied};
        image.fill(Qt::transparent);
        {
            QPainter painter{&image};
            Gui::Theme::PaintCardSurface(painter, QRectF{image.rect()}, 24);
        }

        // The edge stands apart from the surface, so the card shows on a backdrop of its colour.
        QCOMPARE(image.pixelColor(60, 60).rgb(), surface.rgb());
        QVERIFY(image.pixelColor(60, 0).rgb() != surface.rgb());
        QVERIFY(image.pixelColor(0, 60).rgb() != surface.rgb());
        QCOMPARE(image.pixelColor(60, 2).rgb(), surface.rgb());
    }
}

void PopupTests::FitsTheCardToItsContent()
{
    Gui::MainWindow window;
    const auto cardHeight = [&] { return window.CardGeometry().height(); };

    window.Unbind();
    const int bind = cardHeight();
    window.Available();
    window.Bind();
    const int picture = cardHeight();
    auto state = Worn(NoiseMode::Off);
    state.noiseMode.reset();
    window.UpdateState(state);
    const int batteries = cardHeight();
    window.UpdateState(Worn(NoiseMode::Off));
    const int full = cardHeight();

    // Each state is as tall as what it shows, and never taller than the window.
    QVERIFY(picture < bind);
    QVERIFY(bind < batteries);
    QVERIFY(batteries < full);
    // The window leaves room for the phone module as well.
    QVERIFY(full < window.height());
    // The card sits on the window's bottom edge.
    QCOMPARE(window.CardGeometry().bottom(), window.geometry().bottom());

    // A bound phone adds its module; only its watch takes the card to the window's height.
    auto *row = window.findChild<Gui::Widget::PhoneRow *>();
    QVERIFY(row != nullptr);
    QVERIFY(!row->Presentation().visible);
    window.UpdatePhone({.bound = true, .name = "vivo S19 Pro"});
    QVERIFY(row->Presentation().visible);
    const int withPhone = cardHeight();
    QCOMPARE(withPhone, full + Gui::PopupMetrics::kPhoneHeight + Gui::PopupMetrics::kGap);
    QCOMPARE(
        withPhone + Gui::PopupMetrics::kWatchHeight + Gui::PopupMetrics::kGap, window.height());
    QCOMPARE(row->height(), Gui::PopupMetrics::kPhoneHeight);
    // Its battery joins the rings, phone first; the card does not grow for it.
    window.UpdatePhone(ConnectedPhone());
    QVERIFY(row->Presentation().connected);
    QCOMPARE(cardHeight(), withPhone);
    auto *phoneRing = window.findChildren<Gui::Widget::Battery *>().front();
    QCOMPARE(phoneRing->getGlyph(), Gui::Widget::Battery::Glyph::Phone);
    QVERIFY(!phoneRing->isHidden());
    QCOMPARE(phoneRing->getValue(), Gui::Widget::Battery::ValueType{76});

    window.UpdatePhone({});
    QCOMPARE(cardHeight(), full);
}

void PopupTests::ShowsTheWatchUnderThePhone()
{
    Gui::MainWindow window;
    const auto cardHeight = [&] { return window.CardGeometry().height(); };
    // One earbud charging in the case: every ring there is, the widest labels.
    window.UpdateState(MakeState(true, false, false, true, NoiseMode::Off));
    window.UpdatePhone(ConnectedPhone());
    const int withPhone = cardHeight();

    auto *phoneRow = window.findChild<Gui::Widget::PhoneRow *>();
    auto *watchRow = window.findChild<Gui::Widget::WatchRow *>();
    auto *clock = window.findChild<QTimer *>("watchClock");
    QVERIFY(watchRow != nullptr && clock != nullptr);
    QVERIFY(!watchRow->Presentation().visible);
    QVERIFY(watchRow->isHidden());
    QVERIFY(!clock->isActive());

    // The watch fills the window at the tallest, its module right under the phone's.
    window.UpdateWatch(ConnectedWatch());
    QCOMPARE(cardHeight(), window.height());
    QVERIFY(!watchRow->isHidden());
    QCOMPARE(watchRow->height(), Gui::PopupMetrics::kWatchHeight);
    QCOMPARE(watchRow->y(), phoneRow->geometry().bottom() + 1 + Gui::PopupMetrics::kGap);
    const auto row = watchRow->Presentation();
    QCOMPARE(row.name, QString{"vivo WATCH GT2"});
    QVERIFY(row.detail.endsWith("80%"));
    QVERIFY(row.heartRate.contains("72"));
    // The heart rate ages while it is shown.
    QVERIFY(clock->isActive());

    // Its ring sits second, after the phone's; five rings fit side by side in the module.
    std::vector<Gui::Widget::Battery *> rings;
    for (auto *battery : window.findChildren<Gui::Widget::Battery *>()) {
        if (!battery->isHidden()) {
            rings.push_back(battery);
        }
    }
    QCOMPARE(rings.size(), size_t{5});
    std::sort(rings.begin(), rings.end(), [](auto *a, auto *b) { return a->x() < b->x(); });
    QCOMPARE(rings[0]->getGlyph(), Gui::Widget::Battery::Glyph::Phone);
    QCOMPARE(rings[1]->getGlyph(), Gui::Widget::Battery::Glyph::Watch);
    QCOMPARE(rings[1]->getValue(), Gui::Widget::Battery::ValueType{80});
    const QRect module{
        Gui::PopupMetrics::kPadding, 0, Gui::PopupMetrics::kWidth - Gui::PopupMetrics::kPadding * 2,
        1};
    QVERIFY(rings.front()->x() >= module.left());
    QVERIFY(rings.back()->geometry().right() <= module.right());
    for (size_t i = 1; i < rings.size(); ++i) {
        QVERIFY2(
            rings[i - 1]->geometry().right() < rings[i]->x(),
            qPrintable(QString{"ring %1 overlaps the next"}.arg(i - 1)));
    }

    // A reading too old is not shown, and nothing is left to age.
    auto old = ConnectedWatch();
    old.heartRateTime = QDateTime::currentMSecsSinceEpoch() - 11 * 60'000;
    window.UpdateWatch(old);
    QVERIFY(watchRow->Presentation().heartRate.isEmpty());
    QVERIFY(!clock->isActive());

    // Away from the phone, the watch keeps its module and loses its ring.
    window.UpdateWatch({.present = true, .name = "vivo WATCH GT2"});
    QCOMPARE(cardHeight(), window.height());
    QCOMPARE(watchRow->Presentation().detail, QString{"未连接"});
    QVERIFY(rings[1]->isHidden());

    // Forgotten with the phone.
    window.UpdateWatch({});
    QCOMPARE(cardHeight(), withPhone);
    QVERIFY(!watchRow->Presentation().visible);

    // Connected directly, without a phone: the watch has its module all the same.
    window.UpdatePhone({});
    const int withoutPhone = cardHeight();
    auto direct = ConnectedWatch();
    direct.source = Gui::WatchSource::Direct;
    window.UpdateWatch(direct);
    QVERIFY(!watchRow->isHidden());
    QCOMPARE(
        cardHeight(), withoutPhone + Gui::PopupMetrics::kWatchHeight + Gui::PopupMetrics::kGap);
    QCOMPARE(watchRow->Presentation().detail, QString{"直连 · 80%"});
    QVERIFY(!rings[1]->isHidden());
}

void PopupTests::DrainsTheSceneWhileDisconnected()
{
    Gui::MainWindow window;
    auto *scene = window.findChild<Gui::Widget::DeviceScene *>();
    QVERIFY(scene != nullptr);

    window.Available();
    window.Bind();
    QVERIFY(scene->IsDormant());
    QCOMPARE(scene->Dormancy(), 1.0);
    QCOMPARE(scene->LightLevel(), 0.0); // the case light is off

    window.UpdateState(InCase(NoiseMode::Off));
    QVERIFY(!scene->IsDormant());
    QCOMPARE(scene->Dormancy(), 0.0);
    QVERIFY(scene->LightLevel() > 0.0);
}

void PopupTests::LaysOutTheOpenPopupAsStatesArrive()
{
    // The way it goes in use: the popup is open, then the earbuds and the phone report in.
    Gui::MainWindow window;
    window.Available();
    window.Bind();
    window.ShowWithoutActivating();
    QTRY_VERIFY_WITH_TIMEOUT(window.isVisible(), 2000);

    window.UpdateState(InCase(NoiseMode::Off));
    QTest::qWait(150);
    window.UpdatePhone(ConnectedPhone());
    QTest::qWait(1200);

    const QString directory = QString{APD_BINARY_DIR} + "/Binary/popup-preview";
    QDir{}.mkpath(directory);
    QVERIFY(window.grab().toImage().save(directory + "/live-in-case-with-phone.png"));

    // Once the fades are over, no widget paints through its fade effect: the effect paints from
    // a cache that the card growing (moving the content) leaves where the widget used to be.
    const QImage live = window.grab().toImage();
    for (auto *widget : window.findChildren<QWidget *>()) {
        if (auto *effect = widget->graphicsEffect()) {
            QVERIFY2(!effect->isEnabled(), qPrintable(widget->objectName()));
            effect->setEnabled(false);
        }
    }
    QCOMPARE(window.grab().toImage(), live);

    emit window.HideSafely();
    QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), 2000);
}

void PopupTests::FillsTheGaugesAsTheCardOpens()
{
    Gui::MainWindow window;
    window.UpdateState(InCase(NoiseMode::Off));
    auto batteries = window.findChildren<Gui::Widget::Battery *>();
    // The phone's ring stays hidden without a phone.
    batteries.removeIf([](const auto *battery) { return battery->isHidden(); });
    QCOMPARE(batteries.size(), 3);

    window.ShowWithoutActivating();
    // The gauges start empty and count up while the card grows.
    for (auto *battery : batteries) {
        QVERIFY(battery->isSweeping());
        QVERIFY(battery->displayedValue() < battery->getValue());
    }

    // Frames of the card opening, for a look at the bands arriving.
    Gui::Widget::PopupReveal *reveal = nullptr;
    for (auto *widget : QApplication::topLevelWidgets()) {
        if (auto *candidate = qobject_cast<Gui::Widget::PopupReveal *>(widget);
            candidate != nullptr && candidate->isVisible())
        {
            reveal = candidate;
        }
    }
    QVERIFY(reveal != nullptr);
    QList<QImage> frames;
    QElapsedTimer clock;
    clock.start();
    while (reveal->IsPlaying() && clock.elapsed() < 2000) {
        frames.append(reveal->grab().toImage());
        QTest::qWait(45);
    }
    if (!frames.isEmpty()) {
        const QSize tile = frames.front().deviceIndependentSize().toSize();
        QImage strip{
            QSize{tile.width() * static_cast<int>(frames.size()), tile.height()},
            QImage::Format_ARGB32_Premultiplied};
        strip.fill(QColor{"#7F7F7F"});
        QPainter painter{&strip};
        for (int i = 0; i < frames.size(); ++i) {
            painter.drawImage(QRect{QPoint{tile.width() * i, 0}, tile}, frames[i]);
        }
        painter.end();
        const QString directory = QString{APD_BINARY_DIR} + "/Binary/popup-preview";
        QDir{}.mkpath(directory);
        strip.save(directory + "/reveal-frames.png");
    }

    QTRY_VERIFY_WITH_TIMEOUT(window.isVisible(), 2000);
    for (auto *battery : batteries) {
        QTRY_VERIFY_WITH_TIMEOUT(!battery->isSweeping(), 2000);
        QCOMPARE(battery->displayedValue(), static_cast<qreal>(battery->getValue()));
    }
    emit window.HideSafely();
    QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), 2000);
}

void PopupTests::PulsesOnceIntoLowBattery()
{
    QWidget host;
    auto *battery = new Gui::Widget::Battery{&host};
    battery->setShape(Gui::Widget::Battery::Shape::Ring);
    battery->setBatterySize(36, 36);
    battery->setAnimated(true);
    battery->setValue(60);
    host.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host));

    // Draining within the normal range just sweeps.
    battery->setValue(40);
    QVERIFY(battery->isSweeping());
    QVERIFY(!battery->isPulsing());

    // Crossing into the alarm range beats once, and stops.
    battery->setValue(15);
    QVERIFY(battery->isPulsing());
    QTRY_VERIFY_WITH_TIMEOUT(!battery->isPulsing(), 3000);

    // Without motion it simply shows the value.
    battery->setAnimated(false);
    battery->setValue(80);
    QVERIFY(!battery->isSweeping());
    QCOMPARE(battery->displayedValue(), 80.0);
}

void PopupTests::DrawsTheDeviceInsideTheRing()
{
    using Gui::Widget::Battery;
    const auto make = [](Battery::Glyph glyph) {
        auto battery = std::make_unique<Battery>();
        battery->setShape(Battery::Shape::Ring);
        battery->setBatterySize(46, 46);
        battery->setValue(80);
        battery->setGlyph(glyph);
        return battery;
    };
    const auto plain = make(Battery::Glyph::None);
    const auto phone = make(Battery::Glyph::Phone);
    QCOMPARE(phone->getGlyph(), Battery::Glyph::Phone);

    // The label keeps room for the bolt, so plugging in never shifts the ring.
    QVERIFY(phone->width() >= plain->width());
    const int width = phone->width();
    phone->setCharging(true);
    QCOMPARE(phone->width(), width);

    // Something is drawn in the middle of the ring; without a glyph it stays empty.
    const auto inkInCentre = [](Battery &battery) {
        const QImage image = battery.grab().toImage();
        const qreal ratio = image.devicePixelRatio();
        const QColor background = image.pixelColor(0, 0);
        const QPoint centre{
            qRound(battery.width() / 2.0 * ratio), qRound((Battery::kRingHaloRoom + 23) * ratio)};
        const int reach = qRound(8 * ratio);
        int ink = 0;
        for (int dy = -reach; dy <= reach; ++dy) {
            for (int dx = -reach; dx <= reach; ++dx) {
                ink += image.pixelColor(centre + QPoint{dx, dy}) != background ? 1 : 0;
            }
        }
        return ink;
    };
    QCOMPARE(inkInCentre(*plain), 0);
    QVERIFY(inkInCentre(*phone) > 10);
}

void PopupTests::DrawsRoundChoices()
{
    using Gui::Widget::SegmentedControl;
    QWidget host;
    host.resize(300, 70);
    auto *control = new SegmentedControl{&host};
    control->SetStyle(SegmentedControl::Style::Round);
    control->setGeometry(0, 0, 300, 70);
    for (int i = 0; i < 3; ++i) {
        control->AddSegment(SegmentedControl::Icon::Off, QString::number(i));
    }
    host.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host));
    control->SetSelected(1, false);

    // The selection is the round button at the top of its column.
    const QRectF pill = control->PillRect();
    QCOMPARE(pill.width(), qreal{SegmentedControl::kRoundSize});
    QCOMPARE(pill.height(), qreal{SegmentedControl::kRoundSize});
    QCOMPARE(pill.center().x(), 150.0);
    QCOMPARE(pill.top(), 0.0);

    QSignalSpy clicked{control, &SegmentedControl::SegmentClicked};
    ClickSegment(control, 2);
    QCOMPARE(clicked.size(), 1);
    QCOMPARE(clicked.front().front().toInt(), 2);
}

void PopupTests::PresentsTheTrayPanel()
{
    auto input = PanelInput();
    const auto panel = Gui::PresentTrayPanel(input);

    QCOMPARE(panel.earbuds.size(), size_t{2});
    // The pair in use tells its batteries; the other one whether it is there.
    QCOMPARE(panel.earbuds[0].detail, QString{"L 100% · R 86%"});
    QVERIFY(panel.earbuds[0].active);
    QVERIFY(!panel.earbuds[1].connected);
    QVERIFY(!panel.earbuds[1].detail.isEmpty());
    QCOMPARE(panel.noiseMode, std::optional{NoiseMode::NoiseCancelling});
    QVERIFY(panel.noiseEnabled);

    QVERIFY(panel.phone.visible);
    QCOMPARE(panel.phoneBattery, std::optional{76});
    QVERIFY(panel.phoneCharging);
    QCOMPARE(panel.phoneChoices.size(), size_t{2});
    QVERIFY(panel.phoneChoices[0].selected);
    QCOMPARE(panel.phoneChoices[1].address, uint64_t{0});
    QVERIFY(!panel.phoneChoices[1].selected);
    // The watch under the phone, with its heart rate.
    QVERIFY(panel.watch.visible);
    QCOMPARE(panel.watch.name, QString{"vivo WATCH GT2"});
    QCOMPARE(panel.watch.detail, QString{"经手机 · 80%"});
    QCOMPARE(panel.watch.heartRate, QString{"♥ 72 · 1 分钟前"});

    // In the case, noise control waits for an earbud; without a phone, the row offers one.
    input.budsState = InCase(NoiseMode::Off);
    input.phone = {};
    input.phoneAddress = 0;
    input.watch = {};
    const auto idle = Gui::PresentTrayPanel(input);
    QVERIFY(!idle.watch.visible);
    QVERIFY(idle.noiseMode.has_value());
    QVERIFY(!idle.noiseEnabled);
    QVERIFY(!idle.phone.visible);
    QVERIFY(!idle.phone.name.isEmpty());
    QVERIFY(!idle.phoneBattery.has_value());
    QVERIFY(idle.phoneChoices.back().selected);

    // A bound phone Windows does not list stays in the list, selected.
    input.phoneAddress = 9;
    input.phone = {.bound = true, .name = "Old phone"};
    const auto unlisted = Gui::PresentTrayPanel(input);
    QCOMPARE(unlisted.phoneChoices.size(), size_t{3});
    QCOMPARE(unlisted.phoneChoices[1].address, uint64_t{9});
    QVERIFY(unlisted.phoneChoices[1].selected);
}

void PopupTests::DrivesTheTrayPanel()
{
    qRegisterMetaType<NoiseMode>("Core::Buds::NoiseMode");
    Gui::TrayPanel panel;
    panel.SetPresentation(Gui::PresentTrayPanel(PanelInput()));
    const auto row = [&](const QString &name) { return PanelRowNamed(panel, name); };

    panel.Popup(QPoint{600, 600});
    QVERIFY(QTest::qWaitForWindowExposed(&panel));

    // Only earbuds that are connected can be switched to; the pair in use is ticked.
    QVERIFY(row("earbuds:1")->isEnabled());
    QVERIFY(row("earbuds:1")->HasCheckMark());
    QVERIFY(!row("earbuds:2")->isEnabled());

    // The phone's watch shows under the phone row, to look at only. (In zh_CN, as installed.)
    QVERIFY(row("watch") != nullptr);
    QCOMPARE(row("watch")->Title(), QString{"vivo WATCH GT2"});
    QCOMPARE(row("watch")->Detail(), QString{"经手机 · 80%"});
    QVERIFY(row("watch")->testAttribute(Qt::WA_TransparentForMouseEvents));
    QVERIFY(row("watch")->y() > row("phone")->y());

    // Noise control right in the panel.
    QSignalSpy noise{&panel, &Gui::TrayPanel::NoiseModeRequested};
    ClickSegment(panel.findChild<Gui::Widget::SegmentedControl *>(), 2);
    QCOMPARE(noise.size(), 1);
    QCOMPARE(noise.front().front().value<NoiseMode>(), NoiseMode::Transparency);

    // A switch flips where it is, and the panel stays open.
    QSignalSpy latency{&panel, &Gui::TrayPanel::LowAudioLatencyToggled};
    row("lowAudioLatency")->click();
    QCOMPARE(latency.size(), 1);
    QVERIFY(latency.front().front().toBool());
    QVERIFY(panel.isVisible());

    // The phone row opens the list of phones, and asks for it to be looked up again.
    QSignalSpy refresh{&panel, &Gui::TrayPanel::PhoneChoicesRequested};
    QVERIFY(row("phoneChoice:7") == nullptr);
    const int closedHeight = panel.height();
    const int bottom = panel.geometry().bottom();
    row("phone")->click();
    QVERIFY(panel.IsPhoneListExpanded());
    QCOMPARE(refresh.size(), 1);
    QVERIFY(row("phoneChoice:7")->HasCheckMark());
    QVERIFY(panel.height() > closedHeight);
    // It grows upwards, keeping its bottom edge.
    QCOMPARE(panel.geometry().bottom(), bottom);

    // Picking one closes the panel, as a menu item does.
    QSignalSpy chosen{&panel, &Gui::TrayPanel::PhoneChosen};
    row("phoneChoice:0")->click();
    QVERIFY(!panel.isVisible());
    QTRY_COMPARE(chosen.size(), 1);
    QCOMPARE(chosen.front().front().toULongLong(), 0ull);

    // Opening again starts with the list folded; Esc closes it.
    panel.Popup(QPoint{600, 600});
    QVERIFY(QTest::qWaitForWindowExposed(&panel));
    QVERIFY(!panel.IsPhoneListExpanded());
    QTest::keyClick(&panel, Qt::Key_Escape);
    QVERIFY(!panel.isVisible());

    panel.Popup(QPoint{600, 600});
    QVERIFY(QTest::qWaitForWindowExposed(&panel));
    QSignalSpy switched{&panel, &Gui::TrayPanel::SwitchDeviceRequested};
    row("earbuds:1")->click();
    QVERIFY(!panel.isVisible());
    QTRY_COMPARE(switched.size(), 1);
    QCOMPARE(switched.front().front().toULongLong(), 1ull);
}

void PopupTests::PlaysTheConfirmedMode()
{
    Gui::MainWindow window;
    window.UpdateState(Worn(NoiseMode::Off));
    window.ShowWithoutActivating();
    QTRY_VERIFY_WITH_TIMEOUT(window.isVisible(), 2000);

    auto *control = window.findChild<Gui::Widget::SegmentedControl *>();
    QVERIFY(control != nullptr);
    ClickSegment(control, static_cast<int>(NoiseMode::Transparency));
    QVERIFY(!control->IsConfirming());

    window.UpdateState(Worn(NoiseMode::Transparency));
    QVERIFY(control->IsConfirming());
    QTRY_VERIFY_WITH_TIMEOUT(!control->IsConfirming(), 2000);

    emit window.HideSafely();
    QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), 2000);
}

void PopupTests::SlidesTheSwitch()
{
    QWidget host;
    auto *toggle = new Gui::Widget::ToggleSwitch{&host};
    host.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host));
    QCOMPARE(toggle->Position(), 0.0);

    QTest::mouseClick(toggle, Qt::LeftButton);
    QVERIFY(toggle->isChecked());
    QVERIFY(toggle->IsSliding());
    QTRY_COMPARE_WITH_TIMEOUT(toggle->Position(), 1.0, 2000);

    // Set while hidden, it is just there.
    host.hide();
    toggle->setChecked(false);
    QCOMPARE(toggle->Position(), 0.0);
}

void PopupTests::RendersSettingsAndNotificationPreviews()
{
    // Still pictures: everything in its final place.
    Gui::Motion::SetOverride(false);
    const auto restore = qScopeGuard([] { Gui::Motion::SetOverride(true); });

    const QString directory = QString{APD_BINARY_DIR} + "/Binary/popup-preview";
    QDir{}.mkpath(directory);

    Core::QuickConnect::Controller quickConnect{
        std::make_shared<Core::QuickConnect::NullBackend>()};
    auto &theme = Gui::Theme::Manager::Instance();
    for (const auto mode : {Gui::Theme::Mode::Light, Gui::Theme::Mode::Dark}) {
        theme.SetMode(mode);
        const char *themeName = mode == Gui::Theme::Mode::Dark ? "dark" : "light";

        Gui::SettingsWindow settings{[] { return 0; }, quickConnect};
        settings.UpdateDevices({
            {.address = 1, .name = "vivo TWS 5e", .connected = true, .active = true},
            {.address = 2, .name = "vivo TWS 4", .connected = false, .active = false},
        });
        settings.show();
        QVERIFY(QTest::qWaitForWindowExposed(&settings));
        for (int page = 0; page < settings.GetTabCount(); ++page) {
            settings.SetTabIndex(page);
            QTest::qWait(30); // let the scroll area take in the new page's height
            if (page == 0) {
                // A short page fits without a scroll bar.
                auto *area = settings.findChild<QScrollArea *>("pagesScrollArea");
                QVERIFY(area != nullptr);
                QVERIFY(!area->verticalScrollBar()->isVisible());
            }
            QVERIFY(settings.grab().toImage().save(
                QString{"%1/settings-%2-%3.png"}.arg(directory, themeName).arg(page)));
        }
        settings.hide();

        Gui::NotificationWindow notification;
        notification.Show("Quick connect", "Connecting to vivo TWS 5e...", false, true, QRect{});
        QVERIFY(notification.grab().toImage().save(
            QString{"%1/notification-%2.png"}.arg(directory, themeName)));
        notification.hide();
    }
    theme.SetMode(Gui::Theme::Mode::Light);
}

void PopupTests::FollowsTheCardWhileItOpens()
{
    Gui::MainWindow window;
    window.Available();
    window.Bind();
    const int pictureHeight = window.CardGeometry().height();

    window.ShowWithoutActivating();
    Gui::Widget::PopupReveal *reveal = nullptr;
    for (auto *widget : QApplication::topLevelWidgets()) {
        if (auto *candidate = qobject_cast<Gui::Widget::PopupReveal *>(widget);
            candidate != nullptr && candidate->IsExpanding())
        {
            reveal = candidate;
        }
    }
    QVERIFY(reveal != nullptr);
    QCOMPARE(reveal->height(), pictureHeight);

    // The earbuds report in while the card is still growing: it grows into the taller card.
    window.UpdateState(Worn(NoiseMode::Off));
    QVERIFY(!window.isVisible());
    QCOMPARE(reveal->geometry(), window.CardGeometry());
    QVERIFY(reveal->height() > pictureHeight);

    QTRY_VERIFY_WITH_TIMEOUT(window.isVisible(), 2000);
    emit window.HideSafely();
    QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), 2000);
}

void PopupTests::ForgetsHoverWhenHidden()
{
    QWidget host;
    auto *button = new Gui::Widget::CloseButton{&host};
    host.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host));

    QEnterEvent enter{QPointF{4, 4}, QPointF{4, 4}, QPointF{4, 4}};
    QCoreApplication::sendEvent(button, &enter);
    QTRY_COMPARE_WITH_TIMEOUT(button->HoverLevel(), 1.0, 2000);

    // Closed under the mouse, it gets no leave event; it must not open hovered next time.
    host.hide();
    QCOMPARE(button->HoverLevel(), 0.0);
}

void PopupTests::KeepsRoomForTheAlarmHalo()
{
    Gui::Widget::Battery battery;
    battery.setShape(Gui::Widget::Battery::Shape::Ring);
    battery.setBatterySize(36, 36);
    battery.setShowText(false);
    // The ring sits below a margin as deep as its halo and swell reach.
    QCOMPARE(battery.height(), 36 + Gui::Widget::Battery::kRingHaloRoom);
    const qreal penWidth = 36 * 0.09;
    const qreal reach = penWidth * 1.2 + 18 * 0.06; // halo spread and swell at their peak
    QVERIFY(Gui::Widget::Battery::kRingHaloRoom >= reach);
}

void PopupTests::NamesTheBindingButtons()
{
    Gui::SelectWindow selector{"Pick", {"vivo TWS 5e", "vivo TWS 4"}};
    auto *box = selector.findChild<QDialogButtonBox *>();
    QVERIFY(box != nullptr);
    // In the app's own words, not Qt's untranslated English.
    QCOMPARE(box->button(QDialogButtonBox::Yes)->text(), QString{"确定"});
    QCOMPARE(box->button(QDialogButtonBox::Cancel)->text(), QString{"取消"});
    selector.SetAcceptText("绑定");
    QCOMPARE(box->button(QDialogButtonBox::Yes)->text(), QString{"绑定"});

    // A double click picks the item.
    auto *list = selector.findChild<QListWidget *>();
    QVERIFY(list != nullptr);
    selector.show();
    QVERIFY(QTest::qWaitForWindowExposed(&selector));
    const auto rect = list->visualItemRect(list->item(1));
    QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, rect.center());
    QTest::mouseDClick(list->viewport(), Qt::LeftButton, {}, rect.center());
    QVERIFY(selector.HasResult());
    QCOMPARE(selector.GetSeletedIndex(), 1);
}

QTEST_MAIN(PopupTests)

#include "PopupTests.moc"
