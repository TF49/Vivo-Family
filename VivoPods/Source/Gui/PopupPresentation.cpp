//
// VivoPods - part of Vivo Family.
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//

#include "PopupPresentation.h"

#include <algorithm>

namespace Gui {

using namespace PopupMetrics;

QList<QRect> PopupLayout::Modules() const
{
    QList<QRect> modules{earbuds};
    for (const auto &module : {batteries, noise, phone, watch}) {
        if (module.has_value()) {
            modules.append(*module);
        }
    }
    return modules;
}

PopupLayout LayoutPopup(const PopupLayoutInput &input)
{
    constexpr int kInnerWidth = kWidth - kPadding * 2;
    constexpr int kTextLeft = 24;
    constexpr int kCloseSize = 24;
    constexpr int kTextWidth = kWidth - kTextLeft - 60;

    PopupLayout layout;
    layout.title = {kTextLeft, 18, kTextWidth, 30};
    layout.status = {kTextLeft, 48, kTextWidth, 18};
    layout.close = {kWidth - kTextLeft - kCloseSize, 22, kCloseSize, kCloseSize};

    int top = kHeaderHeight;
    const auto stack = [&](int height) {
        const QRect module{kPadding, top, kInnerWidth, height};
        top += height + kGap;
        return module;
    };

    layout.earbuds = stack(kEarbudsHeight + (input.bindButton ? kBindRoom : 0));
    layout.scene = {(kWidth - kSceneWidth) / 2, layout.earbuds.top() + 6, kSceneWidth, kSceneHeight};
    if (input.bindButton) {
        layout.bindButton = QRect{(kWidth - 240) / 2, layout.scene.bottom() + 1 + 4, 240, 40};
    }
    if (input.batteries) {
        layout.batteries = stack(kBatteriesHeight);
    }
    if (input.noise) {
        const QRect noise = stack(kNoiseHeight);
        layout.noise = noise;
        layout.noiseTitle = {noise.left() + 16, noise.top() + 12, noise.width() - 32, 18};
        layout.noiseControl = {
            noise.left() + 8, layout.noiseTitle.bottom() + 1 + 8, noise.width() - 16,
            kRoundControlHeight};
    }
    if (input.phone) {
        layout.phone = stack(kPhoneHeight);
    }
    if (input.watch) {
        layout.watch = stack(kWatchHeight);
    }
    layout.cardHeight = top - kGap + kPadding;
    return layout;
}

int MaxPopupHeight()
{
    int tallest = 0;
    for (int bits = 0; bits < 32; ++bits) {
        const PopupLayoutInput input{
            .bindButton = (bits & 1) != 0,
            .batteries = (bits & 2) != 0,
            .noise = (bits & 4) != 0,
            .phone = (bits & 8) != 0,
            .watch = (bits & 16) != 0,
        };
        // The bind button is there only without earbuds, and noise control only with them.
        if (input.bindButton && input.noise) {
            continue;
        }
        tallest = (std::max)(tallest, LayoutPopup(input).cardHeight);
    }
    return tallest;
}

std::vector<DeviceRingPresentation> PresentDeviceRings(
    const MainWindowPresentation &earbuds, const PhoneView &phone, const WatchView &watch)
{
    std::vector<DeviceRingPresentation> rings;

    if (phone.bound && phone.connected && phone.status.has_value() &&
        phone.status->battery.has_value())
    {
        rings.push_back({
            .glyph = DeviceGlyph::Phone,
            .value = static_cast<uint32_t>(*phone.status->battery),
            .charging = phone.status->charging,
        });
    }

    // The watch does not tell whether it is charging.
    if (const auto battery = WatchBattery(watch); battery.has_value()) {
        rings.push_back({.glyph = DeviceGlyph::Watch, .value = static_cast<uint32_t>(*battery)});
    }

    if (earbuds.deviceModel.has_value()) {
        const auto add = [&](const BatteryPresentation &battery, DeviceGlyph glyph) {
            if (battery.visible) {
                rings.push_back({.glyph = glyph, .value = battery.value, .charging = battery.charging});
            }
        };
        add(earbuds.leftBattery, DeviceGlyph::LeftEarbud);
        add(earbuds.rightBattery, DeviceGlyph::RightEarbud);
        add(earbuds.caseBattery, DeviceGlyph::Case);
    }
    return rings;
}

} // namespace Gui
