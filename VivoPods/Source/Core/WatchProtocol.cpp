//
// VivoPods - part of Vivo Family.
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//

#include "WatchProtocol.h"

#include <algorithm>

#include <QStringList>

namespace Core::Watch {

std::optional<uint64_t> ParseAddress(const QString &text)
{
    const auto parts = text.split(':');
    if (parts.size() != 6) {
        return std::nullopt;
    }

    uint64_t address = 0;
    for (const auto &part : parts) {
        if (part.size() != 2) {
            return std::nullopt;
        }
        // Checked by hand: `toUInt` would take a sign or blanks.
        const auto isHex = [](QChar ch) {
            return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F');
        };
        if (!std::all_of(part.begin(), part.end(), isHex)) {
            return std::nullopt;
        }
        address = (address << 8) | part.toUInt(nullptr, 16);
    }
    if (address == 0) {
        return std::nullopt;
    }
    return address;
}

QString FormatAddress(uint64_t address)
{
    QStringList parts;
    for (int shift = 40; shift >= 0; shift -= 8) {
        parts.append(QString{"%1"}.arg((address >> shift) & 0xFF, 2, 16, QChar{'0'}).toUpper());
    }
    return parts.join(':');
}

std::optional<int> ParseBatteryLevel(std::span<const uint8_t> value)
{
    if (value.empty()) {
        return std::nullopt;
    }
    return (std::min)(static_cast<int>(value[0]), 100);
}

std::optional<int> ParseHeartRateMeasurement(std::span<const uint8_t> value)
{
    if (value.empty()) {
        return std::nullopt;
    }
    const bool wide = (value[0] & 0x01) != 0;
    int rate = 0;
    if (wide) {
        if (value.size() < 3) {
            return std::nullopt;
        }
        rate = value[1] | (value[2] << 8);
    }
    else {
        if (value.size() < 2) {
            return std::nullopt;
        }
        rate = value[1];
    }
    if (rate == 0) {
        return std::nullopt;
    }
    return rate;
}

bool LooksLikeWatch(const QString &name)
{
    return name.contains("WATCH", Qt::CaseInsensitive);
}

std::optional<PairedDevice> PickPairedWatch(const QList<PairedDevice> &devices)
{
    std::optional<PairedDevice> found;
    for (const auto &device : devices) {
        if (device.address == 0 || !LooksLikeWatch(device.name)) {
            continue;
        }
        if (found.has_value()) {
            return std::nullopt;
        }
        found = device;
    }
    return found;
}

} // namespace Core::Watch
