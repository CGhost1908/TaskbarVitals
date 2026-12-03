// "Clean RAM" step plan, argument parsing, exit-code outcome and freed-amount formatting.
#include <cassert>
#include <vector>

#include "../src/ram_purge.h"

using namespace ram_purge;

int main() {
    // The standby and modified lists are opt-in.
    assert((AreasFor(false) & kHeavyAreas) == 0);
    assert(AreasFor(true) == kAllAreas);
    assert(AreasFor(false) == (kWorkingSets | kFileCache | kLowPriorityStandby | kRegistryCache | kCombineLists));

    // Mem Reduct's order and commands.
    const std::vector<Step> all = PlanSteps(kAllAreas);
    assert(all.size() == 7);
    assert(all[0].area == kWorkingSets && all[0].command == kMemoryEmptyWorkingSets);
    assert(all[1].kind == StepKind::FileCache);
    assert(all[2].area == kModifiedList && all[2].command == kMemoryFlushModifiedList);
    assert(all[3].area == kStandbyList && all[3].command == kMemoryPurgeStandbyList);
    assert(all[4].area == kLowPriorityStandby && all[4].command == kMemoryPurgeLowPriorityStandbyList);
    assert(all[5].kind == StepKind::RegistryReconcile);
    assert(all[6].kind == StepKind::CombineLists);
    assert(kMemoryEmptyWorkingSets == 2 && kMemoryPurgeLowPriorityStandbyList == 5);
    assert(kSystemMemoryListInformation == 0x50 && kSystemRegistryReconciliationInformation == 0x9B &&
           kSystemCombinePhysicalMemoryInformation == 0x82);

    const std::vector<Step> safe = PlanSteps(AreasFor(false));
    assert(safe.size() == 5);
    for (const Step& s : safe) assert((s.area & kHeavyAreas) == 0);
    assert(PlanSteps(0).empty());

    // Parsing keeps only known bits.
    assert(ParseAreas(L"--purge-ram 27") == 27u);
    assert(ParseAreas(L"--trace --purge-ram 127") == kAllAreas);
    assert(ParseAreas(L"--purge-ram 4294967295") == kAllAreas);
    assert(ParseAreas(L"--purge-ram") == 0u);
    assert(ParseAreas(L"--purge-ram abc") == 0u);
    assert(ParseAreas(L"--list") == 0u);
    assert(ParseAreas(nullptr) == 0u);

    // Exit code = areas that failed.
    const unsigned areas = AreasFor(false);
    assert(OutcomeFromExitCode(areas, 0) == Outcome::Done);
    assert(OutcomeFromExitCode(areas, kRegistryCache) == Outcome::Partial);
    assert(OutcomeFromExitCode(areas, areas) == Outcome::Failed);
    assert(OutcomeFromExitCode(areas, 0xC0000005ul) == Outcome::Failed);

    assert(FormatFreed(-50) == L"0 MB");
    assert(FormatFreed(0) == L"0 MB");
    assert(FormatFreed(350) == L"350 MB");
    assert(FormatFreed(1024) == L"1.0 GB");
    assert(FormatFreed(1536) == L"1.5 GB");
    return 0;
}
