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
#include <vector>

#include <QList>
#include <QString>

#include "Base.h"
#include "PhonePresentation.h"
#include "WatchPresentation.h"
#include "../Core/Base.h"

namespace Gui {

// What the tray panel (the right-click panel, in place of a context menu) is built from.
struct TrayPanelInput {
    struct PairedPhone {
        uint64_t address{0};
        QString name;
    };

    Status status{Status::Unavailable};
    // The active earbuds' state, while they are connected.
    std::optional<Core::Buds::State> budsState;
    QList<Core::Buds::DeviceSummary> devices;
    PhoneView phone;
    uint64_t phoneAddress{0};
    QList<PairedPhone> pairedPhones;
    bool phoneNotifications{true};
    WatchView watch;
    bool lowAudioLatency{false};
    // Unix ms, which ages the watch's heart rate.
    int64_t nowMs{0};
};

struct TrayPanelPresentation {
    struct EarbudsRow {
        uint64_t address{0};
        QString name;
        // "L 100% · R 86%" for the pair in use, "Connected" or "Not connected" otherwise.
        QString detail;
        bool connected{false};
        bool active{false};

        bool operator==(const EarbudsRow &) const = default;
    };

    struct PhoneChoice {
        // 0 for "Don't use a phone".
        uint64_t address{0};
        QString name;
        bool selected{false};

        bool operator==(const PhoneChoice &) const = default;
    };

    std::vector<EarbudsRow> earbuds;
    // Known once the earbuds reported it; switching needs an earbud worn.
    std::optional<Core::Buds::NoiseMode> noiseMode;
    bool noiseEnabled{false};

    // The phone row: the bound phone, or an invitation to pick one.
    PhoneRowPresentation phone;
    std::optional<int> phoneBattery;
    bool phoneCharging{false};
    // What expanding the phone row offers, ending with "Don't use a phone".
    std::vector<PhoneChoice> phoneChoices;
    bool phoneNotifications{false};

    // The phone's watch, under the phone row; hidden when there is none.
    WatchRowPresentation watch;

    bool lowAudioLatency{false};

    bool operator==(const TrayPanelPresentation &) const = default;
};

TrayPanelPresentation PresentTrayPanel(const TrayPanelInput &input);

} // namespace Gui
