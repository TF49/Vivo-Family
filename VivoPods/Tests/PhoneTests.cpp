#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <span>
#include <vector>

#include <QtTest>
#include <QJsonDocument>
#include <QJsonObject>

#include "Source/Core/Phone.h"
#include "Source/Core/PhoneProtocol.h"
#include "Source/Gui/PhonePresentation.h"
#include "Source/Gui/WatchPresentation.h"

namespace {

using namespace std::chrono_literals;
using namespace Core::Phone;

std::vector<uint8_t> Bytes(const QByteArray &text)
{
    return {text.begin(), text.end()};
}

QJsonObject Json(const QByteArray &line)
{
    return QJsonDocument::fromJson(line).object();
}

constexpr auto kPhoneHello =
    R"({"t":"hello","v":1,"role":"phone","name":"vivo S19 Pro","model":"V2415A","app":"VivoPhone 1.0","features":["status","notify"]})"
    "\n";
constexpr auto kPhoneStatus =
    R"({"t":"status","battery":87,"charging":true,"signal":3,"network":"5G","carrier":"CMCC"})"
    "\n";

//
// A scripted companion app behind fake RFCOMM channels.
//

struct FakePhone {
    std::mutex mutex;
    std::condition_variable wake;
    std::deque<std::vector<uint8_t>> inbox;
    std::vector<QJsonObject> received;
    int connects{0};
    bool reachable{true};
    bool answerHello{true};
    bool answerPing{true};
    int version{1};
    bool linkUp{false};

    void Push(const QByteArray &bytes)
    {
        {
            std::lock_guard<std::mutex> lock{mutex};
            inbox.push_back(Bytes(bytes));
        }
        wake.notify_all();
    }

    void DropLink()
    {
        {
            std::lock_guard<std::mutex> lock{mutex};
            linkUp = false;
        }
        wake.notify_all();
    }

    int ReceivedOfType(const QString &type)
    {
        std::lock_guard<std::mutex> lock{mutex};
        return static_cast<int>(std::count_if(received.begin(), received.end(), [&](const auto &o) {
            return o.value("t").toString() == type;
        }));
    }

    int Connects()
    {
        std::lock_guard<std::mutex> lock{mutex};
        return connects;
    }
};

class FakeChannel final : public Core::Rfcomm::Channel
{
public:
    explicit FakeChannel(std::shared_ptr<FakePhone> phone) : _phone{std::move(phone)} {}

    bool Connect(uint64_t, const Core::Rfcomm::ServiceUuid &service) override
    {
        std::lock_guard<std::mutex> lock{_phone->mutex};
        ++_phone->connects;
        if (_closed || !_phone->reachable || service.data1 != kCompanionService.data1) {
            return false;
        }
        _phone->linkUp = true;
        _phone->inbox.clear();
        return true;
    }

    bool Send(std::span<const uint8_t> bytes) override
    {
        std::vector<QByteArray> replies;
        {
            std::lock_guard<std::mutex> lock{_phone->mutex};
            for (const auto &line : _decoder.Feed(bytes)) {
                const auto object = Json(line);
                _phone->received.push_back(object);
                const auto type = object.value("t").toString();
                if (type == "hello" && _phone->answerHello) {
                    auto hello = QByteArray{kPhoneHello};
                    hello.replace(R"("v":1)", QString{R"("v":%1)"}.arg(_phone->version).toUtf8());
                    replies.push_back(hello + kPhoneStatus);
                }
                else if (type == "ping" && _phone->answerPing) {
                    replies.push_back(R"({"t":"pong"})"
                                      "\n");
                }
            }
        }
        for (const auto &reply : replies) {
            _phone->Push(reply);
        }
        return true;
    }

    std::optional<std::vector<uint8_t>> Receive() override
    {
        std::unique_lock<std::mutex> lock{_phone->mutex};
        _phone->wake.wait_for(lock, 20ms, [this] {
            return _closed || !_phone->linkUp || !_phone->inbox.empty();
        });
        if (_closed || !_phone->linkUp) {
            return std::nullopt;
        }
        if (_phone->inbox.empty()) {
            return std::vector<uint8_t>{};
        }
        auto bytes = std::move(_phone->inbox.front());
        _phone->inbox.pop_front();
        return bytes;
    }

    void Close() override
    {
        {
            std::lock_guard<std::mutex> lock{_phone->mutex};
            _closed = true;
        }
        _phone->wake.notify_all();
    }

private:
    std::shared_ptr<FakePhone> _phone;
    LineDecoder _decoder;
    bool _closed{false};
};

SessionTimings FastTimings()
{
    return SessionTimings{
        .helloTimeout = 300ms,
        .pingInterval = 100ms,
        .silenceTimeout = 400ms,
        .firstRetryDelay = 20ms,
        .maxRetryDelay = 50ms,
    };
}

} // namespace

class PhoneTests : public QObject
{
    Q_OBJECT

private slots:
    void SplitsLinesAcrossReads();
    void DropsOverlongLinesAndResynchronizes();
    void ParsesHello();
    void ParsesStatusWithMissingFields();
    void ParsesNotifications();
    void IgnoresUnknownAndMalformedLines();
    void ParsesTheWatch();
    void ParsesTheWatchLeniently();
    void ParsesTheWatchAddress();
    void EncodesRequests();
    void TitlesNotifications();
    void CachesIconsPerPackage();
    void PresentsThePhoneStatusLine();
    void PresentsThePopupPhoneRow();
    void KnowsTheWatchOnlyThroughAConnectedPhone();
    void PresentsTheWatchRow();
    void AgesTheHeartRate();

    void SessionSaysHelloAndReportsStatus();
    void SessionIgnoresMessagesBeforeHello();
    void SessionAnswersPingsAndFillsInIcons();
    void SessionReportsTheWatch();
    void SessionDropsASilentPhone();
    void SessionRetriesAPhoneThatDoesNotAnswer();
    void SessionRefusesAnotherProtocolVersion();
    void SessionStopsWhenThePhoneIsUnbound();
    void SessionRetriesAtOnceWhenThePhoneLinkComesUp();
    void SessionIgnoresTheLinkItBroughtUpItself();
};

namespace {

// Stands in for Windows reporting the phone's Bluetooth link.
struct FakeLinkWatch {
    std::mutex mutex;
    std::function<void()> onLinkUp;
    uint64_t address{0};

    LinkWatch Factory()
    {
        return [this](uint64_t watched, std::function<void()> callback) -> std::shared_ptr<void> {
            std::lock_guard<std::mutex> lock{mutex};
            address = watched;
            onLinkUp = std::move(callback);
            return std::make_shared<int>(0);
        };
    }

    // The session sets the watch up after its first attempt.
    bool Ready(uint64_t expected)
    {
        std::lock_guard<std::mutex> lock{mutex};
        return onLinkUp != nullptr && address == expected;
    }

    void LinkUp()
    {
        std::function<void()> callback;
        {
            std::lock_guard<std::mutex> lock{mutex};
            callback = onLinkUp;
        }
        QVERIFY(callback != nullptr);
        callback();
    }
};

// Retries are far apart, so only a link-up report can bring a quick reconnect.
SessionTimings SlowRetryTimings(std::chrono::milliseconds cooldown)
{
    auto timings = FastTimings();
    timings.firstRetryDelay = 30s;
    timings.maxRetryDelay = 30s;
    timings.linkUpCooldown = cooldown;
    return timings;
}

} // namespace

void PhoneTests::SplitsLinesAcrossReads()
{
    LineDecoder decoder;
    QVERIFY(decoder.Feed(Bytes(R"({"t":"pi)")).empty());

    const auto lines = decoder.Feed(Bytes("ng\"}\n\n{\"t\":\"pong\"}\n{\"t\""));
    QCOMPARE(lines.size(), size_t{2});
    QCOMPARE(lines[0], QByteArray{R"({"t":"ping"})"});
    QCOMPARE(lines[1], QByteArray{R"({"t":"pong"})"});

    const auto rest = decoder.Feed(Bytes(":\"ping\"}\n"));
    QCOMPARE(rest.size(), size_t{1});
    QCOMPARE(rest[0], QByteArray{R"({"t":"ping"})"});
}

void PhoneTests::DropsOverlongLinesAndResynchronizes()
{
    LineDecoder decoder;
    const QByteArray huge(static_cast<qsizetype>(kMaxLineLength) + 10, 'x');

    QVERIFY(decoder.Feed(Bytes(huge.left(1000))).empty());
    QVERIFY(decoder.Feed(Bytes(huge.mid(1000))).empty());
    const auto lines = decoder.Feed(Bytes("tail-of-huge\n{\"t\":\"pong\"}\n"));
    QCOMPARE(lines.size(), size_t{1});
    QCOMPARE(lines[0], QByteArray{R"({"t":"pong"})"});
    QVERIFY(decoder.DroppedBytes() > kMaxLineLength);

    // A line one byte short of the limit (plus its newline) still goes through.
    LineDecoder exact;
    const QByteArray longest(static_cast<qsizetype>(kMaxLineLength) - 1, 'y');
    const auto kept = exact.Feed(Bytes(longest + "\n"));
    QCOMPARE(kept.size(), size_t{1});
    QCOMPARE(exact.DroppedBytes(), size_t{0});
}

void PhoneTests::ParsesHello()
{
    const auto message = ParseMessage(QByteArray{kPhoneHello}.trimmed());
    QVERIFY(message.has_value());
    const auto *hello = std::get_if<Hello>(&*message);
    QVERIFY(hello != nullptr);
    QCOMPARE(hello->version, 1);
    QCOMPARE(hello->role, QString{"phone"});
    QCOMPARE(hello->name, QString{"vivo S19 Pro"});
    QCOMPARE(hello->model, QString{"V2415A"});
    QCOMPARE(hello->features, (QStringList{"status", "notify"}));
}

void PhoneTests::ParsesStatusWithMissingFields()
{
    const auto full = ParseMessage(QByteArray{kPhoneStatus}.trimmed());
    QVERIFY(full.has_value());
    QCOMPARE(
        std::get<Status>(*full),
        (Status{.battery = 87, .charging = true, .signal = 3, .network = "5G", .carrier = "CMCC"}));

    // No SIM: nulls; out-of-range values are clamped.
    const auto sparse = ParseMessage(
        R"({"t":"status","battery":130,"charging":false,"signal":null,"network":null,"x":1})");
    QVERIFY(sparse.has_value());
    const auto status = std::get<Status>(*sparse);
    QCOMPARE(status.battery, std::optional{100});
    QVERIFY(!status.signal.has_value());
    QVERIFY(status.network.isEmpty());
}

void PhoneTests::ParsesNotifications()
{
    const QByteArray png{"\x89PNG\r\n\x1a\n-fake", 13};
    const auto line = QJsonDocument{QJsonObject{
                                        {"t", "notif.posted"},
                                        {"key", "0|com.tencent.mm|1|null|10123"},
                                        {"pkg", "com.tencent.mm"},
                                        {"appName", "WeChat"},
                                        {"title", "Zhang San"},
                                        {"text", "Dinner tonight?\nAt 7"},
                                        {"time", 1764583200000.0},
                                        {"alert", true},
                                        {"snapshot", false},
                                        {"icon", QString::fromLatin1(png.toBase64())},
                                    }}
                          .toJson(QJsonDocument::Compact);

    const auto message = ParseMessage(line);
    QVERIFY(message.has_value());
    const auto notification = std::get<Notification>(*message);
    QCOMPARE(notification.key, QString{"0|com.tencent.mm|1|null|10123"});
    QCOMPARE(notification.package, QString{"com.tencent.mm"});
    QCOMPARE(notification.text, QString{"Dinner tonight?\nAt 7"});
    QCOMPARE(notification.time, int64_t{1764583200000});
    QVERIFY(notification.alert);
    QVERIFY(!notification.snapshot);
    QCOMPARE(notification.iconPng, png);

    const auto removed = ParseMessage(R"({"t":"notif.removed","key":"k1"})");
    QVERIFY(removed.has_value());
    QCOMPARE(std::get<NotificationRemoved>(*removed).key, QString{"k1"});

    // A notification without a key cannot be updated or removed later.
    QVERIFY(!ParseMessage(R"({"t":"notif.posted","title":"x"})").has_value());
}

void PhoneTests::IgnoresUnknownAndMalformedLines()
{
    QVERIFY(!ParseMessage("not json").has_value());
    QVERIFY(!ParseMessage("[1,2]").has_value());
    QVERIFY(!ParseMessage(R"({"t":"lan.offer","port":1})").has_value());
    QVERIFY(!ParseMessage(R"({"no":"type"})").has_value());
    QVERIFY(ParseMessage(R"({"t":"ping","extra":[1]})").has_value());
}

void PhoneTests::ParsesTheWatch()
{
    const auto full = ParseMessage(
        R"({"t":"watch","name":"vivo WATCH GT2","connected":true,"battery":80,"hr":72,"hrTime":1764583200000})");
    QVERIFY(full.has_value());
    QCOMPARE(
        std::get<Watch>(*full), (Watch{
                                    .present = true,
                                    .name = "vivo WATCH GT2",
                                    .connected = true,
                                    .battery = 80,
                                    .heartRate = 72,
                                    .heartRateTime = int64_t{1764583200000},
                                }));

    // No watch chosen on the phone: a null name, the other fields left out.
    const auto none = ParseMessage(R"({"t":"watch","name":null})");
    QVERIFY(none.has_value());
    QCOMPARE(std::get<Watch>(*none), Watch{});
    QVERIFY(!std::get<Watch>(*none).present);

    // A missing name is no watch as well.
    const auto missing = ParseMessage(R"({"t":"watch","connected":true,"battery":50})");
    QVERIFY(missing.has_value());
    QCOMPARE(std::get<Watch>(*missing), Watch{});

    // A watch the phone is not connected to, with nothing read yet.
    const auto away = ParseMessage(
        R"({"t":"watch","name":"vivo WATCH GT2","connected":false,"battery":null,"hr":null,"hrTime":null})");
    QVERIFY(away.has_value());
    QCOMPARE(std::get<Watch>(*away), (Watch{.present = true, .name = "vivo WATCH GT2"}));
}

void PhoneTests::ParsesTheWatchLeniently()
{
    // Fields of the wrong type count as unknown; unknown fields are ignored.
    const auto odd = ParseMessage(
        R"({"t":"watch","name":"GT2","connected":"yes","battery":"80","hr":[72],"hrTime":"now","x":1})");
    QVERIFY(odd.has_value());
    QCOMPARE(std::get<Watch>(*odd), (Watch{.present = true, .name = "GT2"}));

    // Only the fields that are left out are unknown.
    const auto sparse = ParseMessage(R"({"t":"watch","name":"GT2","connected":true,"hr":64})");
    QVERIFY(sparse.has_value());
    const auto watch = std::get<Watch>(*sparse);
    QVERIFY(watch.connected);
    QVERIFY(!watch.battery.has_value());
    QCOMPARE(watch.heartRate, std::optional{64});
    QVERIFY(!watch.heartRateTime.has_value());

    // A name that is not a string is no watch; out-of-range batteries are clamped.
    QCOMPARE(std::get<Watch>(*ParseMessage(R"({"t":"watch","name":42})")), Watch{});
    QCOMPARE(
        std::get<Watch>(*ParseMessage(R"({"t":"watch","name":"GT2","battery":130})")).battery,
        std::optional{100});

    // Not an object: nothing.
    QVERIFY(!ParseMessage(R"(["watch"])").has_value());
    QVERIFY(!ParseMessage(R"("watch")").has_value());
}

void PhoneTests::ParsesTheWatchAddress()
{
    const auto address = [](const char *line) {
        const auto message = ParseMessage(line);
        return message.has_value() ? std::get<Watch>(*message).address : std::nullopt;
    };

    // As protocol.md 4.8 shows it.
    QCOMPARE(
        address(R"({"t":"watch","name":"vivo WATCH GT2","address":"A4:C1:38:12:34:56","connected":true})"),
        std::optional<uint64_t>{0xA4C138123456});
    const auto full = std::get<Watch>(*ParseMessage(
        R"({"t":"watch","name":"vivo WATCH GT2","address":"A4:C1:38:12:34:56","connected":true,"battery":80})"));
    QVERIFY(full.present);
    QVERIFY(full.connected);
    QCOMPARE(full.battery, std::optional{80});
    // Lower case is taken as well.
    QCOMPARE(
        address(R"({"t":"watch","name":"GT2","address":"a4:c1:38:12:34:5f"})"),
        std::optional<uint64_t>{0xA4C13812345F});

    // Left out: unknown, and the rest of the watch is unaffected.
    QVERIFY(!address(R"({"t":"watch","name":"GT2","connected":true})").has_value());
    QVERIFY(std::get<Watch>(*ParseMessage(R"({"t":"watch","name":"GT2","connected":true})")).connected);

    // Malformed: ignored, never a reason to drop the message.
    for (const auto *line : {
             R"({"t":"watch","name":"GT2","address":"A4:C1:38:12:34"})",
             R"({"t":"watch","name":"GT2","address":"A4:C1:38:12:34:56:78"})",
             R"({"t":"watch","name":"GT2","address":"A4-C1-38-12-34-56"})",
             R"({"t":"watch","name":"GT2","address":"A4C138123456"})",
             R"({"t":"watch","name":"GT2","address":"G4:C1:38:12:34:56"})",
             R"({"t":"watch","name":"GT2","address":"A4:C1:38:12:34:5"})",
             R"({"t":"watch","name":"GT2","address":" A4:C1:38:12:34:56"})",
             R"({"t":"watch","name":"GT2","address":"+4:C1:38:12:34:56"})",
             R"({"t":"watch","name":"GT2","address":"00:00:00:00:00:00"})",
             R"({"t":"watch","name":"GT2","address":""})",
             R"({"t":"watch","name":"GT2","address":null})",
             R"({"t":"watch","name":"GT2","address":42})",
         })
    {
        const auto message = ParseMessage(line);
        QVERIFY2(message.has_value(), line);
        QVERIFY2(std::get<Watch>(*message).present, line);
        QVERIFY2(!std::get<Watch>(*message).address.has_value(), line);
    }

    // No watch chosen: no address either.
    QVERIFY(!address(R"({"t":"watch","name":null,"address":"A4:C1:38:12:34:56"})").has_value());
}

void PhoneTests::EncodesRequests()
{
    const auto hello = EncodeHello("DESKTOP-1", "VivoPods 1.0");
    QVERIFY(hello.endsWith('\n'));
    QCOMPARE(hello.count('\n'), 1);
    const auto object = Json(hello);
    QCOMPARE(object.value("t").toString(), QString{"hello"});
    QCOMPARE(object.value("v").toInt(), kProtocolVersion);
    QCOMPARE(object.value("role").toString(), QString{"pc"});
    QCOMPARE(object.value("name").toString(), QString{"DESKTOP-1"});

    QCOMPARE(Json(EncodeStatusGet()).value("t").toString(), QString{"status.get"});
    QCOMPARE(Json(EncodePing()).value("t").toString(), QString{"ping"});
    QCOMPARE(Json(EncodePong()).value("t").toString(), QString{"pong"});
    const auto dismiss = Json(EncodeNotificationDismiss("a\nb"));
    QCOMPARE(dismiss.value("t").toString(), QString{"notif.dismiss"});
    QCOMPARE(dismiss.value("key").toString(), QString{"a\nb"});
    QCOMPARE(EncodeNotificationDismiss("a\nb").count('\n'), 1);
}

void PhoneTests::TitlesNotifications()
{
    QCOMPARE(DisplayTitle({.appName = "WeChat", .title = "Zhang San"}), QString{"WeChat · Zhang San"});
    QCOMPARE(DisplayTitle({.appName = "WeChat", .title = "WeChat"}), QString{"WeChat"});
    QCOMPARE(DisplayTitle({.appName = "WeChat"}), QString{"WeChat"});
    QCOMPARE(DisplayTitle({.title = "Zhang San"}), QString{"Zhang San"});
}

void PhoneTests::CachesIconsPerPackage()
{
    IconCache cache;
    Notification first{.package = "a", .iconPng = "A1"};
    cache.Apply(first);
    QCOMPARE(first.iconPng, QByteArray{"A1"});

    Notification later{.package = "a"};
    cache.Apply(later);
    QCOMPARE(later.iconPng, QByteArray{"A1"});

    Notification other{.package = "b"};
    cache.Apply(other);
    QVERIFY(other.iconPng.isEmpty());

    cache.Reset();
    Notification afterReset{.package = "a"};
    cache.Apply(afterReset);
    QVERIFY(afterReset.iconPng.isEmpty());
}

void PhoneTests::PresentsThePhoneStatusLine()
{
    using Gui::PhoneStatusLine;
    using Gui::PhoneView;

    QVERIFY(PhoneStatusLine({}).isEmpty());
    QCOMPARE(
        PhoneStatusLine({.bound = true, .name = "vivo S19 Pro"}),
        QString{"vivo S19 Pro · Not connected"});
    QCOMPARE(
        PhoneStatusLine({.bound = true, .connected = true, .name = "vivo S19 Pro"}),
        QString{"vivo S19 Pro · Connected"});
    QCOMPARE(
        PhoneStatusLine(
            {.bound = true,
             .connected = true,
             .name = "vivo S19 Pro",
             .status = Status{.battery = 87, .charging = true, .network = "5G"}}),
        QString{"vivo S19 Pro · 87% · Charging · 5G"});
    QCOMPARE(
        PhoneStatusLine({.bound = true, .connected = true, .status = Status{.battery = 5}}),
        QString{"Phone · 5%"});
}

void PhoneTests::PresentsThePopupPhoneRow()
{
    using Gui::PhoneView;
    using Gui::PresentPhoneRow;

    QVERIFY(!PresentPhoneRow({}).visible);

    const auto away = PresentPhoneRow({.bound = true, .name = "vivo S19 Pro"});
    QVERIFY(away.visible);
    QVERIFY(!away.connected);
    QCOMPARE(away.name, QString{"vivo S19 Pro"});
    QCOMPARE(away.detail, QString{"Not connected"});
    QVERIFY(!away.signal.has_value());
    QVERIFY(away.network.isEmpty());

    const auto fresh = PresentPhoneRow({.bound = true, .connected = true});
    QCOMPARE(fresh.name, QString{"Phone"});
    QCOMPARE(fresh.detail, QString{"Connected"});

    const auto full = PresentPhoneRow(
        {.bound = true,
         .connected = true,
         .name = "vivo S19 Pro",
         .status = Status{
             .battery = 87, .charging = true, .signal = 3, .network = "5G", .carrier = "CMCC"}});
    QVERIFY(full.connected);
    // The network sits with the signal bars; the battery is a ring of its own.
    QCOMPARE(full.detail, QString{"Connected · CMCC"});
    QCOMPARE(full.signal, std::optional{3});
    QCOMPARE(full.network, QString{"5G"});
}

void PhoneTests::KnowsTheWatchOnlyThroughAConnectedPhone()
{
    using Gui::MakeWatchView;
    using Gui::WatchView;

    const Watch watch{
        .present = true,
        .name = "vivo WATCH GT2",
        .connected = true,
        .battery = 80,
        .heartRate = 72,
        .heartRateTime = 1000,
    };
    QCOMPARE(
        MakeWatchView(true, watch), (WatchView{
                                        .present = true,
                                        .connected = true,
                                        .name = "vivo WATCH GT2",
                                        .battery = 80,
                                        .heartRate = 72,
                                        .heartRateTime = 1000,
                                    }));
    QCOMPARE(MakeWatchView(false, watch), WatchView{});
    QCOMPARE(MakeWatchView(true, Watch{}), WatchView{});

    // The battery counts while the phone is connected to the watch.
    QCOMPARE(Gui::WatchBattery(MakeWatchView(true, watch)), std::optional{80});
    auto away = watch;
    away.connected = false;
    QVERIFY(!Gui::WatchBattery(MakeWatchView(true, away)).has_value());
    QVERIFY(!Gui::WatchBattery({}).has_value());
}

void PhoneTests::PresentsTheWatchRow()
{
    using Gui::PresentWatchRow;
    using Gui::WatchView;

    constexpr int64_t now = 1764583200000;
    QVERIFY(!PresentWatchRow({}, now).visible);
    QCOMPARE(PresentWatchRow({}, now), Gui::WatchRowPresentation{});

    const auto full = PresentWatchRow(
        {.present = true,
         .connected = true,
         .name = "vivo WATCH GT2",
         .battery = 80,
         .heartRate = 72,
         .heartRateTime = now - 20'000},
        now);
    QVERIFY(full.visible);
    QVERIFY(full.connected);
    QCOMPARE(full.name, QString{"vivo WATCH GT2"});
    QCOMPARE(full.detail, QString{"Via phone · 80%"});
    QCOMPARE(full.heartRate, QString{"♥ 72 · Just now"});

    const auto noBattery =
        PresentWatchRow({.present = true, .connected = true, .name = "vivo WATCH GT2"}, now);
    QCOMPARE(noBattery.detail, QString{"Via phone"});
    QVERIFY(noBattery.heartRate.isEmpty());

    // Away from the phone: no battery, and a name all the same.
    const auto away = PresentWatchRow({.present = true, .battery = 80}, now);
    QVERIFY(away.visible);
    QVERIFY(!away.connected);
    QCOMPARE(away.name, QString{"Watch"});
    QCOMPARE(away.detail, QString{"Not connected"});
}

void PhoneTests::AgesTheHeartRate()
{
    using Gui::PresentWatchRow;
    using Gui::WatchView;

    constexpr int64_t now = 1764583200000;
    const auto heartRate = [&](std::optional<int> bpm, std::optional<int64_t> ageMs) {
        WatchView view{.present = true, .connected = true, .name = "GT2", .heartRate = bpm};
        if (ageMs.has_value()) {
            view.heartRateTime = now - *ageMs;
        }
        return PresentWatchRow(view, now).heartRate;
    };

    QCOMPARE(heartRate(72, 0), QString{"♥ 72 · Just now"});
    QCOMPARE(heartRate(72, 59'999), QString{"♥ 72 · Just now"});
    QCOMPARE(heartRate(72, 60'000), QString{"♥ 72 · 1 min ago"});
    QCOMPARE(heartRate(68, 3 * 60'000 + 30'000), QString{"♥ 68 · 3 min ago"});
    QCOMPARE(heartRate(68, 10 * 60'000), QString{"♥ 68 · 10 min ago"});
    // Older than 10 minutes, or with no time or no reading: nothing.
    QVERIFY(heartRate(68, 10 * 60'000 + 1).isEmpty());
    QVERIFY(heartRate(68, std::nullopt).isEmpty());
    QVERIFY(heartRate(std::nullopt, 0).isEmpty());
    // The phone's clock a little ahead of this one's.
    QCOMPARE(heartRate(70, -5'000), QString{"♥ 70 · Just now"});
    QVERIFY(heartRate(70, -60 * 60'000).isEmpty());
}

void PhoneTests::SessionSaysHelloAndReportsStatus()
{
    auto phone = std::make_shared<FakePhone>();
    Manager manager{
        nullptr, [phone] { return std::make_unique<FakeChannel>(phone); }, FastTimings(),
        "DESKTOP-1"};

    QString connectedName;
    std::optional<Status> status;
    connect(&manager, &Manager::Connected, &manager, [&](const QString &name) { connectedName = name; });
    connect(&manager, &Manager::StatusUpdated, &manager, [&](const Status &value) { status = value; });

    manager.SetPhone(1, "fallback");
    QTRY_COMPARE(connectedName, QString{"vivo S19 Pro"});
    QTRY_VERIFY(status.has_value());
    QCOMPARE(status->battery, std::optional{87});
    QCOMPARE(status->network, QString{"5G"});
    QCOMPARE(phone->ReceivedOfType("hello"), 1);

    manager.RequestStatus();
    QTRY_COMPARE(phone->ReceivedOfType("status.get"), 1);
}

void PhoneTests::SessionIgnoresMessagesBeforeHello()
{
    auto phone = std::make_shared<FakePhone>();
    phone->answerHello = false;
    Manager manager{nullptr, [phone] { return std::make_unique<FakeChannel>(phone); }, FastTimings()};

    int statuses = 0, connects = 0;
    connect(&manager, &Manager::StatusUpdated, &manager, [&] { ++statuses; });
    connect(&manager, &Manager::Connected, &manager, [&] { ++connects; });

    manager.SetPhone(1);
    QTRY_VERIFY(phone->ReceivedOfType("hello") >= 1);
    phone->Push(kPhoneStatus);
    QTest::qWait(100);
    QCOMPARE(statuses, 0);

    phone->Push(QByteArray{kPhoneHello} + kPhoneStatus);
    QTRY_COMPARE(connects, 1);
    QTRY_COMPARE(statuses, 1);
}

void PhoneTests::SessionAnswersPingsAndFillsInIcons()
{
    auto phone = std::make_shared<FakePhone>();
    Manager manager{nullptr, [phone] { return std::make_unique<FakeChannel>(phone); }, FastTimings()};

    QList<Notification> posted;
    QStringList removed;
    bool connected = false;
    connect(&manager, &Manager::Connected, &manager, [&] { connected = true; });
    connect(&manager, &Manager::NotificationPosted, &manager, [&](const Notification &n) {
        posted.append(n);
    });
    connect(&manager, &Manager::NotificationRemoved, &manager, [&](const QString &key) {
        removed.append(key);
    });

    manager.SetPhone(1);
    QTRY_VERIFY(connected);

    const auto icon = QString::fromLatin1(QByteArray{"PNGDATA"}.toBase64());
    phone->Push(QString{R"({"t":"notif.posted","key":"k1","pkg":"p","title":"a","alert":true,"icon":"%1"})"
                        "\n"
                        R"({"t":"notif.posted","key":"k2","pkg":"p","title":"b","alert":true})"
                        "\n"
                        R"({"t":"notif.removed","key":"k1"})"
                        "\n"
                        R"({"t":"ping"})"
                        "\n"}
                    .arg(icon)
                    .toUtf8());

    QTRY_COMPARE(posted.size(), 2);
    QCOMPARE(posted[1].iconPng, QByteArray{"PNGDATA"});
    QTRY_COMPARE(removed, QStringList{"k1"});
    QTRY_VERIFY(phone->ReceivedOfType("pong") >= 1);
    // The computer keeps the link alive by itself as well.
    QTRY_VERIFY(phone->ReceivedOfType("ping") >= 1);
}

void PhoneTests::SessionReportsTheWatch()
{
    auto phone = std::make_shared<FakePhone>();
    Manager manager{
        nullptr, [phone] { return std::make_unique<FakeChannel>(phone); }, FastTimings()};

    std::vector<Watch> watches;
    int connects = 0;
    connect(&manager, &Manager::Connected, &manager, [&] { ++connects; });
    connect(&manager, &Manager::WatchUpdated, &manager, [&](const Watch &watch) {
        watches.push_back(watch);
    });

    manager.SetPhone(1);
    QTRY_COMPARE(connects, 1);
    phone->Push(
        R"({"t":"watch","name":"vivo WATCH GT2","connected":true,"battery":80,"hr":72,"hrTime":1764583200000})"
        "\n"
        R"({"t":"watch","name":null})"
        "\n");
    QTRY_COMPARE(watches.size(), size_t{2});
    QCOMPARE(watches[0].name, QString{"vivo WATCH GT2"});
    QCOMPARE(watches[0].battery, std::optional{80});
    QVERIFY(!watches[1].present);
}

void PhoneTests::SessionDropsASilentPhone()
{
    auto phone = std::make_shared<FakePhone>();
    phone->answerPing = false;
    Manager manager{nullptr, [phone] { return std::make_unique<FakeChannel>(phone); }, FastTimings()};

    int connects = 0, disconnects = 0;
    connect(&manager, &Manager::Connected, &manager, [&] { ++connects; });
    connect(&manager, &Manager::Disconnected, &manager, [&] { ++disconnects; });

    manager.SetPhone(1);
    QTRY_COMPARE(connects, 1);
    // Pings go unanswered; after the silence timeout the link is dropped and built again.
    QTRY_VERIFY_WITH_TIMEOUT(disconnects >= 1, 3000);
    QTRY_VERIFY(connects >= 2);
    QVERIFY(phone->ReceivedOfType("ping") >= 2);
}

void PhoneTests::SessionRetriesAPhoneThatDoesNotAnswer()
{
    auto phone = std::make_shared<FakePhone>();
    phone->reachable = false;
    Manager manager{nullptr, [phone] { return std::make_unique<FakeChannel>(phone); }, FastTimings()};

    int connects = 0, disconnects = 0;
    connect(&manager, &Manager::Connected, &manager, [&] { ++connects; });
    connect(&manager, &Manager::Disconnected, &manager, [&] { ++disconnects; });

    manager.SetPhone(1);
    QTRY_VERIFY(phone->Connects() >= 3);
    QCOMPARE(connects, 0);
    QCOMPARE(disconnects, 0);

    // Once the app is running on the phone the next attempt gets through.
    {
        std::lock_guard<std::mutex> lock{phone->mutex};
        phone->reachable = true;
    }
    QTRY_COMPARE(connects, 1);
}

void PhoneTests::SessionRefusesAnotherProtocolVersion()
{
    auto phone = std::make_shared<FakePhone>();
    phone->version = 2;
    Manager manager{nullptr, [phone] { return std::make_unique<FakeChannel>(phone); }, FastTimings()};

    int connects = 0, statuses = 0;
    connect(&manager, &Manager::Connected, &manager, [&] { ++connects; });
    connect(&manager, &Manager::StatusUpdated, &manager, [&] { ++statuses; });

    manager.SetPhone(1);
    QTRY_VERIFY(phone->Connects() >= 2);
    QCOMPARE(connects, 0);
    QCOMPARE(statuses, 0);
}

void PhoneTests::SessionStopsWhenThePhoneIsUnbound()
{
    auto phone = std::make_shared<FakePhone>();
    Manager manager{nullptr, [phone] { return std::make_unique<FakeChannel>(phone); }, FastTimings()};

    int connects = 0, disconnects = 0;
    connect(&manager, &Manager::Connected, &manager, [&] { ++connects; });
    connect(&manager, &Manager::Disconnected, &manager, [&] { ++disconnects; });

    manager.SetPhone(1);
    QTRY_COMPARE(connects, 1);

    manager.SetPhone(0);
    QTRY_COMPARE(disconnects, 1);
    const auto attempts = phone->Connects();
    QTest::qWait(150);
    QCOMPARE(phone->Connects(), attempts);

    // A dropped link while bound reconnects.
    manager.SetPhone(1);
    QTRY_COMPARE(connects, 2);
    phone->DropLink();
    QTRY_COMPARE(disconnects, 2);
    QTRY_COMPARE(connects, 3);
}

void PhoneTests::SessionRetriesAtOnceWhenThePhoneLinkComesUp()
{
    auto phone = std::make_shared<FakePhone>();
    phone->reachable = false;
    FakeLinkWatch watch;
    Manager manager{
        nullptr, [phone] { return std::make_unique<FakeChannel>(phone); }, SlowRetryTimings(50ms),
        "DESKTOP-1", watch.Factory()};

    int connects = 0;
    connect(&manager, &Manager::Connected, &manager, [&] { ++connects; });

    manager.SetPhone(42);
    QTRY_COMPARE(phone->Connects(), 1);
    QTRY_VERIFY(watch.Ready(42));

    // The phone's Bluetooth is turned on: no need to wait out the 30 s backoff.
    QTest::qWait(100);
    {
        std::lock_guard<std::mutex> lock{phone->mutex};
        phone->reachable = true;
    }
    watch.LinkUp();
    QTRY_COMPARE(connects, 1);
    QCOMPARE(phone->Connects(), 2);

    // While connected, link reports change nothing.
    watch.LinkUp();
    QTest::qWait(100);
    QCOMPARE(phone->Connects(), 2);
}

void PhoneTests::SessionIgnoresTheLinkItBroughtUpItself()
{
    auto phone = std::make_shared<FakePhone>();
    phone->reachable = false;
    FakeLinkWatch watch;
    Manager manager{
        nullptr, [phone] { return std::make_unique<FakeChannel>(phone); }, SlowRetryTimings(10s),
        "DESKTOP-1", watch.Factory()};

    manager.SetPhone(42);
    QTRY_COMPARE(phone->Connects(), 1);
    QTRY_VERIFY(watch.Ready(42));

    // Right after an attempt the link coming up is our own page of the phone, not the phone
    // coming back; retrying on it would page the phone over and over.
    watch.LinkUp();
    QTest::qWait(200);
    QCOMPARE(phone->Connects(), 1);
}

QTEST_GUILESS_MAIN(PhoneTests)

#include "PhoneTests.moc"
