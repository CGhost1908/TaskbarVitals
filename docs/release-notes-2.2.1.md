## What's New in Taskbar Vitals v2.2.1

A fix for the MCHOSE V9 Pro showing as "Disconnected".

### Fixes
- **MCHOSE V9 Pro:** some dongles refuse the battery request while the headset sleeps. The headset was then shown as "Disconnected" (via HeadsetControl). It now stays listed as asleep with its last level, as it does when the dongle goes quiet.

### Verification & SmartScreen Note
- Official releases are unsigned open-source builds; if Windows Defender SmartScreen appears on first run, pick **More info → Run anyway** and compare your download against `SHA256SUMS.txt`.
- Installed auto-updates verify `SHA256SUMS.txt.sig` offline against the maintainer's ECDSA P-256 key (`src/update_public_key.h`).
