#pragma once
// "Clean RAM": clears the Windows memory lists that Mem Reduct clears, with the same
// NtSetSystemInformation calls in the same order. Every step needs administrator rights, so the tray app
// starts itself elevated with `--purge-ram <areas>` (one UAC prompt per click) and that short-lived
// process runs the steps; the tray app measures the freed memory before and after.
// This header is free of <windows.h> so the step plan and formatting can be tested standalone.
#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>

namespace ram_purge {

enum Area : unsigned {
    kWorkingSets = 1u << 0,          // trims the working set of every process
    kFileCache = 1u << 1,            // system file cache
    kModifiedList = 1u << 2,         // writes modified pages out; can stall the PC for up to a minute
    kStandbyList = 1u << 3,          // drops every cached standby page; can stall the PC for up to a minute
    kLowPriorityStandby = 1u << 4,   // standby pages of priority 0 only
    kRegistryCache = 1u << 5,        // Windows 8.1 and later
    kCombineLists = 1u << 6,         // Windows 10 and later
};
constexpr unsigned kAllAreas = 0x7Fu;
constexpr unsigned kHeavyAreas = kModifiedList | kStandbyList;
constexpr unsigned kSafeAreas = kAllAreas & ~kHeavyAreas;

// The safe lists always; the standby and modified lists only when the user opted in.
inline unsigned AreasFor(bool includeHeavy) { return kSafeAreas | (includeHeavy ? kHeavyAreas : 0u); }

// SYSTEM_INFORMATION_CLASS values and SystemMemoryListInformation commands, as Mem Reduct 3.5.2 passes them.
constexpr int kSystemMemoryListInformation = 80;
constexpr int kSystemRegistryReconciliationInformation = 155;
constexpr int kSystemCombinePhysicalMemoryInformation = 130;
constexpr int kMemoryEmptyWorkingSets = 2;
constexpr int kMemoryFlushModifiedList = 3;
constexpr int kMemoryPurgeStandbyList = 4;
constexpr int kMemoryPurgeLowPriorityStandbyList = 5;

enum class StepKind { MemoryListCommand, FileCache, RegistryReconcile, CombineLists };

struct Step {
    unsigned area;
    StepKind kind;
    int command;  // SystemMemoryListInformation command; 0 for the other kinds
};

// Mem Reduct's order: modified pages are flushed before the standby list is purged, so they are purged too.
inline std::vector<Step> PlanSteps(unsigned areas) {
    static const Step kOrder[] = {
        { kWorkingSets, StepKind::MemoryListCommand, kMemoryEmptyWorkingSets },
        { kFileCache, StepKind::FileCache, 0 },
        { kModifiedList, StepKind::MemoryListCommand, kMemoryFlushModifiedList },
        { kStandbyList, StepKind::MemoryListCommand, kMemoryPurgeStandbyList },
        { kLowPriorityStandby, StepKind::MemoryListCommand, kMemoryPurgeLowPriorityStandbyList },
        { kRegistryCache, StepKind::RegistryReconcile, 0 },
        { kCombineLists, StepKind::CombineLists, 0 },
    };
    std::vector<Step> steps;
    for (const Step& s : kOrder)
        if (areas & s.area) steps.push_back(s);
    return steps;
}

// Reads the areas after `--purge-ram` in a command line; unknown bits are dropped, 0 means nothing to do.
inline unsigned ParseAreas(const wchar_t* cmdLine) {
    const wchar_t* p = cmdLine ? std::wcsstr(cmdLine, L"--purge-ram") : nullptr;
    if (!p) return 0;
    return static_cast<unsigned>(std::wcstoul(p + 11, nullptr, 10)) & kAllAreas;
}

enum class Outcome { Done, Partial, Failed, Cancelled };

// The elevated process exits with the areas whose step failed; anything else (a crash code) failed whole.
inline Outcome OutcomeFromExitCode(unsigned areas, unsigned long exitCode) {
    if (exitCode == 0) return Outcome::Done;
    if (exitCode > kAllAreas || (exitCode & areas) == areas) return Outcome::Failed;
    return Outcome::Partial;
}

// "350 MB", "1.2 GB"; a negative difference (other apps grew meanwhile) shows as 0 MB.
inline std::wstring FormatFreed(long long freedMb) {
    if (freedMb < 0) freedMb = 0;
    wchar_t buf[32];
    if (freedMb >= 1024) std::swprintf(buf, 32, L"%.1f GB", freedMb / 1024.0);
    else std::swprintf(buf, 32, L"%lld MB", freedMb);
    return buf;
}

#ifdef _WIN32
// Elevated side: enables the two privileges and runs the steps; returns the areas that failed.
int RunElevated(unsigned areas);
// Tray side: starts the elevated process on a background thread. When it ends (or UAC is declined),
// posts `msg` to `notify` with WPARAM = Outcome and LPARAM = freed MB. Returns false if one is running.
bool Start(void* notify, unsigned msg, unsigned areas);
bool Running();
#endif

}  // namespace ram_purge
