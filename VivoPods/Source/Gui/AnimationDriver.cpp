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

#include "AnimationDriver.h"

#include <algorithm>
#include <chrono>
#include <cmath>

#include <QGuiApplication>
#include <QScreen>
#include <QTimer>
#include <QWindow>

#if defined APD_OS_WIN
    #include <Windows.h>

    #include <QtGui/qscreen_platform.h>
#endif

#include "../Logger.h"

namespace Gui {

namespace {

using namespace std::chrono_literals;

// How often a running driver looks again at which screens our windows are on.
constexpr auto kScreenCheckInterval = 100ms;
// How long the rates read from the active display paths are trusted.
constexpr auto kPreciseRatesLifetime = 5s;

#if defined APD_OS_WIN
// The refresh rate of every active display path, keyed by its GDI device name ("\\.\DISPLAY1").
// Unlike the integer `DEVMODE` frequency, the path's rational rate tells 59.94 Hz from 60 Hz:
// ticking at 60 on a 59.94 Hz screen puts two ticks into one refresh every 17 seconds.
std::vector<std::pair<QString, qreal>> ActiveDisplayPathRates()
{
    // The configuration can change between the size query and the query itself.
    for (int attempt = 0; attempt < 3; ++attempt) {
        UINT32 pathCount = 0, modeCount = 0;
        if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) !=
            ERROR_SUCCESS)
        {
            return {};
        }
        std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
        std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
        const auto status = QueryDisplayConfig(
            QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount, modes.data(), nullptr);
        if (status == ERROR_INSUFFICIENT_BUFFER) {
            continue;
        }
        if (status != ERROR_SUCCESS) {
            return {};
        }

        std::vector<std::pair<QString, qreal>> rates;
        for (UINT32 i = 0; i < pathCount; ++i) {
            const auto &path = paths[i];
            const auto rate = path.targetInfo.refreshRate;
            if (rate.Denominator == 0) {
                continue;
            }
            const qreal hz = static_cast<qreal>(rate.Numerator) / rate.Denominator;
            if (hz <= 1.0) {
                continue;
            }
            DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
            source.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
            source.header.size = sizeof(source);
            source.header.adapterId = path.sourceInfo.adapterId;
            source.header.id = path.sourceInfo.id;
            if (DisplayConfigGetDeviceInfo(&source.header) == ERROR_SUCCESS) {
                rates.emplace_back(QString::fromWCharArray(source.viewGdiDeviceName), hz);
            }
        }
        return rates;
    }
    return {};
}

QString GdiDeviceName(QScreen *screen)
{
    const auto *native = screen->nativeInterface<QNativeInterface::QWindowsScreen>();
    if (native == nullptr) {
        return {};
    }
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(native->handle(), &info)) {
        return {};
    }
    return QString::fromWCharArray(info.szDevice);
}
#endif

#if defined APD_OS_WIN
// Sleeps until `deadline` on a high-resolution waitable timer (Windows 10 1803+), which wakes
// within a fraction of a millisecond; plain sleeps and timers round up to the system tick.
class PreciseSleeper
{
public:
    PreciseSleeper()
    {
        _timer = CreateWaitableTimerExW(
            nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        if (_timer == nullptr) {
            LOG(Warn, "High-resolution waitable timer unavailable, using a regular one.");
            _timer = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
        }
    }

    ~PreciseSleeper()
    {
        if (_timer != nullptr) {
            CloseHandle(_timer);
        }
    }

    void SleepUntil(std::chrono::steady_clock::time_point deadline)
    {
        const auto remaining = deadline - std::chrono::steady_clock::now();
        if (remaining <= std::chrono::nanoseconds::zero()) {
            return;
        }
        if (_timer == nullptr) {
            std::this_thread::sleep_until(deadline);
            return;
        }
        // Relative due time, in 100 ns units, negative.
        LARGE_INTEGER due;
        due.QuadPart =
            -std::chrono::duration_cast<std::chrono::nanoseconds>(remaining).count() / 100;
        if (SetWaitableTimerEx(_timer, &due, 0, nullptr, nullptr, nullptr, 0)) {
            WaitForSingleObject(_timer, INFINITE);
        }
        else {
            std::this_thread::sleep_until(deadline);
        }
    }

private:
    HANDLE _timer{nullptr};
};
#else
class PreciseSleeper
{
public:
    void SleepUntil(std::chrono::steady_clock::time_point deadline)
    {
        std::this_thread::sleep_until(deadline);
    }
};
#endif

} // namespace

AnimationDriver::AnimationDriver(QObject *parent) : QAnimationDriver{parent}
{
    const auto changed = [this] {
        ForgetPreciseRates();
        UpdateInterval();
    };
    const auto watch = [this, changed](QScreen *screen) {
        connect(screen, &QScreen::refreshRateChanged, this, changed);
    };
    for (auto *screen : QGuiApplication::screens()) {
        watch(screen);
    }
    connect(qApp, &QGuiApplication::screenAdded, this, [watch, changed](QScreen *screen) {
        watch(screen);
        changed();
    });
    connect(qApp, &QGuiApplication::screenRemoved, this, [this, changed] {
        // Removal is reported before the screen leaves the list.
        QTimer::singleShot(0, this, changed);
    });
    connect(qApp, &QGuiApplication::primaryScreenChanged, this, &AnimationDriver::UpdateInterval);

    UpdateInterval();

    _ticker = std::jthread{[this](std::stop_token stopToken) { RunTicker(stopToken); }};
}

AnimationDriver::~AnimationDriver()
{
    _ticker.request_stop();
    _wake.notify_all();
    if (_ticker.joinable()) {
        _ticker.join();
    }
}

qreal AnimationDriver::FramesPerSecondFor(qreal refreshRate)
{
    if (!(refreshRate > 1.0)) {
        return kDefaultFramesPerSecond;
    }
    // Above the cap, tick on every second (third…) refresh rather than at the cap itself: 120
    // ticks on a 144 Hz screen would show some states for one refresh and others for two.
    const auto divisor = (std::max)(1.0, std::ceil(refreshRate / kMaxFramesPerSecond - 1e-6));
    return refreshRate / divisor;
}

qreal AnimationDriver::FramesPerSecondForScreens(const QList<qreal> &refreshRates)
{
    qreal fastest = 0.0;
    for (const auto rate : refreshRates) {
        fastest = (std::max)(fastest, rate);
    }
    return FramesPerSecondFor(fastest);
}

void AnimationDriver::ForgetPreciseRates()
{
    _preciseRates.clear();
    _preciseRatesAge.invalidate();
}

qreal AnimationDriver::RefreshRateOf(QScreen *screen)
{
#if defined APD_OS_WIN
    if (!_preciseRatesAge.isValid() || _preciseRatesAge.durationElapsed() >= kPreciseRatesLifetime)
    {
        _preciseRates = ActiveDisplayPathRates();
        _preciseRatesAge.start();
    }
    const auto device = GdiDeviceName(screen);
    for (const auto &[name, rate] : _preciseRates) {
        if (!device.isEmpty() && name == device) {
            return rate;
        }
    }
#endif
    return screen->refreshRate();
}

void AnimationDriver::UpdateInterval()
{
    _lastCheck.start();

    // The screens our windows are on; an animation in a hidden window is not seen anywhere.
    QList<qreal> rates;
    for (auto *window : QGuiApplication::topLevelWindows()) {
        if (window->isVisible() && window->screen() != nullptr) {
            rates.append(RefreshRateOf(window->screen()));
        }
    }
    if (rates.isEmpty()) {
        if (auto *primary = QGuiApplication::primaryScreen(); primary != nullptr) {
            rates.append(RefreshRateOf(primary));
        }
    }

    const auto framesPerSecond = FramesPerSecondForScreens(rates);
    if (_rateKnown && std::abs(framesPerSecond - _framesPerSecond) < 0.001) {
        return;
    }
    _rateKnown = true;
    _framesPerSecond = framesPerSecond;
    _periodNs = static_cast<int64_t>(std::llround(1e9 / _framesPerSecond));
    LOG(Info, "Animations run at {:.3f} frames per second.", _framesPerSecond);
}

qint64 AnimationDriver::elapsed() const
{
    // Qt adds this to the time it noted when the driver started, so it must count from `start`,
    // not from construction: counting from construction made every animation that started after
    // the first idle period jump straight to its end.
    return _clock.isValid() ? _clock.elapsed() : 0;
}

void AnimationDriver::start()
{
    UpdateInterval();
    _frames = 0;
    _clock.start();
    QAnimationDriver::start();
    {
        std::lock_guard<std::mutex> lock{_mutex};
        _running = true;
    }
    _wake.notify_all();
}

void AnimationDriver::stop()
{
    {
        std::lock_guard<std::mutex> lock{_mutex};
        _running = false;
    }
    QAnimationDriver::stop();
    if (_clock.isValid()) {
        const auto ms = _clock.elapsed();
        if (ms > 0) {
            LOG(Debug, "Animations ran {} frames in {} ms ({:.1f} fps, target {:.1f}).", _frames,
                ms, _frames * 1000.0 / ms, _framesPerSecond);
        }
    }
    _clock.invalidate();
}

void AnimationDriver::Tick()
{
    _tickQueued = false;
    if (!isRunning()) {
        return;
    }
    // A window shown after its animation started, or dragged to another screen while animating.
    if (!_lastCheck.isValid() || _lastCheck.durationElapsed() >= kScreenCheckInterval) {
        UpdateInterval();
    }
    ++_frames;
    advance();
}

void AnimationDriver::RunTicker(std::stop_token stopToken)
{
    using Clock = std::chrono::steady_clock;

    PreciseSleeper sleeper;
    while (!stopToken.stop_requested()) {
        {
            std::unique_lock<std::mutex> lock{_mutex};
            _wake.wait(lock, stopToken, [this] { return _running; });
            if (stopToken.stop_requested()) {
                return;
            }
        }

        // Frames are due on a fixed grid from the moment the animations started, so a late wake
        // shortens the next wait instead of pushing every later frame back.
        auto next = Clock::now();
        while (!stopToken.stop_requested()) {
            {
                std::lock_guard<std::mutex> lock{_mutex};
                if (!_running) {
                    break;
                }
            }

            const std::chrono::nanoseconds period{_periodNs.load()};
            next += period;
            const auto now = Clock::now();
            if (next < now) {
                // Fell behind (the machine slept, the GUI stalled): pick up from now.
                next = now + period;
            }
            sleeper.SleepUntil(next);

            if (!_tickQueued.exchange(true)) {
                QMetaObject::invokeMethod(this, &AnimationDriver::Tick, Qt::QueuedConnection);
            }
        }
    }
}

} // namespace Gui
