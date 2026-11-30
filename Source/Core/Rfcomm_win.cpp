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

#if !defined APD_OS_WIN
    #error "This file shouldn't be compiled."
#endif

#include "Rfcomm.h"

#include <atomic>
#include <mutex>

#include <winsock2.h>
#include <ws2bth.h>

#include "../Logger.h"

namespace Core::Rfcomm {

namespace {

constexpr DWORD kReceiveTimeoutMs = 1000;

bool EnsureWinsock()
{
    static const bool initialized = [] {
        WSADATA data{};
        const int result = WSAStartup(MAKEWORD(2, 2), &data);
        if (result != 0) {
            LOG(Error, "WSAStartup failed: {}", result);
            return false;
        }
        return true;
    }();
    return initialized;
}

class WinsockChannel final : public Channel
{
public:
    ~WinsockChannel() override
    {
        Close();
    }

    bool Connect(uint64_t address, const ServiceUuid &service) override
    {
        if (!EnsureWinsock()) {
            return false;
        }

        const SOCKET sock = ::socket(AF_BTH, SOCK_STREAM, BTHPROTO_RFCOMM);
        if (sock == INVALID_SOCKET) {
            LOG(Warn, "RFCOMM socket() failed: {}", WSAGetLastError());
            return false;
        }
        {
            std::lock_guard<std::mutex> lock{_mutex};
            if (_closed) {
                ::closesocket(sock);
                return false;
            }
            _socket = sock;
        }

        SOCKADDR_BTH sockAddr{};
        sockAddr.addressFamily = AF_BTH;
        sockAddr.btAddr = address;
        sockAddr.serviceClassId = GUID{service.data1, service.data2, service.data3, {}};
        std::copy(service.data4.begin(), service.data4.end(), sockAddr.serviceClassId.Data4);
        // Port 0 with a service class: Windows looks the channel up via SDP.
        sockAddr.port = 0;

        if (::connect(sock, reinterpret_cast<const sockaddr *>(&sockAddr), sizeof(sockAddr)) ==
            SOCKET_ERROR)
        {
            LOG(Warn, "RFCOMM connect() failed: {}", WSAGetLastError());
            Close();
            return false;
        }

        const DWORD timeout = kReceiveTimeoutMs;
        ::setsockopt(
            sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char *>(&timeout),
            sizeof(timeout));
        return true;
    }

    bool Send(std::span<const uint8_t> bytes) override
    {
        std::lock_guard<std::mutex> lock{_mutex};
        if (_socket == INVALID_SOCKET) {
            return false;
        }

        size_t sent = 0;
        while (sent < bytes.size()) {
            const int result = ::send(
                _socket, reinterpret_cast<const char *>(bytes.data() + sent),
                static_cast<int>(bytes.size() - sent), 0);
            if (result == SOCKET_ERROR) {
                LOG(Warn, "RFCOMM send() failed: {}", WSAGetLastError());
                return false;
            }
            sent += static_cast<size_t>(result);
        }
        return true;
    }

    std::optional<std::vector<uint8_t>> Receive() override
    {
        SOCKET sock;
        {
            std::lock_guard<std::mutex> lock{_mutex};
            sock = _socket;
        }
        if (sock == INVALID_SOCKET) {
            return std::nullopt;
        }

        std::vector<uint8_t> buffer(1024);
        const int result =
            ::recv(sock, reinterpret_cast<char *>(buffer.data()), static_cast<int>(buffer.size()), 0);
        if (result > 0) {
            buffer.resize(static_cast<size_t>(result));
            return buffer;
        }
        if (result == SOCKET_ERROR && WSAGetLastError() == WSAETIMEDOUT) {
            return std::vector<uint8_t>{};
        }
        if (result == SOCKET_ERROR) {
            LOG(Info, "RFCOMM recv() ended: {}", WSAGetLastError());
        }
        return std::nullopt;
    }

    void Close() override
    {
        std::lock_guard<std::mutex> lock{_mutex};
        _closed = true;
        if (_socket != INVALID_SOCKET) {
            ::shutdown(_socket, SD_BOTH);
            ::closesocket(_socket);
            _socket = INVALID_SOCKET;
        }
    }

private:
    std::mutex _mutex;
    SOCKET _socket{INVALID_SOCKET};
    bool _closed{false};
};

} // namespace

std::unique_ptr<Channel> CreateChannel()
{
    return std::make_unique<WinsockChannel>();
}

} // namespace Core::Rfcomm
