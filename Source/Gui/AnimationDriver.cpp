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

#if defined APD_OS_WIN
    #include <Windows.h>
#endif

#include "../Logger.h"

namespace Gui {

namespace {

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

    const auto watch = [this](QScreen *screen) {
        connect(screen, &QScreen::refreshRateChanged, this, &AnimationDriver::UpdateInterval);
    };
    for (auto *screen : QGuiApplication::screens()) {
        watch(screen);
    }
    connect(qApp, &QGuiApplication::screenAdded, this, [this, watch](QScreen *screen) {
        watch(screen);
        UpdateInterval();
    });
    connect(qApp, &QGuiApplication::screenRemoved, this, [this] {
        // Removal is reported before the screen leaves the list.
        QTimer::singleShot(0, this, &AnimationDriver::UpdateInterval);
    });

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

qreal AnimationDriver::FramesPerSecondFor(const QList<qreal> &refreshRates)
{
    qreal fastest = 0.0;
    for (const auto rate : refreshRates) {
        fastest = (std::max)(fastest, rate);
    }
    return std::clamp(fastest, kMinFramesPerSecond, kMaxFramesPerSecond);
}

void AnimationDriver::UpdateInterval()
{
    QList<qreal> rates;
    for (const auto *screen : QGuiApplication::screens()) {
        rates.append(screen->refreshRate());
    }
    _framesPerSecond = FramesPerSecondFor(rates);
    _periodNs = static_cast<int64_t>(std::llround(1e9 / _framesPerSecond));
    LOG(Info, "Animations run at {:.0f} frames per second.", _framesPerSecond);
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
    _clock.invalidate();
}

void AnimationDriver::Tick()
{
    _tickQueued = false;
    if (isRunning()) {
        advance();
    }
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
