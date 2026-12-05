#pragma once
// Whether sound is going through an audio endpoint, from the endpoint's peak meter.
// Used to leave a wireless headset alone while nothing plays, so its own power-off timer can run.

namespace audio_activity {

// True when an active endpoint is carrying sound at this moment. nameFragment (case-insensitive) limits the
// check to endpoints whose friendly name contains it, playback and recording; nullptr checks every playback
// endpoint.
bool Playing(const wchar_t* nameFragment);

// Notes which endpoints (playback and recording) carry sound now. Called every few seconds by the poll
// worker, so sound that plays only between two battery polls is not missed. Returns true when a playback endpoint
// carries sound (an open microphone in a chat app does not count). Worker thread only.
bool Sample();

// GetTickCount64() of the last Sample() that heard sound on an endpoint whose friendly name contains
// nameFragment (case-insensitive); 0 when never. Worker thread only.
unsigned long long LastHeard(const wchar_t* nameFragment);

}  // namespace audio_activity
