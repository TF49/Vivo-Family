#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

#include <QtTest>
#include <QDateTime>
#include <QElapsedTimer>

#include "Source/Core/Watch.h"
#include "Source/Core/WatchProtocol.h"
#include "Source/Gui/WatchPresentation.h"

namespace {

using namespace std::chrono_literals;
using namespace Core::Watch;

constexpr uint64_t kAddress = 0xA4C138123456;

std::vector<uint8_t> Bytes(std::initializer_list<uint8_t> bytes)
{
    return bytes;
}

//
// A watch behind a fake Bluetooth LE link and advertisement scan.
//

struct FakeWatch {
    std::mutex mutex;
    bool reachable{true};
    int opens{0};
    int closes{0};
    bool held{false};
    Link::Handlers handlers;

    int scans{0};
    bool scanning{false};
    uint64_t scannedAddress{0};
    std::function<void()> onSeen;
    std::function<void()> onStopped;

    // The watch advertises once; nothing happens unless it is being looked for.
    void Advertise()
    {
        std::function<void()> seen;
        {
            std::lock_guard<std::mutex> lock{mutex};
            if (scanning) {
                seen = onSeen;
            }
        }
        if (seen) {
            seen();
        }
    }

    Link::Handlers Handlers()
    {
        std::lock_guard<std::mutex> lock{mutex};
        return handlers;
    }

    template <class T>
    T Get(T FakeWatch::*member)
    {
        std::lock_guard<std::mutex> lock{mutex};
        return this->*member;
    }
};

class FakeLink final : public Link
{
public:
    explicit FakeLink(std::shared_ptr<FakeWatch> watch) : _watch{std::move(watch)} {}

    bool Open(uint64_t address, Handlers handlers, std::stop_token) override
    {
        {
            std::lock_guard<std::mutex> lock{_watch->mutex};
            ++_watch->opens;
            if (!_watch->reachable || address != kAddress) {
                return false;
            }
            _watch->held = true;
            _watch->handlers = handlers;
        }
        // Read right away, like the battery level.
        handlers.battery(80);
        return true;
    }

    QString Name() const override
    {
        return "vivo WATCH GT2";
    }

    void Close() override
    {
        std::lock_guard<std::mutex> lock{_watch->mutex};
        ++_watch->closes;
        _watch->held = false;
        _watch->handlers = {};
    }

private:
    std::shared_ptr<FakeWatch> _watch;
};

LinkFactory FakeLinks(const std::shared_ptr<FakeWatch> &watch)
{
    return [watch] { return std::make_unique<FakeLink>(watch); };
}

AdvertisementWatch FakeScans(const std::shared_ptr<FakeWatch> &watch)
{
    return [watch](
               uint64_t address, std::function<void()> onSeen,
               std::function<void()> onStopped) -> std::shared_ptr<void> {
        std::lock_guard<std::mutex> lock{watch->mutex};
        ++watch->scans;
        watch->scanning = true;
        watch->scannedAddress = address;
        watch->onSeen = std::move(onSeen);
        watch->onStopped = std::move(onStopped);
        return std::shared_ptr<void>{reinterpret_cast<void *>(1), [watch](void *) {
                                         std::lock_guard<std::mutex> lock{watch->mutex};
                                         watch->scanning = false;
                                         watch->onSeen = {};
                                         watch->onStopped = {};
                                     }};
    };
}

Timings FastTimings()
{
    return {.firstRetryDelay = 200ms, .maxRetryDelay = 800ms};
}

} // namespace

class WatchTests : public QObject
{
    Q_OBJECT

private slots:
    void ParsesAndFormatsAddresses();
    void ParsesBatteryLevels();
    void ParsesHeartRateMeasurements();
    void PicksTheOnlyPairedWatch();
    void LetsThePhoneComeFirst();
    void BacksOffUpToAMinute();
    void MergesThePhoneAndTheDirectConnection();
    void PresentsTheSourceOfTheWatch();

    void ConnectsWhenTheWatchAdvertises();
    void NeverConnectsWhileThePhoneIsConnected();
    void LetsGoOfTheWatchWhenThePhoneReportsIt();
    void LooksAgainAfterAFailureWithBackoff();
    void ForgetsTheWatch();
};

void WatchTests::ParsesAndFormatsAddresses()
{
    QCOMPARE(ParseAddress("A4:C1:38:12:34:56"), std::optional<uint64_t>{kAddress});
    QCOMPARE(ParseAddress("a4:c1:38:12:34:56"), std::optional<uint64_t>{kAddress});
    QCOMPARE(ParseAddress("FF:FF:FF:FF:FF:FF"), std::optional<uint64_t>{0xFFFFFFFFFFFF});
    QCOMPARE(FormatAddress(kAddress), QString{"A4:C1:38:12:34:56"});
    QCOMPARE(FormatAddress(0x0000000A0B0C), QString{"00:00:00:0A:0B:0C"});
    // Round trip.
    for (const uint64_t address : {kAddress, uint64_t{1}, uint64_t{0xFFFFFFFFFFFF}}) {
        QCOMPARE(ParseAddress(FormatAddress(address)), std::optional{address});
    }

    for (const auto *text :
         {"", "A4:C1:38:12:34", "A4:C1:38:12:34:56:78", "A4C138123456", "A4-C1-38-12-34-56",
          "A4:C1:38:12:34:5", "A4:C1:38:12:34:567", "Z4:C1:38:12:34:56", " 4:C1:38:12:34:56",
          "-4:C1:38:12:34:56", "00:00:00:00:00:00", "A4:C1:38:12:34:56:"})
    {
        QVERIFY2(!ParseAddress(text).has_value(), text);
    }
}

void WatchTests::ParsesBatteryLevels()
{
    QCOMPARE(ParseBatteryLevel(Bytes({80})), std::optional{80});
    QCOMPARE(ParseBatteryLevel(Bytes({0})), std::optional{0});
    QCOMPARE(ParseBatteryLevel(Bytes({100, 1})), std::optional{100});
    QCOMPARE(ParseBatteryLevel(Bytes({0xFF})), std::optional{100});
    QVERIFY(!ParseBatteryLevel({}).has_value());
}

void WatchTests::ParsesHeartRateMeasurements()
{
    // Flags bit 0 clear: a uint8 rate, whatever follows (energy, RR intervals).
    QCOMPARE(ParseHeartRateMeasurement(Bytes({0x00, 72})), std::optional{72});
    QCOMPARE(ParseHeartRateMeasurement(Bytes({0x16, 64, 0x10, 0x03})), std::optional{64});
    // Set: a little-endian uint16 rate.
    QCOMPARE(ParseHeartRateMeasurement(Bytes({0x01, 0x48, 0x00})), std::optional{72});
    QCOMPARE(ParseHeartRateMeasurement(Bytes({0x01, 0x2C, 0x01})), std::optional{300});
    // No reading (not worn), or too short.
    QVERIFY(!ParseHeartRateMeasurement(Bytes({0x00, 0})).has_value());
    QVERIFY(!ParseHeartRateMeasurement(Bytes({0x01, 0, 0})).has_value());
    QVERIFY(!ParseHeartRateMeasurement(Bytes({0x00})).has_value());
    QVERIFY(!ParseHeartRateMeasurement(Bytes({0x01, 0x48})).has_value());
    QVERIFY(!ParseHeartRateMeasurement({}).has_value());
}

void WatchTests::PicksTheOnlyPairedWatch()
{
    const PairedDevice gt2{.address = kAddress, .name = "vivo WATCH GT2"};
    const PairedDevice band{.address = 2, .name = "Mi Smart Band"};
    const PairedDevice other{.address = 3, .name = "Galaxy Watch6"};

    QCOMPARE(PickPairedWatch({gt2}), std::optional{gt2});
    QCOMPARE(PickPairedWatch({band, gt2}), std::optional{gt2});
    // The name is matched in any case.
    QCOMPARE(PickPairedWatch({band, other}), std::optional{other});
    QVERIFY(LooksLikeWatch("my watch"));
    QVERIFY(!LooksLikeWatch("TWS 5e"));
    // None, or more than one: no guess.
    QVERIFY(!PickPairedWatch({}).has_value());
    QVERIFY(!PickPairedWatch({band}).has_value());
    QVERIFY(!PickPairedWatch({gt2, other}).has_value());
    QVERIFY(!PickPairedWatch({{.address = 0, .name = "vivo WATCH GT2"}}).has_value());
}

void WatchTests::LetsThePhoneComeFirst()
{
    struct Case {
        PolicyInput input;
        bool mayConnect;
        bool mustRelease;
    };
    const Case cases[] = {
        // No phone: connect to the known watch.
        {{.phoneLinkUp = false, .phoneReportsWatch = false, .addressKnown = true}, true, false},
        // Nothing to connect to.
        {{.phoneLinkUp = false, .phoneReportsWatch = false, .addressKnown = false}, false, true},
        {{.phoneLinkUp = true, .phoneReportsWatch = true, .addressKnown = false}, false, true},
        // The phone is connected: never connect; keep a connection until it reports a watch.
        {{.phoneLinkUp = true, .phoneReportsWatch = false, .addressKnown = true}, false, false},
        {{.phoneLinkUp = true, .phoneReportsWatch = true, .addressKnown = true}, false, true},
        // A report without a link is stale.
        {{.phoneLinkUp = false, .phoneReportsWatch = true, .addressKnown = true}, true, false},
    };
    for (const auto &c : cases) {
        const auto what = QString{"link %1, reports %2, address %3"}
                              .arg(c.input.phoneLinkUp)
                              .arg(c.input.phoneReportsWatch)
                              .arg(c.input.addressKnown);
        QVERIFY2(Policy::MayConnect(c.input) == c.mayConnect, qPrintable(what));
        QVERIFY2(Policy::MustRelease(c.input) == c.mustRelease, qPrintable(what));
        // Never told to connect and to let go at once.
        QVERIFY(!(Policy::MayConnect(c.input) && Policy::MustRelease(c.input)));
    }
}

void WatchTests::BacksOffUpToAMinute()
{
    Backoff backoff;
    QCOMPARE(backoff.Fail(), std::chrono::milliseconds{5s});
    QCOMPARE(backoff.Fail(), std::chrono::milliseconds{10s});
    QCOMPARE(backoff.Fail(), std::chrono::milliseconds{20s});
    QCOMPARE(backoff.Fail(), std::chrono::milliseconds{40s});
    QCOMPARE(backoff.Fail(), std::chrono::milliseconds{60s});
    QCOMPARE(backoff.Fail(), std::chrono::milliseconds{60s});
    backoff.Reset();
    QCOMPARE(backoff.Fail(), std::chrono::milliseconds{5s});
}

void WatchTests::MergesThePhoneAndTheDirectConnection()
{
    using Gui::MergeWatchView;
    using Gui::WatchSource;
    using Gui::WatchView;

    const Core::Phone::Watch phoneWatch{
        .present = true,
        .name = "vivo WATCH GT2",
        .address = kAddress,
        .connected = true,
        .battery = 70,
        .heartRate = 60,
        .heartRateTime = 1000,
    };
    const DirectState direct{
        .known = true,
        .connected = true,
        .name = "GT2 direct",
        .battery = 80,
        .heartRate = 72,
        .heartRateTime = 2000,
    };
    const DirectState knownOnly{.known = true, .name = "vivo WATCH GT2"};

    // The phone wins while it is connected and reports the watch.
    const auto viaPhone = MergeWatchView(true, phoneWatch, direct);
    QCOMPARE(viaPhone.source, WatchSource::Phone);
    QCOMPARE(viaPhone.battery, std::optional{70});
    QCOMPARE(viaPhone, Gui::MakeWatchView(true, phoneWatch));
    // Also when the phone is not connected to the watch itself.
    auto phoneAway = phoneWatch;
    phoneAway.connected = false;
    QCOMPARE(MergeWatchView(true, phoneAway, knownOnly).source, WatchSource::Phone);
    QVERIFY(!MergeWatchView(true, phoneAway, knownOnly).connected);

    // Otherwise this computer's own connection.
    const auto directView = MergeWatchView(false, phoneWatch, direct);
    QCOMPARE(
        directView, (WatchView{
                        .present = true,
                        .connected = true,
                        .name = "GT2 direct",
                        .battery = 80,
                        .heartRate = 72,
                        .heartRateTime = 2000,
                        .source = WatchSource::Direct,
                    }));
    // A connected phone that reports no watch does not hide it.
    QCOMPARE(MergeWatchView(true, Core::Phone::Watch{}, direct), directView);

    // Neither connected: the known watch, not connected, without readings.
    const auto idle = MergeWatchView(false, {}, knownOnly);
    QCOMPARE(
        idle,
        (WatchView{.present = true, .name = "vivo WATCH GT2", .source = WatchSource::Direct}));
    QVERIFY(!Gui::WatchBattery(idle).has_value());

    // Nothing known at all: no watch.
    QCOMPARE(MergeWatchView(false, {}, {}), WatchView{});
    QCOMPARE(MergeWatchView(false, phoneWatch, {}), WatchView{});
    QCOMPARE(MergeWatchView(true, {}, {}), WatchView{});
}

void WatchTests::PresentsTheSourceOfTheWatch()
{
    using Gui::PresentWatchRow;
    using Gui::WatchSource;
    using Gui::WatchView;

    constexpr int64_t now = 1764583200000;
    WatchView view{
        .present = true,
        .connected = true,
        .name = "vivo WATCH GT2",
        .battery = 80,
        .heartRate = 72,
        .heartRateTime = now - 90'000,
    };

    QCOMPARE(PresentWatchRow(view, now).detail, QString{"Via phone · 80%"});
    view.source = WatchSource::Direct;
    const auto direct = PresentWatchRow(view, now);
    QCOMPARE(direct.detail, QString{"Direct · 80%"});
    QVERIFY(direct.connected);
    // The heart rate shows whichever way it came.
    QCOMPARE(direct.heartRate, QString{"♥ 72 · 1 min ago"});

    view.battery.reset();
    QCOMPARE(PresentWatchRow(view, now).detail, QString{"Direct"});

    // Not connected reads the same for both.
    view.connected = false;
    QCOMPARE(PresentWatchRow(view, now).detail, QString{"Not connected"});
    view.source = WatchSource::Phone;
    QCOMPARE(PresentWatchRow(view, now).detail, QString{"Not connected"});
}

void WatchTests::ConnectsWhenTheWatchAdvertises()
{
    auto watch = std::make_shared<FakeWatch>();
    Manager manager{nullptr, FakeLinks(watch), FakeScans(watch), FastTimings()};
    std::vector<DirectState> states;
    connect(&manager, &Manager::DirectUpdated, &manager, [&](const DirectState &state) {
        states.push_back(state);
    });

    // Nothing to look for yet.
    QTest::qWait(50);
    QCOMPARE(watch->Get(&FakeWatch::scans), 0);

    manager.SetWatch(kAddress, "GT2");
    QTRY_VERIFY(!states.empty());
    QCOMPARE(states.back(), (DirectState{.known = true, .name = "GT2"}));
    QTRY_VERIFY(watch->Get(&FakeWatch::scanning));
    QCOMPARE(watch->Get(&FakeWatch::scannedAddress), kAddress);

    watch->Advertise();
    QTRY_VERIFY(!states.empty() && states.back().connected);
    // The watch's own name, and the battery read on connecting.
    QCOMPARE(states.back().name, QString{"vivo WATCH GT2"});
    QCOMPARE(states.back().battery, std::optional{80});
    // No scan while connected.
    QVERIFY(!watch->Get(&FakeWatch::scanning));

    const auto before = QDateTime::currentMSecsSinceEpoch();
    watch->Handlers().heartRate(72);
    QTRY_COMPARE(states.back().heartRate, std::optional{72});
    QVERIFY(states.back().heartRateTime.has_value() && *states.back().heartRateTime >= before);
    watch->Handlers().battery(79);
    QTRY_COMPARE(states.back().battery, std::optional{79});

    // The watch goes away: everything is dropped and it is looked for again.
    watch->Handlers().lost();
    QTRY_VERIFY(!states.back().connected);
    QCOMPARE(states.back(), (DirectState{.known = true, .name = "vivo WATCH GT2"}));
    QTRY_COMPARE(watch->Get(&FakeWatch::closes), 1);
    QTRY_VERIFY(watch->Get(&FakeWatch::scanning));
    QCOMPARE(manager.State(), states.back());

    // And connected again when it comes back.
    watch->Advertise();
    QTRY_VERIFY(states.back().connected);
    QCOMPARE(watch->Get(&FakeWatch::opens), 2);
}

void WatchTests::NeverConnectsWhileThePhoneIsConnected()
{
    auto watch = std::make_shared<FakeWatch>();
    Manager manager{nullptr, FakeLinks(watch), FakeScans(watch), FastTimings()};

    manager.SetPhoneLink(true, false);
    manager.SetWatch(kAddress);
    QTest::qWait(100);
    // Not even looked for.
    QCOMPARE(watch->Get(&FakeWatch::scans), 0);
    watch->Advertise();
    QTest::qWait(50);
    QCOMPARE(watch->Get(&FakeWatch::opens), 0);

    // The phone goes: look for the watch.
    manager.SetPhoneLink(false, false);
    QTRY_VERIFY(watch->Get(&FakeWatch::scanning));
    // Back before the watch shows up: stop looking.
    manager.SetPhoneLink(true, true);
    QTRY_VERIFY(!watch->Get(&FakeWatch::scanning));
    watch->Advertise();
    QTest::qWait(50);
    QCOMPARE(watch->Get(&FakeWatch::opens), 0);
}

void WatchTests::LetsGoOfTheWatchWhenThePhoneReportsIt()
{
    auto watch = std::make_shared<FakeWatch>();
    Manager manager{nullptr, FakeLinks(watch), FakeScans(watch), FastTimings()};
    manager.SetWatch(kAddress);
    QTRY_VERIFY(watch->Get(&FakeWatch::scanning));
    watch->Advertise();
    QTRY_VERIFY(manager.State().connected);

    // The phone connects: the connection is kept until the phone says it has a watch.
    manager.SetPhoneLink(true, false);
    QTest::qWait(100);
    QVERIFY(manager.State().connected);
    QCOMPARE(watch->Get(&FakeWatch::closes), 0);

    // It does: let go at once, and do not look for the watch while the phone is there.
    const auto released = watch->Handlers();
    manager.SetPhoneLink(true, true);
    QTRY_COMPARE(watch->Get(&FakeWatch::closes), 1);
    QVERIFY(!watch->Get(&FakeWatch::held));
    QTRY_VERIFY(!manager.State().connected);
    QVERIFY(!manager.State().battery.has_value());
    QTest::qWait(100);
    QVERIFY(!watch->Get(&FakeWatch::scanning));

    // A late notification of that connection changes nothing.
    released.battery(5);
    released.heartRate(90);
    QTest::qWait(50);
    QVERIFY(!manager.State().battery.has_value());
    QVERIFY(!manager.State().heartRate.has_value());

    // The phone goes away: look for the watch again.
    manager.SetPhoneLink(false, false);
    QTRY_VERIFY(watch->Get(&FakeWatch::scanning));
}

void WatchTests::LooksAgainAfterAFailureWithBackoff()
{
    auto watch = std::make_shared<FakeWatch>();
    watch->reachable = false;
    Manager manager{nullptr, FakeLinks(watch), FakeScans(watch), FastTimings()};
    manager.SetWatch(kAddress);
    QTRY_VERIFY(watch->Get(&FakeWatch::scanning));

    watch->Advertise();
    QTRY_COMPARE(watch->Get(&FakeWatch::opens), 1);
    QTRY_COMPARE(watch->Get(&FakeWatch::closes), 1);
    QVERIFY(!manager.State().connected);

    // Waits (200 ms here) before looking again.
    QElapsedTimer timer;
    timer.start();
    QTRY_VERIFY(watch->Get(&FakeWatch::scanning));
    QVERIFY(timer.elapsed() >= 150);

    // The next failure waits longer.
    watch->Advertise();
    QTRY_COMPARE(watch->Get(&FakeWatch::opens), 2);
    timer.restart();
    QTRY_VERIFY(watch->Get(&FakeWatch::scanning));
    QVERIFY(timer.elapsed() >= 350);

    // A scan that ends by itself (Bluetooth turned off) is started again later.
    const int scans = watch->Get(&FakeWatch::scans);
    std::function<void()> stopped;
    {
        std::lock_guard<std::mutex> lock{watch->mutex};
        stopped = watch->onStopped;
    }
    stopped();
    QTRY_VERIFY_WITH_TIMEOUT(watch->Get(&FakeWatch::scans) > scans, 3000);

    // Success after all.
    {
        std::lock_guard<std::mutex> lock{watch->mutex};
        watch->reachable = true;
    }
    QTRY_VERIFY(watch->Get(&FakeWatch::scanning));
    watch->Advertise();
    QTRY_VERIFY(manager.State().connected);
}

void WatchTests::ForgetsTheWatch()
{
    auto watch = std::make_shared<FakeWatch>();
    Manager manager{nullptr, FakeLinks(watch), FakeScans(watch), FastTimings()};
    std::vector<DirectState> states;
    connect(&manager, &Manager::DirectUpdated, &manager, [&](const DirectState &state) {
        states.push_back(state);
    });

    manager.SetWatch(kAddress, "GT2");
    QTRY_VERIFY(watch->Get(&FakeWatch::scanning));
    watch->Advertise();
    QTRY_VERIFY(!states.empty() && states.back().connected);

    manager.SetWatch(0);
    QTRY_COMPARE(watch->Get(&FakeWatch::closes), 1);
    QTRY_COMPARE(states.back(), DirectState{});
    QTest::qWait(100);
    QVERIFY(!watch->Get(&FakeWatch::scanning));
    QCOMPARE(states.back(), DirectState{});
}

QTEST_GUILESS_MAIN(WatchTests)

#include "WatchTests.moc"
