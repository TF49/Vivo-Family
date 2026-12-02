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

#include <QAbstractAnimation>
#include <QElapsedTimer>

namespace Gui {

// Qt advances every animation from one 16 ms timer, about 60 frames a second whatever the display
// does, and Qt timers on Windows cannot fire more often than every 10 ms anyway. This driver
// ticks from its own thread on a high-resolution waitable timer at the refresh rate of the
// fastest screen, capped at `kMaxFramesPerSecond`, and follows screens being added, removed or
// changing their rate. At most one tick waits on the GUI thread, so a busy GUI drops frames
// rather than queueing them.
class AnimationDriver final : public QAnimationDriver
{
    Q_OBJECT

public:
    static constexpr qreal kMaxFramesPerSecond = 120.0;
    static constexpr qreal kMinFramesPerSecond = 60.0;

    explicit AnimationDriver(QObject *parent = nullptr);
    ~AnimationDriver() override;

    qint64 elapsed() const override;
    qreal FramesPerSecond() const
    {
        return _framesPerSecond;
    }

    // The tick rate for screens refreshing at `refreshRates`.
    static qreal FramesPerSecondFor(const QList<qreal> &refreshRates);

protected:
    void start() override;
    void stop() override;

private:
    // Time since the driver started, as Qt expects from `elapsed`.
    QElapsedTimer _clock;
    qreal _framesPerSecond{kMinFramesPerSecond};

    std::mutex _mutex;
    std::condition_variable_any _wake;
    bool _running{false};
    std::atomic<int64_t> _periodNs{16'666'667};
    std::atomic<bool> _tickQueued{false};
    std::jthread _ticker;

    void UpdateInterval();
    void RunTicker(std::stop_token stopToken);
    void Tick();
};

} // namespace Gui
