//
// VivoPods - part of Vivo Family.
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//

#pragma once

#include <cstdint>
#include <optional>

#include <QChar>
#include <QString>

#include "../Core/PhoneProtocol.h"
#include "../Core/WatchProtocol.h"

namespace Gui {

// Where what is known about the watch comes from.
enum class WatchSource {
    // The phone relays it (protocol.md 4.8).
    Phone,
    // This computer's own Bluetooth LE connection to the watch (`Core::Watch::Manager`).
    Direct,
};

// What the tray knows about the watch: through the connected phone, or through this computer's
// own connection to it (see `MergeWatchView`).
struct WatchView {
    // Nothing known: the watch is hidden.
    bool present{false};
    // Whether the source (the phone, or this computer) is connected to the watch.
    bool connected{false};
    QString name;
    std::optional<int> battery;
    std::optional<int> heartRate;
    // When the heart rate was measured, Unix ms.
    std::optional<int64_t> heartRateTime;
    WatchSource source{WatchSource::Phone};

    bool operator==(const WatchView &rhs) const = default;
};

// The view of what the phone reported, while it is connected.
WatchView MakeWatchView(bool phoneConnected, const Core::Phone::Watch &watch);

// What the tray shows: the phone's report while the phone is connected and reports a watch;
// otherwise this computer's own connection while it is up; otherwise the watch this computer
// knows of, not connected; otherwise nothing.
WatchView MergeWatchView(
    bool phoneConnected, const Core::Phone::Watch &phoneWatch,
    const Core::Watch::DirectState &direct);

// The watch's battery, while the phone is connected to it and it reported one.
std::optional<int> WatchBattery(const WatchView &view);

// Readings older than this are not shown.
constexpr inline int64_t kHeartRateMaxAgeMs = 10 * 60 * 1000;
// What the heart rate text begins with.
constexpr inline QChar kHeartSymbol{0x2665};

// The watch module of the popup and the watch row of the tray panel.
struct WatchRowPresentation {
    // No watch known: there is no row.
    bool visible{false};
    bool connected{false};
    QString name;
    // "Via phone · 80%", "Direct · 80%", "Via phone", "Direct" or "Not connected".
    QString detail;
    // "♥ 72 · Just now", "♥ 72 · 3 min ago"; empty without a reading of the last 10 minutes.
    QString heartRate;

    bool operator==(const WatchRowPresentation &rhs) const = default;
};

// `nowMs` is the current Unix time in ms, which ages the heart rate.
WatchRowPresentation PresentWatchRow(const WatchView &view, int64_t nowMs);

} // namespace Gui
