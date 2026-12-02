//
// AirPodsDesktop - AirPods Desktop User Experience Enhancement Program.
// Copyright (C) 2021-2022 SpriteOvO
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//

#include "AutoStart.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSettings>

#include <Config.h>
#include "../Logger.h"
#include "OS/Windows.h"

namespace Core::AutoStart {

namespace {

// The `Run` value keeps the name earlier versions used for the main program, so turning this on
// also replaces an old "launch the main program at sign-in" entry with the watcher.
QSettings RunKey()
{
    return QSettings{
        "HKEY_CURRENT_USER\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run",
        QSettings::Registry64Format};
}

QString WatcherPath()
{
    return QDir{QCoreApplication::applicationDirPath()}.absoluteFilePath(
        QString::fromWCharArray(Config::Launch::WatcherExecutable));
}

bool IsWatcherRunning()
{
    HANDLE mutex = OpenMutexW(SYNCHRONIZE, FALSE, Config::Launch::WatcherInstanceMutex);
    if (mutex != nullptr) {
        CloseHandle(mutex);
        return true;
    }
    return GetLastError() == ERROR_ACCESS_DENIED;
}

void StartWatcher(const QString &watcherPath)
{
    if (IsWatcherRunning()) {
        return;
    }

    const auto nativePath = QDir::toNativeSeparators(watcherPath).toStdWString();
    const auto directory =
        QDir::toNativeSeparators(QFileInfo{watcherPath}.absolutePath()).toStdWString();
    std::wstring commandLine = L"\"" + nativePath + L"\"";

    STARTUPINFOW startupInfo{.cb = sizeof(STARTUPINFOW)};
    PROCESS_INFORMATION processInfo{};
    if (!CreateProcessW(
            nativePath.c_str(), commandLine.data(), nullptr, nullptr, FALSE, 0, nullptr,
            directory.c_str(), &startupInfo, &processInfo))
    {
        LOG(Warn, "Start the Bluetooth watcher failed. Error: {}", GetLastError());
        return;
    }
    CloseHandle(processInfo.hThread);
    CloseHandle(processInfo.hProcess);
    LOG(Info, "Started the Bluetooth watcher. PID: {}", processInfo.dwProcessId);
}

void StopWatcher()
{
    HANDLE event = OpenEventW(EVENT_MODIFY_STATE, FALSE, Config::Launch::WatcherStopEvent);
    if (event == nullptr) {
        return;
    }
    SetEvent(event);
    CloseHandle(event);
    LOG(Info, "Asked the Bluetooth watcher to stop.");
}

class WindowsService final : public Service
{
public:
    void SetEnabled(bool enabled) override
    {
        auto registry = RunKey();

        if (enabled) {
            const auto watcherPath = WatcherPath();
            if (!QFileInfo::exists(watcherPath)) {
                LOG(Warn, "The Bluetooth watcher is missing: '{}'", watcherPath);
                registry.remove(Config::ProgramName);
                return;
            }
            registry.setValue(
                Config::ProgramName, QString{"\"%1\""}.arg(QDir::toNativeSeparators(watcherPath)));
            StartWatcher(watcherPath);
        }
        else {
            registry.remove(Config::ProgramName);
            StopWatcher();
        }
    }
};

} // namespace

std::unique_ptr<Service> CreateAutoStartService()
{
    return std::make_unique<WindowsService>();
}

} // namespace Core::AutoStart
