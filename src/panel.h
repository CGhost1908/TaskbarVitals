#pragma once
// Shared Fluent settings data model types for the Unified Control Center Hub
// (tabs, settings rows, drill-down subpages, and inline text inputs).
#include <windows.h>

#include <string>
#include <vector>

#include "vector_icons.h"

namespace panel {

enum class Tab { Batteries = 0, System = 1, Appearance = 2, General = 3, Count = 4 };

enum class RowKind {
    SectionHeader,  // Category heading above a card
    DeviceCard,     // Battery device row: icon, name, status/via, battery bar, [↑] [↓] [⋯] [Switch]
    SystemHeader,   // Header of a system card (CPU, RAM, GPU, ...): icon, title, subtitle, value badge, [↑] [↓], optional [Switch]
    Toggle,         // Label + on/off switch
    Choice,         // Label + rounded pill with current choice + chevron (pushes drill-down subpage)
    Action,         // Label + chevron right (runs command)
    Segmented,      // 2-segment toggle bar ([ left | right ])
};

struct Row {
    RowKind kind = RowKind::Action;
    bool newCard = false;      // starts a new rounded card container (unless SectionHeader)
    bool indented = false;     // slightly indented sub-row inside a card
    std::wstring label;        // primary text (or left segment label for Segmented)
    std::wstring sublabel;     // secondary text under label (or right segment label for Segmented)
    std::wstring value;        // right-side badge or current choice text
    wchar_t glyph = 0;         // Segoe Fluent Icons glyph
    vector_icons::VectorIcon vectorIcon = vector_icons::VectorIcon::None;  // crisp custom vector icon
    COLORREF accentColor = 0;  // icon accent colour when hasAccent is true
    bool hasAccent = false;
    bool on = false;           // switch state (or true = left segment active for Segmented)
    bool hasSwitch = true;     // for SystemHeader: RAM, GPU memory and Network have a direct switch
    bool grayed = false;
    bool dim = false;
    bool canUp = false;
    bool canDown = false;
    UINT id = 0;               // primary command / popup id
    UINT id2 = 0;              // right segment command id (Segmented) or "More (⋯)" subpage id (DeviceCard)
    UINT upId = 0;             // command id for [↑] Move earlier
    UINT downId = 0;           // command id for [↓] Move later
    int batteryPct = -1;       // 0..100 for inline DeviceCard battery bar (-1 = hidden)
    bool charging = false;
    bool low = false;
    int group = 0;  // semantic bucket used by Control Center Hub to place rows cleanly across sub-tabs
};

struct FooterButton {
    std::wstring label;
    wchar_t glyph = 0;
    UINT id = 0;
};

struct Model {
    std::vector<Row> tabs[(int)Tab::Count];
    std::vector<FooterButton> footer;
};

enum class OptionKind { Header, Radio, Toggle, Action, Info, Separator };

struct OptionItem {
    OptionKind kind = OptionKind::Action;
    std::wstring label;
    std::wstring sublabel;
    wchar_t glyph = 0;
    bool checked = false;
    bool grayed = false;
    bool destructive = false;
    UINT cmd = 0;
    UINT subPopupId = 0;
};

struct InlineInputSpec {
    bool present = false;
    std::wstring label;
    std::wstring initial;
    std::wstring placeholder;
    std::wstring submitLabel;
    std::wstring resetLabel;
    UINT resetCmd = 0;
    bool resetEnabled = false;
    int maxChars = 64;
    UINT submitTag = 0;
};

struct SubpageModel {
    std::wstring title;
    std::wstring subtitle;
    InlineInputSpec input;
    std::vector<OptionItem> items;
};

}  // namespace panel
