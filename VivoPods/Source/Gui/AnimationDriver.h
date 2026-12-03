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
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

#include <QAbstractAnimation>
#include <QElapsedTimer>
#include <QString>

class QScreen;

namespace Gui {

// Qt advances every animation from one 16 ms timer, about 60 frames a second whatever the display
// does, and Qt timers on Windows cannot fire more often than every 10 ms anyway. This driver
// ticks from its own thread on a high-resolution waitable timer at the refresh rate of the screen
// our windows are on (the fastest of them when they are spread over several, the primary screen
// when none is shown). The rate is read from the active display path, which tells 59.94 Hz from
// 60 Hz, and is checked again while animations run, so a window dragged to another screen or a
// screen switching modes is followed. A screen faster than `kMaxFramesPerSecond` gets a whole
// fraction of its rate (360 Hz → 180), so every tick still lands on a refresh. At most one tick
// waits on the GUI thread, so a busy GUI drops frames rather than queueing them.
class AnimationDriver final : public QAnimationDriver
{
    Q_OBJECT

public:
    static constexpr qreal kMaxFramesPerSecond = 240.0;
    // For screens that do not report a rate (Windows uses 0 and 1 for "hardware default").
    static constexpr qreal kDefaultFramesPerSecond = 60.0;

    explicit AnimationDriver(QObject *parent = nullptr);
    ~AnimationDriver() override;

    qint64 elapsed() const override;
    qreal FramesPerSecond() const
    {
        return _framesPerSecond;
    }

    // The tick rate for a screen refreshing at `refreshRate` Hz.
    static qreal FramesPerSecondFor(qreal refreshRate);
    // The tick rate when windows are shown on screens refreshing at `refreshRates`.
    static qreal FramesPerSecondForScreens(const QList<qreal> &refreshRates);

protected:
    void start() override;
    void stop() override;

private:
    // Time since the driver started, as Qt expects from `elapsed`.
    QElapsedTimer _clock;
    qreal _framesPerSecond{kDefaultFramesPerSecond};
    bool _rateKnown{false};

    // GDI device name → refresh rate of the active display paths. Read again after a few seconds:
    // some drivers switch modes without a display change message, which Qt's rate relies on.
    std::vector<std::pair<QString, qreal>> _preciseRates;
    QElapsedTimer _preciseRatesAge;
    QElapsedTimer _lastCheck;

    // Frames delivered since animations started, for the log.
    int _frames{0};

    std::mutex _mutex;
    std::condition_variable_any _wake;
    bool _running{false};
    std::atomic<int64_t> _periodNs{16'666'667};
    std::atomic<bool> _tickQueued{false};
    std::jthread _ticker;

    void UpdateInterval();
    void ForgetPreciseRates();
    qreal RefreshRateOf(QScreen *screen);
    void RunTicker(std::stop_token stopToken);
    void Tick();
};

} // namespace Gui
