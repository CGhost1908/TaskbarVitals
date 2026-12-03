#pragma once
// Unified Windows 11 Native Fluent Control Center Hub for Taskbar Vitals.
// Merges Overview, Devices & History, System Vitals, Live Appearance Preview, and Settings
// into a single Direct2D / Mica Alt left-rail application window.
#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

#include "devices.h"
#include "fluent_ui.h"
#include "history_model.h"
#include "panel.h"
#include "widget.h"

namespace dashboard {

constexpr int kTabOverview = 0;
constexpr int kTabDevices = 1;
constexpr int kTabVitals = 2;
constexpr int kTabAppearance = 3;
constexpr int kTabSettings = 4;

// Live hardware snapshot displayed in the dashboard's System Vitals tab and Overview quick strip.
struct VitalsSnapshot {
    int cpuPct = -1;
    int cpuTempC = -1;
    int cpuWatts = -1;
    int ramPct = -1;
    double ramUsedGb = 0.0;
    double ramTotalGb = 0.0;
    bool ramCleaning = false;  // "Clean RAM" is waiting for UAC or running

    bool gpuAvailable = false;
    std::wstring gpuName;
    int gpuPct = -1;
    int gpuTempC = -1;
    int gpuWatts = -1;
    int gpuClockMhz = -1;
    int vramClockMhz = -1;
    int vramPct = -1;
    double vramUsedGb = 0.0;
    double vramTotalGb = 0.0;

    bool diskAvailable = false;
    std::wstring diskName;
    std::wstring diskDrive;
    int diskTempC = -1;
    int diskPct = -1;
    double diskReadMBs = 0.0;
    double diskWriteMBs = 0.0;
    double diskFreeGb = 0.0;
    double diskTotalGb = 0.0;

    bool netAvailable = false;
    std::wstring netDownFull;
    std::wstring netUpFull;
    bool netTesting = false;
    bool netTestDone = false;
    bool netTestFailed = false;
    std::wstring netTestDown;
    std::wstring netTestUp;

    bool batPresent = false;
    int batPct = -1;
    bool batCharging = false;
    bool batAcOnline = false;
    bool batHasWatts = false;
    std::wstring batWattsText;
    std::wstring batRemainingText;
    std::uint32_t batRemainingMwh = 0;
    std::uint32_t batMaxMwh = 0;

    std::vector<int> cpuHist, ramHist, gpuHist, vramHist, diskHist, netHist, batHist;
};

struct PreviewState {
    std::vector<WidgetItem> items;
    bool light = false;
    bool customIcons = true;
    bool ringStyle = false;
    bool twoRows = false;
    bool stacked = false;
    bool showPercentSign = true;
    bool brandColors = false;
    bool systemColors = false;
};

struct HubHost {
    void (*buildSettings)(panel::Model& out) = nullptr;
    bool (*buildSubpage)(UINT popupId, panel::SubpageModel& out) = nullptr;
    void (*runCommand)(UINT cmd) = nullptr;
    bool (*submitInput)(UINT popupId, UINT submitTag, const std::wstring& value, std::wstring& errorOut) = nullptr;
    void (*buildPreview)(PreviewState& out) = nullptr;
    void (*speedTest)() = nullptr;
    void (*cleanRam)() = nullptr;
    void (*refreshNow)() = nullptr;
    bool (*light)() = nullptr;
    fluent::ThemePreset (*uiTheme)() = nullptr;
};

void SetHost(const HubHost& host);
void RefreshSettings();
void RefreshTheme();

// Shows or restores the Control Center Hub (`initialTab`: kTabOverview .. kTabSettings).
void Show(HWND owner = nullptr, int initialTab = kTabOverview);
void Close();
bool IsOpen();

void UpdateDevices(const std::vector<DeviceStatus>& devices, const battery_history::Store& store);
void UpdateVitals(const VitalsSnapshot& vitals);
void SetSpeedTestHandler(void (*fn)());
void SelectDevice(const std::wstring& key);

}  // namespace dashboard
