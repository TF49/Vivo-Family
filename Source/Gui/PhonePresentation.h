//
// VivoPods - part of Vivo Family.
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//

#pragma once

#include <optional>

#include <QString>

#include "../Core/PhoneProtocol.h"

namespace Gui {

// What the tray knows about the bound phone.
struct PhoneView {
    // Nothing bound: the phone line is hidden.
    bool bound{false};
    bool connected{false};
    QString name;
    std::optional<Core::Phone::Status> status;

    bool operator==(const PhoneView &rhs) const = default;
};

// One line for the tray menu and tooltip, e.g. "vivo S19 Pro · 87% · Charging · 5G".
// Empty when no phone is bound.
QString PhoneStatusLine(const PhoneView &view);

// The phone module of the popup. Its battery is a ring in the batteries module.
struct PhoneRowPresentation {
    // Nothing bound: there is no module.
    bool visible{false};
    bool connected{false};
    QString name;
    // "Connected · CMCC", "Not connected".
    QString detail;
    // Bars out of 4 and "5G", while connected and known.
    std::optional<int> signal;
    QString network;

    bool operator==(const PhoneRowPresentation &rhs) const = default;
};

PhoneRowPresentation PresentPhoneRow(const PhoneView &view);

} // namespace Gui
