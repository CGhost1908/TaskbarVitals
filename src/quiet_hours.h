#pragma once
// Pure time-window and fullscreen Quiet Hours / Do Not Disturb evaluation.
// Free of <windows.h> so scheduling rules can be verified standalone.

namespace quiet_hours {

enum class Mode : int {
    Off = 0,
    Night22To08 = 1,
    Night23To07 = 2,
    Night00To08 = 3,
    FullscreenOnly = 4,
};

constexpr int kModeCount = 5;

inline Mode ClampMode(int v) {
    if (v >= 0 && v < kModeCount) return static_cast<Mode>(v);
    return Mode::Off;
}

inline bool IsQuietNow(Mode mode, int localHour, bool isFullscreen) {
    if (mode == Mode::Off) return false;
    if (mode == Mode::FullscreenOnly) return isFullscreen;
    if (localHour < 0 || localHour > 23) return false;
    switch (mode) {
        case Mode::Night22To08:    return localHour >= 22 || localHour < 8;
        case Mode::Night23To07:    return localHour >= 23 || localHour < 7;
        case Mode::Night00To08:    return localHour >= 0 && localHour < 8;
        case Mode::Off:
        case Mode::FullscreenOnly:
        default:                   return false;
    }
}

}  // namespace quiet_hours
