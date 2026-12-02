//
// VivoPods - part of Vivo Family.
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//

#include "PhoneProtocol.h"

#include <algorithm>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>

#include "WatchProtocol.h"

namespace Core::Phone {

namespace {

QByteArray ToLine(const QJsonObject &object)
{
    auto line = QJsonDocument{object}.toJson(QJsonDocument::Compact);
    line.append('\n');
    return line;
}

std::optional<int> OptionalInt(const QJsonObject &object, const char *name)
{
    const auto value = object.value(QLatin1String{name});
    if (!value.isDouble()) {
        return std::nullopt;
    }
    return value.toInt();
}

std::optional<int64_t> OptionalInt64(const QJsonObject &object, const char *name)
{
    const auto value = object.value(QLatin1String{name});
    if (!value.isDouble()) {
        return std::nullopt;
    }
    return static_cast<int64_t>(value.toDouble());
}

} // namespace

std::vector<QByteArray> LineDecoder::Feed(std::span<const uint8_t> bytes)
{
    std::vector<QByteArray> lines;

    for (const auto byte : bytes) {
        if (byte == '\n') {
            if (_discarding) {
                _discarding = false;
                ++_droppedBytes;
            }
            else if (!_buffer.isEmpty()) {
                lines.push_back(std::move(_buffer));
            }
            _buffer.clear();
            continue;
        }

        if (_discarding) {
            ++_droppedBytes;
            continue;
        }

        // The limit counts the newline, so a line may hold one byte less.
        if (static_cast<size_t>(_buffer.size()) + 1 >= kMaxLineLength) {
            _droppedBytes += static_cast<size_t>(_buffer.size()) + 1;
            _buffer.clear();
            _discarding = true;
            continue;
        }
        _buffer.append(static_cast<char>(byte));
    }
    return lines;
}

void LineDecoder::Reset()
{
    _buffer.clear();
    _discarding = false;
    _droppedBytes = 0;
}

std::optional<Message> ParseMessage(const QByteArray &line)
{
    QJsonParseError error{};
    const auto document = QJsonDocument::fromJson(line, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) {
        return std::nullopt;
    }

    const auto object = document.object();
    const auto type = object.value("t").toString();

    if (type == "hello") {
        Hello hello{
            .version = object.value("v").toInt(0),
            .role = object.value("role").toString(),
            .name = object.value("name").toString(),
            .model = object.value("model").toString(),
            .app = object.value("app").toString(),
        };
        for (const auto &feature : object.value("features").toArray()) {
            if (feature.isString()) {
                hello.features.append(feature.toString());
            }
        }
        return hello;
    }

    if (type == "status") {
        Status status{
            .battery = OptionalInt(object, "battery"),
            .charging = object.value("charging").toBool(false),
            .signal = OptionalInt(object, "signal"),
            .network = object.value("network").toString(),
            .carrier = object.value("carrier").toString(),
        };
        if (status.battery.has_value()) {
            status.battery = std::clamp(*status.battery, 0, 100);
        }
        if (status.signal.has_value()) {
            status.signal = std::clamp(*status.signal, 0, 4);
        }
        return status;
    }

    if (type == "notif.posted") {
        Notification notification{
            .key = object.value("key").toString(),
            .package = object.value("pkg").toString(),
            .appName = object.value("appName").toString(),
            .title = object.value("title").toString(),
            .text = object.value("text").toString(),
            .time = static_cast<int64_t>(object.value("time").toDouble(0)),
            .alert = object.value("alert").toBool(false),
            .snapshot = object.value("snapshot").toBool(false),
        };
        if (notification.key.isEmpty()) {
            return std::nullopt;
        }
        const auto icon = object.value("icon").toString();
        if (!icon.isEmpty()) {
            notification.iconPng = QByteArray::fromBase64(icon.toLatin1());
        }
        return notification;
    }

    if (type == "notif.removed") {
        const auto key = object.value("key").toString();
        if (key.isEmpty()) {
            return std::nullopt;
        }
        return NotificationRemoved{.key = key};
    }

    if (type == "watch") {
        // A null, missing or not a string name: no watch chosen on the phone.
        const auto name = object.value("name");
        if (!name.isString()) {
            return Watch{};
        }
        // Fields of the wrong type count as unknown.
        Watch watch{
            .present = true,
            .name = name.toString(),
            .address = Core::Watch::ParseAddress(object.value("address").toString()),
            .connected = object.value("connected").toBool(false),
            .battery = OptionalInt(object, "battery"),
            .heartRate = OptionalInt(object, "hr"),
            .heartRateTime = OptionalInt64(object, "hrTime"),
        };
        if (watch.battery.has_value()) {
            watch.battery = std::clamp(*watch.battery, 0, 100);
        }
        if (watch.heartRate.has_value() && *watch.heartRate <= 0) {
            watch.heartRate.reset();
        }
        return watch;
    }

    if (type == "ping") {
        return Ping{};
    }
    if (type == "pong") {
        return Pong{};
    }
    return std::nullopt;
}

QByteArray EncodeHello(const QString &computerName, const QString &app)
{
    return ToLine(QJsonObject{
        {"t", "hello"},
        {"v", kProtocolVersion},
        {"role", "pc"},
        {"name", computerName},
        {"app", app},
    });
}

QByteArray EncodeStatusGet()
{
    return ToLine(QJsonObject{{"t", "status.get"}});
}

QByteArray EncodePing()
{
    return ToLine(QJsonObject{{"t", "ping"}});
}

QByteArray EncodePong()
{
    return ToLine(QJsonObject{{"t", "pong"}});
}

QByteArray EncodeNotificationDismiss(const QString &key)
{
    return ToLine(QJsonObject{{"t", "notif.dismiss"}, {"key", key}});
}

QString DisplayTitle(const Notification &notification)
{
    if (notification.appName.isEmpty()) {
        return notification.title;
    }
    if (notification.title.isEmpty() || notification.title == notification.appName) {
        return notification.appName;
    }
    return QString{"%1 · %2"}.arg(notification.appName, notification.title);
}

void IconCache::Apply(Notification &notification)
{
    const auto it = std::find_if(_icons.begin(), _icons.end(), [&](const auto &entry) {
        return entry.first == notification.package;
    });

    if (!notification.iconPng.isEmpty()) {
        if (it != _icons.end()) {
            it->second = notification.iconPng;
        }
        else {
            _icons.emplace_back(notification.package, notification.iconPng);
        }
        return;
    }
    if (it != _icons.end()) {
        notification.iconPng = it->second;
    }
}

void IconCache::Reset()
{
    _icons.clear();
}

} // namespace Core::Phone
