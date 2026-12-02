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

#include "Bluetooth_win.h"

#include <thread>

#include "../Logger.h"
#include "OS/Windows.h"

namespace Core::Bluetooth {

using namespace std::placeholders;

using namespace WinrtFoundation;
using namespace WinrtBluetooth;
using namespace WinrtDevicesEnumeration;

//////////////////////////////////////////////////
// Device
//

Device::Device(BluetoothDevice device) : _device{std::move(device)}
{
    RegisterHandlers();
}

Device::Device(const Device &rhs)
{
    CopyFrom(rhs);
}

Device::Device(Device &&rhs) noexcept
{
    MoveFrom(std::move(rhs));
}

Device::~Device()
{
    UnregisterHandlers();
}

Device &Device::operator=(const Device &rhs)
{
    CopyFrom(rhs);
    return *this;
}

Device &Device::operator=(Device &&rhs) noexcept
{
    MoveFrom(std::move(rhs));
    return *this;
}

uint64_t Device::GetAddress() const
{
    // A moved-from device has nothing to ask.
    return _device.has_value() ? _device->BluetoothAddress() : 0;
}

std::string Device::GetName() const
{
    return _device.has_value() ? winrt::to_string(_device->Name()) : std::string{};
}

uint16_t Device::GetVendorId() const
{
    return GetProperty<uint16_t>(kPropertyBluetoothVendorId, 0);
}

uint16_t Device::GetProductId() const
{
    return GetProperty<uint16_t>(kPropertyBluetoothProductId, 0);
}

DeviceState Device::GetConnectionState() const
{
    return _device.has_value() && _device->ConnectionStatus() == BluetoothConnectionStatus::Connected
               ? DeviceState::Connected
               : DeviceState::Disconnected;
}

bool Device::IsPhone() const
{
    if (!_device.has_value()) {
        return false;
    }
    try {
        return _device->ClassOfDevice().MajorClass() == BluetoothMajorClass::Phone;
    }
    catch (const OS::Windows::Winrt::Exception &ex) {
        LOG(Warn, "Reading the class of device failed. {}", Helper::ToString(ex));
        return false;
    }
}

winrt::hstring Device::GetAepId() const
{
    return GetProperty<winrt::hstring>(kPropertyAepContainerId, {});
}

void Device::RegisterHandlers()
{
    UnregisterHandlers();
    // Moved-from, or a device Windows handed out as null.
    if (!_device.has_value() || *_device == nullptr) {
        return;
    }

    _tokenConnectionStatusChanged = _device->ConnectionStatusChanged(
        [this](const BluetoothDevice &sender, IInspectable) { OnConnectionStatusChanged(sender); });

    _tokenNameChanged = _device->NameChanged(
        [this](const BluetoothDevice &sender, IInspectable) { OnNameChanged(sender); });
}

void Device::UnregisterHandlers()
{
    if (_tokenConnectionStatusChanged) {
        _device->ConnectionStatusChanged(_tokenConnectionStatusChanged);
        _tokenConnectionStatusChanged = {};
    }

    if (_tokenNameChanged) {
        _device->NameChanged(_tokenNameChanged);
        _tokenNameChanged = {};
    }
}

void Device::CopyFrom(const Device &rhs)
{
    _device = rhs._device;
    _info = rhs._info;
    RegisterHandlers();
}

void Device::MoveFrom(Device &&rhs) noexcept
{
    rhs.UnregisterHandlers();
    _device = std::move(rhs._device);
    _info = std::move(rhs._info);
    RegisterHandlers();
}

const std::optional<DeviceInformation> &Device::GetInfo() const
{
    if (_info.has_value()) {
        return _info;
    }

    // The blocking `get()` runs on a dedicated thread rather than the caller's. `GetProductId()`
    // and `GetVendorId()` are reached from the GUI thread - `CompleteBoundDeviceLookup` arrives
    // there by queued connection, and `MainWindow::ShowDeviceSelector` runs there outright - and
    // QApplication puts that thread in an STA, where blocking on a WinRT async asserts in debug
    // and can deadlock in release because the completion has to marshal back into the blocked
    // apartment.
    std::thread{[this]() {
        OS::Windows::Winrt::Initialize();
        try {
            // clang-format off
            _info = DeviceInformation::CreateFromIdAsync(
                _device->DeviceInformation().Id(),
                {
                    kPropertyBluetoothProductId, // uint16
                    kPropertyBluetoothVendorId,  // uint16
                    kPropertyAepContainerId,     // hstring
                }
            ).get();
            // clang-format on
        }
        catch (const OS::Windows::Winrt::Exception &ex) {
            LOG(Warn, "DeviceInformation::CreateFromIdAsync() failed. {}", Helper::ToString(ex));
        }
    }}.join();

    return _info;
}

void Device::OnConnectionStatusChanged(const BluetoothDevice &sender)
{
    CbConnectionStatusChanged().Invoke(GetConnectionState());
}

void Device::OnNameChanged(const BluetoothDevice &sender)
{
    CbNameChanged().Invoke(GetName());
}

//////////////////////////////////////////////////
// DevicesManager
//

namespace Details {
class DeviceManager final : public Helper::Singleton<DeviceManager>,
                            Details::DeviceManagerAbstract<Device>
{
protected:
    DeviceManager() = default;
    friend Helper::Singleton<DeviceManager>;

public:
    std::vector<Device> GetDevicesByState(DeviceState state) const override
    {
        std::vector<Device> result;

        try {
            winrt::hstring aqsString;

            switch (state) {
            case Core::Bluetooth::DeviceState::Paired:
                aqsString = BluetoothDevice::GetDeviceSelectorFromPairingState(true);
                break;
            case Core::Bluetooth::DeviceState::Disconnected:
                aqsString = BluetoothDevice::GetDeviceSelectorFromConnectionStatus(
                    BluetoothConnectionStatus::Disconnected);
                break;
            case Core::Bluetooth::DeviceState::Connected:
                aqsString = BluetoothDevice::GetDeviceSelectorFromConnectionStatus(
                    BluetoothConnectionStatus::Connected);
                break;
            default:
                APD_ASSERT(false);
                break;
            }

            auto collection =
                WinrtDevicesEnumeration::DeviceInformation::FindAllAsync(aqsString).get();

            result.reserve(collection.Size());

            for (uint32_t i = 0; i < collection.Size(); ++i) {
                const auto &deviceInfo = collection.GetAt(i);

                try {
                    auto device = BluetoothDevice::FromIdAsync(deviceInfo.Id()).get();
                    // Null rather than an exception when Windows cannot open it right now.
                    if (device == nullptr) {
                        LOG(Warn, "BluetoothDevice::FromIdAsync() returned null.");
                        continue;
                    }
                    result.emplace_back(std::move(device));
                }
                catch (const OS::Windows::Winrt::Exception &ex) {
                    LOG(Warn, "BluetoothDevice::FromIdAsync() failed. {}", Helper::ToString(ex));
                }
            }

            return result;
        }
        catch (const OS::Windows::Winrt::Exception &ex) {
            return result;
        }
    }

    std::optional<Device> FindDevice(uint64_t address) const override
    {
        auto devices = GetDevicesByState(Bluetooth::DeviceState::Paired);
        for (const auto &device : devices) {
            if (device.GetAddress() == address) {
                (void)device.GetProductId();
                return device;
            }
        }
        return std::nullopt;
    }
};
} // namespace Details

namespace DeviceManager {

std::vector<Device> GetDevicesByState(DeviceState state)
{
    return Details::DeviceManager::GetInstance().GetDevicesByState(state);
}

std::optional<Device> FindDevice(uint64_t address)
{
    return Details::DeviceManager::GetInstance().FindDevice(address);
}
} // namespace DeviceManager

} // namespace Core::Bluetooth
