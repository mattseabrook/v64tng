#pragma once

#include <windows.h>
#include <mmsystem.h>
#include <cmath>
#include <span>
#include <vector>
#include "vdx.h"

// VDX previews use the original unsigned 8-bit, mono PCM stream.
inline double previewRate(const VDXFile& clip)
{
    const double fps = clip.frameRate ? clip.frameRate : 15.0;
    if (clip.rateOverride) return clip.rateOverride;
    if (clip.audioData.empty()) return (clip.playbackFlags & 0x8000) ? fps : 26.0;
    const double seconds = clip.audioData.size() / 22050.0;
    const auto count = clip.frameData.size();
    if (count > 1 && std::abs(count / fps - seconds) > seconds * 0.10)
        return count / seconds;
    return fps;
}

// Each preview window owns its device and keeps the submitted bytes alive
// until waveOutReset returns the buffer, even if the selection changes.
class PreviewAudio {
    HWAVEOUT device = nullptr;
    WAVEHDR header{};
    std::vector<uint8_t> samples;
public:
    PreviewAudio() = default;
    PreviewAudio(const PreviewAudio&) = delete;
    PreviewAudio& operator=(const PreviewAudio&) = delete;
    ~PreviewAudio() { stop(); }

    void stop()
    {
        if (!device) return;
        waveOutReset(device);
        if (header.dwFlags & WHDR_PREPARED)
            waveOutUnprepareHeader(device, &header, sizeof(header));
        waveOutClose(device);
        device = nullptr;
        header = {};
        samples.clear();
    }

    void play(HWND owner, std::span<const uint8_t> pcm)
    {
        stop();
        if (pcm.empty()) return;
        samples.assign(pcm.begin(), pcm.end());
        WAVEFORMATEX format{WAVE_FORMAT_PCM, 1, 22050, 22050, 1, 8, 0};
        header.lpData = reinterpret_cast<LPSTR>(samples.data());
        header.dwBufferLength = static_cast<DWORD>(samples.size());
        if (waveOutOpen(&device, WAVE_MAPPER, &format, 0, 0, CALLBACK_NULL) ||
            waveOutPrepareHeader(device, &header, sizeof(header)) ||
            waveOutWrite(device, &header, sizeof(header))) {
            stop();
            MessageBoxW(owner, L"Audio is unavailable. Preview will continue silently.",
                L"GroovieV1", MB_ICONWARNING);
        }
    }
};
