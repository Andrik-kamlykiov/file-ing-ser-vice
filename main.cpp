#include <windows.h>
#include <mmsystem.h>
#include <cmath>
#include <cstdint>
#include <vector>

struct MAGCOLOREFFECT {
    float transform[5][5];
};

typedef BOOL(WINAPI* pMagInitialize)();
typedef BOOL(WINAPI* pMagUninitialize)();
typedef BOOL(WINAPI* pMagSetFullscreenColorEffect)(MAGCOLOREFFECT* pEffect);

MAGCOLOREFFECT MakeHueMatrix(float angleRad) {
    float c = cosf(angleRad);
    float s = sinf(angleRad);
    const float rw = 0.213f, gw = 0.715f, bw = 0.072f;

    MAGCOLOREFFECT m = {};
    m.transform[0][0] = rw + c * (1.0f - rw) - s * rw;
    m.transform[0][1] = rw - c * rw + s * 0.143f;
    m.transform[0][2] = rw - c * rw - s * (1.0f - rw);

    m.transform[1][0] = gw - c * gw - s * gw;
    m.transform[1][1] = gw + c * (1.0f - gw) + s * 0.140f;
    m.transform[1][2] = gw - c * gw + s * gw;

    m.transform[2][0] = bw - c * bw + s * (1.0f - bw);
    m.transform[2][1] = bw - c * bw - s * 0.283f;
    m.transform[2][2] = bw + c * (1.0f - bw) + s * bw;

    m.transform[3][3] = 1.0f;
    m.transform[4][4] = 1.0f;
    return m;
}

uint8_t EvalBytebeat(uint32_t t) {
    if (t == 0) return 0;
    int shift = t ^ 4;
    int part = (shift >= 32) ? 0 : (256 >> shift);
    int d = ((t >> 8) ^ (3 / (int)t) ^ part) ^ (4 % 5);
    return (uint8_t)(d != 0 ? (t ^ (t / d)) : t);
}

int main() {
    HMODULE hMag = LoadLibraryA("Magnification.dll");
    if (!hMag) return 1;

    auto MagInit = (pMagInitialize)GetProcAddress(hMag, "MagInitialize");
    auto MagUninit = (pMagUninitialize)GetProcAddress(hMag, "MagUninitialize");
    auto MagSetColor = (pMagSetFullscreenColorEffect)GetProcAddress(hMag, "MagSetFullscreenColorEffect");

    if (!MagInit || !MagUninit || !MagSetColor || !MagInit()) return 1;

    const int sampleRate = 8000;
    const int durationSec = 5;
    const int totalSamples = sampleRate * durationSec;
    std::vector<uint8_t> audioBuf(totalSamples);
    for (int t = 0; t < totalSamples; ++t) {
        audioBuf[t] = EvalBytebeat((uint32_t)t);
    }

    WAVEFORMATEX wfx = {};
    wfx.wFormatTag = WAVE_FORMAT_PCM;
    wfx.nChannels = 1;
    wfx.nSamplesPerSec = sampleRate;
    wfx.wBitsPerSample = 8;
    wfx.nBlockAlign = 1;
    wfx.nAvgBytesPerSec = sampleRate;

    HWAVEOUT hWaveOut = nullptr;
    WAVEHDR waveHdr = {};
    if (waveOutOpen(&hWaveOut, WAVE_MAPPER, &wfx, 0, 0, CALLBACK_NULL) == MMSYSERR_NOERROR) {
        waveHdr.lpData = reinterpret_cast<LPSTR>(audioBuf.data());
        waveHdr.dwBufferLength = (DWORD)audioBuf.size();
        waveOutPrepareHeader(hWaveOut, &waveHdr, sizeof(WAVEHDR));
        waveOutWrite(hWaveOut, &waveHdr, sizeof(WAVEHDR));
    }

    HDC hdc = GetDC(NULL);
    int w = GetSystemMetrics(SM_CXSCREEN);
    int h = GetSystemMetrics(SM_CYSCREEN);

    for (int i = 0; i < 300; ++i) {
        MAGCOLOREFFECT fx = MakeHueMatrix(i * 0.08f);
        if ((i / 30) % 2 == 1) {
            for (int r = 0; r < 3; ++r)
                for (int col = 0; col < 3; ++col)
                    fx.transform[r][col] = -fx.transform[r][col];
            fx.transform[4][0] = 1.0f;
            fx.transform[4][1] = 1.0f;
            fx.transform[4][2] = 1.0f;
        }
        MagSetColor(&fx);

        int x = rand() % w;
        int sliceW = 20 + (rand() % 80);
        int dy = (rand() % 15) - 5;
        BitBlt(hdc, x, dy, sliceW, h, hdc, x, 0, SRCCOPY);

        if (i % 15 == 0) {
            HBRUSH brush = CreateSolidBrush(RGB(rand() % 256, rand() % 256, rand() % 256));
            SelectObject(hdc, brush);
            PatBlt(hdc, rand() % w, rand() % h, 150, 150, PATINVERT);
            DeleteObject(brush);
        }

        Sleep(16);
    }

    if (hWaveOut) {
        waveOutReset(hWaveOut);
        waveOutUnprepareHeader(hWaveOut, &waveHdr, sizeof(WAVEHDR));
        waveOutClose(hWaveOut);
    }

    ReleaseDC(NULL, hdc);
    MagUninit();
    FreeLibrary(hMag);
    InvalidateRect(NULL, NULL, TRUE);
    return 0;
}
