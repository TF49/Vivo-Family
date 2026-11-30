//
// AirPodsDesktop - AirPods Desktop User Experience Enhancement Program.
// Copyright (C) 2021-2022 SpriteOvO
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program.  If not, see <https://www.gnu.org/licenses/>.
//

#include "Buds.h"

#include <algorithm>
#include <ctime>
#include <utility>

#include "GlobalMedia.h"
#include "../Helper.h"
#include "../Logger.h"

namespace Core::Buds {

namespace {

// The Bluetooth SIG company id vivo's earbuds report in their Device ID record.
constexpr uint16_t kVivoVendorId = 0x02B0;

Vivo::DateTime LocalNow()
{
    const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm local{};
    localtime_s(&local, &now);
    return Vivo::DateTime{
        .year = local.tm_year + 1900,
        .month = local.tm_mon + 1,
        .day = local.tm_mday,
        .hour = local.tm_hour,
        .minute = local.tm_min,
        .second = local.tm_sec,
    };
}

} // namespace

std::optional<bool> Details::EarDetectionTracker::Update(const State &state)
{
    const bool bothInEar = state.pods.left.isInEar && state.pods.right.isInEar;
    const bool changed = _lastBothInEar.has_value() && _lastBothInEar != bothInEar;
    _lastBothInEar = bothInEar;
    return changed ? std::optional{bothInEar} : std::nullopt;
}

void Details::EarDetectionTracker::Reset()
{
    _lastBothInEar.reset();
}

std::optional<uint64_t>
Details::ChooseActive(const std::vector<Candidate> &candidates, uint64_t preferred)
{
    const Candidate *latest = nullptr;
    for (const auto &candidate : candidates) {
        if (!candidate.connected) {
            continue;
        }
        if (candidate.address == preferred) {
            return candidate.address;
        }
        if (latest == nullptr || candidate.connectedOrder > latest->connectedOrder) {
            latest = &candidate;
        }
    }
    return latest != nullptr ? std::optional{latest->address} : std::nullopt;
}

Manager::Manager(QObject *parent, ChannelFactory channelFactory, Details::SessionTimings timings)
    : QObject{parent}, _channelFactory{std::move(channelFactory)}, _timings{timings}
{
    qRegisterMetaType<Core::Buds::State>("Core::Buds::State");
    qRegisterMetaType<QList<Core::Buds::DeviceSummary>>("QList<Core::Buds::DeviceSummary>");

    _lookupRetryTimer->setSingleShot(true);
    connect(_lookupRetryTimer, &QTimer::timeout, this, [this] {
        LOG(Info, "Retry looking up the bound earbuds.");
        StartDeviceLookup();
    });
}

Manager::~Manager()
{
    StopSession();

    _deviceLookupThread.request_stop();
    if (_deviceLookupThread.joinable()) {
        _deviceLookupThread.join();
    }

    // Dropping the devices unregisters their callbacks before the rest of `this` goes.
    std::lock_guard<std::mutex> lock{_mutex};
    _tracked.clear();
}

void Manager::Start()
{
    emit AvailabilityChanged(true);
}

void Manager::OnAutomaticEarDetectionChanged(bool enable)
{
    _automaticEarDetection = enable;
}

void Manager::OnBoundDevicesChanged(std::vector<uint64_t> addresses)
{
    _boundAddresses = std::move(addresses);
    StartDeviceLookup();
}

void Manager::StartDeviceLookup()
{
    _lookupRetryTimer->stop();
    _deviceLookupThread.request_stop();
    if (_deviceLookupThread.joinable()) {
        _deviceLookupThread.join();
    }

    uint64_t generation = 0;
    {
        std::lock_guard<std::mutex> lock{_mutex};
        generation = ++_lookupGeneration;
        if (_boundAddresses.empty()) {
            _tracked.clear();
        }
    }

    if (_boundAddresses.empty()) {
        LOG(Info, "No earbuds bound.");
        SelectActive();
        PublishDevices();
        return;
    }

    LOG(Info, "Look up {} bound earbuds.", _boundAddresses.size());

    _deviceLookupThread = std::jthread{
        [this, generation, addresses = _boundAddresses](std::stop_token stop) {
            OS::Windows::Winrt::Initialize();
            auto paired = Bluetooth::DeviceManager::GetDevicesByState(
                Bluetooth::DeviceState::Paired);
            if (stop.stop_requested()) {
                return;
            }

            std::vector<Tracked> tracked;
            for (const auto address : addresses) {
                Tracked entry{.address = address};
                const auto it = std::find_if(paired.begin(), paired.end(), [&](const auto &device) {
                    return device.GetAddress() == address;
                });
                if (it != paired.end()) {
                    entry.name = QString::fromStdString(it->GetName());
                    // Copied, not moved: the next address is still looked up in `paired`.
                    entry.device = *it;
                }
                tracked.push_back(std::move(entry));
            }

            QMetaObject::invokeMethod(
                this,
                [this, generation, tracked = std::move(tracked)]() mutable {
                    CompleteDeviceLookup(generation, std::move(tracked));
                },
                Qt::QueuedConnection);
        }};
}

void Manager::CompleteDeviceLookup(uint64_t generation, std::vector<Tracked> tracked)
{
    bool anyUnresolved = false;
    {
        std::lock_guard<std::mutex> lock{_mutex};
        if (generation != _lookupGeneration) {
            LOG(Info, "Ignore a stale device lookup result.");
            return;
        }

        // A device Windows cannot open right now (the radio is off, the adapter is still starting)
        // stays bound and shows as not connected; the lookup is retried until it opens. Bound
        // earbuds are only ever removed by the user.
        for (auto &entry : tracked) {
            if (entry.device.has_value()) {
                continue;
            }
            anyUnresolved = true;
            const auto previous =
                std::find_if(_tracked.begin(), _tracked.end(), [&](const auto &old) {
                    return old.address == entry.address;
                });
            if (previous != _tracked.end()) {
                entry.name = previous->name;
            }
        }

        _tracked = std::move(tracked);
        // Registered once the devices sit where they stay, so the callbacks see live entries.
        for (auto &entry : _tracked) {
            if (!entry.device.has_value()) {
                LOG(Warn, "Bound earbuds '{}' cannot be opened right now.", entry.name);
                continue;
            }
            entry.connected =
                entry.device->GetConnectionState() == Bluetooth::DeviceState::Connected;
            if (entry.connected) {
                entry.connectedOrder = ++_connectionCounter;
            }
            entry.device->CbConnectionStatusChanged() +=
                [this, address = entry.address](Bluetooth::DeviceState state) {
                    OnConnectionStateChanged(address, state);
                };
            LOG(Info, "Bound earbuds '{}', connected: {}", entry.name, entry.connected);
        }
    }

    if (anyUnresolved) {
        _lookupRetryTimer->start(_timings.lookupRetryInterval);
    }

    SelectActive();
    PublishDevices();
}

void Manager::OnConnectionStateChanged(uint64_t address, Bluetooth::DeviceState state)
{
    {
        std::lock_guard<std::mutex> lock{_mutex};
        const auto it = std::find_if(_tracked.begin(), _tracked.end(), [&](const auto &entry) {
            return entry.address == address;
        });
        if (it == _tracked.end()) {
            return;
        }

        const bool connected = state == Bluetooth::DeviceState::Connected;
        if (connected == it->connected) {
            return;
        }
        it->connected = connected;
        if (connected) {
            it->connectedOrder = ++_connectionCounter;
            // Newly connected earbuds take over from an earlier manual pick.
            if (_preferred != address) {
                _preferred = 0;
            }
        }
        LOG(Info, "Earbuds '{}' connected: {}", it->name, connected);
    }

    // Sessions start and stop on the manager's own thread: stopping joins the session thread.
    QMetaObject::invokeMethod(
        this,
        [this] {
            SelectActive();
            PublishDevices();
        },
        Qt::QueuedConnection);
}

void Manager::SwitchTo(uint64_t address)
{
    {
        std::lock_guard<std::mutex> lock{_mutex};
        _preferred = address;
    }
    SelectActive();
    PublishDevices();
}

void Manager::SelectActive()
{
    std::optional<uint64_t> choice;
    QString name;
    {
        std::lock_guard<std::mutex> lock{_mutex};
        std::vector<Details::Candidate> candidates;
        for (const auto &entry : _tracked) {
            candidates.push_back({entry.address, entry.connected, entry.connectedOrder});
        }
        choice = Details::ChooseActive(candidates, _preferred);
        if (choice.has_value()) {
            name = std::find_if(_tracked.begin(), _tracked.end(), [&](const auto &entry) {
                       return entry.address == *choice;
                   })->name;
        }
    }

    if (choice == _sessionAddress) {
        return;
    }

    StopSession();
    _sessionAddress = choice;
    emit DeviceConnectionChanged(choice.has_value());
    if (choice.has_value()) {
        StartSession(*choice, ModelFromDeviceName(name), name);
    }
}

void Manager::PublishDevices()
{
    QList<DeviceSummary> devices;
    {
        std::lock_guard<std::mutex> lock{_mutex};
        for (const auto &entry : _tracked) {
            devices.append({
                .address = entry.address,
                .name = entry.name,
                .connected = entry.connected,
                .active = _sessionAddress == entry.address,
            });
        }
    }
    emit DevicesChanged(devices);
}

void Manager::SetNoiseMode(NoiseMode mode)
{
    LOG(Info, "SetNoiseMode: {}", Helper::ToString(mode));

    std::lock_guard<std::mutex> lock{_channelMutex};
    if (_channel == nullptr) {
        LOG(Warn, "SetNoiseMode ignored, no control session.");
        return;
    }
    const auto frame = Vivo::MakeSetNoiseMode(mode, _noiseSuffix);
    LOG(Trace, "-> {}", Helper::ToString(frame));
    _channel->Send(Vivo::Encode(frame));
}

void Manager::StartSessionForTesting(uint64_t address, Model model, QString displayName)
{
    StartSession(address, model, std::move(displayName));
}

void Manager::StopSessionForTesting()
{
    StopSession();
}

void Manager::StartSession(uint64_t address, Model model, QString displayName)
{
    StopSession();

    LOG(Info, "Start the control session. Model: {}", Helper::ToString(model));
    _sessionThread = std::jthread{
        [this, address, model, displayName = std::move(displayName)](std::stop_token stopToken) {
            RunSession(stopToken, address, model, displayName);
        }};
}

void Manager::StopSession()
{
    if (!_sessionThread.joinable()) {
        return;
    }

    LOG(Info, "Stop the control session.");
    _sessionThread.request_stop();
    _sessionWait.notify_all();
    _sessionThread.join();
    _sessionThread = {};
}

void Manager::RunSession(
    std::stop_token stopToken, uint64_t address, Model model, QString displayName)
{
    OS::Windows::Winrt::Initialize();

    Vivo::StateReducer reducer{model, std::move(displayName), address};
    bool announced = false;
    auto retryDelay = _timings.firstRetryDelay;

    while (!stopToken.stop_requested()) {
        auto channel = _channelFactory();
        bool handshaken = false;
        {
            // Wakes a pending connect or receive when the session is stopped.
            std::stop_callback closeOnStop{stopToken, [&channel] { channel->Close(); }};

            if (channel->Connect(address, kControlService)) {
                LOG(Info, "Control channel connected.");
                {
                    std::lock_guard<std::mutex> lock{_channelMutex};
                    _channel = channel.get();
                    _noiseSuffix = Vivo::kDefaultNoiseSuffix;
                }
                handshaken = RunConnection(stopToken, *channel, model, reducer, announced);
                {
                    std::lock_guard<std::mutex> lock{_channelMutex};
                    _channel = nullptr;
                }
            }
            channel->Close();
        }

        if (handshaken) {
            LOG(Info, "Control channel closed.");
            reducer.Reset();
            retryDelay = _timings.firstRetryDelay;
            emit Disconnected();
        }
        if (stopToken.stop_requested()) {
            break;
        }

        LOG(Info, "Retry the control channel in {} ms.", retryDelay.count());
        std::unique_lock<std::mutex> lock{_channelMutex};
        _sessionWait.wait_for(lock, stopToken, retryDelay, [] { return false; });
        retryDelay = (std::min)(retryDelay * 2, _timings.maxRetryDelay);
    }
}

bool Manager::RunConnection(
    std::stop_token stopToken, Rfcomm::Channel &channel, Model model,
    Vivo::StateReducer &reducer, bool &announced)
{
    using Clock = std::chrono::steady_clock;

    const auto send = [&channel](const Vivo::Frame &frame) {
        LOG(Trace, "-> {}", Helper::ToString(frame));
        return channel.Send(Vivo::Encode(frame));
    };

    Vivo::FrameDecoder decoder;
    Details::EarDetectionTracker earDetection;

    if (!send(Vivo::MakeHandshake())) {
        return false;
    }

    const auto startedAt = Clock::now();
    auto nextPoll = Clock::time_point::max();
    bool handshaken = false;

    // The answers to the first queries arrive one by one. Showing each at once flashed an
    // incomplete popup (battery known, where the earbuds are not) that was redrawn moments later,
    // so the first state goes out complete, or once the earbuds took too long to answer.
    bool snapshotReady = false;
    auto snapshotDeadline = Clock::time_point::max();
    const auto snapshotComplete = [&reducer] {
        const auto &state = reducer.Current();
        return reducer.HasBattery() && state.wearReported && state.noiseMode.has_value();
    };

    const auto publish = [&] {
        const auto state = reducer.Current();
        emit StateUpdated(state);
        if (!announced) {
            announced = true;
            emit Connected();
        }
        if (const auto changed = earDetection.Update(state)) {
            OnBothInEar(*changed);
        }
    };

    while (!stopToken.stop_requested()) {
        const auto data = channel.Receive();
        if (!data.has_value()) {
            break;
        }

        for (const auto &frame : decoder.Feed(*data)) {
            if (frame.command != Vivo::Command::Report(Vivo::Command::Telemetry)) {
                LOG(Trace, "<- {}", Helper::ToString(frame));
            }

            if (!handshaken) {
                if (Vivo::IsReport(frame, Vivo::Command::Handshake)) {
                    LOG(Info, "Control channel handshake done.");
                    handshaken = true;
                    for (const auto &query : Vivo::MakeInitialQueries(model)) {
                        send(query);
                    }
                    nextPoll = Clock::now() + _timings.batteryPollInterval;
                    snapshotDeadline = Clock::now() + _timings.initialSnapshotTimeout;
                }
                continue;
            }

            if (Vivo::IsReport(frame, Vivo::Command::TimeSync)) {
                send(Vivo::MakeTimeSyncReply(LocalNow()));
                continue;
            }

            if (const auto modelCode = Vivo::ParseModelCode(frame)) {
                LOG(Info, "Earbuds model code: '{}'", *modelCode);
                continue;
            }

            if (const auto suffix = Vivo::ParseNoiseSuffix(frame)) {
                std::lock_guard<std::mutex> lock{_channelMutex};
                _noiseSuffix = *suffix;
            }

            if (!reducer.Apply(frame)) {
                continue;
            }
            if (!snapshotReady) {
                if (snapshotComplete()) {
                    snapshotReady = true;
                    publish();
                }
                continue;
            }
            if (reducer.HasBattery()) {
                publish();
            }
        }

        const auto now = Clock::now();
        if (handshaken && !snapshotReady && now >= snapshotDeadline && reducer.HasBattery()) {
            LOG(Info, "Not every first report arrived in time; showing what there is.");
            snapshotReady = true;
            publish();
        }
        if (!handshaken && now - startedAt > _timings.handshakeTimeout) {
            LOG(Warn, "Control channel handshake timed out.");
            break;
        }
        if (handshaken && now >= nextPoll) {
            send(Vivo::MakeQueryBattery());
            nextPoll = now + _timings.batteryPollInterval;
        }
    }

    if (decoder.DroppedBytes() != 0) {
        LOG(Warn, "Control channel dropped {} unframed bytes.", decoder.DroppedBytes());
    }
    return handshaken;
}

void Manager::OnBothInEar(bool isBothInEar)
{
    if (!_automaticEarDetection) {
        LOG(Info, "automatic_ear_detection: Do nothing because it is disabled. ({})", isBothInEar);
        return;
    }

    LOG(Info, "automatic_ear_detection: bothInEar changed to {}", isBothInEar);

    if (isBothInEar) {
        GlobalMedia::Play();
    }
    else {
        GlobalMedia::Pause();
    }
}

std::vector<Bluetooth::Device> GetDevices()
{
    std::vector<Bluetooth::Device> devices =
        Bluetooth::DeviceManager::GetDevicesByState(Bluetooth::DeviceState::Paired);

    LOG(Info, "Paired devices count: {}", devices.size());

    std::erase_if(devices, [](const Bluetooth::Device &device) {
        const auto vendorId = device.GetVendorId();
        const auto name = QString::fromStdString(device.GetName());
        const bool keep =
            vendorId == kVivoVendorId || name.contains("TWS", Qt::CaseInsensitive);

        LOG(Trace, "Device VendorId: '{}', ProductId: '{}', keep: {}", vendorId,
            device.GetProductId(), keep);
        return !keep;
    });

    std::stable_partition(devices.begin(), devices.end(), [](const Bluetooth::Device &device) {
        return ModelFromDeviceName(QString::fromStdString(device.GetName())) == Model::TWS_5e;
    });

    LOG(Info, "vivo earbuds count: {} (filtered)", devices.size());
    return devices;
}

} // namespace Core::Buds
