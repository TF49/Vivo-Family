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

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace Core::Rfcomm {

struct ServiceUuid {
    uint32_t data1;
    uint16_t data2;
    uint16_t data3;
    std::array<uint8_t, 8> data4;
};

// A classic Bluetooth RFCOMM stream to a service of a paired device. All calls block; use it from
// a worker thread. `Close` may be called from any thread and wakes a pending `Receive`.
class Channel
{
public:
    virtual ~Channel() = default;

    // Connects to the service, resolving its channel number via SDP.
    virtual bool Connect(uint64_t address, const ServiceUuid &service) = 0;
    virtual bool Send(std::span<const uint8_t> bytes) = 0;
    // Waits up to about a second for data. Returns an empty vector when nothing arrived in time,
    // and nothing once the channel is closed or broken.
    virtual std::optional<std::vector<uint8_t>> Receive() = 0;
    virtual void Close() = 0;
};

std::unique_ptr<Channel> CreateChannel();

} // namespace Core::Rfcomm
