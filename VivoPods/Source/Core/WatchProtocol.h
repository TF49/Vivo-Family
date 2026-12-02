//
// VivoPods - part of Vivo Family.
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//

#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>
#include <span>

#include <QList>
#include <QString>

//
// What this computer needs to talk to the watch (a vivo WATCH GT2) itself, over Bluetooth LE.
//
// The watch accepts one central at a time. While vivo Health on the phone holds it, it does not
// advertise and this computer cannot reach it; when the phone lets go, this computer may connect
// and read the standard Battery (0x180F) and Heart Rate (0x180D) services. It never fights the
// phone for the watch: see `Policy`.
//
// Everything here is plain logic, no Bluetooth, so it is tested on its own.
//
namespace Core::Watch {

// "A4:C1:38:12:34:56" (either case) to 0xA4C138123456; nothing for anything else, or all zeros.
std::optional<uint64_t> ParseAddress(const QString &text);
// 0xA4C138123456 to "A4:C1:38:12:34:56".
QString FormatAddress(uint64_t address);

// Battery Level (0x2A19): one byte, 0-100. Nothing for an empty value; above 100 is clamped.
std::optional<int> ParseBatteryLevel(std::span<const uint8_t> value);
// Heart Rate Measurement (0x2A37): flags bit 0 picks a uint8 or a little-endian uint16 rate.
// Nothing for a value too short, or a rate of 0 (the sensor has no reading, e.g. not worn).
std::optional<int> ParseHeartRateMeasurement(std::span<const uint8_t> value);

// A paired Bluetooth LE device Windows knows.
struct PairedDevice {
    uint64_t address{0};
    QString name;

    bool operator==(const PairedDevice &rhs) const = default;
};

// Whether the name looks like a watch: it contains "WATCH", in any case.
bool LooksLikeWatch(const QString &name);
// The paired watch to use when nothing else names one: the only paired device that looks like a
// watch. Nothing when there is none, or more than one to choose from.
std::optional<PairedDevice> PickPairedWatch(const QList<PairedDevice> &devices);

// What this computer's own connection to the watch knows.
struct DirectState {
    // An address is known, so the watch can be connected directly.
    bool known{false};
    bool connected{false};
    QString name;
    // 0-100; known only while connected.
    std::optional<int> battery;
    // Beats per minute, and when they arrived (Unix ms).
    std::optional<int> heartRate;
    std::optional<int64_t> heartRateTime;

    bool operator==(const DirectState &rhs) const = default;
};

// What decides whether this computer may hold the watch.
struct PolicyInput {
    // The companion app on the phone is connected (`Phone::Manager` `Connected` .. `Disconnected`).
    bool phoneLinkUp{false};
    // The connected phone reports a watch (`Phone::Watch::present`).
    bool phoneReportsWatch{false};
    // Which watch to connect to is known.
    bool addressKnown{false};

    bool operator==(const PolicyInput &rhs) const = default;
};

// The phone comes first.
//
// While the phone's companion app is connected this computer never connects to the watch: the
// phone may want it back at any moment. Once the phone reports a watch, a connection this computer
// holds is dropped at once, so vivo Health can take the watch again. (A connection is kept through
// the moment between the phone's hello and its first `watch` message, and with a phone that does
// not report watches; it is just not made again.)
namespace Policy {

// Whether to look for the watch's advertisements and connect when it shows up.
constexpr bool MayConnect(const PolicyInput &input)
{
    return input.addressKnown && !input.phoneLinkUp;
}

// Whether a connection this computer holds has to go now.
constexpr bool MustRelease(const PolicyInput &input)
{
    return !input.addressKnown || (input.phoneLinkUp && input.phoneReportsWatch);
}

} // namespace Policy

// Waits between failed attempts: 5 s, doubling up to 60 s, back to 5 s after a success.
class Backoff
{
public:
    static constexpr std::chrono::milliseconds kFirst{std::chrono::seconds{5}};
    static constexpr std::chrono::milliseconds kMax{std::chrono::seconds{60}};

    explicit Backoff(std::chrono::milliseconds first = kFirst, std::chrono::milliseconds max = kMax)
        : _first{first}, _max{max}, _next{first}
    {
    }

    // How long to wait after this failure; the next one waits twice as long.
    std::chrono::milliseconds Fail()
    {
        const auto delay = _next;
        _next = (std::min)(_next * 2, _max);
        return delay;
    }

    void Reset()
    {
        _next = _first;
    }

private:
    std::chrono::milliseconds _first, _max, _next;
};

} // namespace Core::Watch
