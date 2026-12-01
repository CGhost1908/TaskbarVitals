// Portable unit tests for Quiet Hours / Do Not Disturb mode clamping and schedule evaluation.
#include "../src/quiet_hours.h"

#include <cassert>
#include <cstdio>

namespace {

void TestClampMode() {
    using namespace quiet_hours;
    assert(ClampMode(-1) == Mode::Off);
    assert(ClampMode(0) == Mode::Off);
    assert(ClampMode(1) == Mode::Night22To08);
    assert(ClampMode(2) == Mode::Night23To07);
    assert(ClampMode(3) == Mode::Night00To08);
    assert(ClampMode(4) == Mode::FullscreenOnly);
    assert(ClampMode(5) == Mode::Off);
    assert(ClampMode(99) == Mode::Off);
}

void TestIsQuietNow() {
    using namespace quiet_hours;

    // Off is never quiet.
    assert(!IsQuietNow(Mode::Off, 0, false));
    assert(!IsQuietNow(Mode::Off, 23, true));

    // 22:00 - 08:00
    assert(!IsQuietNow(Mode::Night22To08, 21, false));
    assert(IsQuietNow(Mode::Night22To08, 22, false));
    assert(IsQuietNow(Mode::Night22To08, 23, false));
    assert(IsQuietNow(Mode::Night22To08, 0, false));
    assert(IsQuietNow(Mode::Night22To08, 7, false));
    assert(!IsQuietNow(Mode::Night22To08, 8, false));

    // 23:00 - 07:00
    assert(!IsQuietNow(Mode::Night23To07, 22, false));
    assert(IsQuietNow(Mode::Night23To07, 23, false));
    assert(IsQuietNow(Mode::Night23To07, 0, false));
    assert(IsQuietNow(Mode::Night23To07, 6, false));
    assert(!IsQuietNow(Mode::Night23To07, 7, false));

    // 00:00 - 08:00
    assert(!IsQuietNow(Mode::Night00To08, 23, false));
    assert(IsQuietNow(Mode::Night00To08, 0, false));
    assert(IsQuietNow(Mode::Night00To08, 7, false));
    assert(!IsQuietNow(Mode::Night00To08, 8, false));

    // During full-screen apps (independent of hour)
    assert(IsQuietNow(Mode::FullscreenOnly, 14, true));
    assert(!IsQuietNow(Mode::FullscreenOnly, 14, false));
    assert(IsQuietNow(Mode::FullscreenOnly, 2, true));
    assert(!IsQuietNow(Mode::FullscreenOnly, 2, false));

    // Out-of-range hours for hour-based modes
    assert(!IsQuietNow(Mode::Night22To08, -1, true));
    assert(!IsQuietNow(Mode::Night22To08, 24, true));
    assert(!IsQuietNow(Mode::Night23To07, -1, false));
    assert(!IsQuietNow(Mode::Night00To08, 24, false));
}

}  // namespace

int main() {
    TestClampMode();
    TestIsQuietNow();
    std::puts("Quiet hours tests passed.");
    return 0;
}
