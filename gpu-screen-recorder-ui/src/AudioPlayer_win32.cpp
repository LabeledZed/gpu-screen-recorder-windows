#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <stdio.h>
#include <vector>
#include <string>

#include "../include/AudioPlayer.hpp"
#include "../include/Win32Compat.hpp"

namespace gsr {

AudioPlayer::~AudioPlayer() {
    stop_playing_audio = true;
    if(thread.joinable())
        thread.join();
}

bool AudioPlayer::play(const char *filepath) {
    if(!filepath || !filepath[0])
        return false;

    stop_playing_audio = true;
    if(thread.joinable())
        thread.join();
    stop_playing_audio = false;

    std::wstring wpath = win32_utf8_to_wide(filepath);
    FILE *f = _wfopen(wpath.c_str(), L"rb");
    if(!f)
        return false;

    fseek(f, 0, SEEK_END);
    long fsz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if(fsz <= 0 || fsz > 16 * 1024 * 1024) {
        fclose(f);
        return false;
    }

    std::vector<char> pcm((size_t)fsz);
    if(fread(pcm.data(), 1, (size_t)fsz, f) != (size_t)fsz) {
        fclose(f);
        return false;
    }
    fclose(f);

    thread = std::thread([this, data = std::move(pcm)]() {
        WAVEFORMATEX wf;
        memset(&wf, 0, sizeof(wf));
        wf.wFormatTag = WAVE_FORMAT_PCM;
        wf.nChannels = 2;
        wf.nSamplesPerSec = 48000;
        wf.wBitsPerSample = 16;
        wf.nBlockAlign = (wf.nChannels * wf.wBitsPerSample) / 8;
        wf.nAvgBytesPerSec = wf.nSamplesPerSec * wf.nBlockAlign;

        HWAVEOUT hwo = nullptr;
        if(waveOutOpen(&hwo, WAVE_MAPPER, &wf, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR)
            return;

        WAVEHDR hdr;
        memset(&hdr, 0, sizeof(hdr));
        hdr.lpData = (LPSTR)data.data();
        hdr.dwBufferLength = (DWORD)data.size();
        if(waveOutPrepareHeader(hwo, &hdr, sizeof(hdr)) == MMSYSERR_NOERROR) {
            if(waveOutWrite(hwo, &hdr, sizeof(hdr)) == MMSYSERR_NOERROR) {
                while(!stop_playing_audio && !(hdr.dwFlags & WHDR_DONE))
                    Sleep(10);
                if(stop_playing_audio)
                    waveOutReset(hwo);
            }
            waveOutUnprepareHeader(hwo, &hdr, sizeof(hdr));
        }
        waveOutClose(hwo);
    });

    return true;
}

} // namespace gsr

#endif /* _WIN32 */
