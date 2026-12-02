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

#include <optional>

#include <QEasingCurve>

namespace Gui::Motion {

// Shared timing, so motion across the popups, notifications and settings reads as one system.
// Durations in milliseconds.
inline constexpr int kQuick = 140;    // hover and press feedback
inline constexpr int kBase = 240;     // fades, text swaps, small moves
inline constexpr int kGentle = 360;   // a card or page arriving
inline constexpr int kEmphasis = 640; // gauges filling, numbers counting

// Things arriving decelerate; things leaving accelerate; a small overshoot marks a "pop".
inline QEasingCurve Enter()
{
    return QEasingCurve{QEasingCurve::OutCubic};
}
inline QEasingCurve Exit()
{
    return QEasingCurve{QEasingCurve::InCubic};
}
inline QEasingCurve Pop()
{
    QEasingCurve curve{QEasingCurve::OutBack};
    curve.setOvershoot(1.6);
    return curve;
}
inline QEasingCurve Breathe()
{
    return QEasingCurve{QEasingCurve::InOutSine};
}

// Whether the interface animates. Follows Windows' "Animation effects" accessibility setting
// (Settings > Accessibility > Visual effects), read fresh on every call so turning it off takes
// effect at the next change without a restart. When it is off, changes jump to their end state.
bool Enabled();

// Pins `Enabled()` to a value, or follows Windows again with `std::nullopt`. For tests, which
// must not depend on the settings of the machine they run on.
void SetOverride(std::optional<bool> enabled);

} // namespace Gui::Motion
