//
// VivoPods - part of Vivo Family.
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//

#include "Phone.h"

#include <algorithm>
#include <span>
#include <type_traits>
#include <utility>
#include <variant>

#include <QSysInfo>

#include <Config.h>
#include "Bluetooth.h"
#include "../Logger.h"

namespace Core::Phone {

namespace {

std::span<const uint8_t> AsBytes(const QByteArray &line)
{
    return {reinterpret_cast<const uint8_t *>(line.constData()), static_cast<size_t>(line.size())};
}

} // namespace

Manager::Manager(
    QObject *parent, ChannelFactory channelFactory, SessionTimings timings, QString computerName,
    LinkWatch linkWatch)
    : QObject{parent}, _channelFactory{std::move(channelFactory)}, _timings{timings},
      _linkWatch{std::move(linkWatch)},
      _computerName{computerName.isEmpty() ? QSysInfo::machineHostName() : std::move(computerName)}
{
    qRegisterMetaType<Core::Phone::Status>("Core::Phone::Status");
    qRegisterMetaType<Core::Phone::Notification>("Core::Phone::Notification");
    qRegisterMetaType<Core::Phone::Watch>("Core::Phone::Watch");
    qRegisterMetaType<QList<Core::Phone::DeviceSummary>>("QList<Core::Phone::DeviceSummary>");
}

Manager::~Manager()
{
    StopSession();
    if (_lookupThread.joinable()) {
        _lookupThread.request_stop();
        _lookupThread.join();
    }
}

void Manager::SetPhone(uint64_t address, QString fallbackName)
{
    if (address == _address) {
        return;
    }
    _address = address;

    StopSession();
    if (address != 0) {
        StartSession(address, std::move(fallbackName));
    }
    else {
        LOG(Info, "No phone bound.");
    }
}

void Manager::RequestStatus()
{
    Send(EncodeStatusGet());
}

void Manager::DismissNotification(const QString &key)
{
    Send(EncodeNotificationDismiss(key));
}

void Manager::RefreshPairedPhones()
{
    // Opening the menu asks again; a lookup still running answers for both.
    if (_lookupBusy.exchange(true)) {
        return;
    }
    if (_lookupThread.joinable()) {
        _lookupThread.join();
    }
    _lookupThread = std::jthread{[this](std::stop_token stop) {
        auto phones = GetPairedPhones();
        _lookupBusy = false;
        if (stop.stop_requested()) {
            return;
        }
        emit PairedPhonesChanged(phones);
    }};
}

void Manager::Send(const QByteArray &line)
{
    std::lock_guard<std::mutex> lock{_channelMutex};
    if (_channel == nullptr) {
        LOG(Info, "Phone not connected; drop an outgoing message.");
        return;
    }
    _channel->Send(AsBytes(line));
}

void Manager::StartSession(uint64_t address, QString fallbackName)
{
    LOG(Info, "Start the phone session.");
    _sessionThread = std::jthread{
        [this, address, fallbackName = std::move(fallbackName)](std::stop_token stopToken) {
            RunSession(stopToken, address, fallbackName);
        }};
}

void Manager::StopSession()
{
    if (!_sessionThread.joinable()) {
        return;
    }
    LOG(Info, "Stop the phone session.");
    _sessionThread.request_stop();
    _sessionWait.notify_all();
    _sessionThread.join();
    _sessionThread = {};
}

void Manager::RunSession(std::stop_token stopToken, uint64_t address, QString fallbackName)
{
#if defined APD_OS_WIN
    OS::Windows::Winrt::Initialize();
#endif

    // Set up after the first attempt, so opening the device never delays it.
    std::shared_ptr<void> linkWatch;
    bool linkWatchTried = false;

    auto retryDelay = _timings.firstRetryDelay;

    while (!stopToken.stop_requested()) {
        {
            std::lock_guard<std::mutex> lock{_channelMutex};
            _retryNow = false;
            _attempting = true;
        }

        auto channel = _channelFactory();
        auto end = ConnectionEnd::NoHello;
        {
            // Wakes a pending connect or receive when the session is stopped.
            std::stop_callback closeOnStop{stopToken, [&channel] { channel->Close(); }};

            if (channel->Connect(address, kCompanionService)) {
                LOG(Info, "Phone channel connected.");
                {
                    std::lock_guard<std::mutex> lock{_channelMutex};
                    _channel = channel.get();
                }
                end = RunConnection(stopToken, *channel, fallbackName);
                {
                    std::lock_guard<std::mutex> lock{_channelMutex};
                    _channel = nullptr;
                }
            }
            channel->Close();
        }

        {
            std::lock_guard<std::mutex> lock{_channelMutex};
            _attempting = false;
            _attemptEndedAt = std::chrono::steady_clock::now();
        }

        switch (end) {
        case ConnectionEnd::Closed:
            LOG(Info, "Phone channel closed.");
            retryDelay = _timings.firstRetryDelay;
            emit Disconnected();
            break;
        case ConnectionEnd::VersionMismatch:
            // Nothing changes until one side is updated; check back rarely.
            retryDelay = _timings.maxRetryDelay;
            break;
        case ConnectionEnd::NoHello:
            break;
        }
        if (stopToken.stop_requested()) {
            break;
        }

        if (!linkWatchTried && _linkWatch) {
            linkWatchTried = true;
            linkWatch = _linkWatch(address, [this] { OnLinkUp(); });
        }

        LOG(Info, "Retry the phone channel in {} ms.", retryDelay.count());
        std::unique_lock<std::mutex> lock{_channelMutex};
        const bool linkUp =
            _sessionWait.wait_for(lock, stopToken, retryDelay, [this] { return _retryNow; });
        if (linkUp && !stopToken.stop_requested()) {
            LOG(Info, "The phone's Bluetooth link came up; retry now.");
            // The app on the phone may need a moment to start listening again.
            retryDelay = _timings.firstRetryDelay;
        }
        else {
            retryDelay = (std::min)(retryDelay * 2, _timings.maxRetryDelay);
        }
    }
}

void Manager::OnLinkUp()
{
    {
        std::lock_guard<std::mutex> lock{_channelMutex};
        if (_attempting ||
            std::chrono::steady_clock::now() - _attemptEndedAt < _timings.linkUpCooldown) {
            return;
        }
        _retryNow = true;
    }
    _sessionWait.notify_all();
}

Manager::ConnectionEnd Manager::RunConnection(
    std::stop_token stopToken, Rfcomm::Channel &channel, const QString &fallbackName)
{
    using Clock = std::chrono::steady_clock;

    const auto send = [&channel](const QByteArray &line) { return channel.Send(AsBytes(line)); };

    if (!send(EncodeHello(_computerName, QString{"VivoPods %1"}.arg(Config::Version::String)))) {
        return ConnectionEnd::NoHello;
    }

    LineDecoder decoder;
    IconCache icons;
    bool helloDone = false;
    const auto startedAt = Clock::now();
    auto lastReceived = startedAt;
    auto nextPing = Clock::time_point::max();

    while (!stopToken.stop_requested()) {
        const auto data = channel.Receive();
        if (!data.has_value()) {
            break;
        }
        const auto now = Clock::now();
        if (!data->empty()) {
            lastReceived = now;
        }

        for (const auto &line : decoder.Feed(*data)) {
            const auto message = ParseMessage(line);
            if (!message.has_value()) {
                LOG(Trace, "Phone: ignore line '{}'", line.left(200).toStdString());
                continue;
            }

            if (!helloDone) {
                // Nothing counts before the phone introduced itself.
                const auto *hello = std::get_if<Hello>(&*message);
                if (hello == nullptr || hello->role != "phone") {
                    continue;
                }
                if (hello->version != kProtocolVersion) {
                    LOG(Warn, "Phone speaks protocol v{}, this computer v{}.", hello->version,
                        kProtocolVersion);
                    return ConnectionEnd::VersionMismatch;
                }
                helloDone = true;
                nextPing = now + _timings.pingInterval;
                const auto name = hello->name.isEmpty() ? fallbackName : hello->name;
                LOG(Info, "Phone '{}' ({}, {}) said hello. Features: {}", name, hello->model,
                    hello->app, hello->features.join(',').toStdString());
                emit Connected(name);
                continue;
            }

            std::visit(
                [&](const auto &value) {
                    using T = std::decay_t<decltype(value)>;
                    if constexpr (std::is_same_v<T, Status>) {
                        emit StatusUpdated(value);
                    }
                    else if constexpr (std::is_same_v<T, Notification>) {
                        auto notification = value;
                        icons.Apply(notification);
                        emit NotificationPosted(notification);
                    }
                    // Qualified: the signal of the same name hides the type in here.
                    else if constexpr (std::is_same_v<T, ::Core::Phone::NotificationRemoved>) {
                        emit NotificationRemoved(value.key);
                    }
                    else if constexpr (std::is_same_v<T, Watch>) {
                        emit WatchUpdated(value);
                    }
                    else if constexpr (std::is_same_v<T, Ping>) {
                        send(EncodePong());
                    }
                },
                *message);
        }

        if (!helloDone && now - startedAt > _timings.helloTimeout) {
            LOG(Warn, "The phone did not say hello in time.");
            return ConnectionEnd::NoHello;
        }
        if (helloDone && now - lastReceived > _timings.silenceTimeout) {
            LOG(Warn, "The phone went silent; drop the connection.");
            break;
        }
        if (helloDone && now >= nextPing) {
            send(EncodePing());
            nextPing = now + _timings.pingInterval;
        }
    }

    if (decoder.DroppedBytes() != 0) {
        LOG(Warn, "Phone channel dropped {} bytes of overlong lines.", decoder.DroppedBytes());
    }
    return helloDone ? ConnectionEnd::Closed : ConnectionEnd::NoHello;
}

std::shared_ptr<void> WatchBluetoothLink(uint64_t address, std::function<void()> onLinkUp)
{
#if defined APD_OS_WIN
    // Opened by address: enumerating every paired device takes long and can fail to open some.
    Bluetooth::WinrtBluetooth::BluetoothDevice opened{nullptr};
    try {
        opened = Bluetooth::WinrtBluetooth::BluetoothDevice::FromBluetoothAddressAsync(address).get();
    }
    catch (const OS::Windows::Winrt::Exception &ex) {
        LOG(Warn, "Opening the phone to watch its link failed. {}", Helper::ToString(ex));
    }
    if (opened == nullptr) {
        LOG(Warn, "The bound phone cannot be opened; its link is not watched.");
        return nullptr;
    }
    LOG(Info, "Watch the phone's Bluetooth link.");
    auto device = std::make_shared<Bluetooth::Device>(std::move(opened));
    device->CbConnectionStatusChanged() +=
        [onLinkUp = std::move(onLinkUp)](Bluetooth::DeviceState state) {
            if (state == Bluetooth::DeviceState::Connected) {
                onLinkUp();
            }
        };
    return device;
#else
    return nullptr;
#endif
}

QList<DeviceSummary> GetPairedPhones()
{
    QList<DeviceSummary> phones;
#if defined APD_OS_WIN
    OS::Windows::Winrt::Initialize();
    for (const auto &device :
         Bluetooth::DeviceManager::GetDevicesByState(Bluetooth::DeviceState::Paired))
    {
        if (!device.IsPhone()) {
            continue;
        }
        phones.append({
            .address = device.GetAddress(),
            .name = QString::fromStdString(device.GetName()),
        });
    }
#endif
    LOG(Info, "Paired phones: {}", phones.size());
    return phones;
}

} // namespace Core::Phone
