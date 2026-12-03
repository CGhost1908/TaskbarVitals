## What's New in Taskbar Vitals v2.2.0

Clean RAM in one click, and updates you actually see.

### New
- **Clean RAM:** from the right-click menu or the RAM card in the Control Center. It clears the same Windows memory lists as Mem Reduct: process working sets, the system file cache, the low-priority standby list, the registry cache, and memory list combining. A notification shows how much memory was freed.
  - Windows only allows this with administrator rights, so each click shows one UAC prompt. The app itself still runs without administrator rights. Declining the prompt does nothing.
  - **Clean RAM: also clear the standby and modified lists** (Control Center settings, under RAM usage) clears those two lists as well. They can freeze the PC for up to a minute, so this option is off by default. It is included in settings export, import and reset.
- **Update window:** when a new release is found, the update window now opens on its own about 30 seconds after launch, at most once per launch, and not while a full-screen game, a presentation or Focus assist is active. It offers **Download and install**, **Skip this version** and **Later**; the release notes moved to a link. A skipped version does not open the window again, a newer release does.

### Translations
- All 20 translations cover Clean RAM.

### Verification & SmartScreen Note
- Official releases are unsigned open-source builds; if Windows Defender SmartScreen appears on first run, pick **More info → Run anyway** and compare your download against `SHA256SUMS.txt`.
- Installed auto-updates verify `SHA256SUMS.txt.sig` offline against the maintainer's ECDSA P-256 key (`src/update_public_key.h`).
