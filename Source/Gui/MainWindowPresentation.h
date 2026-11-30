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
#include <vector>

#include <QPoint>
#include <QRect>
#include <QSize>
#include <QString>

#include "Base.h"
#include "../Core/Base.h"

namespace Gui {

enum class ButtonAction : uint32_t {
    NoButton,
    Bind,
};

enum class BatteryBadge : uint32_t {
    None,
    Left,
    Right,
    Case,
};

// The line under the title saying where the earbuds are.
enum class WearSummary : uint32_t {
    Unknown,
    BothInEar,
    LeftInEar,
    RightInEar,
    InCase,
    OutOfCase,
};

// Where each earbud is drawn in the picture.
struct ScenePresentation {
    bool leftInCase{false}, rightInCase{false};
    bool leftInEar{false}, rightInEar{false};

    bool operator==(const ScenePresentation &) const = default;
};

struct BatteryPresentation {
    bool visible{false};
    bool charging{false};
    uint32_t value{0};
    BatteryBadge badge{BatteryBadge::None};

    bool operator==(const BatteryPresentation &) const = default;
};

struct MainWindowPresentation {
    Status status{Status::Unavailable};
    QString title;
    ButtonAction buttonAction{ButtonAction::NoButton};
    // The earbuds picture, shown while the earbuds report their state.
    std::optional<Core::Buds::Model> deviceModel;
    // Whose earbuds these are, to draw them in their colour.
    uint64_t deviceAddress{0};
    ScenePresentation scene;
    WearSummary wear{WearSummary::Unknown};
    BatteryPresentation leftBattery;
    BatteryPresentation rightBattery;
    BatteryPresentation caseBattery;
    // The noise control row is shown once the earbuds reported their mode.
    std::optional<Core::Buds::NoiseMode> noiseMode;
    // False while no earbud is worn: the earbuds ignore noise control then.
    bool noiseControlEnabled{false};

    bool operator==(const MainWindowPresentation &) const = default;
};

class MainWindowViewModel
{
public:
    void UpdateState(const Core::Buds::State &state);
    void Available();
    void Unavailable();
    void Disconnect();
    void Bind();
    void Unbind();

    MainWindowPresentation Present() const;

private:
    Status _status{Status::Unavailable};
    std::optional<Core::Buds::State> _state;
};

// Decides when to warn about a low battery: once per part when it drops to `kThreshold` or below
// while not charging, again only after it charged back to `kRearm` or was put on the charger.
class LowBatteryMonitor
{
public:
    static constexpr uint32_t kThreshold = 20;
    static constexpr uint32_t kRearm = 25;

    struct Alert {
        BatteryBadge part{BatteryBadge::None};
        uint32_t value{0};

        bool operator==(const Alert &) const = default;
    };

    std::vector<Alert> Update(const Core::Buds::State &state);

private:
    bool _alerted[3]{false, false, false}; // left, right, case
};

// The picture of `model` in the resources.
QString DeviceImageResource(Core::Buds::Model model);
QPoint PopupPosition(const QRect &availableGeometry, QSize windowSize, QSize margin);

} // namespace Gui
