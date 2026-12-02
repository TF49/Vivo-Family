//
// VivoPods - part of Vivo Family.
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//

#include "TrayPanelPresentation.h"

#include <QCoreApplication>
#include <QStringList>

namespace Gui {

namespace {

// "L 100% · R 86%", the parts that report a level.
QString BatterySummary(const Core::Buds::State &state)
{
    QStringList parts;
    if (state.pods.left.battery.Available()) {
        parts.append(QString{"L %1%"}.arg(state.pods.left.battery.Value()));
    }
    if (state.pods.right.battery.Available()) {
        parts.append(QString{"R %1%"}.arg(state.pods.right.battery.Value()));
    }
    return parts.join(QString{" · "});
}

} // namespace

TrayPanelPresentation PresentTrayPanel(const TrayPanelInput &input)
{
    TrayPanelPresentation result;

    const bool budsReporting = input.status == Status::Updating && input.budsState.has_value();
    for (const auto &device : input.devices) {
        TrayPanelPresentation::EarbudsRow row{
            .address = device.address,
            .name = device.name.isEmpty() ? QCoreApplication::translate("TrayPanelPresentation", "Unknown earbuds") : device.name,
            .connected = device.connected,
            .active = device.active,
        };
        if (!device.connected) {
            row.detail = QCoreApplication::translate("TrayPanelPresentation", "Not connected");
        }
        else {
            const auto summary =
                device.active && budsReporting ? BatterySummary(*input.budsState) : QString{};
            row.detail = summary.isEmpty() ? QCoreApplication::translate("TrayPanelPresentation", "Connected") : summary;
        }
        result.earbuds.push_back(row);
    }

    if (budsReporting && input.budsState->noiseMode.has_value()) {
        result.noiseMode = input.budsState->noiseMode;
        result.noiseEnabled = Core::Buds::CanControlNoise(*input.budsState);
    }

    result.phone = PresentPhoneRow(input.phone);
    if (!result.phone.visible) {
        result.phone.name = QCoreApplication::translate("TrayPanelPresentation", "No phone in use");
        result.phone.detail = QCoreApplication::translate("TrayPanelPresentation", "Choose a phone");
    }
    if (input.phone.connected && input.phone.status.has_value()) {
        result.phoneBattery = input.phone.status->battery;
        result.phoneCharging = input.phone.status->charging;
    }

    bool boundListed = false;
    for (const auto &phone : input.pairedPhones) {
        const bool selected = phone.address == input.phoneAddress;
        boundListed = boundListed || selected;
        result.phoneChoices.push_back({
            .address = phone.address,
            .name = phone.name.isEmpty() ? QCoreApplication::translate("TrayPanelPresentation", "Unknown phone") : phone.name,
            .selected = selected,
        });
    }
    if (input.phoneAddress != 0 && !boundListed) {
        // Bound, but Windows did not list it (yet): keep it there and selected.
        result.phoneChoices.push_back({
            .address = input.phoneAddress,
            .name = input.phone.name.isEmpty() ? QCoreApplication::translate("TrayPanelPresentation", "Bound phone") : input.phone.name,
            .selected = true,
        });
    }
    result.phoneChoices.push_back({
        .address = 0,
        .name = QCoreApplication::translate("TrayPanelPresentation", "Don't use a phone"),
        .selected = input.phoneAddress == 0,
    });

    result.phoneNotifications = input.phoneNotifications;
    result.watch = PresentWatchRow(input.watch, input.nowMs);
    result.lowAudioLatency = input.lowAudioLatency;
    return result;
}

} // namespace Gui
