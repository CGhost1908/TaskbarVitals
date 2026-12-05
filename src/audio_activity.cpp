#include "audio_activity.h"

#include <windows.h>
#include <mmdeviceapi.h>

#include <cwctype>
#include <map>
#include <string>

// IAudioMeterInformation (endpointvolume.h); some MinGW versions only forward-declare it. Kept out of the
// anonymous namespace: with internal linkage GCC -O2 sees no implementation of it and drops the call.
struct AudioActivityMeter : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetPeakValue(float* peak) = 0;
};

namespace {

using IAudioMeter = AudioActivityMeter;
const IID kIidAudioMeter = { 0xC02216F6, 0x8C67, 0x4B5B, { 0x9D, 0x00, 0xD0, 0x08, 0xE7, 0x3E, 0x00, 0x64 } };
// PKEY_Device_FriendlyName {A45C254E-DF1C-4EFD-8020-67D146A850E0}, 14
const PROPERTYKEY kFriendlyName = { { 0xA45C254E, 0xDF1C, 0x4EFD, { 0x80, 0x20, 0x67, 0xD1, 0x46, 0xA8, 0x50, 0xE0 } }, 14 };

// Lower-case endpoint name -> tick of the last sample that heard sound on it.
std::map<std::wstring, unsigned long long> g_lastHeard;

std::wstring Lower(std::wstring s) {
    for (auto& ch : s) ch = (wchar_t)std::towlower(ch);
    return s;
}

std::wstring FriendlyName(IMMDevice* dev) {
    std::wstring name;
    IPropertyStore* props = nullptr;
    if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &props)) && props) {
        PROPVARIANT pv;
        PropVariantInit(&pv);
        if (SUCCEEDED(props->GetValue(kFriendlyName, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal) name = pv.pwszVal;
        PropVariantClear(&pv);
        props->Release();
    }
    return name;
}

bool HasSound(IMMDevice* dev) {
    bool sound = false;
    IAudioMeter* meter = nullptr;
    if (SUCCEEDED(dev->Activate(kIidAudioMeter, CLSCTX_INPROC_SERVER, nullptr, reinterpret_cast<void**>(&meter))) && meter) {
        float peak = 0;
        sound = SUCCEEDED(meter->GetPeakValue(&peak)) && peak > 0.0001f;
        meter->Release();
    }
    return sound;
}

// Calls visit(lowerCaseName, device) for each active endpoint of the flow until it returns true.
template <class Visit>
void ForEachEndpoint(EDataFlow flow, Visit visit) {
    HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IMMDeviceEnumerator* en = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER, __uuidof(IMMDeviceEnumerator),
                                   reinterpret_cast<void**>(&en))) && en) {
        IMMDeviceCollection* list = nullptr;
        if (SUCCEEDED(en->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, &list)) && list) {
            UINT count = 0;
            list->GetCount(&count);
            bool done = false;
            for (UINT i = 0; i < count && !done; i++) {
                IMMDevice* dev = nullptr;
                if (FAILED(list->Item(i, &dev)) || !dev) continue;
                done = visit(Lower(FriendlyName(dev)), dev);
                dev->Release();
            }
            list->Release();
        }
        en->Release();
    }
    if (SUCCEEDED(init)) CoUninitialize();
}

}  // namespace

namespace audio_activity {

bool Playing(const wchar_t* nameFragment) {
    const std::wstring fragment = nameFragment ? Lower(nameFragment) : L"";
    bool playing = false;
    ForEachEndpoint(nameFragment ? eAll : eRender, [&](const std::wstring& name, IMMDevice* dev) {
        if (fragment.empty() || name.find(fragment) != std::wstring::npos) playing = HasSound(dev);
        return playing;
    });
    return playing;
}

bool Sample() {
    const unsigned long long now = GetTickCount64();
    bool playback = false;
    for (EDataFlow flow : { eRender, eCapture }) {
        ForEachEndpoint(flow, [&](const std::wstring& name, IMMDevice* dev) {
            if (HasSound(dev)) {
                g_lastHeard[name] = now;
                playback |= flow == eRender;
            }
            return false;
        });
    }
    return playback;
}

unsigned long long LastHeard(const wchar_t* nameFragment) {
    const std::wstring fragment = Lower(nameFragment);
    unsigned long long last = 0;
    for (const auto& [name, tick] : g_lastHeard)
        if (name.find(fragment) != std::wstring::npos && tick > last) last = tick;
    return last;
}

}  // namespace audio_activity
