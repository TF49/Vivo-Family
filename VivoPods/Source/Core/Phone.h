//
// VivoPods - part of Vivo Family.
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//

#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <stop_token>
#include <thread>

#include <QList>
#include <QMetaType>
#include <QObject>
#include <QString>

#include "PhoneProtocol.h"
#include "Rfcomm.h"

namespace Core::Phone {

// The RFCOMM service the companion app listens on.
constexpr inline Rfcomm::ServiceUuid kCompanionService{
    0x7c3e9a52, 0x4b1d, 0x4f8e, {0x9d, 0x6a, 0x2e, 0x5b, 0x8c, 0x1f, 0x0a, 0x47}};

// How the session paces itself. Tests shorten them.
struct SessionTimings {
    // How long the phone may take to answer our hello.
    std::chrono::milliseconds helloTimeout{std::chrono::seconds{5}};
    std::chrono::milliseconds pingInterval{std::chrono::seconds{30}};
    // A connection that brought nothing for this long is taken for dead.
    std::chrono::milliseconds silenceTimeout{std::chrono::seconds{75}};
    std::chrono::milliseconds firstRetryDelay{std::chrono::seconds{5}};
    std::chrono::milliseconds maxRetryDelay{std::chrono::seconds{60}};
    // Windows reports the phone's link coming up while we connect, and for a while after, because
    // of our own attempt; those reports do not mean the phone just came within reach.
    std::chrono::milliseconds linkUpCooldown{std::chrono::seconds{10}};
};

// Calls `onLinkUp` (from any thread) whenever Windows sees the Bluetooth link to the phone come up,
// for as long as the returned handle lives. Null when there is nothing to watch.
using LinkWatch = std::function<std::shared_ptr<void>(uint64_t address, std::function<void()> onLinkUp)>;

struct DeviceSummary {
    uint64_t address{0};
    QString name;

    bool operator==(const DeviceSummary &rhs) const = default;
};

// Keeps a connection to the companion app on the bound phone and reports what it sends.
//
// The phone is the server, so there is no Windows connection state to follow: while a phone is
// bound the session simply keeps trying, backing off up to `maxRetryDelay`. A failed attempt costs
// one Bluetooth page of the phone. When the phone's link comes up (its Bluetooth was just turned on,
// it came back within reach) the session tries again at once instead of waiting out the backoff.
class Manager : public QObject
{
    Q_OBJECT

public:
    using ChannelFactory = std::function<std::unique_ptr<Rfcomm::Channel>()>;

    explicit Manager(
        QObject *parent = nullptr, ChannelFactory channelFactory = &Rfcomm::CreateChannel,
        SessionTimings timings = {}, QString computerName = {}, LinkWatch linkWatch = {});
    ~Manager();

    // GUI thread. `address` 0 unbinds the phone.
    void SetPhone(uint64_t address, QString fallbackName = {});

    // Thread-safe. Ignored while not connected.
    void RequestStatus();
    void DismissNotification(const QString &key);

    // Looks the paired phones up off the GUI thread; answers with `PairedPhonesChanged`.
    void RefreshPairedPhones();

Q_SIGNALS:
    // The companion app answered the hello. `phoneName` is what it calls itself.
    void Connected(const QString &phoneName);
    // A connection that had been up ended.
    void Disconnected();
    void StatusUpdated(const Core::Phone::Status &status);
    void NotificationPosted(const Core::Phone::Notification &notification);
    void NotificationRemoved(const QString &key);
    // The phone's watch, sent after the hello and on every change. Forget it on `Disconnected`.
    void WatchUpdated(const Core::Phone::Watch &watch);
    void PairedPhonesChanged(const QList<Core::Phone::DeviceSummary> &phones);

private:
    enum class ConnectionEnd {
        // Never got through the hello.
        NoHello,
        // The phone speaks another protocol version.
        VersionMismatch,
        // Was up, then broke, went silent or was stopped.
        Closed,
    };

    ChannelFactory _channelFactory;
    SessionTimings _timings;
    QString _computerName;
    LinkWatch _linkWatch;

    uint64_t _address{0}; // GUI thread only

    std::mutex _channelMutex;
    Rfcomm::Channel *_channel{nullptr};
    // Guarded by `_channelMutex` as well.
    bool _retryNow{false};
    bool _attempting{false};
    std::chrono::steady_clock::time_point _attemptEndedAt{};
    std::condition_variable_any _sessionWait;
    std::jthread _sessionThread;
    std::jthread _lookupThread;
    std::atomic<bool> _lookupBusy{false};

    void StartSession(uint64_t address, QString fallbackName);
    void StopSession();
    void RunSession(std::stop_token stopToken, uint64_t address, QString fallbackName);
    ConnectionEnd
    RunConnection(std::stop_token stopToken, Rfcomm::Channel &channel, const QString &fallbackName);
    void Send(const QByteArray &line);
    void OnLinkUp();
};

// Watches the paired device's connection status through Windows. Blocks while it looks the device
// up; call it off the GUI thread.
std::shared_ptr<void> WatchBluetoothLink(uint64_t address, std::function<void()> onLinkUp);

// Paired devices Windows classes as phones. Blocks; call it off the GUI thread.
QList<DeviceSummary> GetPairedPhones();

} // namespace Core::Phone

Q_DECLARE_METATYPE(Core::Phone::Status)
Q_DECLARE_METATYPE(Core::Phone::Notification)
Q_DECLARE_METATYPE(Core::Phone::Watch)
Q_DECLARE_METATYPE(Core::Phone::DeviceSummary)
