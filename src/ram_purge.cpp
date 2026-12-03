#include "ram_purge.h"

#include <windows.h>
#include <shellapi.h>
#include <objbase.h>

#include <atomic>
#include <thread>

namespace ram_purge {

namespace {

using NtSetSystemInformationFn = LONG(NTAPI*)(int infoClass, PVOID info, ULONG length);

// MEMORY_COMBINE_INFORMATION_EX: Mem Reduct passes it zeroed, 0x18 bytes on x64.
struct MemoryCombineInformationEx {
    HANDLE handle;
    ULONG_PTR pagesCombined;
    ULONG flags;
};
static_assert(sizeof(void*) != 8 || sizeof(MemoryCombineInformationEx) == 0x18, "layout of MEMORY_COMBINE_INFORMATION_EX");

std::atomic<bool> g_running{ false };

// The memory list commands need SeProfileSingleProcessPrivilege, the file cache SeIncreaseQuotaPrivilege.
bool EnablePrivileges() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) return false;
    struct {
        DWORD count;
        LUID_AND_ATTRIBUTES privileges[2];
    } tp{};
    tp.count = 2;
    bool ok = LookupPrivilegeValueW(nullptr, SE_PROF_SINGLE_PROCESS_NAME, &tp.privileges[0].Luid) &&
              LookupPrivilegeValueW(nullptr, SE_INCREASE_QUOTA_NAME, &tp.privileges[1].Luid);
    tp.privileges[0].Attributes = tp.privileges[1].Attributes = SE_PRIVILEGE_ENABLED;
    // AdjustTokenPrivileges succeeds even when a privilege is missing; that shows only in GetLastError.
    ok = ok && AdjustTokenPrivileges(token, FALSE, reinterpret_cast<PTOKEN_PRIVILEGES>(&tp), 0, nullptr, nullptr) &&
         GetLastError() == ERROR_SUCCESS;
    CloseHandle(token);
    return ok;
}

ULONGLONG AvailablePhys() {
    MEMORYSTATUSEX m{ sizeof(m) };
    return GlobalMemoryStatusEx(&m) ? m.ullAvailPhys : 0;
}

void Worker(HWND notify, UINT msg, unsigned areas) {
    const ULONGLONG before = AvailablePhys();
    Outcome outcome = Outcome::Failed;

    wchar_t exe[MAX_PATH]{};
    wchar_t args[32]{};
    swprintf(args, 32, L"--purge-ram %u", areas);
    HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const DWORD exeLen = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (exeLen > 0 && exeLen < MAX_PATH) {
        SHELLEXECUTEINFOW sei{ sizeof(sei) };
        sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
        sei.lpVerb = L"runas";
        sei.lpFile = exe;
        sei.lpParameters = args;
        sei.nShow = SW_HIDE;
        if (ShellExecuteExW(&sei) && sei.hProcess) {
            WaitForSingleObject(sei.hProcess, INFINITE);
            DWORD code = 1;
            if (GetExitCodeProcess(sei.hProcess, &code)) outcome = OutcomeFromExitCode(areas, code);
            CloseHandle(sei.hProcess);
        } else if (GetLastError() == ERROR_CANCELLED) {
            outcome = Outcome::Cancelled;
        }
    }
    if (SUCCEEDED(com)) CoUninitialize();

    const ULONGLONG after = AvailablePhys();
    const long long freedMb = (static_cast<long long>(after) - static_cast<long long>(before)) / (1024 * 1024);
    g_running = false;
    PostMessageW(notify, msg, static_cast<WPARAM>(outcome), static_cast<LPARAM>(freedMb));
}

}  // namespace

int RunElevated(unsigned areas) {
    areas &= kAllAreas;
    auto setInfo = reinterpret_cast<NtSetSystemInformationFn>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtSetSystemInformation")));
    if (!setInfo || !EnablePrivileges()) return static_cast<int>(areas);

    unsigned failed = 0;
    for (const Step& s : PlanSteps(areas)) {
        bool ok = false;
        switch (s.kind) {
            case StepKind::MemoryListCommand: {
                int command = s.command;
                ok = setInfo(kSystemMemoryListInformation, &command, sizeof(command)) >= 0;
                break;
            }
            case StepKind::FileCache:
                // The documented wrapper for what Mem Reduct does by hand: SystemFileCacheInformationEx with
                // the minimum and maximum working set at -1 empties the system file cache.
                ok = SetSystemFileCacheSize(static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1), 0) != FALSE;
                break;
            case StepKind::RegistryReconcile:
                ok = setInfo(kSystemRegistryReconciliationInformation, nullptr, 0) >= 0;
                break;
            case StepKind::CombineLists: {
                MemoryCombineInformationEx info{};
                ok = setInfo(kSystemCombinePhysicalMemoryInformation, &info, sizeof(info)) >= 0;
                break;
            }
        }
        if (!ok) failed |= s.area;
    }
    return static_cast<int>(failed);
}

bool Start(void* notify, unsigned msg, unsigned areas) {
    if (g_running.exchange(true)) return false;
    std::thread(Worker, static_cast<HWND>(notify), static_cast<UINT>(msg), areas & kAllAreas).detach();
    return true;
}

bool Running() { return g_running; }

}  // namespace ram_purge
