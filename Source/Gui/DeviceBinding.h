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
#include <cstdint>
#include <thread>
#include <vector>

#include <QObject>
#include <QPointer>
#include <QWidget>

#include "../Core/Bluetooth.h"

namespace Gui {

// Edits the list of bound earbuds (`Core::Settings` field `bound_devices`).
class DeviceBinder : public QObject
{
    Q_OBJECT

public:
    explicit DeviceBinder(QWidget *dialogParent);
    ~DeviceBinder();

    // Lists the paired vivo earbuds that are not bound yet and binds the one the user picks,
    // ahead of the others. Runs the Bluetooth enumeration off the GUI thread.
    void AddDevice();

    static void Remove(uint64_t address);
    static void RemoveAll();

private:
    QPointer<QWidget> _dialogParent;
    std::atomic<bool> _running{false};
    std::jthread _thread;

    void ShowSelector(std::vector<Core::Bluetooth::Device> devices);
};

} // namespace Gui
