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

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include <QString>

#include "Base.h"

//
// The vivo earbuds control protocol.
//
// The earbuds expose a private RFCOMM service (UUID `00000837-d102-11e1-9b23-00025b00a5a5`, the
// one vivo's Android app uses) that speaks a Qualcomm GAIA derived framing:
//
//   FF [version] [flags] [length] [vendor:2] [command:2] [payload...] [checksum?]
//
// - `length` counts the payload only. It is one byte, or two (big-endian) when bit 1 of `flags`
//   is set; the earbuds use that for their JSON telemetry pushes.
// - Bit 0 of `flags` appends a one-byte checksum, which the earbuds have not been seen to use.
// - `vendor` is 0x000A for the generic GAIA handshake and 0x001B for vivo's own commands.
// - `command` 0x01xx sets, 0x02xx queries, and the earbuds answer with `command | 0x8000`.
//
// The earbuds stay silent when a request carries the wrong version: the handshake and the battery
// query must be version 4, the other queries version 3. Setting the noise mode is accepted at
// version 4 by both the TWS 5e and the TWS 3e.
//
// Setting the noise mode takes a model specific suffix after the mode byte. Rather than keeping a
// table, the session echoes the suffix the earbuds report with their mode (`03 01` on the 5e, `04`
// on the 3e; community notes claiming `03` for the 3e are wrong). Pushes after a switch carry a
// zero suffix, which is not a usable one.
//
// The TWS 3e only pushes battery changes after the "registration" queries 0x0202-0x0206; the 5e
// does not need them.
//
// Captured from a vivo TWS 5e (DPD2546A, BES2710, firmware 2.2.3) and a vivo TWS 3e (DPD2321A,
// BES2600).
//
namespace Core::Vivo {

constexpr inline uint16_t kVendorGaia = 0x000A;
constexpr inline uint16_t kVendorVivo = 0x001B;

// The RFCOMM service class of the control channel.
constexpr inline auto kServiceUuid = "00000837-d102-11e1-9b23-00025b00a5a5";

// The noise mode suffix of the TWS 5 family, used until the earbuds report their own.
inline const std::vector<uint8_t> kDefaultNoiseSuffix{0x03, 0x01};

namespace Command {
constexpr inline uint16_t Handshake = 0x0300;
constexpr inline uint16_t QueryBattery = 0x0207;
constexpr inline uint16_t QueryWear = 0x020D;
constexpr inline uint16_t QueryModel = 0x021B;
constexpr inline uint16_t QueryNoiseMode = 0x0230;
constexpr inline uint16_t SetNoiseMode = 0x0130;
constexpr inline uint16_t TimeSync = 0x0509;
constexpr inline uint16_t Telemetry = 0x0224;

constexpr inline uint16_t Report(uint16_t command)
{
    return command | 0x8000;
}
} // namespace Command

struct Frame {
    uint8_t version{3};
    uint8_t flags{0};
    uint16_t vendor{kVendorVivo};
    uint16_t command{0};
    std::vector<uint8_t> payload;

    bool operator==(const Frame &rhs) const = default;
};

std::vector<uint8_t> Encode(const Frame &frame);

// Reassembles frames from the byte stream of the RFCOMM channel, which may split or join them.
class FrameDecoder
{
public:
    // Frames larger than this are taken for garbage and resynchronized past.
    static constexpr size_t kMaxPayloadLength = 4096;

    std::vector<Frame> Feed(std::span<const uint8_t> bytes);
    void Reset();

    // Bytes skipped while looking for the start of a frame.
    size_t DroppedBytes() const
    {
        return _droppedBytes;
    }

private:
    std::vector<uint8_t> _buffer;
    size_t _droppedBytes{0};
};

//
// Requests
//

Frame MakeHandshake();
Frame MakeQueryBattery();
Frame MakeQueryWear();
Frame MakeQueryModel();
Frame MakeQueryNoiseMode();
// `suffix` is what the earbuds reported after their mode, see `ParseNoiseSuffix`.
Frame MakeSetNoiseMode(
    Buds::NoiseMode mode, const std::vector<uint8_t> &suffix = kDefaultNoiseSuffix);

// What to ask right after the handshake.
std::vector<Frame> MakeInitialQueries(Buds::Model model);

struct DateTime {
    int year{2000};
    int month{1};
    int day{1};
    int hour{0};
    int minute{0};
    int second{0};
};

// The answer to the earbuds' time request (0x8509): plain binary, the year split in century and
// year, e.g. `14 1a 08 06 0b 0c 1d` for 2026-08-06 11:12:29.
Frame MakeTimeSyncReply(const DateTime &now);

//
// Reports
//

struct BatteryReport {
    // A level above 100 (0xFF in practice) means the part is not reported, e.g. the case while
    // the pods are out of it.
    std::optional<uint8_t> left, right, caseBox;
    bool leftCharging{false}, rightCharging{false}, caseCharging{false};

    bool operator==(const BatteryReport &rhs) const = default;
};

struct WearReport {
    bool leftInCase{false}, rightInCase{false};
    bool leftInEar{false}, rightInEar{false};

    bool operator==(const WearReport &rhs) const = default;
};

bool IsReport(const Frame &frame, uint16_t queryCommand);

// 0x8207: [00][left %][right %][case %][charging: bit0 left, bit1 right, bit2 case]
std::optional<BatteryReport> ParseBattery(const Frame &frame);
// 0x820D: [00][bit0 left in case, bit1 right in case, bit2 left in ear, bit3 right in ear]
std::optional<WearReport> ParseWear(const Frame &frame);
// 0x8230 / 0x8130: [00][mode][model specific suffix...]
std::optional<Buds::NoiseMode> ParseNoiseMode(const Frame &frame);
// The suffix of a noise mode report, unless it is missing or all zero.
std::optional<std::vector<uint8_t>> ParseNoiseSuffix(const Frame &frame);
// 0x821B: [00][length][model code][length][chip], e.g. "DPD2546A" and "BES2710IUC3"
std::optional<QString> ParseModelCode(const Frame &frame);

// Folds the reports of one connection into a `Buds::State`.
class StateReducer
{
public:
    explicit StateReducer(
        Buds::Model model = Buds::Model::Unknown, QString displayName = {}, uint64_t address = 0);

    // Returns true when the frame changed the state.
    bool Apply(const Frame &frame);
    void Reset();

    const Buds::State &Current() const
    {
        return _state;
    }

    // Whether a battery report arrived yet; until then the state is not worth showing.
    bool HasBattery() const
    {
        return _hasBattery;
    }

private:
    Buds::Model _model;
    QString _displayName;
    uint64_t _address{0};
    Buds::State _state;
    bool _hasBattery{false};
};

} // namespace Core::Vivo

template <>
inline QString Helper::ToString<Core::Vivo::Frame>(const Core::Vivo::Frame &value)
{
    return QString{"v%1 vendor=%2 cmd=%3 payload=%4"}
        .arg(static_cast<int>(value.version))
        .arg(static_cast<int>(value.vendor), 4, 16, QChar{'0'})
        .arg(static_cast<int>(value.command), 4, 16, QChar{'0'})
        .arg(Helper::ToString(value.payload));
}
