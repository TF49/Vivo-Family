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

#include "DeviceBinding.h"

#include <algorithm>

#include <QMessageBox>

#include <Config.h>
#include "../Core/Base.h"
#include "../Core/Buds.h"
#include "../Core/Settings.h"
#include "../Logger.h"
#include "SelectWindow.h"

namespace Gui {

DeviceBinder::DeviceBinder(QWidget *dialogParent)
    : QObject{dialogParent}, _dialogParent{dialogParent}
{
}

DeviceBinder::~DeviceBinder()
{
    _thread.request_stop();
    if (_thread.joinable()) {
        _thread.join();
    }
}

void DeviceBinder::AddDevice()
{
    if (_running.exchange(true)) {
        LOG(Info, "Ignore duplicate device query while one is already running.");
        return;
    }
    if (_thread.joinable()) {
        _thread.join();
    }

    _thread = std::jthread{[this](std::stop_token stopToken) {
        Core::OS::Windows::Winrt::Initialize();
        auto devices = Core::Buds::GetDevices();
        if (stopToken.stop_requested()) {
            return;
        }

        QMetaObject::invokeMethod(
            this,
            [this, devices = std::move(devices)]() mutable {
                _running = false;
                ShowSelector(std::move(devices));
            },
            Qt::QueuedConnection);
    }};
}

void DeviceBinder::ShowSelector(std::vector<Core::Bluetooth::Device> devices)
{
    const auto bound = Core::Buds::ParseBoundDevices(Core::Settings::GetCurrent().bound_devices);
    const bool anyPaired = !devices.empty();
    std::erase_if(devices, [&](const Core::Bluetooth::Device &device) {
        return std::find(bound.begin(), bound.end(), device.GetAddress()) != bound.end();
    });

    if (devices.empty()) {
        // Built by hand to name the button: Qt's own catalogue, which would, is not loaded.
        QMessageBox box{
            QMessageBox::Information, Config::ProgramName,
            anyPaired ? tr("All paired vivo earbuds are bound already.\n"
                           "Pair another pair in Windows Bluetooth Settings to add it.")
                      : tr("No paired vivo earbuds found.\n"
                           "You need to pair your earbuds in Windows Bluetooth Settings first."),
            QMessageBox::NoButton, _dialogParent};
        box.setDefaultButton(box.addButton(tr("OK"), QMessageBox::AcceptRole));
        box.exec();
        return;
    }

    int selectedIndex = 0;
    if (devices.size() > 1) {
        QStringList names;
        for (const auto &device : devices) {
            names.append(QString::fromStdString(device.GetName()));
        }

        SelectWindow selector{tr("Please select your earbuds below."), names, _dialogParent};
        selector.SetAcceptText(tr("Bind"));
        if (selector.exec() == -1 || !selector.HasResult()) {
            LOG(Info, "No earbuds selected.");
            return;
        }
        selectedIndex = selector.GetSeletedIndex();
        if (selectedIndex < 0 || selectedIndex >= static_cast<int>(devices.size())) {
            return;
        }
    }

    const auto &device = devices.at(selectedIndex);
    LOG(Info, "Bind earbuds '{}'.", device.GetName());

    auto settings = Core::Settings::ModifiableAccess();
    auto addresses = Core::Buds::ParseBoundDevices(settings->bound_devices);
    addresses.insert(addresses.begin(), device.GetAddress());
    settings->bound_devices = Core::Buds::FormatBoundDevices(addresses);
}

void DeviceBinder::Remove(uint64_t address)
{
    auto settings = Core::Settings::ModifiableAccess();
    auto addresses = Core::Buds::ParseBoundDevices(settings->bound_devices);
    std::erase(addresses, address);
    settings->bound_devices = Core::Buds::FormatBoundDevices(addresses);
}

void DeviceBinder::RemoveAll()
{
    Core::Settings::ModifiableAccess()->bound_devices.clear();
}

} // namespace Gui
