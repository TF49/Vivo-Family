//
// VivoPods - part of Vivo Family.
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//

#if !defined APD_OS_WIN
    #error "This file shouldn't be compiled."
#endif

#include "Watch.h"

#include <optional>
#include <vector>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Devices.Bluetooth.h>
#include <winrt/Windows.Devices.Bluetooth.Advertisement.h>
#include <winrt/Windows.Devices.Bluetooth.GenericAttributeProfile.h>
#include <winrt/Windows.Devices.Enumeration.h>
#include <winrt/Windows.Storage.Streams.h>

#include "../Logger.h"
#include "OS/Windows.h"

namespace Core::Watch {

namespace {

using namespace std::chrono_literals;

namespace WinrtFoundation = winrt::Windows::Foundation;
namespace WinrtBluetooth = winrt::Windows::Devices::Bluetooth;
namespace WinrtAdvertisement = winrt::Windows::Devices::Bluetooth::Advertisement;
namespace WinrtGatt = winrt::Windows::Devices::Bluetooth::GenericAttributeProfile;
namespace WinrtEnumeration = winrt::Windows::Devices::Enumeration;
namespace WinrtStreams = winrt::Windows::Storage::Streams;

// How long one step of connecting may take. Bounded so that quitting never waits long on a watch
// that went away halfway.
constexpr auto kStepTimeout = 10s;
// Unsubscribing while letting go is a courtesy; it must not hold the release up.
constexpr auto kReleaseStepTimeout = 2s;

// The result of `operation`, or nothing when it failed or took longer than `timeout`.
template <class Operation>
auto Await(const Operation &operation, std::chrono::milliseconds timeout)
    -> std::optional<decltype(operation.GetResults())>
{
    if (operation.wait_for(timeout) != WinrtFoundation::AsyncStatus::Completed) {
        try {
            operation.Cancel();
        }
        catch (const OS::Windows::Winrt::Exception &) {
        }
        return std::nullopt;
    }
    return operation.GetResults();
}

std::vector<uint8_t> Bytes(const WinrtStreams::IBuffer &buffer)
{
    std::vector<uint8_t> bytes(buffer.Length());
    if (!bytes.empty()) {
        WinrtStreams::DataReader::FromBuffer(buffer).ReadBytes(bytes);
    }
    return bytes;
}

QString ToQString(const winrt::hstring &text)
{
    return QString::fromWCharArray(text.c_str(), static_cast<qsizetype>(text.size()));
}

QString UuidText(const winrt::guid &uuid)
{
    // "{0000180f-0000-1000-8000-00805f9b34fb}" without the braces.
    auto text = ToQString(winrt::to_hstring(uuid));
    if (text.startsWith('{') && text.endsWith('}')) {
        text = text.mid(1, text.size() - 2);
    }
    return text.toLower();
}

class WinrtLink final : public Link
{
public:
    ~WinrtLink() override
    {
        Close();
    }

    bool Open(uint64_t address, Handlers handlers, std::stop_token stop) override
    {
        _handlers = std::move(handlers);
        try {
            return OpenOrThrow(address, stop);
        }
        catch (const OS::Windows::Winrt::Exception &ex) {
            LOG(Warn, "Connecting to the watch failed. {}", Helper::ToString(ex));
            return false;
        }
    }

    QString Name() const override
    {
        return _name;
    }

    void Close() override
    {
        // Windows keeps the link up while anything holds it: let the session go first, then
        // every service and the device.
        if (_session != nullptr) {
            try {
                _session.MaintainConnection(false);
            }
            catch (const OS::Windows::Winrt::Exception &ex) {
                LOG(Warn, "Letting go of the watch's session failed. {}", Helper::ToString(ex));
            }
        }

        bool reachable = false;
        try {
            reachable =
                _device != nullptr &&
                _device.ConnectionStatus() == WinrtBluetooth::BluetoothConnectionStatus::Connected;
        }
        catch (const OS::Windows::Winrt::Exception &) {
        }
        for (auto &subscription : _subscriptions) {
            try {
                subscription.characteristic.ValueChanged(subscription.token);
                if (reachable) {
                    // Tell the watch to stop sending; a watch gone away is not waited for.
                    Await(
                        subscription.characteristic
                            .WriteClientCharacteristicConfigurationDescriptorAsync(
                                WinrtGatt::GattClientCharacteristicConfigurationDescriptorValue::
                                    None),
                        kReleaseStepTimeout);
                }
            }
            catch (const OS::Windows::Winrt::Exception &ex) {
                LOG(Info, "Unsubscribing from the watch failed. {}", Helper::ToString(ex));
            }
        }
        _subscriptions.clear();

        if (_device != nullptr && _statusToken) {
            try {
                _device.ConnectionStatusChanged(_statusToken);
            }
            catch (const OS::Windows::Winrt::Exception &) {
            }
            _statusToken = {};
        }

        for (auto &service : _services) {
            try {
                service.Close();
            }
            catch (const OS::Windows::Winrt::Exception &) {
            }
        }
        _services.clear();

        if (_session != nullptr) {
            try {
                _session.Close();
            }
            catch (const OS::Windows::Winrt::Exception &) {
            }
            _session = nullptr;
        }
        if (_device != nullptr) {
            try {
                _device.Close();
            }
            catch (const OS::Windows::Winrt::Exception &) {
            }
            _device = nullptr;
        }
        _handlers = {};
    }

private:
    struct Subscription {
        WinrtGatt::GattCharacteristic characteristic{nullptr};
        winrt::event_token token{};
    };

    Handlers _handlers;
    QString _name;
    WinrtBluetooth::BluetoothLEDevice _device{nullptr};
    WinrtGatt::GattSession _session{nullptr};
    std::vector<WinrtGatt::GattDeviceService> _services;
    std::vector<Subscription> _subscriptions;
    winrt::event_token _statusToken{};

    bool OpenOrThrow(uint64_t address, std::stop_token stop)
    {
        const auto device = Await(
            WinrtBluetooth::BluetoothLEDevice::FromBluetoothAddressAsync(address), kStepTimeout);
        if (!device.has_value() || *device == nullptr) {
            LOG(Warn, "The watch cannot be opened.");
            return false;
        }
        _device = *device;
        _name = ToQString(_device.Name());
        if (stop.stop_requested()) {
            return false;
        }

        // Keeps the link up between reads, instead of Windows dropping it when idle.
        const auto session = Await(
            WinrtGatt::GattSession::FromDeviceIdAsync(_device.BluetoothDeviceId()), kStepTimeout);
        if (session.has_value() && *session != nullptr) {
            _session = *session;
            _session.MaintainConnection(true);
        }
        else {
            LOG(Warn, "No GATT session for the watch; connect without one.");
        }
        if (stop.stop_requested()) {
            return false;
        }

        const auto result = Await(
            _device.GetGattServicesAsync(WinrtBluetooth::BluetoothCacheMode::Uncached),
            kStepTimeout);
        if (!result.has_value()) {
            LOG(Warn, "The watch's GATT services did not come.");
            return false;
        }
        if (result->Status() != WinrtGatt::GattCommunicationStatus::Success) {
            LOG(Warn, "Reading the watch's GATT services failed: status {}.",
                static_cast<int32_t>(result->Status()));
            return false;
        }

        QStringList uuids;
        for (const auto &service : result->Services()) {
            _services.push_back(service);
            uuids.append(UuidText(service.Uuid()));
        }
        // For working out what else the watch offers.
        LOG(Info, "Watch '{}' GATT services ({}): {}", _name, uuids.size(), uuids.join(", "));

        for (const auto &service : _services) {
            if (stop.stop_requested()) {
                return false;
            }
            const auto uuid = service.Uuid();
            if (uuid == WinrtGatt::GattServiceUuids::Battery()) {
                SetUpBattery(service);
            }
            else if (uuid == WinrtGatt::GattServiceUuids::HeartRate()) {
                SetUpHeartRate(service);
            }
        }

        _statusToken = _device.ConnectionStatusChanged(
            [lost = _handlers.lost](const WinrtBluetooth::BluetoothLEDevice &sender, const auto &) {
                if (sender.ConnectionStatus() ==
                    WinrtBluetooth::BluetoothConnectionStatus::Disconnected)
                {
                    lost();
                }
            });
        if (_device.ConnectionStatus() != WinrtBluetooth::BluetoothConnectionStatus::Connected) {
            LOG(Warn, "The watch disconnected while setting up.");
            return false;
        }
        return true;
    }

    std::optional<WinrtGatt::GattCharacteristic>
    FindCharacteristic(const WinrtGatt::GattDeviceService &service, const winrt::guid &uuid)
    {
        const auto result = Await(
            service.GetCharacteristicsForUuidAsync(
                uuid, WinrtBluetooth::BluetoothCacheMode::Uncached),
            kStepTimeout);
        if (!result.has_value() ||
            result->Status() != WinrtGatt::GattCommunicationStatus::Success ||
            result->Characteristics().Size() == 0)
        {
            LOG(Warn, "The watch's characteristic {} is not available.", UuidText(uuid));
            return std::nullopt;
        }
        return result->Characteristics().GetAt(0);
    }

    void SetUpBattery(const WinrtGatt::GattDeviceService &service)
    {
        const auto characteristic =
            FindCharacteristic(service, WinrtGatt::GattCharacteristicUuids::BatteryLevel());
        if (!characteristic.has_value()) {
            return;
        }

        const auto read = Await(
            characteristic->ReadValueAsync(WinrtBluetooth::BluetoothCacheMode::Uncached),
            kStepTimeout);
        if (read.has_value() && read->Status() == WinrtGatt::GattCommunicationStatus::Success) {
            if (const auto level = ParseBatteryLevel(Bytes(read->Value())); level.has_value()) {
                LOG(Info, "Watch battery: {}%", *level);
                _handlers.battery(*level);
            }
        }
        else {
            LOG(Warn, "Reading the watch's battery failed.");
        }

        Subscribe(*characteristic, [battery = _handlers.battery](std::span<const uint8_t> value) {
            if (const auto level = ParseBatteryLevel(value); level.has_value()) {
                battery(*level);
            }
        });
    }

    void SetUpHeartRate(const WinrtGatt::GattDeviceService &service)
    {
        const auto characteristic =
            FindCharacteristic(service, WinrtGatt::GattCharacteristicUuids::HeartRateMeasurement());
        if (!characteristic.has_value()) {
            return;
        }
        Subscribe(
            *characteristic, [heartRate = _handlers.heartRate](std::span<const uint8_t> value) {
                if (const auto bpm = ParseHeartRateMeasurement(value); bpm.has_value()) {
                    heartRate(*bpm);
                }
            });
    }

    // Notifications, or indications when that is all the characteristic offers.
    void Subscribe(
        const WinrtGatt::GattCharacteristic &characteristic,
        std::function<void(std::span<const uint8_t>)> onValue)
    {
        using Properties = WinrtGatt::GattCharacteristicProperties;
        using Cccd = WinrtGatt::GattClientCharacteristicConfigurationDescriptorValue;

        const auto properties = characteristic.CharacteristicProperties();
        Cccd value = Cccd::None;
        if ((properties & Properties::Notify) == Properties::Notify) {
            value = Cccd::Notify;
        }
        else if ((properties & Properties::Indicate) == Properties::Indicate) {
            value = Cccd::Indicate;
        }
        else {
            LOG(Info, "The watch's {} cannot notify.", UuidText(characteristic.Uuid()));
            return;
        }

        // The handler goes first, so nothing sent right after subscribing is missed.
        const auto token =
            characteristic.ValueChanged([onValue = std::move(onValue)](
                                            const WinrtGatt::GattCharacteristic &,
                                            const WinrtGatt::GattValueChangedEventArgs &args) {
                try {
                    onValue(Bytes(args.CharacteristicValue()));
                }
                catch (const OS::Windows::Winrt::Exception &ex) {
                    LOG(Warn, "Reading a value from the watch failed. {}", Helper::ToString(ex));
                }
            });
        const auto status = Await(
            characteristic.WriteClientCharacteristicConfigurationDescriptorAsync(value),
            kStepTimeout);
        if (!status.has_value() || *status != WinrtGatt::GattCommunicationStatus::Success) {
            LOG(Warn, "Subscribing to the watch's {} failed.", UuidText(characteristic.Uuid()));
            characteristic.ValueChanged(token);
            return;
        }
        LOG(Info, "Subscribed to the watch's {}.", UuidText(characteristic.Uuid()));
        _subscriptions.push_back({characteristic, token});
    }
};

} // namespace

std::unique_ptr<Link> CreateLink()
{
    return std::make_unique<WinrtLink>();
}

std::shared_ptr<void>
WatchAdvertisements(uint64_t address, std::function<void()> onSeen, std::function<void()> onStopped)
{
    struct Scan {
        WinrtAdvertisement::BluetoothLEAdvertisementWatcher watcher;
        WinrtAdvertisement::BluetoothLEAdvertisementWatcher::Received_revoker received;
        WinrtAdvertisement::BluetoothLEAdvertisementWatcher::Stopped_revoker stopped;

        ~Scan()
        {
            // Revoked first: stopping on purpose is not the scan ending by itself.
            received.revoke();
            stopped.revoke();
            try {
                watcher.Stop();
            }
            catch (const OS::Windows::Winrt::Exception &ex) {
                LOG(Warn, "Stopping the scan for the watch failed. {}", Helper::ToString(ex));
            }
        }
    };

    try {
        auto scan = std::make_shared<Scan>();
        // Passive: the advertisement itself is all it takes, no scan requests to the watch.
        scan->watcher.ScanningMode(WinrtAdvertisement::BluetoothLEScanningMode::Passive);
        scan->received = scan->watcher.Received(
            winrt::auto_revoke,
            [address, onSeen = std::move(onSeen)](
                const auto &,
                const WinrtAdvertisement::BluetoothLEAdvertisementReceivedEventArgs &args) {
                if (args.BluetoothAddress() == address) {
                    onSeen();
                }
            });
        scan->stopped = scan->watcher.Stopped(
            winrt::auto_revoke,
            [onStopped = std::move(onStopped)](
                const auto &,
                const WinrtAdvertisement::BluetoothLEAdvertisementWatcherStoppedEventArgs &args) {
                LOG(Warn, "The scan for the watch stopped: error {}.",
                    static_cast<int32_t>(args.Error()));
                onStopped();
            });
        scan->watcher.Start();
        return scan;
    }
    catch (const OS::Windows::Winrt::Exception &ex) {
        LOG(Warn, "Scanning for the watch failed. {}", Helper::ToString(ex));
        return nullptr;
    }
}

QList<PairedDevice> GetPairedWatches()
{
    QList<PairedDevice> watches;
    OS::Windows::Winrt::Initialize();
    try {
        const auto selector =
            WinrtBluetooth::BluetoothLEDevice::GetDeviceSelectorFromPairingState(true);
        const auto infos = WinrtEnumeration::DeviceInformation::FindAllAsync(selector).get();
        for (const auto &info : infos) {
            const auto name = ToQString(info.Name());
            // Only the watches are opened: opening every paired device takes long.
            if (!LooksLikeWatch(name)) {
                continue;
            }
            try {
                const auto device = WinrtBluetooth::BluetoothLEDevice::FromIdAsync(info.Id()).get();
                if (device == nullptr) {
                    continue;
                }
                watches.append({.address = device.BluetoothAddress(), .name = name});
                device.Close();
            }
            catch (const OS::Windows::Winrt::Exception &ex) {
                LOG(Warn, "Opening a paired watch failed. {}", Helper::ToString(ex));
            }
        }
    }
    catch (const OS::Windows::Winrt::Exception &ex) {
        LOG(Warn, "Listing the paired Bluetooth LE devices failed. {}", Helper::ToString(ex));
    }
    LOG(Info, "Paired watches: {}", watches.size());
    return watches;
}

} // namespace Core::Watch
