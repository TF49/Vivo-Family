//
// VivoPods - part of Vivo Family.
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//

#include "Watch.h"

#include <utility>

#include <QDateTime>

#include "../Logger.h"
#if defined APD_OS_WIN
    #include "OS/Windows.h"
#endif

namespace Core::Watch {

Manager::Manager(
    QObject *parent, LinkFactory linkFactory, AdvertisementWatch advertisementWatch,
    Timings timings)
    : QObject{parent}, _linkFactory{std::move(linkFactory)},
      _advertisementWatch{std::move(advertisementWatch)}, _timings{timings}
{
    qRegisterMetaType<Core::Watch::DirectState>("Core::Watch::DirectState");
    qRegisterMetaType<QList<Core::Watch::PairedDevice>>("QList<Core::Watch::PairedDevice>");

    _thread = std::jthread{[this](std::stop_token stop) { Run(stop); }};
}

Manager::~Manager()
{
    _thread.request_stop();
    _wake.notify_all();
    _thread.join();
    if (_lookupThread.joinable()) {
        _lookupThread.request_stop();
        _lookupThread.join();
    }
}

void Manager::SetWatch(uint64_t address, const QString &name)
{
    std::lock_guard<std::mutex> lock{_mutex};
    const bool addressChanged = address != _address;
    if (addressChanged) {
        LOG(Info, "Direct watch address: {}", address == 0 ? "none" : "set");
        _address = address;
        _changed = true;
        // A connection to the old watch reports nothing more; the worker drops it.
        _activeConnection = 0;
        _state = DirectState{.known = address != 0};
    }
    if (address != 0 && !name.isEmpty() && !_state.connected) {
        _state.name = name;
    }
    PublishLocked();
    _wake.notify_all();
}

void Manager::SetPhoneLink(bool up, bool reportsWatch)
{
    std::lock_guard<std::mutex> lock{_mutex};
    if (up == _phoneLinkUp && reportsWatch == _phoneReportsWatch) {
        return;
    }
    _phoneLinkUp = up;
    _phoneReportsWatch = reportsWatch;
    _changed = true;
    _wake.notify_all();
}

void Manager::RefreshPairedWatches()
{
    if (_lookupBusy.exchange(true)) {
        return;
    }
    if (_lookupThread.joinable()) {
        _lookupThread.join();
    }
    _lookupThread = std::jthread{[this](std::stop_token stop) {
        auto watches = GetPairedWatches();
        _lookupBusy = false;
        if (stop.stop_requested()) {
            return;
        }
        emit PairedWatchesChanged(watches);
    }};
}

DirectState Manager::State() const
{
    std::lock_guard<std::mutex> lock{_mutex};
    return _state;
}

PolicyInput Manager::InputLocked() const
{
    return {
        .phoneLinkUp = _phoneLinkUp,
        .phoneReportsWatch = _phoneReportsWatch,
        .addressKnown = _address != 0,
    };
}

void Manager::PublishLocked()
{
    // Posted while `_mutex` is held, so the states arrive in the order they were made, whichever
    // thread made them; the WinRT callbacks run on threads of their own.
    QMetaObject::invokeMethod(
        this, [this, state = _state] { emit DirectUpdated(state); }, Qt::QueuedConnection);
}

void Manager::Notify(const std::function<void()> &change)
{
    {
        std::lock_guard<std::mutex> lock{_mutex};
        change();
    }
    _wake.notify_all();
}

void Manager::WaitFor(std::stop_token stop, std::chrono::milliseconds delay)
{
    LOG(Info, "Look for the watch again in {} ms.", delay.count());
    std::unique_lock<std::mutex> lock{_mutex};
    // A new address cuts the wait short.
    const auto address = _address;
    _wake.wait_for(lock, stop, delay, [&] { return _address != address; });
}

void Manager::Run(std::stop_token stop)
{
#if defined APD_OS_WIN
    OS::Windows::Winrt::Initialize();
#endif

    Backoff backoff{_timings.firstRetryDelay, _timings.maxRetryDelay};
    std::shared_ptr<void> scan;
    uint64_t scanAddress = 0;

    while (!stop.stop_requested()) {
        std::unique_lock<std::mutex> lock{_mutex};
        _changed = false;
        const auto input = InputLocked();
        const auto address = _address;

        if (!Policy::MayConnect(input)) {
            if (scan != nullptr) {
                lock.unlock();
                LOG(Info, "Stop looking for the watch: {}.",
                    input.addressKnown ? "the phone is connected" : "no watch");
                scan.reset();
                continue;
            }
            backoff.Reset();
            _wake.wait(lock, stop, [this] { return _changed; });
            continue;
        }

        if (scan == nullptr || scanAddress != address) {
            lock.unlock();
            // The old scan goes first, so nothing it saw counts for the new one.
            scan.reset();
            lock.lock();
            _seen = false;
            _scanStopped = false;
            lock.unlock();
            LOG(Info, "Look for the watch's advertisements.");
            scan = _advertisementWatch(
                address, [this] { Notify([this] { _seen = true; }); },
                [this] { Notify([this] { _scanStopped = true; }); });
            scanAddress = address;
            if (scan == nullptr) {
                WaitFor(stop, backoff.Fail());
            }
            continue;
        }

        _wake.wait(lock, stop, [this] { return _changed || _seen || _scanStopped; });
        if (stop.stop_requested() || _changed) {
            continue;
        }
        if (_scanStopped) {
            _scanStopped = false;
            lock.unlock();
            LOG(Warn, "The scan for the watch stopped.");
            scan.reset();
            WaitFor(stop, backoff.Fail());
            continue;
        }

        // Seen: the phone does not hold the watch right now.
        _seen = false;
        lock.unlock();
        // The watch stops advertising once connected anyway.
        scan.reset();
        if (Connect(stop, address)) {
            backoff.Reset();
        }
        else if (!stop.stop_requested()) {
            WaitFor(stop, backoff.Fail());
        }
    }
}

bool Manager::Connect(std::stop_token stop, uint64_t address)
{
    auto link = _linkFactory();

    uint64_t id = 0;
    {
        std::lock_guard<std::mutex> lock{_mutex};
        id = ++_lastConnection;
        _activeConnection = id;
        _lost = false;
    }

    // Handlers of an earlier connection, still running on a WinRT thread, change nothing.
    const auto update = [this, id](const std::function<void(DirectState &)> &change) {
        std::lock_guard<std::mutex> lock{_mutex};
        if (id != _activeConnection) {
            return;
        }
        change(_state);
        PublishLocked();
    };
    Link::Handlers handlers{
        .battery = [update](int percent) { update([&](DirectState &s) { s.battery = percent; }); },
        .heartRate =
            [update](int bpm) {
                update([&](DirectState &s) {
                    s.heartRate = bpm;
                    s.heartRateTime = QDateTime::currentMSecsSinceEpoch();
                });
            },
        .lost =
            [this, id] {
                Notify([this, id] {
                    if (id == _activeConnection) {
                        _lost = true;
                    }
                });
            },
    };

    LOG(Info, "The watch advertises; connect to it directly.");
    const bool opened = link->Open(address, std::move(handlers), stop);

    std::unique_lock<std::mutex> lock{_mutex};
    const auto mustGo = [&] {
        return _lost || _address != address || Policy::MustRelease(InputLocked());
    };
    // The phone came while connecting: never stay connected next to it.
    const bool phoneCame = !Policy::MayConnect(InputLocked());
    bool held = false;
    if (opened && !phoneCame && !mustGo() && !stop.stop_requested()) {
        LOG(Info, "Connected to the watch directly.");
        _state.connected = true;
        if (const auto name = link->Name(); !name.isEmpty()) {
            _state.name = name;
        }
        PublishLocked();
        held = true;

        _wake.wait(lock, stop, mustGo);
        if (_lost) {
            LOG(Info, "The direct connection to the watch dropped.");
        }
        else if (!stop.stop_requested()) {
            LOG(Info, "Let go of the watch: {}.",
                _address != address ? "another watch" : "the phone takes it");
        }
    }
    else if (opened) {
        LOG(Info, "Let go of the watch right after connecting.");
    }
    else {
        LOG(Warn, "Connecting to the watch directly failed.");
    }

    // A watch that drops the connection as soon as it is made counts as a failure, so it backs off.
    const bool succeeded = held || (opened && !_lost);
    if (_activeConnection == id) {
        _activeConnection = 0;
    }
    lock.unlock();

    link->Close();
    link.reset();

    lock.lock();
    if (_address == address) {
        _state.connected = false;
        _state.battery.reset();
        _state.heartRate.reset();
        _state.heartRateTime.reset();
        PublishLocked();
    }
    return succeeded;
}

} // namespace Core::Watch
