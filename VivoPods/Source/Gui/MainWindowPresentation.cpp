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

#include "MainWindowPresentation.h"

#include <algorithm>

namespace Gui {

namespace {

BatteryPresentation PresentBattery(const Core::Buds::BasicState &state, BatteryBadge badge)
{
    if (!state.battery.Available()) {
        return {};
    }

    return {
        .visible = true,
        .charging = state.isCharging,
        .value = state.battery.Value(),
        .badge = badge,
    };
}

} // namespace

void MainWindowViewModel::UpdateState(const Core::Buds::State &state)
{
    _status = Status::Updating;
    _state = state;
}

void MainWindowViewModel::Available()
{
    if (_status == Status::Unavailable) {
        _status = Status::Disconnected;
    }
}

void MainWindowViewModel::Unavailable()
{
    _status = Status::Unavailable;
    _state.reset();
}

void MainWindowViewModel::Disconnect()
{
    if (_status == Status::Unbind) {
        return;
    }

    _status = Status::Disconnected;
    _state.reset();
}

void MainWindowViewModel::Bind()
{
    _status = Status::Disconnected;
    _state.reset();
}

void MainWindowViewModel::Unbind()
{
    _status = Status::Unbind;
    _state.reset();
}

MainWindowPresentation MainWindowViewModel::Present() const
{
    MainWindowPresentation result;
    result.status = _status;

    switch (_status) {
    case Status::Unavailable:
    case Status::Disconnected:
    case Status::Unbind:
        result.title = DisplayableStatus(_status);
        break;
    default:
        break;
    }

    if (_status == Status::Unbind) {
        result.buttonAction = ButtonAction::Bind;
    }

    if (!_state.has_value()) {
        return result;
    }

    result.title = _state->displayName.isEmpty() ? Helper::ToString(_state->model)
                                                 : _state->displayName;
    result.deviceModel = _state->model;
    result.deviceAddress = _state->address;
    result.leftBattery = PresentBattery(_state->pods.left, BatteryBadge::Left);
    result.rightBattery = PresentBattery(_state->pods.right, BatteryBadge::Right);
    result.caseBattery = PresentBattery(_state->caseBox, BatteryBadge::Case);
    result.noiseMode = _state->noiseMode;
    result.noiseControlEnabled = Core::Buds::CanControlNoise(*_state);

    const auto &left = _state->pods.left;
    const auto &right = _state->pods.right;
    if (_state->wearReported) {
        result.scene = {
            .leftInCase = left.isInCase,
            .rightInCase = right.isInCase,
            .leftInEar = left.isInEar,
            .rightInEar = right.isInEar,
        };
        if (left.isInEar && right.isInEar) {
            result.wear = WearSummary::BothInEar;
        }
        else if (left.isInEar) {
            result.wear = WearSummary::LeftInEar;
        }
        else if (right.isInEar) {
            result.wear = WearSummary::RightInEar;
        }
        else if (left.isInCase && right.isInCase) {
            result.wear = WearSummary::InCase;
        }
        else {
            result.wear = WearSummary::OutOfCase;
        }
    }
    return result;
}

std::vector<LowBatteryMonitor::Alert> LowBatteryMonitor::Update(const Core::Buds::State &state)
{
    std::vector<Alert> alerts;
    const std::pair<const Core::Buds::BasicState *, BatteryBadge> parts[] = {
        {&state.pods.left, BatteryBadge::Left},
        {&state.pods.right, BatteryBadge::Right},
        {&state.caseBox, BatteryBadge::Case},
    };
    for (size_t i = 0; i < std::size(parts); ++i) {
        const auto &[part, badge] = parts[i];
        if (!part->battery.Available()) {
            continue; // not reported (e.g. the case while the pods are out): no news either way
        }
        const auto value = part->battery.Value();
        if (part->isCharging || value >= kRearm) {
            _alerted[i] = false;
        }
        else if (value <= kThreshold && !_alerted[i]) {
            _alerted[i] = true;
            alerts.push_back({badge, value});
        }
    }
    return alerts;
}

QString DeviceImageResource(Core::Buds::Model model)
{
    // Only the TWS 5e has a picture of its own; other vivo earbuds borrow it.
    Q_UNUSED(model);
    return ":/Resource/Image/Device/TWS_5e.svg";
}

QPoint PopupPosition(const QRect &availableGeometry, QSize windowSize, QSize margin)
{
    return {
        (std::max)(
            availableGeometry.left(),
            availableGeometry.right() + 1 - windowSize.width() - margin.width()),
        (std::max)(
            availableGeometry.top(),
            availableGeometry.bottom() + 1 - windowSize.height() - margin.height())};
}

} // namespace Gui
