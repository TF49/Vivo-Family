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

#include <QtTest>

#include "Source/Watcher/WatcherPolicy.h"

using Watcher::Action;
using Watcher::Policy;

class WatcherPolicyTests : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void LaunchesWhenBluetoothIsOnAtStart()
    {
        Policy policy;
        QCOMPARE(policy.Evaluate(true, false, 0), Action::LaunchApp);
    }

    void LeavesARunningProgramAlone()
    {
        Policy policy;
        QCOMPARE(policy.Evaluate(true, true, 0), Action::None);
        QCOMPARE(policy.Evaluate(true, true, 2'000), Action::None);
    }

    void DoesNothingWhenBluetoothIsOffAtStart()
    {
        Policy policy;
        QCOMPARE(policy.Evaluate(false, false, 0), Action::None);
        // A copy the user starts while Bluetooth is off is not closed.
        QCOMPARE(policy.Evaluate(false, true, 2'000), Action::None);
    }

    void LaunchesWhenBluetoothTurnsOn()
    {
        Policy policy;
        policy.Evaluate(false, false, 0);
        QCOMPARE(policy.Evaluate(true, false, 1'000), Action::LaunchApp);
    }

    void QuitsOnceWhenBluetoothTurnsOff()
    {
        Policy policy;
        policy.Evaluate(true, true, 0);
        QCOMPARE(policy.Evaluate(false, true, 1'000), Action::QuitApp);
        QCOMPARE(policy.Evaluate(false, true, 3'000), Action::None);
    }

    // Strict sync: a program that exits while Bluetooth is on, for whatever reason, comes back.
    void RelaunchesAfterItExitsWhileBluetoothIsOn()
    {
        Policy policy;
        QCOMPARE(policy.Evaluate(true, false, 0), Action::LaunchApp);
        QCOMPARE(policy.Evaluate(true, true, 60'000), Action::None);
        QCOMPARE(policy.Evaluate(true, false, 62'000), Action::LaunchApp);
        QCOMPARE(policy.RetryDelayMs(), uint64_t{0});
    }

    void BacksOffWhenItKeepsExitingRightAfterLaunch()
    {
        Policy policy;
        QCOMPARE(policy.Evaluate(true, false, 0), Action::LaunchApp);

        // Gone 2 s later: retried right away, then not again within 5 s.
        QCOMPARE(policy.Evaluate(true, false, 2'000), Action::LaunchApp);
        QCOMPARE(policy.RetryDelayMs(), Policy::kMinRetryDelayMs);
        QCOMPARE(policy.Evaluate(true, false, 4'000), Action::None);
        QCOMPARE(policy.Evaluate(true, false, 6'000), Action::None);
        QCOMPARE(policy.Evaluate(true, false, 7'000), Action::LaunchApp);
        QCOMPARE(policy.RetryDelayMs(), uint64_t{10'000});

        // The delay doubles up to the cap.
        uint64_t now = 7'000;
        for (int i = 0; i < 10; ++i) {
            now += policy.RetryDelayMs();
            QCOMPARE(policy.Evaluate(true, false, now), Action::LaunchApp);
        }
        QCOMPARE(policy.RetryDelayMs(), Policy::kMaxRetryDelayMs);
    }

    void BackoffResetsAfterAStableRun()
    {
        Policy policy;
        policy.Evaluate(true, false, 0);
        policy.Evaluate(true, false, 2'000);
        QVERIFY(policy.RetryDelayMs() > 0);

        QCOMPARE(policy.Evaluate(true, true, 2'000 + Policy::kStableMs), Action::None);
        QCOMPARE(policy.RetryDelayMs(), uint64_t{0});
    }

    void BackoffResetsWhenBluetoothTurnsOff()
    {
        Policy policy;
        policy.Evaluate(true, false, 0);
        policy.Evaluate(true, false, 2'000);
        QVERIFY(policy.RetryDelayMs() > 0);

        policy.Evaluate(false, false, 3'000);
        QCOMPARE(policy.Evaluate(true, false, 4'000), Action::LaunchApp);
        QCOMPARE(policy.RetryDelayMs(), uint64_t{0});
    }
};

QTEST_APPLESS_MAIN(WatcherPolicyTests)

#include "WatcherPolicyTests.moc"
