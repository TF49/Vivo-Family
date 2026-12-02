#include <algorithm>
#include <array>
#include <span>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <vector>

#include <QtTest>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryFile>

#include <Config.h>
#include "Source/Core/Buds.h"
#include "Source/Core/Settings.h"
#include "Source/Core/SettingsRepository.h"
#include "Source/Core/VivoProtocol.h"
#include "Source/Gui/MainWindowPresentation.h"
#include "Source/Gui/PopupPresentation.h"
#include "Source/Gui/TaskbarGeometry.h"
#include "Source/Utils.h"

#include <sddl.h>

namespace {

using namespace std::chrono_literals;
using Core::Buds::Model;
using Core::Buds::NoiseMode;
using Core::Vivo::Frame;

std::vector<uint8_t> Hex(const char *text)
{
    std::vector<uint8_t> result;
    for (const auto &part : QString{text}.split(' ', Qt::SkipEmptyParts)) {
        result.push_back(static_cast<uint8_t>(part.toUInt(nullptr, 16)));
    }
    return result;
}

// A frame laid out by hand, independent of `Core::Vivo::Encode`.
std::vector<uint8_t> Raw(uint8_t version, uint16_t vendor, uint16_t command, const char *payload)
{
    const auto bytes = Hex(payload);
    std::vector<uint8_t> result{
        0xFF,
        version,
        0x00,
        static_cast<uint8_t>(bytes.size()),
        static_cast<uint8_t>(vendor >> 8),
        static_cast<uint8_t>(vendor & 0xFF),
        static_cast<uint8_t>(command >> 8),
        static_cast<uint8_t>(command & 0xFF)};
    result.insert(result.end(), bytes.begin(), bytes.end());
    return result;
}

void Append(std::vector<uint8_t> &to, const std::vector<uint8_t> &bytes)
{
    to.insert(to.end(), bytes.begin(), bytes.end());
}

// Replies captured from a vivo TWS 5e (DPD2546A, firmware 2.2.3) worn in both ears with noise
// cancelling on.
const auto kHandshakeReply = Raw(3, 0x000A, 0x8300, "00 03 03 01");
const auto kBatteryReply = Raw(3, 0x001B, 0x8207, "00 64 64 ff 00");
const auto kWearReply = Raw(3, 0x001B, 0x820D, "00 0c");
const auto kNoiseReply = Raw(3, 0x001B, 0x8230, "00 00 03 01");
const auto kModelReply = Raw(
    3, 0x001B, 0x821B,
    "00 08 44 50 44 32 35 34 36 41 0b 42 45 53 32 37 31 30 49 55 43 33");
const auto kTimeRequest = Raw(3, 0x001B, 0x8509, "00");

// A telemetry push: two-byte length (flags 0x02), 366 bytes of `[00][len16][JSON]`.
std::vector<uint8_t> TelemetryPush()
{
    std::vector<uint8_t> result = Hex("ff 04 02 01 6e 00 1b 82 24 00 01 6d");
    const QByteArray json = QByteArray{R"({"eventId":"A102|10128","params":{"x":"y"}})"}.leftJustified(363, ' ');
    result.insert(result.end(), json.begin(), json.end());
    return result;
}

//
// A scripted pair of earbuds behind fake RFCOMM channels.
//

struct FakeEarbuds {
    std::mutex mutex;
    std::condition_variable wake;
    std::deque<std::vector<uint8_t>> inbox;
    std::vector<Frame> sent;
    int connects{0};
    bool answer{true};
    bool answerWear{true};
    std::vector<uint8_t> noiseReply = kNoiseReply;
    bool linkUp{false};
    uint8_t leftBattery{80};

    void Push(std::vector<uint8_t> bytes)
    {
        {
            std::lock_guard<std::mutex> lock{mutex};
            inbox.push_back(std::move(bytes));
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

    std::vector<Frame> Sent()
    {
        std::lock_guard<std::mutex> lock{mutex};
        return sent;
    }
};

class FakeChannel final : public Core::Rfcomm::Channel
{
public:
    explicit FakeChannel(std::shared_ptr<FakeEarbuds> earbuds) : _earbuds{std::move(earbuds)} {}

    bool Connect(uint64_t, const Core::Rfcomm::ServiceUuid &) override
    {
        std::lock_guard<std::mutex> lock{_earbuds->mutex};
        ++_earbuds->connects;
        _earbuds->linkUp = true;
        _earbuds->inbox.clear();
        return !_closed;
    }

    bool Send(std::span<const uint8_t> bytes) override
    {
        std::vector<std::vector<uint8_t>> replies;
        {
            std::lock_guard<std::mutex> lock{_earbuds->mutex};
            for (const auto &frame : _decoder.Feed(bytes)) {
                _earbuds->sent.push_back(frame);
                if (_earbuds->answer) {
                    Answer(frame, replies);
                }
            }
        }
        for (auto &reply : replies) {
            _earbuds->Push(std::move(reply));
        }
        return true;
    }

    std::optional<std::vector<uint8_t>> Receive() override
    {
        std::unique_lock<std::mutex> lock{_earbuds->mutex};
        _earbuds->wake.wait_for(lock, 50ms, [this] {
            return _closed || !_earbuds->linkUp || !_earbuds->inbox.empty();
        });
        if (_closed || !_earbuds->linkUp) {
            return std::nullopt;
        }
        if (_earbuds->inbox.empty()) {
            return std::vector<uint8_t>{};
        }
        auto bytes = std::move(_earbuds->inbox.front());
        _earbuds->inbox.pop_front();
        return bytes;
    }

    void Close() override
    {
        {
            std::lock_guard<std::mutex> lock{_earbuds->mutex};
            _closed = true;
        }
        _earbuds->wake.notify_all();
    }

private:
    std::shared_ptr<FakeEarbuds> _earbuds;
    Core::Vivo::FrameDecoder _decoder;
    bool _closed{false};

    void Answer(const Frame &frame, std::vector<std::vector<uint8_t>> &replies)
    {
        if (frame.vendor == Core::Vivo::kVendorGaia && frame.command == 0x0300) {
            Append(replies.emplace_back(TelemetryPush()), kHandshakeReply);
            return;
        }
        switch (frame.command) {
        case 0x0207: {
            auto reply = Raw(3, 0x001B, 0x8207, "00 00 46 ff 00");
            reply[9] = _earbuds->leftBattery;
            replies.push_back(std::move(reply));
            break;
        }
        case 0x020D:
            if (_earbuds->answerWear) {
                replies.push_back(kWearReply);
            }
            break;
        case 0x0230:
            replies.push_back(_earbuds->noiseReply);
            break;
        case 0x021B:
            replies.push_back(kModelReply);
            break;
        case 0x0130: {
            auto reply = Raw(3, 0x001B, 0x8130, "00 00 03 01");
            reply[9] = frame.payload.at(0);
            replies.push_back(std::move(reply));
            break;
        }
        default:
            break;
        }
    }
};

class RecordingSettingsObserver final : public Core::Settings::ApplyObserver
{
public:
    void OnLanguageLocaleChanged(const QLocale &) override {}
    void OnAppearanceModeChanged(Core::Settings::AppearanceMode mode) override
    {
        appearanceMode = mode;
        ++appearanceModeChanges;
    }
    void OnAutoRunChanged(bool enable) override
    {
        autoRun = enable;
        ++autoRunChanges;
    }
    void OnLowAudioLatencyChanged(bool) override {}
    void OnAutomaticEarDetectionChanged(bool) override {}
    void OnBoundDevicesChanged(const QString &) override {}
    void OnDeviceColorsChanged(const QString &) override {}
    void OnTrayIconBatteryChanged(Core::Settings::TrayIconBatteryBehavior) override {}
    void OnTrayQuickConnectEnabledChanged(bool enable) override
    {
        quickConnectEnabled = enable;
        ++quickConnectEnabledChanges;
    }
    void OnAudioAutoConnectEnabledChanged(bool enable) override
    {
        audioAutoConnectEnabled = enable;
        ++audioAutoConnectChanges;
    }
    void OnTrayQuickConnectDeviceChanged(const QString &deviceId) override
    {
        quickConnectDeviceId = deviceId;
        ++quickConnectDeviceChanges;
    }
    void OnTaskbarBatteryChanged(Core::Settings::TaskbarStatusBehavior) override {}
    void OnPhoneAddressChanged(uint64_t) override {}

    bool autoRun{false};
    int autoRunChanges{0};
    Core::Settings::AppearanceMode appearanceMode{Core::Settings::AppearanceMode::System};
    int appearanceModeChanges{0};
    bool quickConnectEnabled{false};
    bool audioAutoConnectEnabled{false};
    int audioAutoConnectChanges{};
    int quickConnectEnabledChanges{0};
    QString quickConnectDeviceId;
    int quickConnectDeviceChanges{0};
};

class FailingSyncRepository final : public Core::Settings::Repository
{
public:
    bool Contains(const QString &key) const override
    {
        return _values.Contains(key);
    }

    QVariant Read(const QString &key) const override
    {
        return _values.Read(key);
    }

    QStringList Keys() const override
    {
        return _values.Keys();
    }

    void Write(const QString &key, const QVariant &value) override
    {
        _values.Write(key, value);
    }

    void Remove(const QString &key) override
    {
        _values.Remove(key);
    }

    bool Sync() override
    {
        return false;
    }

private:
    Core::Settings::MemoryRepository _values;
};

} // namespace

class BudsDomainTests : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();

    void EncodesRequestsTheEarbudsAnswer();
    void DecodesCapturedReplies();
    void ReassemblesFramesSplitAcrossReads();
    void ResynchronizesPastGarbage();
    void DecodesLongTelemetryFrames();
    void ParsesBatteryLevelsAndChargingBits();
    void ParsesWearFlags();
    void ParsesNoiseModeReportsAndAcks();
    void ReducesReportsIntoState();
    void MapsDeviceNamesToModels();
    void StartsEachModelWithItsQueries();
    void EchoesTheReportedNoiseSuffix();
    void ParsesAndFormatsBoundDevices();
    void KeepsAColorPerPairOfEarbuds();
    void FollowsTheLatestConnectedEarbuds();
    void AlertsOnceOnLowBattery();

    void PresentsMainWindowLifecycleStates();
    void PresentsMainWindowDeviceState();
    void HidesUnreportedCaseBattery();
    void SummarizesWhereTheEarbudsAre();
    void NoiseControlNeedsAWornEarbud();

    void SessionReportsStateAfterHandshake();
    void SessionSwitchesNoiseMode();
    void SessionAnswersTimeRequests();
    void SessionPollsBattery();
    void SessionReconnectsAfterLinkDrop();
    void SessionRetriesSilentEarbuds();
    void SessionUsesTheTws3eNoiseSuffix();
    void SessionShowsAnIncompleteFirstStateAfterATimeout();

    void PackagesCompatibleLowLatencySilence();
    void LoadsSettingsThroughRepository();
    void KeepsTheWatchAddress();
    void MigratesLegacySettingsRepository();
    void PreservesExistingSettingsDuringMigration();
    void RollsBackFailedSettingsMigration();
    void PropagatesQuickConnectSettings();
    void RejectsNullSettingsRepository();
    void ConvertsTaskbarGeometryAcrossDpiBoundaries();
    void TreatsInaccessibleInstanceMutexAsRunning();
    void LaysThePopupOutAsModules();
    void PresentsTheDeviceRingsPhoneFirst();

private:
    static Core::Buds::Details::SessionTimings FastTimings()
    {
        return {
            .handshakeTimeout = 300ms,
            .batteryPollInterval = 150ms,
            .firstRetryDelay = 30ms,
            .maxRetryDelay = 120ms,
            .initialSnapshotTimeout = 200ms,
        };
    }
};

void BudsDomainTests::initTestCase()
{
    qRegisterMetaType<Core::Buds::State>("Core::Buds::State");
}

void BudsDomainTests::EncodesRequestsTheEarbudsAnswer()
{
    // The exact requests the TWS 5e answered during the capture.
    QCOMPARE(Core::Vivo::Encode(Core::Vivo::MakeHandshake()), Hex("ff 04 00 00 00 0a 03 00"));
    QCOMPARE(Core::Vivo::Encode(Core::Vivo::MakeQueryBattery()), Hex("ff 04 00 00 00 1b 02 07"));
    QCOMPARE(Core::Vivo::Encode(Core::Vivo::MakeQueryModel()), Hex("ff 03 00 00 00 1b 02 1b"));
    QCOMPARE(Core::Vivo::Encode(Core::Vivo::MakeQueryWear()), Hex("ff 03 00 00 00 1b 02 0d"));
    QCOMPARE(
        Core::Vivo::Encode(Core::Vivo::MakeQueryNoiseMode()), Hex("ff 03 00 00 00 1b 02 30"));

    QCOMPARE(
        Core::Vivo::Encode(Core::Vivo::MakeSetNoiseMode(NoiseMode::Transparency)),
        Hex("ff 04 00 03 00 1b 01 30 02 03 01"));
    QCOMPARE(
        Core::Vivo::Encode(Core::Vivo::MakeSetNoiseMode(NoiseMode::NoiseCancelling)),
        Hex("ff 04 00 03 00 1b 01 30 00 03 01"));

    QCOMPARE(
        Core::Vivo::Encode(Core::Vivo::MakeTimeSyncReply({2026, 8, 6, 11, 12, 29})),
        Hex("ff 03 00 07 00 1b 05 09 14 1a 08 06 0b 0c 1d"));
}

void BudsDomainTests::DecodesCapturedReplies()
{
    std::vector<uint8_t> stream;
    for (const auto *reply :
         {&kHandshakeReply, &kBatteryReply, &kModelReply, &kWearReply, &kNoiseReply})
    {
        Append(stream, *reply);
    }

    Core::Vivo::FrameDecoder decoder;
    const auto frames = decoder.Feed(stream);
    QCOMPARE(frames.size(), size_t{5});
    QCOMPARE(decoder.DroppedBytes(), size_t{0});

    QVERIFY(Core::Vivo::IsReport(frames[0], Core::Vivo::Command::Handshake));
    QCOMPARE(frames[0].vendor, Core::Vivo::kVendorGaia);
    QCOMPARE(frames[0].payload, Hex("00 03 03 01"));

    QVERIFY(Core::Vivo::IsReport(frames[1], Core::Vivo::Command::QueryBattery));
    QCOMPARE(Core::Vivo::ParseModelCode(frames[2]), std::optional<QString>{"DPD2546A"});
    QVERIFY(Core::Vivo::ParseWear(frames[3]).has_value());
    QCOMPARE(Core::Vivo::ParseNoiseMode(frames[4]), std::optional{NoiseMode::NoiseCancelling});
}

void BudsDomainTests::ReassemblesFramesSplitAcrossReads()
{
    std::vector<uint8_t> stream;
    Append(stream, kBatteryReply);
    Append(stream, kWearReply);

    Core::Vivo::FrameDecoder decoder;
    std::vector<Frame> frames;
    for (const auto byte : stream) {
        const std::array<uint8_t, 1> one{byte};
        for (auto &frame : decoder.Feed(one)) {
            frames.push_back(std::move(frame));
        }
    }

    QCOMPARE(frames.size(), size_t{2});
    QCOMPARE(frames[0].command, uint16_t{0x8207});
    QCOMPARE(frames[1].command, uint16_t{0x820D});
}

void BudsDomainTests::ResynchronizesPastGarbage()
{
    std::vector<uint8_t> stream = Hex("00 13 ff 09 00 7a");
    Append(stream, kBatteryReply);

    Core::Vivo::FrameDecoder decoder;
    const auto frames = decoder.Feed(stream);
    QCOMPARE(frames.size(), size_t{1});
    QCOMPARE(frames[0].command, uint16_t{0x8207});
    QCOMPARE(decoder.DroppedBytes(), size_t{6});
}

void BudsDomainTests::DecodesLongTelemetryFrames()
{
    // The earbuds push telemetry right after the handshake; a decoder reading the one-byte
    // length would lose its place in the stream here.
    auto stream = TelemetryPush();
    Append(stream, kBatteryReply);

    Core::Vivo::FrameDecoder decoder;
    const auto frames = decoder.Feed(stream);
    QCOMPARE(frames.size(), size_t{2});
    QCOMPARE(frames[0].command, uint16_t{0x8224});
    QCOMPARE(frames[0].payload.size(), size_t{366});
    QCOMPARE(frames[1].command, uint16_t{0x8207});

    // Our own long frames use the two-byte length as well.
    Frame longFrame{.version = 3, .command = 0x0101, .payload = std::vector<uint8_t>(300, 0x5a)};
    QCOMPARE(decoder.Feed(Core::Vivo::Encode(longFrame)).at(0).payload, longFrame.payload);
}

void BudsDomainTests::ParsesBatteryLevelsAndChargingBits()
{
    Core::Vivo::FrameDecoder decoder;

    const auto worn = Core::Vivo::ParseBattery(decoder.Feed(kBatteryReply).at(0));
    QVERIFY(worn.has_value());
    QCOMPARE(worn->left, std::optional<uint8_t>{100});
    QCOMPARE(worn->right, std::optional<uint8_t>{100});
    QVERIFY(!worn->caseBox.has_value()); // 0xFF: not reported while the pods are out
    QVERIFY(!worn->leftCharging && !worn->rightCharging && !worn->caseCharging);

    const auto charging = Core::Vivo::ParseBattery(
        decoder.Feed(Raw(3, 0x001B, 0x8207, "00 2a 64 37 05")).at(0));
    QVERIFY(charging.has_value());
    QCOMPARE(charging->left, std::optional<uint8_t>{42});
    QCOMPARE(charging->caseBox, std::optional<uint8_t>{55});
    QVERIFY(charging->leftCharging);
    QVERIFY(!charging->rightCharging);
    QVERIFY(charging->caseCharging);

    QVERIFY(!Core::Vivo::ParseBattery(decoder.Feed(Raw(3, 0x001B, 0x8207, "00 2a")).at(0)));
    QVERIFY(!Core::Vivo::ParseBattery(decoder.Feed(kWearReply).at(0)));
}

void BudsDomainTests::ParsesWearFlags()
{
    Core::Vivo::FrameDecoder decoder;

    const auto worn = Core::Vivo::ParseWear(decoder.Feed(kWearReply).at(0));
    const Core::Vivo::WearReport bothWorn{
        .leftInCase = false, .rightInCase = false, .leftInEar = true, .rightInEar = true};
    QCOMPARE(worn, std::optional{bothWorn});

    const auto oneInCase =
        Core::Vivo::ParseWear(decoder.Feed(Raw(3, 0x001B, 0x820D, "00 09")).at(0));
    const Core::Vivo::WearReport leftInCaseRightWorn{
        .leftInCase = true, .rightInCase = false, .leftInEar = false, .rightInEar = true};
    QCOMPARE(oneInCase, std::optional{leftInCaseRightWorn});
}

void BudsDomainTests::ParsesNoiseModeReportsAndAcks()
{
    Core::Vivo::FrameDecoder decoder;
    QCOMPARE(
        Core::Vivo::ParseNoiseMode(decoder.Feed(Raw(3, 0x001B, 0x8130, "00 02 03 01")).at(0)),
        std::optional{NoiseMode::Transparency});
    QCOMPARE(
        Core::Vivo::ParseNoiseMode(decoder.Feed(Raw(3, 0x001B, 0x8230, "00 01 03 01")).at(0)),
        std::optional{NoiseMode::Off});
    QVERIFY(!Core::Vivo::ParseNoiseMode(decoder.Feed(Raw(3, 0x001B, 0x8230, "00 07")).at(0)));
}

void BudsDomainTests::ReducesReportsIntoState()
{
    Core::Vivo::FrameDecoder decoder;
    Core::Vivo::StateReducer reducer{Model::TWS_5e, "vivo TWS 5e"};

    QVERIFY(!reducer.HasBattery());
    QVERIFY(reducer.Apply(decoder.Feed(kWearReply).at(0)));
    QVERIFY(!reducer.HasBattery());

    QVERIFY(reducer.Apply(decoder.Feed(kBatteryReply).at(0)));
    QVERIFY(reducer.HasBattery());
    QVERIFY(!reducer.Apply(decoder.Feed(kBatteryReply).at(0))); // nothing new
    QVERIFY(reducer.Apply(decoder.Feed(kNoiseReply).at(0)));
    QVERIFY(!reducer.Apply(decoder.Feed(kModelReply).at(0))); // not part of the state

    const auto &state = reducer.Current();
    QCOMPARE(state.model, Model::TWS_5e);
    QCOMPARE(state.displayName, QString{"vivo TWS 5e"});
    QCOMPARE(state.pods.left.battery.Value(), 100u);
    QCOMPARE(state.pods.right.battery.Value(), 100u);
    QVERIFY(!state.caseBox.battery.Available());
    QVERIFY(state.pods.left.isInEar && state.pods.right.isInEar);
    QVERIFY(!state.caseBox.isBothPodsInCase);
    QCOMPARE(state.noiseMode, std::optional{NoiseMode::NoiseCancelling});

    QVERIFY(reducer.Apply(decoder.Feed(Raw(3, 0x001B, 0x820D, "00 03")).at(0)));
    QVERIFY(reducer.Current().caseBox.isBothPodsInCase);

    reducer.Reset();
    QVERIFY(!reducer.HasBattery());
    QCOMPARE(reducer.Current().model, Model::TWS_5e);
    QVERIFY(!reducer.Current().noiseMode.has_value());
}

void BudsDomainTests::MapsDeviceNamesToModels()
{
    QCOMPARE(Core::Buds::ModelFromDeviceName("vivo TWS 5e"), Model::TWS_5e);
    QCOMPARE(Core::Buds::ModelFromDeviceName("iQOO TWS 5E"), Model::TWS_5e);
    QCOMPARE(Core::Buds::ModelFromDeviceName("vivo TWS 3e"), Model::TWS_3e);
    QCOMPARE(Core::Buds::ModelFromDeviceName("vivo TWS Air"), Model::Unknown);
}

void BudsDomainTests::StartsEachModelWithItsQueries()
{
    const auto commands = [](Model model) {
        std::vector<uint16_t> result;
        for (const auto &frame : Core::Vivo::MakeInitialQueries(model)) {
            result.push_back(frame.command);
        }
        return result;
    };
    QCOMPARE(commands(Model::TWS_5e), (std::vector<uint16_t>{0x0207, 0x0230, 0x020D, 0x021B}));
    // The 3e pushes its battery only after the registration queries.
    QCOMPARE(
        commands(Model::TWS_3e), (std::vector<uint16_t>{
                                     0x0202, 0x0203, 0x0204, 0x0205, 0x0206, 0x0207, 0x0230,
                                     0x020D, 0x021B}));
    QCOMPARE(Core::Vivo::MakeInitialQueries(Model::TWS_3e).front().version, uint8_t{4});
}

void BudsDomainTests::EchoesTheReportedNoiseSuffix()
{
    Core::Vivo::FrameDecoder decoder;
    // Captured: the 5e reports `03 01`, the 3e `04`; pushes after a switch carry `00`.
    QCOMPARE(
        Core::Vivo::ParseNoiseSuffix(decoder.Feed(kNoiseReply).at(0)),
        (std::optional{std::vector<uint8_t>{0x03, 0x01}}));
    QCOMPARE(
        Core::Vivo::ParseNoiseSuffix(decoder.Feed(Raw(3, 0x001B, 0x8230, "00 01 04")).at(0)),
        std::optional{std::vector<uint8_t>{0x04}});
    QVERIFY(!Core::Vivo::ParseNoiseSuffix(decoder.Feed(Raw(3, 0x001B, 0x8230, "00 01 00")).at(0)));
    QVERIFY(!Core::Vivo::ParseNoiseSuffix(decoder.Feed(Raw(3, 0x001B, 0x8230, "00 01")).at(0)));

    // The 3e acknowledged exactly this frame during the capture.
    QCOMPARE(
        Core::Vivo::Encode(Core::Vivo::MakeSetNoiseMode(NoiseMode::Off, {0x04})),
        Hex("ff 04 00 02 00 1b 01 30 01 04"));
}

void BudsDomainTests::ParsesAndFormatsBoundDevices()
{
    QCOMPARE(
        Core::Buds::ParseBoundDevices("D096EAEBA88E,70357B7744BC"),
        (std::vector<uint64_t>{0xD096EAEBA88E, 0x70357B7744BC}));
    QCOMPARE(
        Core::Buds::FormatBoundDevices({0xD096EAEBA88E, 0x0A0B0C0D0E0F}),
        QString{"D096EAEBA88E,0A0B0C0D0E0F"});
    // Garbage, zeros and repeats are dropped.
    QCOMPARE(
        Core::Buds::ParseBoundDevices(" d096eaeba88e ,xyz,,0,D096EAEBA88E"),
        (std::vector<uint64_t>{0xD096EAEBA88E}));
    QVERIFY(Core::Buds::ParseBoundDevices("").empty());
}

void BudsDomainTests::KeepsAColorPerPairOfEarbuds()
{
    using Core::Buds::DeviceColor;
    constexpr uint64_t k5e = 0xD096EAEBA88E, k3e = 0x70357B7744BC;

    QCOMPARE(Core::Buds::ColorOf("", k5e), DeviceColor::White);
    auto colors = Core::Buds::WithColor("", k5e, DeviceColor::Black);
    QCOMPARE(colors, QString{"D096EAEBA88E=Black"});
    colors = Core::Buds::WithColor(colors, k3e, DeviceColor::SkyBlue);
    QCOMPARE(Core::Buds::ColorOf(colors, k5e), DeviceColor::Black);
    QCOMPARE(Core::Buds::ColorOf(colors, k3e), DeviceColor::SkyBlue);

    // Setting it again replaces the entry instead of adding one.
    colors = Core::Buds::WithColor(colors, k5e, DeviceColor::White);
    QCOMPARE(colors.count('='), 2);
    QCOMPARE(Core::Buds::ColorOf(colors, k5e), DeviceColor::White);

    // Unknown names and garbage fall back to white.
    QCOMPARE(Core::Buds::ColorOf("D096EAEBA88E=Gold,xyz", k5e), DeviceColor::White);

    // Each colour has its full set of artwork.
    for (const auto color : {DeviceColor::White, DeviceColor::Black, DeviceColor::SkyBlue}) {
        const auto directory =
            QStringLiteral(":/Resource/Image/Device/") + Core::Buds::ToSettingName(color);
        for (const auto *part : {"Bud", "CaseBack", "CaseFront"}) {
            QVERIFY2(
                QFile::exists(QString{"%1/TWS_5e_%2.svg"}.arg(directory, part)),
                qPrintable(directory + "/" + part));
        }
    }
}

void BudsDomainTests::FollowsTheLatestConnectedEarbuds()
{
    using Core::Buds::Details::Candidate;
    using Core::Buds::Details::ChooseActive;

    const std::vector<Candidate> none{{1, false, 0}, {2, false, 0}};
    QVERIFY(!ChooseActive(none, 0).has_value());

    const std::vector<Candidate> both{{1, true, 5}, {2, true, 7}};
    QCOMPARE(ChooseActive(both, 0), std::optional<uint64_t>{2});
    // A manual pick wins while it is connected...
    QCOMPARE(ChooseActive(both, 1), std::optional<uint64_t>{1});
    // ...and falls back to the latest one when it is not.
    const std::vector<Candidate> pickedGone{{1, false, 5}, {2, true, 7}};
    QCOMPARE(ChooseActive(pickedGone, 1), std::optional<uint64_t>{2});
}

void BudsDomainTests::AlertsOnceOnLowBattery()
{
    using Alert = Gui::LowBatteryMonitor::Alert;

    Core::Buds::State state;
    state.pods.left.battery = Core::Buds::Battery{50};
    state.pods.right.battery = Core::Buds::Battery{30};

    Gui::LowBatteryMonitor monitor;
    QVERIFY(monitor.Update(state).empty());

    state.pods.left.battery = Core::Buds::Battery{20};
    QCOMPARE(monitor.Update(state), (std::vector<Alert>{{Gui::BatteryBadge::Left, 20}}));
    // No repeat while it stays low, even as it drops further.
    state.pods.left.battery = Core::Buds::Battery{12};
    QVERIFY(monitor.Update(state).empty());

    // The case is not reported while the pods are out: no alert, no reset.
    state.caseBox.battery = Core::Buds::Battery{};
    QVERIFY(monitor.Update(state).empty());

    // Charging rearms it; dropping low again alerts again.
    state.pods.left.isCharging = true;
    QVERIFY(monitor.Update(state).empty());
    state.pods.left.isCharging = false;
    state.pods.left.battery = Core::Buds::Battery{18};
    state.caseBox.battery = Core::Buds::Battery{9};
    QCOMPARE(
        monitor.Update(state),
        (std::vector<Alert>{{Gui::BatteryBadge::Left, 18}, {Gui::BatteryBadge::Case, 9}}));

    // Hovering around the threshold does not rearm it; 25% does.
    state.pods.left.battery = Core::Buds::Battery{22};
    QVERIFY(monitor.Update(state).empty());
    state.pods.left.battery = Core::Buds::Battery{19};
    QVERIFY(monitor.Update(state).empty());
    state.pods.left.battery = Core::Buds::Battery{25};
    QVERIFY(monitor.Update(state).empty());
    state.pods.left.battery = Core::Buds::Battery{20};
    QCOMPARE(monitor.Update(state).size(), size_t{1});
}

void BudsDomainTests::PresentsMainWindowLifecycleStates()
{
    Gui::MainWindowViewModel viewModel;

    auto presentation = viewModel.Present();
    QCOMPARE(presentation.title, QString{"Unavailable"});
    QCOMPARE(presentation.buttonAction, Gui::ButtonAction::NoButton);
    QVERIFY(!presentation.deviceModel.has_value());
    QVERIFY(!presentation.noiseMode.has_value());

    viewModel.Available();
    QCOMPARE(viewModel.Present().title, QString{"Disconnected"});

    viewModel.Unbind();
    presentation = viewModel.Present();
    QCOMPARE(presentation.title, QString{"Waiting for Binding"});
    QCOMPARE(presentation.buttonAction, Gui::ButtonAction::Bind);

    viewModel.Disconnect();
    QCOMPARE(viewModel.Present(), presentation);

    viewModel.Bind();
    QCOMPARE(viewModel.Present().title, QString{"Disconnected"});
}

void BudsDomainTests::PresentsMainWindowDeviceState()
{
    Core::Buds::State state;
    state.model = Model::TWS_5e;
    state.displayName = "vivo TWS 5e";
    state.pods.left.battery = Core::Buds::Battery{80};
    state.pods.right.battery = Core::Buds::Battery{70};
    state.pods.right.isCharging = true;
    state.caseBox.battery = Core::Buds::Battery{55};
    state.noiseMode = NoiseMode::Transparency;

    Gui::MainWindowViewModel viewModel;
    viewModel.Available();
    viewModel.UpdateState(state);
    const auto presentation = viewModel.Present();

    QCOMPARE(presentation.title, QString{"vivo TWS 5e"});
    QCOMPARE(presentation.deviceModel, std::optional{Model::TWS_5e});
    QCOMPARE(presentation.buttonAction, Gui::ButtonAction::NoButton);
    QCOMPARE(
        presentation.leftBattery,
        (Gui::BatteryPresentation{true, false, 80, Gui::BatteryBadge::Left}));
    QCOMPARE(
        presentation.rightBattery,
        (Gui::BatteryPresentation{true, true, 70, Gui::BatteryBadge::Right}));
    QCOMPARE(
        presentation.caseBattery,
        (Gui::BatteryPresentation{true, false, 55, Gui::BatteryBadge::Case}));
    QCOMPARE(presentation.noiseMode, std::optional{NoiseMode::Transparency});
    QVERIFY(QFile::exists(Gui::DeviceImageResource(Model::TWS_5e)));

    viewModel.Disconnect();
    QVERIFY(!viewModel.Present().deviceModel.has_value());
    QVERIFY(!viewModel.Present().noiseMode.has_value());
}

void BudsDomainTests::HidesUnreportedCaseBattery()
{
    Core::Buds::State state;
    state.model = Model::TWS_5e;
    state.pods.left.battery = Core::Buds::Battery{100};
    state.pods.right.battery = Core::Buds::Battery{100};

    Gui::MainWindowViewModel viewModel;
    viewModel.UpdateState(state);
    const auto presentation = viewModel.Present();
    QVERIFY(!presentation.caseBattery.visible);
    // A device without a name of its own falls back to the model name.
    QCOMPARE(presentation.title, QString{"vivo TWS 5e"});
}

void BudsDomainTests::SummarizesWhereTheEarbudsAre()
{
    Core::Vivo::FrameDecoder decoder;
    Core::Vivo::StateReducer reducer{Model::TWS_5e, "vivo TWS 5e"};
    reducer.Apply(decoder.Feed(kBatteryReply).at(0));

    Gui::MainWindowViewModel viewModel;
    viewModel.UpdateState(reducer.Current());
    QCOMPARE(viewModel.Present().wear, Gui::WearSummary::Unknown);

    const auto wearAfter = [&](const char *flags) {
        reducer.Apply(decoder.Feed(Raw(3, 0x001B, 0x820D, flags)).at(0));
        viewModel.UpdateState(reducer.Current());
        return viewModel.Present();
    };

    auto presentation = wearAfter("00 0c");
    QCOMPARE(presentation.wear, Gui::WearSummary::BothInEar);
    QCOMPARE(presentation.scene, (Gui::ScenePresentation{false, false, true, true}));

    presentation = wearAfter("00 03");
    QCOMPARE(presentation.wear, Gui::WearSummary::InCase);
    QCOMPARE(presentation.scene, (Gui::ScenePresentation{true, true, false, false}));

    QCOMPARE(wearAfter("00 06").wear, Gui::WearSummary::LeftInEar); // right in the case
    QCOMPARE(wearAfter("00 08").wear, Gui::WearSummary::RightInEar);
    QCOMPARE(wearAfter("00 00").wear, Gui::WearSummary::OutOfCase);
}

void BudsDomainTests::NoiseControlNeedsAWornEarbud()
{
    Core::Vivo::FrameDecoder decoder;
    Core::Vivo::StateReducer reducer{Model::TWS_5e, "vivo TWS 5e"};
    reducer.Apply(decoder.Feed(kBatteryReply).at(0));
    reducer.Apply(decoder.Feed(kNoiseReply).at(0));

    // Not known yet where the earbuds are: worth a try.
    QVERIFY(Core::Buds::CanControlNoise(reducer.Current()));

    reducer.Apply(decoder.Feed(Raw(3, 0x001B, 0x820D, "00 03")).at(0));
    QVERIFY(!Core::Buds::CanControlNoise(reducer.Current()));
    Gui::MainWindowViewModel viewModel;
    viewModel.UpdateState(reducer.Current());
    QVERIFY(!viewModel.Present().noiseControlEnabled);

    reducer.Apply(decoder.Feed(Raw(3, 0x001B, 0x820D, "00 06")).at(0)); // left worn
    QVERIFY(Core::Buds::CanControlNoise(reducer.Current()));
    viewModel.UpdateState(reducer.Current());
    QVERIFY(viewModel.Present().noiseControlEnabled);
}

void BudsDomainTests::SessionReportsStateAfterHandshake()
{
    auto earbuds = std::make_shared<FakeEarbuds>();
    Core::Buds::Manager manager{
        nullptr, [earbuds] { return std::make_unique<FakeChannel>(earbuds); }, FastTimings()};

    std::vector<Core::Buds::State> states;
    int connected = 0;
    connect(&manager, &Core::Buds::Manager::StateUpdated, &manager, [&](const auto &state) {
        states.push_back(state);
    });
    connect(&manager, &Core::Buds::Manager::Connected, &manager, [&] { ++connected; });

    manager.StartSessionForTesting(0xD096EAEBA88E, Model::TWS_5e, "vivo TWS 5e");

    QTRY_VERIFY(!states.empty() && states.back().noiseMode.has_value() &&
                states.back().pods.left.isInEar);
    QCOMPARE(connected, 1);
    // The very first state is already complete: no half-known popup flashing before it.
    QVERIFY(states.front().wearReported);
    QVERIFY(states.front().noiseMode.has_value());
    QVERIFY(states.front().pods.left.battery.Available());

    const auto &state = states.back();
    QCOMPARE(state.pods.left.battery.Value(), 80u);
    QCOMPARE(state.pods.right.battery.Value(), 70u);
    QCOMPARE(state.noiseMode, std::optional{NoiseMode::NoiseCancelling});

    // Handshake first, then the initial queries.
    const auto sent = earbuds->Sent();
    QVERIFY(sent.size() >= 5);
    QCOMPARE(Core::Vivo::Encode(sent[0]), Core::Vivo::Encode(Core::Vivo::MakeHandshake()));
    QCOMPARE(sent[1].command, uint16_t{0x0207});

    manager.StopSessionForTesting();
}

void BudsDomainTests::SessionSwitchesNoiseMode()
{
    auto earbuds = std::make_shared<FakeEarbuds>();
    Core::Buds::Manager manager{
        nullptr, [earbuds] { return std::make_unique<FakeChannel>(earbuds); }, FastTimings()};

    std::optional<Core::Buds::State> last;
    connect(&manager, &Core::Buds::Manager::StateUpdated, &manager, [&](const auto &state) {
        last = state;
    });

    manager.StartSessionForTesting(1, Model::TWS_5e, "vivo TWS 5e");
    QTRY_VERIFY(last.has_value() && last->noiseMode == NoiseMode::NoiseCancelling);

    manager.SetNoiseMode(NoiseMode::Transparency);
    QTRY_COMPARE(last->noiseMode, std::optional{NoiseMode::Transparency});

    const auto sent = earbuds->Sent();
    const auto set = std::find_if(sent.begin(), sent.end(), [](const Frame &frame) {
        return frame.command == 0x0130;
    });
    QVERIFY(set != sent.end());
    QCOMPARE(Core::Vivo::Encode(*set), Hex("ff 04 00 03 00 1b 01 30 02 03 01"));

    manager.StopSessionForTesting();

    // Without a session the request goes nowhere.
    manager.SetNoiseMode(NoiseMode::Off);
    QCOMPARE(earbuds->Sent().size(), sent.size());
}

void BudsDomainTests::SessionAnswersTimeRequests()
{
    auto earbuds = std::make_shared<FakeEarbuds>();
    Core::Buds::Manager manager{
        nullptr, [earbuds] { return std::make_unique<FakeChannel>(earbuds); }, FastTimings()};

    int updates = 0;
    connect(&manager, &Core::Buds::Manager::StateUpdated, &manager, [&] { ++updates; });
    manager.StartSessionForTesting(1, Model::TWS_5e, "vivo TWS 5e");
    QTRY_VERIFY(updates > 0);

    earbuds->Push(kTimeRequest);
    QTRY_VERIFY([&] {
        const auto sent = earbuds->Sent();
        return std::any_of(sent.begin(), sent.end(), [](const Frame &frame) {
            return frame.command == 0x0509 && frame.payload.size() == 7;
        });
    }());

    manager.StopSessionForTesting();
}

void BudsDomainTests::SessionPollsBattery()
{
    auto earbuds = std::make_shared<FakeEarbuds>();
    Core::Buds::Manager manager{
        nullptr, [earbuds] { return std::make_unique<FakeChannel>(earbuds); }, FastTimings()};

    std::optional<Core::Buds::State> last;
    connect(&manager, &Core::Buds::Manager::StateUpdated, &manager, [&](const auto &state) {
        last = state;
    });
    manager.StartSessionForTesting(1, Model::TWS_5e, "vivo TWS 5e");
    QTRY_VERIFY(last.has_value());

    {
        std::lock_guard<std::mutex> lock{earbuds->mutex};
        earbuds->leftBattery = 55;
    }
    QTRY_COMPARE(last->pods.left.battery.Value(), 55u);

    manager.StopSessionForTesting();
}

void BudsDomainTests::SessionReconnectsAfterLinkDrop()
{
    auto earbuds = std::make_shared<FakeEarbuds>();
    Core::Buds::Manager manager{
        nullptr, [earbuds] { return std::make_unique<FakeChannel>(earbuds); }, FastTimings()};

    int updates = 0, disconnects = 0, connected = 0;
    bool updatedAfterDisconnect = false;
    connect(&manager, &Core::Buds::Manager::StateUpdated, &manager, [&] {
        ++updates;
        // Signals from the session thread arrive in order, so this is a reconnection's report.
        updatedAfterDisconnect = updatedAfterDisconnect || disconnects > 0;
    });
    connect(&manager, &Core::Buds::Manager::Disconnected, &manager, [&] { ++disconnects; });
    connect(&manager, &Core::Buds::Manager::Connected, &manager, [&] { ++connected; });

    manager.StartSessionForTesting(1, Model::TWS_5e, "vivo TWS 5e");
    QTRY_VERIFY(updates > 0);

    earbuds->DropLink();
    QTRY_COMPARE(disconnects, 1);

    QTRY_VERIFY(updatedAfterDisconnect);
    QTRY_VERIFY(earbuds->connects >= 2);
    // The popup is announced once per Bluetooth connection, not on every channel reconnect.
    QCOMPARE(connected, 1);

    manager.StopSessionForTesting();
    QTRY_COMPARE(disconnects, 2);
}

void BudsDomainTests::SessionRetriesSilentEarbuds()
{
    auto earbuds = std::make_shared<FakeEarbuds>();
    earbuds->answer = false;
    Core::Buds::Manager manager{
        nullptr, [earbuds] { return std::make_unique<FakeChannel>(earbuds); }, FastTimings()};

    int updates = 0, disconnects = 0;
    connect(&manager, &Core::Buds::Manager::StateUpdated, &manager, [&] { ++updates; });
    connect(&manager, &Core::Buds::Manager::Disconnected, &manager, [&] { ++disconnects; });

    manager.StartSessionForTesting(1, Model::TWS_5e, "vivo TWS 5e");
    // Each attempt times out on the handshake and is retried with a fresh channel.
    QTRY_VERIFY_WITH_TIMEOUT(earbuds->connects >= 2, 3000);
    QCOMPARE(updates, 0);
    QCOMPARE(disconnects, 0);

    // Stopping interrupts a pending attempt promptly.
    QElapsedTimer timer;
    timer.start();
    manager.StopSessionForTesting();
    QVERIFY(timer.elapsed() < 1000);
}

void BudsDomainTests::SessionShowsAnIncompleteFirstStateAfterATimeout()
{
    auto earbuds = std::make_shared<FakeEarbuds>();
    earbuds->answerWear = false;
    Core::Buds::Manager manager{
        nullptr, [earbuds] { return std::make_unique<FakeChannel>(earbuds); }, FastTimings()};

    std::vector<Core::Buds::State> states;
    QElapsedTimer clock;
    qint64 firstAt = -1;
    connect(&manager, &Core::Buds::Manager::StateUpdated, &manager, [&](const auto &state) {
        if (states.empty()) {
            firstAt = clock.elapsed();
        }
        states.push_back(state);
    });
    clock.start();
    manager.StartSessionForTesting(1, Model::TWS_5e, "vivo TWS 5e");

    QTRY_VERIFY_WITH_TIMEOUT(!states.empty(), 3000);
    // Held back for the timeout, then shown with what is known.
    QVERIFY2(firstAt >= 150, qPrintable(QString::number(firstAt)));
    QVERIFY(!states.front().wearReported);
    QVERIFY(states.front().pods.left.battery.Available());

    manager.StopSessionForTesting();
}

void BudsDomainTests::SessionUsesTheTws3eNoiseSuffix()
{
    auto earbuds = std::make_shared<FakeEarbuds>();
    earbuds->noiseReply = Raw(3, 0x001B, 0x8230, "00 01 04");
    Core::Buds::Manager manager{
        nullptr, [earbuds] { return std::make_unique<FakeChannel>(earbuds); }, FastTimings()};

    std::optional<Core::Buds::State> last;
    connect(&manager, &Core::Buds::Manager::StateUpdated, &manager, [&](const auto &state) {
        last = state;
    });
    manager.StartSessionForTesting(1, Model::TWS_3e, "vivo TWS 3e");
    QTRY_VERIFY(last.has_value() && last->noiseMode == NoiseMode::Off);

    // The registration queries went out after the handshake.
    const auto sent = earbuds->Sent();
    QVERIFY(std::any_of(sent.begin(), sent.end(), [](const Frame &frame) {
        return frame.command == 0x0206;
    }));

    manager.SetNoiseMode(NoiseMode::NoiseCancelling);
    QTRY_VERIFY([&] {
        const auto frames = earbuds->Sent();
        return std::any_of(frames.begin(), frames.end(), [](const Frame &frame) {
            return frame.command == 0x0130 && frame.payload == std::vector<uint8_t>{0x00, 0x04};
        });
    }());

    manager.StopSessionForTesting();
}

void BudsDomainTests::PackagesCompatibleLowLatencySilence()
{
    QFile qrc{QString{APD_SOURCE_DIR} + "/Source/Resource/Resource.qrc"};
    QVERIFY(qrc.open(QIODevice::ReadOnly | QIODevice::Text));

    const auto qrcContents = QString::fromUtf8(qrc.readAll());
    QVERIFY(qrcContents.contains("<file>Audio/Silence.mp3</file>"));
    QVERIFY(QFile::exists(QString{APD_SOURCE_DIR} + "/Source/Resource/Audio/Silence.mp3"));
}

void BudsDomainTests::LoadsSettingsThroughRepository()
{
    auto repository = std::make_unique<Core::Settings::MemoryRepository>();
    repository->Write("abi_version", Core::Settings::kFieldsAbiVersion);
    repository->Write("auto_run", true);
    repository->Write("appearance_mode", QString{"Dark"});
    Core::Settings::SetRepository(std::move(repository));

    QCOMPARE(Core::Settings::Load(), Core::Settings::LoadResult::Successful);
    QVERIFY(Core::Settings::GetCurrent().auto_run);
    QCOMPARE(Core::Settings::GetCurrent().appearance_mode, Core::Settings::AppearanceMode::Dark);

    RecordingSettingsObserver observer;
    Core::Settings::SetApplyObserver(&observer);
    Core::Settings::Apply();
    QCOMPARE(observer.autoRunChanges, 1);
    QVERIFY(observer.autoRun);
    QCOMPARE(observer.appearanceModeChanges, 1);
    QCOMPARE(observer.appearanceMode, Core::Settings::AppearanceMode::Dark);

    Core::Settings::SetApplyObserver(nullptr);
    Core::Settings::SetRepository(Core::Settings::CreatePersistentRepository());
}

void BudsDomainTests::KeepsTheWatchAddress()
{
    auto repository = std::make_unique<Core::Settings::MemoryRepository>();
    auto *storage = repository.get();
    repository->Write("abi_version", Core::Settings::kFieldsAbiVersion);
    Core::Settings::SetRepository(std::move(repository));

    // Unknown until the phone or Windows names a watch.
    QCOMPARE(Core::Settings::Load(), Core::Settings::LoadResult::Successful);
    QCOMPARE(Core::Settings::GetCurrent().watch_address, uint64_t{0});

    Core::Settings::ModifiableAccess()->watch_address = 0xA4C138123456;
    QCOMPARE(storage->Read("watch_address").toULongLong(), qulonglong{0xA4C138123456});
    QCOMPARE(Core::Settings::Load(), Core::Settings::LoadResult::Successful);
    QCOMPARE(Core::Settings::GetCurrent().watch_address, uint64_t{0xA4C138123456});

    Core::Settings::SetRepository(Core::Settings::CreatePersistentRepository());
}

void BudsDomainTests::MigratesLegacySettingsRepository()
{
    Core::Settings::MemoryRepository current;
    Core::Settings::MemoryRepository legacy;
    legacy.Write("auto_run", true);
    legacy.Write("device_address", QVariant::fromValue<qulonglong>(0x12345678));
    legacy.Write("abi_version", Core::Settings::kFieldsAbiVersion);

    QVERIFY(Core::Settings::Details::MigrateLegacySettings(current, legacy));
    QCOMPARE(current.Read("auto_run").toBool(), true);
    QCOMPARE(current.Read("device_address").toULongLong(), qulonglong{0x12345678});
    QCOMPARE(current.Read("abi_version").toUInt(), Core::Settings::kFieldsAbiVersion);
}

void BudsDomainTests::PreservesExistingSettingsDuringMigration()
{
    Core::Settings::MemoryRepository current;
    Core::Settings::MemoryRepository legacy;
    current.Write("auto_run", false);
    legacy.Write("abi_version", Core::Settings::kFieldsAbiVersion);
    legacy.Write("auto_run", true);
    legacy.Write("language_locale", QStringLiteral("zh_TW"));

    QVERIFY(Core::Settings::Details::MigrateLegacySettings(current, legacy));
    QCOMPARE(current.Read("auto_run").toBool(), false);
    QCOMPARE(current.Read("language_locale").toString(), QStringLiteral("zh_TW"));

    current.Write("auto_run", true);
    QVERIFY(!Core::Settings::Details::MigrateLegacySettings(current, legacy));
    QCOMPARE(current.Read("auto_run").toBool(), true);
}

void BudsDomainTests::RollsBackFailedSettingsMigration()
{
    FailingSyncRepository current;
    Core::Settings::MemoryRepository legacy;
    legacy.Write("abi_version", Core::Settings::kFieldsAbiVersion);
    legacy.Write("auto_run", true);

    QVERIFY(!Core::Settings::Details::MigrateLegacySettings(current, legacy));
    QVERIFY(current.Keys().isEmpty());
}

void BudsDomainTests::PropagatesQuickConnectSettings()
{
    auto repository = std::make_unique<Core::Settings::MemoryRepository>();
    repository->Write("abi_version", Core::Settings::kFieldsAbiVersion);
    repository->Write("tray_quick_connect_enabled", true);
    repository->Write("tray_quick_connect_device_id", "{A}");
    repository->Write("audio_auto_connect_enabled", true);
    Core::Settings::SetRepository(std::move(repository));

    QCOMPARE(Core::Settings::Load(), Core::Settings::LoadResult::Successful);

    RecordingSettingsObserver observer;
    Core::Settings::SetApplyObserver(&observer);
    Core::Settings::Apply();
    QVERIFY(observer.quickConnectEnabled);
    QCOMPARE(observer.quickConnectEnabledChanges, 1);
    QCOMPARE(observer.quickConnectDeviceId, QString{"{A}"});
    QCOMPARE(observer.quickConnectDeviceChanges, 1);
    QVERIFY(observer.audioAutoConnectEnabled);
    QCOMPARE(observer.audioAutoConnectChanges, 1);

    Core::Settings::SetApplyObserver(nullptr);
    Core::Settings::SetRepository(Core::Settings::CreatePersistentRepository());
}

void BudsDomainTests::RejectsNullSettingsRepository()
{
    auto repository = std::make_unique<Core::Settings::MemoryRepository>();
    repository->Write("abi_version", Core::Settings::kFieldsAbiVersion);
    repository->Write("auto_run", true);
    Core::Settings::SetRepository(std::move(repository));

    Core::Settings::SetRepository(nullptr);

    QCOMPARE(Core::Settings::Load(), Core::Settings::LoadResult::Successful);
    QVERIFY(Core::Settings::GetCurrent().auto_run);
    Core::Settings::SetRepository(Core::Settings::CreatePersistentRepository());
}

void BudsDomainTests::ConvertsTaskbarGeometryAcrossDpiBoundaries()
{
    // Reproduces issue #217: one 2560x1440 monitor at 125% display scaling. Win32 reports
    // physical pixels, while QWidget geometry is expressed in device-independent pixels.
    const auto layout =
        Gui::TaskbarGeometry::CalculateLayout(QSize{2560, 50}, QRect{160, 0, 2325, 50}, 120, true);

    QCOMPARE(layout.statusLogical, QRect(1988, 0, 60, 40));
    QCOMPARE(layout.taskButtonsNative, QRect(160, 0, 2325, 50));

    QCOMPARE(Gui::TaskbarGeometry::LogicalToNative(layout.statusLogical.right() + 1, 120), 2560);

    const auto restored =
        Gui::TaskbarGeometry::RestoreTaskButtons(QSize{2560, 50}, layout.taskButtonsNative, true);
    QCOMPARE(restored, QRect(160, 0, 2400, 50));

    const auto vertical =
        Gui::TaskbarGeometry::CalculateLayout(QSize{50, 1440}, QRect{0, 120, 50, 1270}, 120, false);
    QCOMPARE(vertical.statusLogical, QRect(0, 1112, 40, 40));
    QCOMPARE(vertical.taskButtonsNative, QRect(0, 120, 50, 1270));
}

void BudsDomainTests::TreatsInaccessibleInstanceMutexAsRunning()
{
    const auto pid = QCoreApplication::applicationPid();

    // A fresh name is the first instance; opening it again reports the running one.
    const auto freeName = QString{"VivoPodsDesktopTests_Free_%1"}.arg(pid);
    QVERIFY(Utils::Process::SingleInstance(freeName));
    QVERIFY(!Utils::Process::SingleInstance(freeName));

    // Reproduces issues #50, #158, #164 and #247: the running instance was started elevated, so a
    // non-elevated launch may not open its mutex and gets ERROR_ACCESS_DENIED instead of
    // ERROR_ALREADY_EXISTS. A DACL that only grants SYSTEM access stands in for that here.
    const auto deniedName = QString{"VivoPodsDesktopTests_Denied_%1"}.arg(pid);
    const auto deniedMutexName = ("Global\\" + deniedName + "_InstanceMutex").toStdWString();

    PSECURITY_DESCRIPTOR descriptor = nullptr;
    QVERIFY(ConvertStringSecurityDescriptorToSecurityDescriptorW(
        L"D:P(A;;GA;;;SY)", SDDL_REVISION_1, &descriptor, nullptr));
    SECURITY_ATTRIBUTES attributes{sizeof(attributes), descriptor, FALSE};
    HANDLE owner = CreateMutexW(&attributes, FALSE, deniedMutexName.c_str());
    LocalFree(descriptor);
    QVERIFY(owner != nullptr);

    QVERIFY(CreateMutexW(nullptr, FALSE, deniedMutexName.c_str()) == nullptr);
    QCOMPARE(GetLastError(), static_cast<DWORD>(ERROR_ACCESS_DENIED));
    QVERIFY(!Utils::Process::SingleInstance(deniedName));

    CloseHandle(owner);
}

void BudsDomainTests::LaysThePopupOutAsModules()
{
    using namespace Gui;

    const auto full = LayoutPopup({.batteries = true, .noise = true, .phone = true, .watch = true});
    const auto modules = full.Modules();
    QCOMPARE(modules.size(), 5);
    for (qsizetype i = 0; i < modules.size(); ++i) {
        // Full width inside the panel's padding, stacked one gap apart.
        QCOMPARE(modules[i].left(), PopupMetrics::kPadding);
        QCOMPARE(modules[i].right() + 1, PopupMetrics::kWidth - PopupMetrics::kPadding);
        if (i > 0) {
            QCOMPARE(modules[i].top(), modules[i - 1].bottom() + 1 + PopupMetrics::kGap);
        }
    }
    QVERIFY(modules.front().top() > full.status.bottom());
    QVERIFY(!full.close.intersects(full.title));
    QCOMPARE(full.cardHeight, modules.back().bottom() + 1 + PopupMetrics::kPadding);
    QCOMPARE(full.cardHeight, MaxPopupHeight());
    QVERIFY(full.earbuds.contains(full.scene));
    QVERIFY(full.noise->contains(full.noiseTitle));
    QVERIFY(full.noise->contains(full.noiseControl));
    QVERIFY(!full.noiseTitle.intersects(full.noiseControl));
    // The watch sits right under the phone.
    QCOMPARE(full.phone->height(), PopupMetrics::kPhoneHeight);
    QCOMPARE(full.watch->height(), PopupMetrics::kWatchHeight);
    QCOMPARE(full.watch->top(), full.phone->bottom() + 1 + PopupMetrics::kGap);
    QCOMPARE(modules.back(), *full.watch);

    // The watch adds its module to the phone's.
    const auto phoneOnly = LayoutPopup({.batteries = true, .noise = true, .phone = true});
    QVERIFY(!phoneOnly.watch.has_value());
    QCOMPARE(
        phoneOnly.cardHeight + PopupMetrics::kWatchHeight + PopupMetrics::kGap, full.cardHeight);

    // Only the earbuds module is always there.
    const auto bare = LayoutPopup({});
    QCOMPARE(bare.Modules().size(), 1);
    QVERIFY(!bare.batteries && !bare.noise && !bare.phone && !bare.watch && !bare.bindButton);
    QVERIFY(bare.cardHeight < full.cardHeight);

    const auto bind = LayoutPopup({.bindButton = true});
    QVERIFY(bind.bindButton.has_value());
    QVERIFY(bind.earbuds.contains(*bind.bindButton));
    QVERIFY(!bind.bindButton->intersects(bind.scene));
    QVERIFY(bind.cardHeight > bare.cardHeight);
}

void BudsDomainTests::PresentsTheDeviceRingsPhoneFirst()
{
    using namespace Gui;

    MainWindowPresentation earbuds;
    earbuds.deviceModel = Core::Buds::Model::TWS_5e;
    earbuds.leftBattery = {.visible = true, .value = 100, .badge = BatteryBadge::Left};
    earbuds.rightBattery = {
        .visible = true, .charging = true, .value = 90, .badge = BatteryBadge::Right};
    earbuds.caseBattery = {.visible = false, .badge = BatteryBadge::Case};

    const PhoneView phone{
        .bound = true,
        .connected = true,
        .status = Core::Phone::Status{.battery = 76, .charging = true},
    };
    const auto rings = PresentDeviceRings(earbuds, phone, {});
    QCOMPARE(rings.size(), size_t{3});
    QVERIFY((rings[0] == DeviceRingPresentation{DeviceGlyph::Phone, 76, true}));
    QVERIFY((rings[1] == DeviceRingPresentation{DeviceGlyph::LeftEarbud, 100, false}));
    QVERIFY((rings[2] == DeviceRingPresentation{DeviceGlyph::RightEarbud, 90, true}));

    // A phone away or not yet reporting has no ring; nor have earbuds that are not connected.
    QCOMPARE(PresentDeviceRings(earbuds, {.bound = true}, {}).size(), size_t{2});
    QCOMPARE(PresentDeviceRings({}, phone, {}).size(), size_t{1});
    QVERIFY(PresentDeviceRings({}, {}, {}).empty());

    // The watch's ring follows the phone's, while the phone is connected to it and it reported
    // a battery.
    const WatchView watch{
        .present = true, .connected = true, .name = "vivo WATCH GT2", .battery = 80};
    const auto withWatch = PresentDeviceRings(earbuds, phone, watch);
    QCOMPARE(withWatch.size(), size_t{4});
    QVERIFY((withWatch[0] == DeviceRingPresentation{DeviceGlyph::Phone, 76, true}));
    QVERIFY((withWatch[1] == DeviceRingPresentation{DeviceGlyph::Watch, 80, false}));
    QVERIFY((withWatch[2] == DeviceRingPresentation{DeviceGlyph::LeftEarbud, 100, false}));
    auto noBattery = watch;
    noBattery.battery.reset();
    QCOMPARE(PresentDeviceRings(earbuds, phone, noBattery).size(), size_t{3});
    auto away = watch;
    away.connected = false;
    QCOMPARE(PresentDeviceRings(earbuds, phone, away).size(), size_t{3});
    QCOMPARE(PresentDeviceRings({}, {}, watch).size(), size_t{1});
}

QTEST_GUILESS_MAIN(BudsDomainTests)

#include "BudsDomainTests.moc"
