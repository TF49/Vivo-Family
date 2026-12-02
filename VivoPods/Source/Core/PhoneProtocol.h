//
// VivoPods - part of Vivo Family.
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//

#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <variant>
#include <vector>

#include <QByteArray>
#include <QString>
#include <QStringList>

//
// The protocol between this computer and the Vivo Family companion app on the phone.
//
// The contract lives in `VivoPhone/docs/protocol.md` next to this repository; change it there
// first. In short: the phone runs a secure RFCOMM server, this computer connects as the client,
// and both sides exchange NDJSON — one UTF-8 JSON object per `\n` terminated line, each with a
// string field `t`. Unknown types and fields are ignored, malformed lines are dropped.
//
namespace Core::Phone {

constexpr inline int kProtocolVersion = 1;
// Including the terminating newline.
constexpr inline size_t kMaxLineLength = 256 * 1024;

struct Hello {
    int version{0};
    QString role;
    QString name;
    QString model;
    QString app;
    QStringList features;

    bool operator==(const Hello &rhs) const = default;
};

struct Status {
    std::optional<int> battery;
    bool charging{false};
    // Cellular signal bars, 0-4.
    std::optional<int> signal;
    // "5G", "4G", "3G" or "2G"; empty when unknown.
    QString network;
    QString carrier;

    bool operator==(const Status &rhs) const = default;
};

struct Notification {
    QString key;
    QString package;
    QString appName;
    QString title;
    QString text;
    int64_t time{0};
    bool alert{false};
    bool snapshot{false};
    // A 64x64 PNG, only sent the first time a package shows up in a connection.
    QByteArray iconPng;

    bool operator==(const Notification &rhs) const = default;
};

struct NotificationRemoved {
    QString key;

    bool operator==(const NotificationRemoved &rhs) const = default;
};

// The watch the phone is connected to (protocol.md 4.8). The phone sends the whole state each time.
struct Watch {
    // False when the phone has no watch chosen (`name` null): the watch is hidden.
    bool present{false};
    QString name;
    // The watch's Bluetooth address; unknown when the phone left it out or sent it malformed. This
    // computer remembers it to connect to the same watch itself while the phone does not hold it.
    std::optional<uint64_t> address;
    // Whether the phone's GATT client is connected to the watch.
    bool connected{false};
    // 0-100; unknown when the watch has no battery service, was not read yet or is away.
    std::optional<int> battery;
    // Beats per minute, and when they were measured (Unix ms).
    std::optional<int> heartRate;
    std::optional<int64_t> heartRateTime;

    bool operator==(const Watch &rhs) const = default;
};

struct Ping {
    bool operator==(const Ping &) const = default;
};

struct Pong {
    bool operator==(const Pong &) const = default;
};

using Message = std::variant<Hello, Status, Notification, NotificationRemoved, Watch, Ping, Pong>;

// Splits the byte stream of the channel, which may split or join messages, into lines.
class LineDecoder
{
public:
    std::vector<QByteArray> Feed(std::span<const uint8_t> bytes);
    void Reset();

    // Bytes of overlong lines thrown away.
    size_t DroppedBytes() const
    {
        return _droppedBytes;
    }

private:
    QByteArray _buffer;
    // Inside an overlong line: everything up to the next newline is dropped.
    bool _discarding{false};
    size_t _droppedBytes{0};
};

// Nothing for a malformed line or a message type this side does not handle.
std::optional<Message> ParseMessage(const QByteArray &line);

// Each returns one line, newline included.
QByteArray EncodeHello(const QString &computerName, const QString &app);
QByteArray EncodeStatusGet();
QByteArray EncodePing();
QByteArray EncodePong();
QByteArray EncodeNotificationDismiss(const QString &key);

// The title a notification is shown with on this computer: "App · Title", or whichever exists.
QString DisplayTitle(const Notification &notification);

// Remembers app icons within one connection: the phone sends each only once.
class IconCache
{
public:
    // Stores the icon `notification` carries, or fills in the one stored for its package.
    void Apply(Notification &notification);
    void Reset();

private:
    std::vector<std::pair<QString, QByteArray>> _icons;
};

} // namespace Core::Phone
