//
// VivoPods - part of Vivo Family.
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//

#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <stop_token>
#include <thread>

#include <QList>
#include <QMetaType>
#include <QObject>
#include <QString>

#include "WatchProtocol.h"

namespace Core::Watch {

// One direct Bluetooth LE connection to the watch: its battery and heart rate.
class Link
{
public:
    // Called from any thread, also while `Open` runs.
    struct Handlers {
        std::function<void(int percent)> battery;
        std::function<void(int bpm)> heartRate;
        // Windows reports the connection down.
        std::function<void()> lost;
    };

    virtual ~Link() = default;

    // Blocks: connects to the watch, reads its battery and subscribes to what it offers. False
    // when the watch cannot be reached or offers no GATT services; `Close` it all the same.
    virtual bool Open(uint64_t address, Handlers handlers, std::stop_token stop) = 0;
    // What the watch calls itself; empty when unknown.
    virtual QString Name() const = 0;
    // Blocks briefly. Lets go of the watch so Windows drops the link; no handler runs afterwards.
    virtual void Close() = 0;
};

using LinkFactory = std::function<std::unique_ptr<Link>()>;
// Looks for the advertisements of the watch at `address` for as long as the returned handle lives.
// `onSeen` runs (from any thread) on each one; `onStopped` when the scan ends by itself, e.g. as
// Bluetooth turns off. Null when the scan cannot start.
using AdvertisementWatch = std::function<std::shared_ptr<void>(
    uint64_t address, std::function<void()> onSeen, std::function<void()> onStopped)>;

struct Timings {
    std::chrono::milliseconds firstRetryDelay{Backoff::kFirst};
    std::chrono::milliseconds maxRetryDelay{Backoff::kMax};
};

std::unique_ptr<Link> CreateLink();
std::shared_ptr<void> WatchAdvertisements(
    uint64_t address, std::function<void()> onSeen, std::function<void()> onStopped);
// Paired Bluetooth LE devices whose name looks like a watch. Blocks; call it off the GUI thread.
QList<PairedDevice> GetPairedWatches();

// Connects this computer to the watch itself, as a supplement to what the phone relays.
//
// While a watch address is known and `Policy::MayConnect` allows it, a worker thread looks for the
// watch's advertisements (it advertises only while the phone does not hold it), connects when it
// shows up, reads its battery and follows its heart rate. When the connection drops it looks again;
// failures are retried after 5 s, doubling up to 60 s. As soon as `Policy::MustRelease` says so the
// connection is dropped and the scan stopped, so vivo Health on the phone gets the watch back.
class Manager : public QObject
{
    Q_OBJECT

public:
    explicit Manager(
        QObject *parent = nullptr, LinkFactory linkFactory = &CreateLink,
        AdvertisementWatch advertisementWatch = &WatchAdvertisements, Timings timings = {});
    ~Manager();

    // GUI thread. Which watch to connect to; 0 forgets it. `name` shows until the watch tells its
    // own; an empty one keeps the name known for the same address.
    void SetWatch(uint64_t address, const QString &name = {});
    // GUI thread. Whether the phone's companion app is connected, and whether it reports a watch.
    void SetPhoneLink(bool up, bool reportsWatch);
    // Looks the paired watches up off the GUI thread; answers with `PairedWatchesChanged`.
    void RefreshPairedWatches();

    // Thread-safe.
    DirectState State() const;

Q_SIGNALS:
    // Each change of the direct connection's state. Delivered on the manager's thread.
    void DirectUpdated(const Core::Watch::DirectState &state);
    void PairedWatchesChanged(const QList<Core::Watch::PairedDevice> &watches);

private:
    LinkFactory _linkFactory;
    AdvertisementWatch _advertisementWatch;
    Timings _timings;

    mutable std::mutex _mutex;
    std::condition_variable_any _wake;
    // Guarded by `_mutex`.
    uint64_t _address{0};
    bool _phoneLinkUp{false};
    bool _phoneReportsWatch{false};
    // Set by every change of the above; cleared when the worker looks at them.
    bool _changed{false};
    bool _seen{false};
    bool _scanStopped{false};
    bool _lost{false};
    // The connection whose handlers may update the state; 0 for none.
    uint64_t _activeConnection{0};
    uint64_t _lastConnection{0};
    DirectState _state;

    std::jthread _thread;
    std::jthread _lookupThread;
    std::atomic<bool> _lookupBusy{false};

    PolicyInput InputLocked() const;
    // Hands the state to the manager's thread, in order. Holds `_mutex`.
    void PublishLocked();
    void Notify(const std::function<void()> &change);

    void Run(std::stop_token stop);
    // False when the connection could not be made.
    bool Connect(std::stop_token stop, uint64_t address);
    void WaitFor(std::stop_token stop, std::chrono::milliseconds delay);
};

} // namespace Core::Watch

Q_DECLARE_METATYPE(Core::Watch::DirectState)
Q_DECLARE_METATYPE(Core::Watch::PairedDevice)
