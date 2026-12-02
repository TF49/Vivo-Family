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
#include <optional>
#include <vector>

#include <QString>
#include <QStringList>

#include "../Helper.h"
#include "../Logger.h"

namespace Core::Buds {

class Battery
{
public:
    using ValueType = uint32_t;

    Battery() = default;
    inline Battery(ValueType value) : _optValue{value} {}

    bool operator==(const Battery &rhs) const = default;

    inline bool Available() const
    {
        return _optValue.has_value();
    }

    inline ValueType Value() const
    {
        if (!_optValue.has_value()) {
            LOG(Warn, "Trying to get the battery value but unavailable.");
            return 0;
        }
        return _optValue.value();
    }

    inline bool IsLowBattery() const
    {
        if (!_optValue.has_value()) {
            LOG(Warn, "Trying to determine that the battery is low but unavailable.");
            return false;
        }
        return _optValue.value() <= 20;
    }

private:
    std::optional<ValueType> _optValue;
};

enum class Model : uint32_t {
    Unknown = 0,
    TWS_5e,
    TWS_3e,

    _Max
};

enum class Side : uint32_t { Left, Right };

// The values are the mode byte of the vivo noise control commands (0x0130 / 0x8230).
enum class NoiseMode : uint8_t {
    NoiseCancelling = 0,
    Off = 1,
    Transparency = 2,
};

struct BasicState {
    Battery battery;
    bool isCharging{false};

    bool operator==(const BasicState &rhs) const = default;
};

struct PodState : BasicState {
    bool isInEar{false};
    bool isInCase{false};

    bool operator==(const PodState &rhs) const = default;
};

struct CaseState : BasicState {
    bool isBothPodsInCase{false};

    bool operator==(const CaseState &rhs) const = default;
};

struct PodsState {
    PodState left, right;

    bool operator==(const PodsState &rhs) const = default;
};

struct State {
    // The Bluetooth address of the earbuds this is about.
    uint64_t address{0};
    Model model{Model::Unknown};
    PodsState pods;
    CaseState caseBox;
    // Whether the earbuds reported where they are; the in-ear and in-case flags mean nothing before.
    bool wearReported{false};
    std::optional<NoiseMode> noiseMode;
    QString displayName;

    bool operator==(const State &rhs) const = default;
};

// Maps the Bluetooth name of a paired device to the model it is.
inline Model ModelFromDeviceName(const QString &name)
{
    if (name.contains("5e", Qt::CaseInsensitive)) {
        return Model::TWS_5e;
    }
    if (name.contains("3e", Qt::CaseInsensitive)) {
        return Model::TWS_3e;
    }
    return Model::Unknown;
}

// Noise control only acts on an earbud that is worn; in the case or in the hand the earbuds
// ignore the command. Before the earbuds said where they are, it is worth a try.
inline bool CanControlNoise(const State &state)
{
    return !state.wearReported || state.pods.left.isInEar || state.pods.right.isInEar;
}

// The bound earbuds are stored as their Bluetooth addresses in hex, most preferred first, e.g.
// "D096EAEBA88E,70357B7744BC". Malformed or repeated entries are dropped.
inline std::vector<uint64_t> ParseBoundDevices(const QString &text)
{
    std::vector<uint64_t> result;
    for (const auto &part : text.split(',', Qt::SkipEmptyParts)) {
        bool ok = false;
        const uint64_t address = part.trimmed().toULongLong(&ok, 16);
        if (ok && address != 0 && std::find(result.begin(), result.end(), address) == result.end()) {
            result.push_back(address);
        }
    }
    return result;
}

inline QString FormatBoundDevices(const std::vector<uint64_t> &addresses)
{
    QStringList parts;
    for (const auto address : addresses) {
        parts.append(QString{"%1"}.arg(address, 12, 16, QChar{'0'}).toUpper());
    }
    return parts.join(',');
}

// The colour a pair of earbuds is drawn in. The earbuds do not report theirs, so the user picks it.
enum class DeviceColor : uint8_t {
    White,
    Black,
    SkyBlue,
};

inline QString ToSettingName(DeviceColor color)
{
    switch (color) {
    case DeviceColor::Black:
        return "Black";
    case DeviceColor::SkyBlue:
        return "SkyBlue";
    default:
        return "White";
    }
}

// The colours of the bound earbuds, stored as "D096EAEBA88E=Black,70357B7744BC=White". Earbuds
// without an entry, or with one this version does not know, are white.
inline DeviceColor ColorOf(const QString &colors, uint64_t address)
{
    for (const auto &entry : colors.split(',', Qt::SkipEmptyParts)) {
        const auto parts = entry.split('=');
        bool ok = false;
        if (parts.size() != 2 || parts[0].trimmed().toULongLong(&ok, 16) != address || !ok) {
            continue;
        }
        const auto name = parts[1].trimmed();
        if (name == "Black") {
            return DeviceColor::Black;
        }
        if (name == "SkyBlue") {
            return DeviceColor::SkyBlue;
        }
        return DeviceColor::White;
    }
    return DeviceColor::White;
}

// `colors` with the entry of `address` set to `color`.
inline QString WithColor(const QString &colors, uint64_t address, DeviceColor color)
{
    QStringList entries;
    for (const auto &entry : colors.split(',', Qt::SkipEmptyParts)) {
        bool ok = false;
        const auto key = entry.section('=', 0, 0).trimmed().toULongLong(&ok, 16);
        if (ok && key != address) {
            entries.append(entry.trimmed());
        }
    }
    entries.append(
        QString{"%1=%2"}.arg(address, 12, 16, QChar{'0'}).toUpper().arg(ToSettingName(color)));
    return entries.join(',');
}

// A bound pair of earbuds, for picking which one the popup shows.
struct DeviceSummary {
    uint64_t address{0};
    QString name;
    bool connected{false};
    bool active{false};

    bool operator==(const DeviceSummary &rhs) const = default;
};

} // namespace Core::Buds

template <>
inline QString Helper::ToString<Core::Buds::Model>(const Core::Buds::Model &value)
{
    switch (value) {
    case Core::Buds::Model::TWS_5e:
        return "vivo TWS 5e";
    case Core::Buds::Model::TWS_3e:
        return "vivo TWS 3e";
    default:
        return "vivo TWS";
    }
}

template <>
inline QString Helper::ToString<Core::Buds::Side>(const Core::Buds::Side &value)
{
    switch (value) {
    case Core::Buds::Side::Left:
        return "Left";
    case Core::Buds::Side::Right:
        return "Right";
    default:
        return "Unknown";
    }
}

template <>
inline QString Helper::ToString<Core::Buds::NoiseMode>(const Core::Buds::NoiseMode &value)
{
    switch (value) {
    case Core::Buds::NoiseMode::NoiseCancelling:
        return "NoiseCancelling";
    case Core::Buds::NoiseMode::Off:
        return "Off";
    case Core::Buds::NoiseMode::Transparency:
        return "Transparency";
    default:
        return "Unknown";
    }
}
