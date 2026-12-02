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

#include <algorithm>
#include <cstdint>
#include <optional>

namespace Watcher {

enum class Action {
    None,
    LaunchApp,
    QuitApp,
};

// Keeps the main program in step with Bluetooth.
//
// While Bluetooth is on the main program must be running: it is launched whenever it is not,
// whether the user quit it, it crashed or it was ended. When Bluetooth turns off it is asked to
// quit. A copy the user starts while Bluetooth is off is left alone.
//
// A program that exits before it has been seen running for `kStableMs` after a launch is retried
// with a growing delay, so a crash on startup does not become a launch loop. The delay resets once
// a launch has been seen running that long, or when Bluetooth turns off.
//
class Policy
{
public:
    static constexpr uint64_t kStableMs = 30'000;
    static constexpr uint64_t kMinRetryDelayMs = 5'000;
    static constexpr uint64_t kMaxRetryDelayMs = 60'000;

    // `nowMs` is a monotonic clock (`GetTickCount64()` in the watcher).
    Action Evaluate(bool bluetoothOn, bool appRunning, uint64_t nowMs)
    {
        const auto previous = _lastOn;
        _lastOn = bluetoothOn;

        if (!bluetoothOn) {
            _lastLaunchMs.reset();
            _retryDelayMs = 0;
            return previous.value_or(false) ? Action::QuitApp : Action::None;
        }

        if (appRunning) {
            // Seen running long enough after our launch: it is healthy, so forget the backoff.
            if (_lastLaunchMs.has_value() && nowMs - *_lastLaunchMs >= kStableMs) {
                _lastLaunchMs.reset();
                _retryDelayMs = 0;
            }
            return Action::None;
        }

        if (_lastLaunchMs.has_value()) {
            // Gone again before it was seen running stably: wait longer before the next launch.
            if (nowMs - *_lastLaunchMs < _retryDelayMs) {
                return Action::None;
            }
            _retryDelayMs = std::clamp(_retryDelayMs * 2, kMinRetryDelayMs, kMaxRetryDelayMs);
        }
        _lastLaunchMs = nowMs;
        return Action::LaunchApp;
    }

    uint64_t RetryDelayMs() const
    {
        return _retryDelayMs;
    }

private:
    std::optional<bool> _lastOn;
    std::optional<uint64_t> _lastLaunchMs;
    uint64_t _retryDelayMs{0};
};

} // namespace Watcher
