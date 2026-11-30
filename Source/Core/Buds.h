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

#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <thread>
#include <vector>

#include <QList>
#include <QObject>
#include <QTimer>

#include "Base.h"
#include "Bluetooth.h"
#include "Rfcomm.h"
#include "VivoProtocol.h"

namespace Core::Buds {

namespace Details {

// Remembers the last "both pods in ear" value so that only a change plays or pauses media.
class EarDetectionTracker
{
public:
    std::optional<bool> Update(const State &state);
    void Reset();

private:
    std::optional<bool> _lastBothInEar;
};

// How the control session paces itself. Tests shorten them.
struct SessionTimings {
    std::chrono::milliseconds handshakeTimeout{std::chrono::seconds{4}};
    std::chrono::milliseconds batteryPollInterval{std::chrono::seconds{30}};
    std::chrono::milliseconds firstRetryDelay{std::chrono::seconds{3}};
    std::chrono::milliseconds maxRetryDelay{std::chrono::seconds{30}};
    // How long the first state waits for every first report before it is shown anyway.
    std::chrono::milliseconds initialSnapshotTimeout{800};
    // How often bound earbuds Windows could not open are looked up again.
    std::chrono::milliseconds lookupRetryInterval{std::chrono::seconds{10}};
};

// Which of the bound earbuds the popup follows: the one the user picked while it is connected,
// otherwise the one that connected last.
struct Candidate {
    uint64_t address{0};
    bool connected{false};
    uint64_t connectedOrder{0}; // grows with every connection
};
std::optional<uint64_t> ChooseActive(const std::vector<Candidate> &candidates, uint64_t preferred);

} // namespace Details

// The private RFCOMM control service of vivo earbuds.
constexpr inline Rfcomm::ServiceUuid kControlService{
    0x00000837, 0xd102, 0x11e1, {0x9b, 0x23, 0x00, 0x02, 0x5b, 0x00, 0xa5, 0xa5}};

class Manager : public QObject
{
    Q_OBJECT

public:
    using ChannelFactory = std::function<std::unique_ptr<Rfcomm::Channel>()>;

    explicit Manager(
        QObject *parent = nullptr, ChannelFactory channelFactory = &Rfcomm::CreateChannel,
        Details::SessionTimings timings = {});
    ~Manager();

    void Start();

    void OnAutomaticEarDetectionChanged(bool enable);
    // `addresses` are the bound earbuds, most preferred first.
    void OnBoundDevicesChanged(std::vector<uint64_t> addresses);
    // Makes the popup follow `address` while it is connected.
    void SwitchTo(uint64_t address);

    // Thread-safe. Ignored while no control session is up.
    void SetNoiseMode(NoiseMode mode);

    // Runs a control session against `address` directly, without the Bluetooth device lookup.
    // For tests.
    void StartSessionForTesting(uint64_t address, Model model, QString displayName);
    void StopSessionForTesting();

Q_SIGNALS:
    void StateUpdated(const Core::Buds::State &newState);
    // The control session ended; the earbuds are disconnected or not reachable.
    void Disconnected();
    // The control session came up for the first time since the earbuds connected.
    void Connected();
    void AvailabilityChanged(bool available);
    // Whether the earbuds the popup follows are connected to this computer.
    void DeviceConnectionChanged(bool connected);
    void DevicesChanged(const QList<Core::Buds::DeviceSummary> &devices);

private:
    struct Tracked {
        uint64_t address{0};
        std::optional<Bluetooth::Device> device;
        QString name;
        bool connected{false};
        uint64_t connectedOrder{0};
    };

    ChannelFactory _channelFactory;
    Details::SessionTimings _timings;

    // Guards the bound devices; their connection callbacks arrive on WinRT threads.
    std::mutex _mutex;
    std::vector<Tracked> _tracked;
    uint64_t _preferred{0};
    uint64_t _connectionCounter{0};
    uint64_t _lookupGeneration{0};
    std::vector<uint64_t> _boundAddresses; // GUI thread only
    QTimer *_lookupRetryTimer = new QTimer{this};
    std::jthread _deviceLookupThread;

    // GUI thread only.
    std::optional<uint64_t> _sessionAddress;

    std::atomic<bool> _automaticEarDetection{false};

    // The channel of the running session, for `SetNoiseMode` and for waking the session up.
    std::mutex _channelMutex;
    Rfcomm::Channel *_channel{nullptr};
    std::vector<uint8_t> _noiseSuffix{Vivo::kDefaultNoiseSuffix};
    std::condition_variable_any _sessionWait;
    std::jthread _sessionThread;

    void StartDeviceLookup();
    void CompleteDeviceLookup(uint64_t generation, std::vector<Tracked> tracked);
    void OnConnectionStateChanged(uint64_t address, Bluetooth::DeviceState state);
    void SelectActive();
    void PublishDevices();

    void StartSession(uint64_t address, Model model, QString displayName);
    void StopSession();
    void RunSession(std::stop_token stopToken, uint64_t address, Model model, QString displayName);
    // Returns true when the session got through the handshake.
    bool RunConnection(
        std::stop_token stopToken, Rfcomm::Channel &channel, Model model,
        Vivo::StateReducer &reducer, bool &announced);
    bool Send(const Vivo::Frame &frame);
    void OnBothInEar(bool isBothInEar);
};

// Paired devices that look like vivo earbuds, the TWS 5e first.
std::vector<Bluetooth::Device> GetDevices();

} // namespace Core::Buds

Q_DECLARE_METATYPE(Core::Buds::DeviceSummary)
