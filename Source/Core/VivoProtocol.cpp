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

#include "VivoProtocol.h"

#include <algorithm>
#include <utility>

namespace Core::Vivo {

namespace {

constexpr uint8_t kPreamble = 0xFF;
constexpr uint8_t kFlagChecksum = 0x01;
constexpr uint8_t kFlagLongLength = 0x02;
constexpr uint8_t kMaxVersion = 4;

Frame MakeRequest(uint8_t version, uint16_t vendor, uint16_t command, std::vector<uint8_t> payload)
{
    return Frame{
        .version = version,
        .flags = 0,
        .vendor = vendor,
        .command = command,
        .payload = std::move(payload),
    };
}

std::optional<uint8_t> BatteryLevel(uint8_t value)
{
    return value <= 100 ? std::optional<uint8_t>{value} : std::nullopt;
}

} // namespace

std::vector<uint8_t> Encode(const Frame &frame)
{
    const auto length = frame.payload.size();
    const bool longLength = length > 0xFF;

    std::vector<uint8_t> result;
    result.reserve(9 + length);
    result.push_back(kPreamble);
    result.push_back(frame.version);
    // Requests never carry a checksum; the length width follows the payload.
    result.push_back(static_cast<uint8_t>(
        (frame.flags & ~(kFlagChecksum | kFlagLongLength)) | (longLength ? kFlagLongLength : 0)));
    if (longLength) {
        result.push_back(static_cast<uint8_t>(length >> 8));
    }
    result.push_back(static_cast<uint8_t>(length & 0xFF));
    result.push_back(static_cast<uint8_t>(frame.vendor >> 8));
    result.push_back(static_cast<uint8_t>(frame.vendor & 0xFF));
    result.push_back(static_cast<uint8_t>(frame.command >> 8));
    result.push_back(static_cast<uint8_t>(frame.command & 0xFF));
    result.insert(result.end(), frame.payload.begin(), frame.payload.end());
    return result;
}

std::vector<Frame> FrameDecoder::Feed(std::span<const uint8_t> bytes)
{
    _buffer.insert(_buffer.end(), bytes.begin(), bytes.end());

    std::vector<Frame> frames;
    const auto &buffer = _buffer;
    size_t pos = 0;

    const auto skip = [&] {
        ++pos;
        ++_droppedBytes;
    };

    while (true) {
        while (pos < buffer.size() && buffer[pos] != kPreamble) {
            skip();
        }
        const size_t available = buffer.size() - pos;
        if (available < 3) {
            break;
        }

        const uint8_t version = buffer[pos + 1];
        const uint8_t flags = buffer[pos + 2];
        if (version == 0 || version > kMaxVersion ||
            (flags & ~(kFlagChecksum | kFlagLongLength)) != 0)
        {
            skip();
            continue;
        }

        const size_t lengthBytes = (flags & kFlagLongLength) != 0 ? 2 : 1;
        if (available < 3 + lengthBytes) {
            break;
        }
        const size_t length = lengthBytes == 2
                                  ? (static_cast<size_t>(buffer[pos + 3]) << 8) | buffer[pos + 4]
                                  : buffer[pos + 3];
        if (length > kMaxPayloadLength) {
            skip();
            continue;
        }

        const size_t headerLength = 3 + lengthBytes + 4;
        const size_t checksumLength = (flags & kFlagChecksum) != 0 ? 1 : 0;
        const size_t total = headerLength + length + checksumLength;
        if (available < total) {
            break;
        }

        const size_t field = pos + 3 + lengthBytes;
        Frame frame{
            .version = version,
            .flags = flags,
            .vendor = static_cast<uint16_t>((buffer[field] << 8) | buffer[field + 1]),
            .command = static_cast<uint16_t>((buffer[field + 2] << 8) | buffer[field + 3]),
            .payload = {
                buffer.begin() + static_cast<std::ptrdiff_t>(pos + headerLength),
                buffer.begin() + static_cast<std::ptrdiff_t>(pos + headerLength + length)},
        };
        frames.push_back(std::move(frame));
        pos += total;
    }

    _buffer.erase(_buffer.begin(), _buffer.begin() + static_cast<std::ptrdiff_t>(pos));
    return frames;
}

void FrameDecoder::Reset()
{
    _buffer.clear();
    _droppedBytes = 0;
}

Frame MakeHandshake()
{
    return MakeRequest(4, kVendorGaia, Command::Handshake, {});
}

Frame MakeQueryBattery()
{
    return MakeRequest(4, kVendorVivo, Command::QueryBattery, {});
}

Frame MakeQueryWear()
{
    return MakeRequest(3, kVendorVivo, Command::QueryWear, {});
}

Frame MakeQueryModel()
{
    return MakeRequest(3, kVendorVivo, Command::QueryModel, {});
}

Frame MakeQueryNoiseMode()
{
    return MakeRequest(3, kVendorVivo, Command::QueryNoiseMode, {});
}

Frame MakeSetNoiseMode(Buds::NoiseMode mode, const std::vector<uint8_t> &suffix)
{
    std::vector<uint8_t> payload{static_cast<uint8_t>(mode)};
    payload.insert(payload.end(), suffix.begin(), suffix.end());
    return MakeRequest(4, kVendorVivo, Command::SetNoiseMode, std::move(payload));
}

std::vector<Frame> MakeInitialQueries(Buds::Model model)
{
    std::vector<Frame> queries;
    if (model != Buds::Model::TWS_5e) {
        // Turns on the pushes of the older generations; answered, then ignored.
        for (uint16_t command = 0x0202; command <= 0x0206; ++command) {
            queries.push_back(MakeRequest(4, kVendorVivo, command, {}));
        }
    }
    queries.push_back(MakeQueryBattery());
    queries.push_back(MakeQueryNoiseMode());
    queries.push_back(MakeQueryWear());
    queries.push_back(MakeQueryModel());
    return queries;
}

Frame MakeTimeSyncReply(const DateTime &now)
{
    return MakeRequest(
        3, kVendorVivo, Command::TimeSync,
        {
            static_cast<uint8_t>(now.year / 100),
            static_cast<uint8_t>(now.year % 100),
            static_cast<uint8_t>(now.month),
            static_cast<uint8_t>(now.day),
            static_cast<uint8_t>(now.hour),
            static_cast<uint8_t>(now.minute),
            static_cast<uint8_t>(now.second),
        });
}

bool IsReport(const Frame &frame, uint16_t queryCommand)
{
    const auto vendor = queryCommand == Command::Handshake ? kVendorGaia : kVendorVivo;
    return frame.vendor == vendor && frame.command == Command::Report(queryCommand);
}

std::optional<BatteryReport> ParseBattery(const Frame &frame)
{
    if (!IsReport(frame, Command::QueryBattery) || frame.payload.size() < 4) {
        return std::nullopt;
    }

    const auto &p = frame.payload;
    const uint8_t charging = p.size() >= 5 ? p[4] : 0;
    return BatteryReport{
        .left = BatteryLevel(p[1]),
        .right = BatteryLevel(p[2]),
        .caseBox = BatteryLevel(p[3]),
        .leftCharging = (charging & 0x01) != 0,
        .rightCharging = (charging & 0x02) != 0,
        .caseCharging = (charging & 0x04) != 0,
    };
}

std::optional<WearReport> ParseWear(const Frame &frame)
{
    if (!IsReport(frame, Command::QueryWear) || frame.payload.size() < 2) {
        return std::nullopt;
    }

    const uint8_t flags = frame.payload[1];
    return WearReport{
        .leftInCase = (flags & 0x01) != 0,
        .rightInCase = (flags & 0x02) != 0,
        .leftInEar = (flags & 0x04) != 0,
        .rightInEar = (flags & 0x08) != 0,
    };
}

std::optional<Buds::NoiseMode> ParseNoiseMode(const Frame &frame)
{
    if (!(IsReport(frame, Command::QueryNoiseMode) || IsReport(frame, Command::SetNoiseMode)) ||
        frame.payload.size() < 2)
    {
        return std::nullopt;
    }

    switch (frame.payload[1]) {
    case static_cast<uint8_t>(Buds::NoiseMode::NoiseCancelling):
        return Buds::NoiseMode::NoiseCancelling;
    case static_cast<uint8_t>(Buds::NoiseMode::Off):
        return Buds::NoiseMode::Off;
    case static_cast<uint8_t>(Buds::NoiseMode::Transparency):
        return Buds::NoiseMode::Transparency;
    default:
        return std::nullopt;
    }
}

std::optional<std::vector<uint8_t>> ParseNoiseSuffix(const Frame &frame)
{
    if (!ParseNoiseMode(frame).has_value() || frame.payload.size() < 3) {
        return std::nullopt;
    }
    std::vector<uint8_t> suffix{frame.payload.begin() + 2, frame.payload.end()};
    if (std::all_of(suffix.begin(), suffix.end(), [](uint8_t byte) { return byte == 0; })) {
        return std::nullopt;
    }
    return suffix;
}

std::optional<QString> ParseModelCode(const Frame &frame)
{
    if (!IsReport(frame, Command::QueryModel) || frame.payload.size() < 2) {
        return std::nullopt;
    }

    const size_t length = frame.payload[1];
    if (length == 0 || frame.payload.size() < 2 + length) {
        return std::nullopt;
    }
    return QString::fromLatin1(
        reinterpret_cast<const char *>(frame.payload.data() + 2), static_cast<qsizetype>(length));
}

StateReducer::StateReducer(Buds::Model model, QString displayName, uint64_t address)
    : _model{model}, _displayName{std::move(displayName)}, _address{address}
{
    Reset();
}

void StateReducer::Reset()
{
    _state = Buds::State{};
    _state.address = _address;
    _state.model = _model;
    _state.displayName = _displayName;
    _hasBattery = false;
}

bool StateReducer::Apply(const Frame &frame)
{
    const auto before = _state;

    if (const auto battery = ParseBattery(frame)) {
        const auto toBattery = [](const std::optional<uint8_t> &level) {
            return level.has_value() ? Buds::Battery{*level} : Buds::Battery{};
        };
        _state.pods.left.battery = toBattery(battery->left);
        _state.pods.left.isCharging = battery->leftCharging;
        _state.pods.right.battery = toBattery(battery->right);
        _state.pods.right.isCharging = battery->rightCharging;
        _state.caseBox.battery = toBattery(battery->caseBox);
        _state.caseBox.isCharging = battery->caseCharging;
        const bool first = !_hasBattery;
        _hasBattery = true;
        return first || _state != before;
    }

    if (const auto wear = ParseWear(frame)) {
        _state.pods.left.isInCase = wear->leftInCase;
        _state.pods.right.isInCase = wear->rightInCase;
        _state.pods.left.isInEar = wear->leftInEar;
        _state.pods.right.isInEar = wear->rightInEar;
        _state.caseBox.isBothPodsInCase = wear->leftInCase && wear->rightInCase;
        _state.wearReported = true;
        return _state != before;
    }

    if (const auto mode = ParseNoiseMode(frame)) {
        _state.noiseMode = mode;
        return _state != before;
    }

    return false;
}

} // namespace Core::Vivo
