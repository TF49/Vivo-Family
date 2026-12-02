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

//
// The Bluetooth watcher: a small, windowless program that runs from sign-in instead of the main
// program. It follows the state of the Bluetooth radios, launches the main program when Bluetooth
// turns on and asks it to quit when Bluetooth turns off. It deliberately does not use Qt, so it
// stays a few megabytes in memory.
//

#if !defined _WIN32
    #error "The Bluetooth watcher is Windows only."
#endif

#include <Windows.h>
#include <share.h>

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <format>
#include <string>
#include <string_view>
#include <vector>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Devices.Enumeration.h>
#include <winrt/Windows.Devices.Radios.h>

#include <Config.h>
#include "WatcherPolicy.h"

#pragma comment(lib, "WindowsApp.lib")

namespace {

using namespace winrt::Windows::Devices::Enumeration;
using namespace winrt::Windows::Devices::Radios;

// Radios report a burst of changes while an adapter starts, stops or the system resumes from
// sleep. Act only after the state has been quiet for this long, so a short flicker neither quits
// nor relaunches the main program.
constexpr DWORD kSettleMilliseconds = 1500;
// While Bluetooth is on, how often to make sure the main program is still running.
constexpr DWORD kCheckMilliseconds = 2000;
constexpr std::uintmax_t kMaxLogBytes = 512 * 1024;

class UniqueHandle
{
public:
    UniqueHandle() = default;
    explicit UniqueHandle(HANDLE handle) : _handle{handle} {}
    UniqueHandle(const UniqueHandle &) = delete;
    UniqueHandle &operator=(const UniqueHandle &) = delete;
    ~UniqueHandle()
    {
        Reset();
    }

    void Reset(HANDLE handle = nullptr)
    {
        if (_handle != nullptr) {
            CloseHandle(_handle);
        }
        _handle = handle;
    }

    HANDLE Get() const
    {
        return _handle;
    }
    explicit operator bool() const
    {
        return _handle != nullptr;
    }

private:
    HANDLE _handle{nullptr};
};

std::string ToUtf8(std::wstring_view text)
{
    if (text.empty()) {
        return {};
    }
    const int size = WideCharToMultiByte(
        CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(
        CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size, nullptr,
        nullptr);
    return result;
}

std::filesystem::path ExecutableDirectory()
{
    std::wstring buffer(MAX_PATH, L'\0');
    for (;;) {
        const DWORD length =
            GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (length < buffer.size()) {
            buffer.resize(length);
            break;
        }
        buffer.resize(buffer.size() * 2);
    }
    return std::filesystem::path{buffer}.parent_path();
}

class Log
{
public:
    static void Open()
    {
        wchar_t *localAppData = nullptr;
        size_t length = 0;
        if (_wdupenv_s(&localAppData, &length, L"LOCALAPPDATA") != 0 || localAppData == nullptr) {
            return;
        }
        std::filesystem::path directory = std::filesystem::path{localAppData} / CONFIG_PROGRAM_NAME;
        free(localAppData);

        std::error_code error;
        std::filesystem::create_directories(directory, error);
        const auto path = directory / CONFIG_PROGRAM_NAME "Watcher.log";

        // Keep the log small: start over once it grows past the limit.
        const auto size = std::filesystem::file_size(path, error);
        const bool truncate = !error && size > kMaxLogBytes;
        _file = _wfsopen(path.c_str(), truncate ? L"w" : L"a", _SH_DENYWR);
    }

    static void Write(std::string_view message)
    {
        if (_file == nullptr) {
            return;
        }
        SYSTEMTIME now{};
        GetLocalTime(&now);
        const auto line = std::format(
            "[{:04}-{:02}-{:02} {:02}:{:02}:{:02}.{:03}] {}\n", now.wYear, now.wMonth, now.wDay,
            now.wHour, now.wMinute, now.wSecond, now.wMilliseconds, message);
        std::fwrite(line.data(), 1, line.size(), _file);
        std::fflush(_file);
    }

private:
    static inline FILE *_file{nullptr};
};

// The copy this watcher launched last. It takes a moment to create its instance mutex, so until
// then this handle is what tells that it is still starting rather than gone.
UniqueHandle launchedProcess;

bool IsMainProgramRunning()
{
    if (launchedProcess && WaitForSingleObject(launchedProcess.Get(), 0) == WAIT_TIMEOUT) {
        return true;
    }
    UniqueHandle mutex{OpenMutexW(SYNCHRONIZE, FALSE, Config::Launch::MainInstanceMutex)};
    // A copy started elevated owns a mutex we may not open; that still means it is running.
    return mutex || GetLastError() == ERROR_ACCESS_DENIED;
}

void LaunchMainProgram()
{
    const auto directory = ExecutableDirectory();
    const auto executable = directory / Config::Launch::MainExecutable;
    // CreateProcessW may write into the command line buffer, so it must be mutable.
    std::wstring commandLine = L"\"" + executable.wstring() + L"\"";

    STARTUPINFOW startupInfo{.cb = sizeof(STARTUPINFOW)};
    PROCESS_INFORMATION processInfo{};
    if (!CreateProcessW(
            executable.c_str(), commandLine.data(), nullptr, nullptr, FALSE, 0, nullptr,
            directory.c_str(), &startupInfo, &processInfo))
    {
        Log::Write(
            std::format(
                "Launching '{}' failed. Error: {}", ToUtf8(executable.wstring()), GetLastError()));
        return;
    }
    CloseHandle(processInfo.hThread);
    launchedProcess.Reset(processInfo.hProcess);
    Log::Write(std::format("Launched the main program. PID: {}", processInfo.dwProcessId));
}

void RequestMainProgramQuit()
{
    UniqueHandle event{OpenEventW(EVENT_MODIFY_STATE, FALSE, Config::Launch::QuitRequestEvent)};
    if (!event) {
        Log::Write(
            std::format("Main program is not listening, nothing to quit ({}).", GetLastError()));
        return;
    }
    SetEvent(event.Get());
    Log::Write("Asked the main program to quit.");
}

// Follows every Bluetooth radio of the system. Callbacks run on WinRT thread-pool threads and only
// signal events; all the work happens on the main thread.
class RadioMonitor
{
public:
    RadioMonitor(HANDLE rescanEvent, HANDLE changedEvent)
        : _rescanEvent{rescanEvent}, _changedEvent{changedEvent}
    {
        // Adapters can appear late at sign-in or come and go (USB dongles, Device Manager), so
        // watch the radio device interfaces and take a fresh look at the radios on every change.
        _deviceWatcher = DeviceInformation::CreateWatcher(Radio::GetDeviceSelector());
        _deviceWatcher.Added([this](auto &&, auto &&) { SetEvent(_rescanEvent); });
        _deviceWatcher.Updated([this](auto &&, auto &&) { SetEvent(_rescanEvent); });
        _deviceWatcher.Removed([this](auto &&, auto &&) { SetEvent(_rescanEvent); });
        _deviceWatcher.EnumerationCompleted([this](auto &&, auto &&) { SetEvent(_rescanEvent); });
        _deviceWatcher.Start();
    }

    ~RadioMonitor()
    {
        try {
            _deviceWatcher.Stop();
        }
        catch (const winrt::hresult_error &) {
            // Stopping a watcher that already stopped or aborted throws; nothing to clean up.
        }
    }

    void Rescan()
    {
        try {
            std::vector<Subscription> radios;
            for (const auto &radio : Radio::GetRadiosAsync().get()) {
                if (radio.Kind() != RadioKind::Bluetooth) {
                    continue;
                }
                auto revoker = radio.StateChanged(
                    winrt::auto_revoke, [this](auto &&, auto &&) { SetEvent(_changedEvent); });
                radios.push_back({radio, std::move(revoker)});
            }
            _radios = std::move(radios);
        }
        catch (const winrt::hresult_error &ex) {
            Log::Write(
                std::format(
                    "Enumerating radios failed. Code: {:#x}, Message: {}",
                    static_cast<uint32_t>(ex.code()), winrt::to_string(ex.message())));
        }
    }

    bool AnyBluetoothOn() const
    {
        for (const auto &subscription : _radios) {
            try {
                if (subscription.radio.State() == RadioState::On) {
                    return true;
                }
            }
            catch (const winrt::hresult_error &) {
                // The adapter went away under us; the device watcher triggers a rescan.
            }
        }
        return false;
    }

    size_t BluetoothRadioCount() const
    {
        return _radios.size();
    }

private:
    struct Subscription {
        Radio radio;
        Radio::StateChanged_revoker revoker;
    };

    HANDLE _rescanEvent, _changedEvent;
    DeviceWatcher _deviceWatcher{nullptr};
    std::vector<Subscription> _radios;
};

int Run()
{
    // Owned until the process exits; a second copy sees it and leaves.
    UniqueHandle instance{CreateMutexW(nullptr, FALSE, Config::Launch::WatcherInstanceMutex)};
    if (!instance || GetLastError() == ERROR_ALREADY_EXISTS) {
        return 0;
    }

    Log::Open();
    Log::Write(std::format("Watcher started. Version: {}", CONFIG_VERSION_STRING));

    UniqueHandle stopEvent{CreateEventW(nullptr, TRUE, FALSE, Config::Launch::WatcherStopEvent)};
    UniqueHandle rescanEvent{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    UniqueHandle changedEvent{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    if (!stopEvent || !rescanEvent || !changedEvent) {
        Log::Write(std::format("Creating events failed. Error: {}", GetLastError()));
        return 1;
    }
    // A stop request left over from an earlier session must not end this one.
    ResetEvent(stopEvent.Get());

    winrt::init_apartment(winrt::apartment_type::multi_threaded);

    Watcher::Policy policy;
    {
        RadioMonitor monitor{rescanEvent.Get(), changedEvent.Get()};
        monitor.Rescan();

        const HANDLE handles[] = {stopEvent.Get(), rescanEvent.Get(), changedEvent.Get()};
        bool pending = true;
        bool bluetoothOn = false;
        bool settledOnce = false;

        for (;;) {
            // Settle a burst of radio changes first; otherwise keep checking on the main program
            // while Bluetooth is on, and sleep until the next change while it is off.
            const DWORD timeout = pending       ? kSettleMilliseconds
                                  : bluetoothOn ? kCheckMilliseconds
                                                : INFINITE;
            const DWORD result = WaitForMultipleObjects(
                static_cast<DWORD>(std::size(handles)), handles, FALSE, timeout);

            if (result == WAIT_OBJECT_0) {
                Log::Write("Stop requested.");
                break;
            }
            if (result == WAIT_OBJECT_0 + 1) {
                monitor.Rescan();
                pending = true;
            }
            else if (result == WAIT_OBJECT_0 + 2) {
                pending = true;
            }
            else if (result == WAIT_TIMEOUT) {
                if (pending) {
                    pending = false;
                    const bool on = monitor.AnyBluetoothOn();
                    if (on != bluetoothOn || !settledOnce) {
                        Log::Write(
                            std::format(
                                "Bluetooth is {} ({} radio(s)).", on ? "on" : "off",
                                monitor.BluetoothRadioCount()));
                    }
                    bluetoothOn = on;
                    settledOnce = true;
                }

                const bool running = IsMainProgramRunning();
                switch (policy.Evaluate(bluetoothOn, running, GetTickCount64())) {
                case Watcher::Action::LaunchApp:
                    if (policy.RetryDelayMs() > 0) {
                        Log::Write(
                            std::format(
                                "Main program keeps exiting; next retry no sooner than {} s.",
                                policy.RetryDelayMs() / 1000));
                    }
                    LaunchMainProgram();
                    break;
                case Watcher::Action::QuitApp:
                    RequestMainProgramQuit();
                    break;
                case Watcher::Action::None:
                    break;
                }
            }
            else {
                Log::Write(std::format("Waiting failed. Error: {}", GetLastError()));
                break;
            }
        }
    }

    Log::Write("Watcher exited.");
    return 0;
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    try {
        return Run();
    }
    catch (const winrt::hresult_error &ex) {
        Log::Write(
            std::format(
                "Unhandled WinRT error. Code: {:#x}, Message: {}", static_cast<uint32_t>(ex.code()),
                winrt::to_string(ex.message())));
    }
    catch (const std::exception &ex) {
        Log::Write(std::format("Unhandled error: {}", ex.what()));
    }
    return 1;
}
