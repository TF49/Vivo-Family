//
// VivoPods - part of Vivo Family.
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//

#include "WatchPresentation.h"

#include <QCoreApplication>
#include <QStringList>

namespace Gui {

namespace {

// "Just now" or "3 min ago"; empty for a reading too old, or too far ahead of this computer's
// clock, to tell anything.
QString HeartRateAge(int64_t ageMs)
{
    if (ageMs > kHeartRateMaxAgeMs || ageMs < -kHeartRateMaxAgeMs) {
        return {};
    }
    const int64_t minutes = ageMs / (60 * 1000);
    if (minutes < 1) {
        return QCoreApplication::translate("WatchPresentation", "Just now");
    }
    return QCoreApplication::translate("WatchPresentation", "%1 min ago").arg(minutes);
}

} // namespace

WatchView MakeWatchView(bool phoneConnected, const Core::Phone::Watch &watch)
{
    if (!phoneConnected || !watch.present) {
        return {};
    }
    return {
        .present = true,
        .connected = watch.connected,
        .name = watch.name,
        .battery = watch.battery,
        .heartRate = watch.heartRate,
        .heartRateTime = watch.heartRateTime,
    };
}

WatchView MergeWatchView(
    bool phoneConnected, const Core::Phone::Watch &phoneWatch,
    const Core::Watch::DirectState &direct)
{
    if (phoneConnected && phoneWatch.present) {
        return MakeWatchView(phoneConnected, phoneWatch);
    }
    if (!direct.known && !direct.connected) {
        return {};
    }
    WatchView view{
        .present = true,
        .connected = direct.connected,
        .name = direct.name,
        .source = WatchSource::Direct,
    };
    if (direct.connected) {
        view.battery = direct.battery;
        view.heartRate = direct.heartRate;
        view.heartRateTime = direct.heartRateTime;
    }
    return view;
}

std::optional<int> WatchBattery(const WatchView &view)
{
    if (!view.present || !view.connected) {
        return std::nullopt;
    }
    return view.battery;
}

WatchRowPresentation PresentWatchRow(const WatchView &view, int64_t nowMs)
{
    if (!view.present) {
        return {};
    }

    WatchRowPresentation row{
        .visible = true,
        .connected = view.connected,
        .name = view.name.isEmpty() ? QCoreApplication::translate("WatchPresentation", "Watch")
                                    : view.name,
    };
    if (!view.connected) {
        row.detail = QCoreApplication::translate("WatchPresentation", "Not connected");
    }
    else {
        QStringList parts{
            view.source == WatchSource::Direct
                ? QCoreApplication::translate("WatchPresentation", "Direct")
                : QCoreApplication::translate("WatchPresentation", "Via phone")};
        if (const auto battery = WatchBattery(view); battery.has_value()) {
            parts.append(QString{"%1%"}.arg(*battery));
        }
        row.detail = parts.join(QString{" · "});
    }

    if (view.heartRate.has_value() && view.heartRateTime.has_value()) {
        const auto age = HeartRateAge(nowMs - *view.heartRateTime);
        if (!age.isEmpty()) {
            row.heartRate = QString{"%1 %2 · %3"}.arg(kHeartSymbol).arg(*view.heartRate).arg(age);
        }
    }
    return row;
}

} // namespace Gui
