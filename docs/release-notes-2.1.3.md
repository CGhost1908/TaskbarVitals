## What's New in Taskbar Vitals v2.1.3

One window for everything: the settings panel and the device dashboard are now a single Control Center, with window themes, quiet hours and one-click taskbar presets.

### Control Center
- **One window:** settings, devices, history and system readings live in one Control Center with tabs and sub-tabs (Devices & history, System vitals, Appearance, Settings). The old small settings panel is gone.
- **Window themes:** Glass Dark (default), Fluent Acrylic Dark, Fluent Acrylic Light, or follow the Windows light/dark setting. The right-click menu, hover cards and the in-game corner alert use the same theme.
- **Manage & order:** turning devices on and off, reordering, renaming and the ignored-devices list are next to the devices now.
- The window remembers its size and position, the scrollbar can be dragged, and there are keyboard shortcuts: `Ctrl+1..5` for tabs, `F5` / `Ctrl+R` to refresh, `Alt+Left` / `Backspace` to go back.

### New
- **Quiet hours:** mutes alert sounds and desktop notifications at night (22:00–08:00, 23:00–07:00, 00:00–08:00) or while a full-screen app runs. The in-game corner alert still shows.
- **Test the in-game alert and sound** from Settings → Alerts, without waiting for a low battery.
- **Taskbar presets:** Minimal, Compact and Gamer set the strip up in one click (Appearance → Quick presets).
- **Reset settings to defaults** (Settings → General → Advanced & backup). Language, battery history and the start-with-Windows setting are kept.
- Settings export and import now include the window theme and quiet hours.

### Fixes
- **Phone Link:** the phone's battery is read on any Windows display language, not only English and Japanese. Other languages used to fall back to Windows' Bluetooth level in steps of 10.

### Translations
- All 20 translations cover the new Control Center, themes and features.

### Verification & SmartScreen Note
- Official releases are unsigned open-source builds; if Windows Defender SmartScreen appears on first run, pick **More info → Run anyway** and compare your download against `SHA256SUMS.txt`.
- Installed auto-updates verify `SHA256SUMS.txt.sig` offline against the maintainer's ECDSA P-256 key (`src/update_public_key.h`).
