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
#include <QRect>

#include "MainWindowPresentation.h"
#include "PhonePresentation.h"
#include "WatchPresentation.h"

namespace Gui {

// The popup is a panel of rounded modules, like macOS Control Center.
namespace PopupMetrics {
constexpr int kWidth = 340;
// Between the panel's edge and its modules.
constexpr int kPadding = 14;
constexpr int kGap = 10;
constexpr int kPanelRadius = 24;
constexpr int kModuleRadius = 16;
constexpr int kHeaderHeight = 74;
constexpr int kEarbudsHeight = 132;
// What the bind button under the picture adds to the earbuds module.
constexpr int kBindRoom = 52;
constexpr int kBatteriesHeight = 96;
constexpr int kNoiseHeight = 116;
constexpr int kRoundControlHeight = 70;
constexpr int kPhoneHeight = 60;
constexpr int kWatchHeight = 60;
// The earbuds picture (`Widget::DeviceScene::kSize`).
constexpr int kSceneWidth = 280;
constexpr int kSceneHeight = 120;
} // namespace PopupMetrics

struct PopupLayoutInput {
    bool bindButton{false};
    bool batteries{false};
    bool noise{false};
    bool phone{false};
    // Through the phone, or this computer's own connection to it.
    bool watch{false};

    bool operator==(const PopupLayoutInput &) const = default;
};

// Where everything sits, in card coordinates: (0, 0) is the card's top-left corner.
struct PopupLayout {
    int cardHeight{0};
    QRect title, status, close;
    QRect earbuds, scene;
    std::optional<QRect> bindButton;
    std::optional<QRect> batteries;
    std::optional<QRect> noise;
    // Inside `noise`: the heading (or a hint in its place) and the round buttons.
    QRect noiseTitle, noiseControl;
    std::optional<QRect> phone;
    std::optional<QRect> watch;

    // The module backgrounds, top to bottom.
    QList<QRect> Modules() const;
};

PopupLayout LayoutPopup(const PopupLayoutInput &input);
// The tallest card any input gives; the popup window is this tall.
int MaxPopupHeight();

// What a ring of the batteries module belongs to.
// In the order the rings are shown.
enum class DeviceGlyph { Phone, Watch, LeftEarbud, RightEarbud, Case };

struct DeviceRingPresentation {
    DeviceGlyph glyph{DeviceGlyph::Phone};
    uint32_t value{0};
    bool charging{false};

    bool operator==(const DeviceRingPresentation &) const = default;
};

// The rings of the batteries module, phone and watch first, like the iOS Batteries widget.
std::vector<DeviceRingPresentation> PresentDeviceRings(
    const MainWindowPresentation &earbuds, const PhoneView &phone, const WatchView &watch);

} // namespace Gui
