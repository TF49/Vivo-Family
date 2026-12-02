//
// VivoPods - part of Vivo Family.
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//

#include "PhonePresentation.h"

#include <QCoreApplication>
#include <QStringList>

namespace Gui {

QString PhoneStatusLine(const PhoneView &view)
{
    if (!view.bound) {
        return {};
    }

    const auto name =
        view.name.isEmpty() ? QCoreApplication::translate("PhonePresentation", "Phone") : view.name;
    QStringList parts{name};

    if (!view.connected) {
        parts.append(QCoreApplication::translate("PhonePresentation", "Not connected"));
        return parts.join(QString{" · "});
    }
    if (!view.status.has_value()) {
        parts.append(QCoreApplication::translate("PhonePresentation", "Connected"));
        return parts.join(QString{" · "});
    }

    const auto &status = *view.status;
    if (status.battery.has_value()) {
        parts.append(QString{"%1%"}.arg(*status.battery));
    }
    if (status.charging) {
        parts.append(QCoreApplication::translate("PhonePresentation", "Charging"));
    }
    if (!status.network.isEmpty()) {
        parts.append(status.network);
    }
    return parts.join(QString{" · "});
}

PhoneRowPresentation PresentPhoneRow(const PhoneView &view)
{
    if (!view.bound) {
        return {};
    }

    PhoneRowPresentation row{
        .visible = true,
        .connected = view.connected,
        .name = view.name.isEmpty() ? QCoreApplication::translate("PhonePresentation", "Phone")
                                    : view.name,
    };
    if (!view.connected) {
        row.detail = QCoreApplication::translate("PhonePresentation", "Not connected");
        return row;
    }

    QStringList parts{QCoreApplication::translate("PhonePresentation", "Connected")};
    if (view.status.has_value()) {
        const auto &status = *view.status;
        row.signal = status.signal;
        row.network = status.network;
        if (!status.carrier.isEmpty()) {
            parts.append(status.carrier);
        }
    }
    row.detail = parts.join(QString{" · "});
    return row;
}

} // namespace Gui
