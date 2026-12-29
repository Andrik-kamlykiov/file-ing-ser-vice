#ifndef WAVERR_BUSY
#define WAVERR_BUSY (WAVERR_BASE + 6)
#endif
#include <windows.h>
#include <mmsystem.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>
#include <algorithm>

#pragma comment(lib, "winmm.lib")

struct MAGCOLOREFFECT { float transform[5][5]; };

typedef BOOL(WINAPI* pMagInitialize)();
typedef BOOL(WINAPI* pMagUninitialize)();
typedef BOOL(WINAPI* pMagSetFullscreenColorEffect)(MAGCOLOREFFECT* pEffect);

/* ---- safe arithmetic ---- */
static inline uint32_t sdiv(uint32_t a, uint32_t b) { return b ? a / b : 0u; }
static inline uint32_t smod(uint32_t a, uint32_t b) { return b ? a % b : 0u; }

/* ---- color matrices ---- */
static MAGCOLOREFFECT MakeHueMatrix(float angleRad) {
    float c = cosf(angleRad), s = sinf(angleRad);
    const float rw = 0.213f, gw = 0.715f, bw = 0.072f;
    MAGCOLOREFFECT m = {};
    m.transform[0][0] = rw + c*(1-rw) - s*rw;
    m.transform[0][1] = rw - c*rw + s*0.143f;
    m.transform[0][2] = rw - c*rw - s*(1-rw);
    m.transform[1][0] = gw - c*gw - s*gw;
    m.transform[1][1] = gw + c*(1-gw) + s*0.140f;
    m.transform[1][2] = gw - c*gw + s*gw;
    m.transform[2][0] = bw - c*bw + s*(1-bw);
    m.transform[2][1] = bw - c*bw - s*0.283f;
    m.transform[2][2] = bw + c*(1-bw) + s*bw;
    m.transform[3][3] = 1.0f;
    m.transform[4][4] = 1.0f;
    return m;
}
static MAGCOLOREFFECT MakeInvertMatrix() {
    MAGCOLOREFFECT m = {};
    m.transform[0][0] = -1.0f;
    m.transform[1][1] = -1.0f;
    m.transform[2][2] = -1.0f;
    m.transform[4][0] = 1.0f;
    m.transform[4][1] = 1.0f;
    m.transform[4][2] = 1.0f;
    m.transform[3][3] = 1.0f;
    m.transform[4][4] = 1.0f;
    return m;
}
static MAGCOLOREFFECT MakeSaturateMatrix(float sat) {
    MAGCOLOREFFECT m = {};
    const float rw = 0.213f, gw = 0.715f, bw = 0.072f;
    float sr = (1.0f - sat) * rw;
    float sg = (1.0f - sat) * gw;
    float sb = (1.0f - sat) * bw;
    m.transform[0][0] = sr + sat; m.transform[0][1] = sg;        m.transform[0][2] = sb;
    m.transform[1][0] = sr;        m.transform[1][1] = sg + sat; m.transform[1][2] = sb;
    m.transform[2][0] = sr;        m.transform[2][1] = sg;        m.transform[2][2] = sb + sat;
    m.transform[3][3] = 1.0f;
    m.transform[4][4] = 1.0f;
    return m;
}
static MAGCOLOREFFECT InvertMatrix(MAGCOLOREFFECT fx) {
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c)
            fx.transform[r][c] = -fx.transform[r][c];
    fx.transform[4][0] = 1.0f;
    fx.transform[4][1] = 1.0f;
    fx.transform[4][2] = 1.0f;
    return fx;
}

/* ---- bytebeats (all div/mod-by-zero safe) ---- */
static uint8_t BB_A(uint32_t t) {
    return (uint8_t)(t ^ smod(5u, t >> 8) ^ (54u & (t >> 3)) ^ (t * (t >> 10)));
}
static uint8_t BB_B(uint32_t t) {
    return (uint8_t)(
        (t * ((t >> 8) ^ (t >> 10)))
        ^ ((t >> 4) * 5u)
        ^ sdiv(t, ((t >> 9) & 15u) | 1u)
        ^ ((t * 2u) >> (t & 31u))
    );
}
static uint8_t BB_C(uint32_t t) {
    return (uint8_t)(
        t ^ sdiv(t, (t >> 8) ^ 12u)
        ^ (t * ((t >> 10) & 7u))
        ^ (t * 4u) ^ 2u
    );
}
/* BB_D: branch selector changed from (t>>14)&3 to (t>>11)&3 so that all
   four branches actually play inside one 1.28 s phase. */
static uint8_t BB_D(uint32_t t) {
    uint32_t s = (t >> 11) & 3u;
    if (s == 0) {
        return (uint8_t)(t ^ sdiv(t, (t >> 8) ^ (12u | ((t >> 12) & 3u))));
    } else if (s == 1) {
        uint32_t p = t & 16383u;
        return (uint8_t)(
            p ^ smod(5u, p >> 6) ^ (54u & (p >> 3)) ^ (p * (4u + (p >> 10)))
        );
    } else if (s == 2) {
        return (uint8_t)(
            (t * ((t >> 8) ^ (t >> 10)))
            ^ ((t >> 4) * 5u)
            ^ (sdiv(t, ((t >> 9) & 15u) + 1u) - 3u)
        );
    } else {
        return (uint8_t)(
            (t ^ sdiv(t, (t >> 8) ^ 65535u))
            ^ (t * ((t >> 8) ^ (t >> 10)))
        );
    }
}
static uint8_t EvalBytebeatForPhase(uint32_t t, int phase) {
    switch (phase) {
        case 0:  return BB_A(t);
        case 1:  return BB_B(t);
        case 2:  return BB_C(t);
        case 3:  return BB_D(t);
        case 4:  return BB_A(t) ^ BB_B(t);
        case 5:  return BB_C(t) ^ BB_D(t);
        case 6:  return BB_A(t);
        case 7:  return BB_B(t);
        case 8:  return BB_C(t);
        case 9:  return BB_A(t) ^ BB_B(t);
        case 10: return BB_B(t) ^ BB_C(t);
        case 11: return BB_D(t);
    }
    return 0;
}

/* ---- main ---- */
int main() {
    HMODULE hMag = LoadLibraryA("Magnification.dll");
    if (!hMag) return 1;
    auto MagInit     = (pMagInitialize)GetProcAddress(hMag, "MagInitialize");
    auto MagUninit   = (pMagUninitialize)GetProcAddress(hMag, "MagUninitialize");
    auto MagSetColor = (pMagSetFullscreenColorEffect)GetProcAddress(hMag, "MagSetFullscreenColorEffect");
    if (!MagInit || !MagUninit || !MagSetColor || !MagInit()) return 1;

    const int sampleRate      = 8000;
    const int msPerFrame      = 16;
    const int numPhases       = 12;
    const int framesPerPhase  = 80;
    const int totalFrames     = numPhases * framesPerPhase;      // 960
    const int totalMs         = totalFrames * msPerFrame;        // 15360
    const int totalSamples    = (sampleRate * totalMs) / 1000;   // 122880
    const int samplesPerPhase = totalSamples / numPhases;        // 10240

    /* Fill audio buffer.
       FIX: each phase gets its own local time `pt = t - phase*samplesPerPhase`
       so every bytebeat starts at t=0 and BB_D's four branches all fire. */
    std::vector<uint8_t> audioBuf(totalSamples);
    for (int t = 0; t < totalSamples; ++t) {
        int phase = t / samplesPerPhase;
        if (phase >= numPhases) phase = numPhases - 1;
        uint32_t pt = (uint32_t)(t - phase * samplesPerPhase);
        audioBuf[t] = EvalBytebeatForPhase(pt, phase);
    }

    WAVEFORMATEX wfx = {};
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 1;
    wfx.nSamplesPerSec  = sampleRate;
    wfx.wBitsPerSample  = 8;
    wfx.nBlockAlign     = 1;
    wfx.nAvgBytesPerSec = sampleRate;

    /* FIX: chunked submission.
       A single 15 s buffer is silently truncated by some drivers after ~1 s,
       which is why only BB_A (phase 0) was ever audible.  Submit in 1 s
       chunks, retry on WAVERR_BUSY. */
        /* ---- audio: single big buffer, one waveOutWrite (no queuing) ---- */
    HWAVEOUT hWaveOut = nullptr;
    WAVEHDR  waveHdr  = {};
    bool audioPlaying = false;
    MMRESULT wr = waveOutOpen(&hWaveOut, WAVE_MAPPER, &wfx, 0, 0, CALLBACK_NULL);
    if (wr == MMSYSERR_NOERROR) {
        waveHdr.lpData         = (LPSTR)audioBuf.data();
        waveHdr.dwBufferLength = (DWORD)audioBuf.size();
        waveOutPrepareHeader(hWaveOut, &waveHdr, sizeof(WAVEHDR));
        if (waveOutWrite(hWaveOut, &waveHdr, sizeof(WAVEHDR)) == MMSYSERR_NOERROR)
            audioPlaying = true;
    }
    HDC hdc = GetDC(NULL);
    int w = GetSystemMetrics(SM_CXSCREEN);
    int h = GetSystemMetrics(SM_CYSCREEN);

    HDC     memDC  = CreateCompatibleDC(hdc);
    HBITMAP memBmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ oldBmp = SelectObject(memDC, memBmp);

    int lastSubmittedPhase = -1;

    LARGE_INTEGER freq, start;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&start);

    for (int i = 0; i < totalFrames; ++i) {
        int phase = i / framesPerPhase;

        /* submit this phase's audio chunk once, at the exact moment
           the phase begins — one buffer in flight, no queue overflow */
        if (hWaveOut && phase != lastSubmittedPhase) {
            lastSubmittedPhase = phase;
            WAVEHDR* h = &hdrs[phase];
            ZeroMemory(h, sizeof(WAVEHDR));
            h->lpData         = (LPSTR)(audioBuf.data() + phase * samplesPerPhase);
            h->dwBufferLength = (DWORD)samplesPerPhase;
            waveOutPrepareHeader(hWaveOut, h, sizeof(WAVEHDR));
            MMRESULT w = waveOutWrite(hWaveOut, h, sizeof(WAVEHDR));
            (void)w;
        }

        MAGCOLOREFFECT fx = {};

        switch (phase) {
            case 0:  fx = MakeHueMatrix(i * 0.08f); break;
            case 1:  fx = ((i / 4) % 2) ? MakeHueMatrix(i * 0.15f) : MakeInvertMatrix(); break;
            case 2:  fx = MakeSaturateMatrix(1.5f + 0.9f * sinf(i * 0.3f)); break;
            case 3:  fx = MakeHueMatrix(i * 0.25f); if ((i / 20) % 2) fx = InvertMatrix(fx); break;
            case 4:  fx = MakeHueMatrix(-i * 0.12f); break;
            case 5:  fx = MakeSaturateMatrix(0.5f + 2.0f * (float)(i % 10) / 10.0f); break;
            case 6:  fx = MakeHueMatrix(i * 0.10f); break;
            case 7:  fx = MakeSaturateMatrix(1.0f + 1.0f * sinf(i * 0.2f)); break;
            case 8:  fx = MakeHueMatrix(i * 0.30f); if ((i / 10) % 2) fx = InvertMatrix(fx); break;
            case 9:  fx = MakeHueMatrix(i * 0.50f); break;
            case 10: fx = MakeSaturateMatrix(0.2f + 2.5f * sinf(i * 0.4f)); break;
            case 11: fx = MakeHueMatrix(i * 0.15f); break;
        }
        MagSetColor(&fx);

        switch (phase) {
            case 0: { int x = rand()%w, sw = 20+(rand()%80), dy = (rand()%15)-5;
                BitBlt(hdc, x, dy, sw, h, hdc, x, 0, SRCCOPY); break; }
            case 1: { int x = rand()%w, sw = 20+(rand()%80), dy = (rand()%60)-30;
                BitBlt(hdc, x, 0, sw, h, hdc, x, dy, SRCCOPY); break; }
            case 2: { int x = rand()%w, sw = 20+(rand()%80), x2 = rand()%w;
                BitBlt(hdc, x, 0, sw, h, hdc, x2, 0, SRCCOPY); break; }
            case 3: { int y = rand()%h, h2 = 30+(rand()%100);
                BitBlt(hdc, 0, y, w, h2, hdc, 0, (y+20)%h, SRCCOPY); break; }
            case 4: { int x = rand()%w, sw = 20+(rand()%80), dy = (rand()%40)-20;
                BitBlt(hdc, x, dy, sw, h, hdc, x, 0, SRCCOPY); break; }
            case 5: { int x = rand()%w, sw = 20+(rand()%80), y = rand()%h, sx = (rand()%10)-5;
                BitBlt(hdc, 0, y, w, 8, hdc, sx, y, SRCCOPY);
                BitBlt(hdc, x, 0, sw, h, hdc, x, 0, SRCCOPY); break; }

            case 6: { // DESKTOP SCROLL
                BitBlt(memDC, 0, 0, w, h, hdc, 0, 0, SRCCOPY);
                int dx = 60, dy = 45;
                BitBlt(hdc, dx, dy, w-dx, h-dy, memDC, 0, 0, SRCCOPY);
                BitBlt(hdc, 0,  dy, dx,   h-dy, memDC, w-dx, 0, SRCCOPY);
                BitBlt(hdc, dx, 0,  w-dx, dy,   memDC, 0, h-dy, SRCCOPY);
                BitBlt(hdc, 0,  0,  dx,   dy,   memDC, w-dx, h-dy, SRCCOPY);
                break; }

            case 7: { // SCREEN MELT
                BitBlt(memDC, 0, 0, w, h, hdc, 0, 0, SRCCOPY);
                int bands = 25, bh = h / bands;
                for (int b = 0; b < bands; ++b) {
                    int srcY = ((b * bh) + (rand() % 200) - 100 + h) % h;
                    BitBlt(hdc, 0, b * bh, w, bh, memDC, 0, srcY, SRCCOPY);
                }
                break; }

            case 8: { // SCREEN SPLIT
                BitBlt(memDC, 0, 0, w, h, hdc, 0, 0, SRCCOPY);
                int mode = (i / 15) % 3;
                if (mode == 0) {
                    BitBlt(hdc, 0,   0, w/2, h, memDC, w/2, 0, SRCCOPY);
                    BitBlt(hdc, w/2, 0, w/2, h, memDC, 0,   0, SRCCOPY);
                } else if (mode == 1) {
                    BitBlt(hdc, 0, 0,   w, h/2, memDC, 0, h/2, SRCCOPY);
                    BitBlt(hdc, 0, h/2, w, h/2, memDC, 0, 0,   SRCCOPY);
                } else {
                    BitBlt(hdc, 0,   0,   w/2, h/2, memDC, w/2, h/2, SRCCOPY);
                    BitBlt(hdc, w/2, h/2, w/2, h/2, memDC, 0,   0,   SRCCOPY);
                    BitBlt(hdc, w/2, 0,   w/2, h/2, memDC, 0,   h/2, SRCCOPY);
                    BitBlt(hdc, 0,   h/2, w/2, h/2, memDC, w/2, 0,   SRCCOPY);
                }
                break; }

            case 9: { // SPIN
                BitBlt(memDC, 0, 0, w, h, hdc, 0, 0, SRCCOPY);
                float th = i * 0.15f;
                float cosT = cosf(th), sinT = sinf(th);
                int cx = w / 2, cy = h / 2;
                float hw = (float)w / 2.0f, hh = (float)h / 2.0f;
                POINT pt[3];
                pt[0].x = (LONG)(cx + (-hw)*cosT - (-hh)*sinT);
                pt[0].y = (LONG)(cy + (-hw)*sinT + (-hh)*cosT);
                pt[1].x = (LONG)(cx + ( hw)*cosT - (-hh)*sinT);
                pt[1].y = (LONG)(cy + ( hw)*sinT + (-hh)*cosT);
                pt[2].x = (LONG)(cx + (-hw)*cosT - ( hh)*sinT);
                pt[2].y = (LONG)(cy + (-hw)*sinT + ( hh)*cosT);
                if (!PlgBlt(hdc, pt, memDC, 0, 0, w, h, NULL, 0, 0))
                    BitBlt(hdc, 0, 0, w, h, memDC, 0, 0, SRCCOPY);
                break; }

            case 10: { // FULL-SCREEN XOR
                HBRUSH b1 = CreateSolidBrush(RGB(rand()%256, rand()%256, rand()%256));
                HGDIOBJ ob = SelectObject(hdc, b1);
                PatBlt(hdc, 0, 0, w, h, PATINVERT);
                DeleteObject(b1);
                HBRUSH b2 = CreateSolidBrush(RGB(rand()%256, rand()%256, rand()%256));
                SelectObject(hdc, b2);
                PatBlt(hdc, 0, 0, w, h, PATINVERT);
                SelectObject(hdc, ob);
                DeleteObject(b2);
                break; }

            case 11: { // FINAL: split → spin 4 quadrants → split → melt
                BitBlt(memDC, 0, 0, w, h, hdc, 0, 0, SRCCOPY);

                int qw = w / 2, qh = h / 2;
                int qx[4] = { 0, qw, 0, qw };
                int qy[4] = { 0, 0, qh, qh };
                for (int q = 0; q < 4; ++q) {
                    float th = ((q & 1) ? -1.0f : 1.0f) * (i * 0.12f + q * 0.3f);
                    float cosT = cosf(th), sinT = sinf(th);
                    int cx = qx[q] + qw / 2, cy = qy[q] + qh / 2;
                    float hw = (float)qw / 2.0f, hh = (float)qh / 2.0f;
                    POINT pt[3];
                    pt[0].x = (LONG)(cx + (-hw)*cosT - (-hh)*sinT);
                    pt[0].y = (LONG)(cy + (-hw)*sinT + (-hh)*cosT);
                    pt[1].x = (LONG)(cx + ( hw)*cosT - (-hh)*sinT);
                    pt[1].y = (LONG)(cy + ( hw)*sinT + (-hh)*cosT);
                    pt[2].x = (LONG)(cx + (-hw)*cosT - ( hh)*sinT);
                    pt[2].y = (LONG)(cy + (-hw)*sinT + ( hh)*cosT);
                    PlgBlt(hdc, pt, memDC, qx[q], qy[q], qw, qh, NULL, 0, 0);
                }

                BitBlt(memDC, 0, 0, w, h, hdc, 0, 0, SRCCOPY);
                int nBands = 24, bh = h / nBands;
                for (int b = 0; b < nBands; ++b) {
                    int shift = (rand() % 80) - 40;
                    int srcY  = (b * bh + shift + h) % h;
                    BitBlt(hdc, 0, b * bh, w, bh, memDC, 0, srcY, SRCCOPY);
                }

                BitBlt(memDC, 0, 0, w, h, hdc, 0, 0, SRCCOPY);
                for (int b = 0; b < nBands; ++b) {
                    int srcY = (b * bh + (rand() % 150) - 75 + h) % h;
                    BitBlt(hdc, 0, b * bh, w, bh, memDC, 0, srcY, SRCCOPY);
                }
                break; }
        }

        if (i % 15 == 0) {
            HBRUSH brush = CreateSolidBrush(RGB(rand()%256, rand()%256, rand()%256));
            HGDIOBJ oldBrush = SelectObject(hdc, brush);
            PatBlt(hdc, rand()%w, rand()%h, 150, 150, PATINVERT);
            SelectObject(hdc, oldBrush);
            DeleteObject(brush);
        }
        {   /* drift-corrected real-time pacing */
            LARGE_INTEGER now;
            QueryPerformanceCounter(&now);
            double elapsedMs = (double)(now.QuadPart - start.QuadPart)
                             * 1000.0 / (double)freq.QuadPart;
            double targetMs  = (double)(i + 1) * msPerFrame;
            int    sleepMs   = (int)(targetMs - elapsedMs);
            if (sleepMs > 0) Sleep(sleepMs);
        }
    }

        if (hWaveOut) {
        if (audioPlaying) {
            DWORD t0 = GetTickCount();
            while (!(waveHdr.dwFlags & WHDR_DONE) && GetTickCount() - t0 < 20000)
                Sleep(50);
        }
        waveOutUnprepareHeader(hWaveOut, &waveHdr, sizeof(WAVEHDR));
        waveOutClose(hWaveOut);
    }
    SelectObject(memDC, oldBmp);
    DeleteObject(memBmp);
    DeleteDC(memDC);

    ReleaseDC(NULL, hdc);
    MagUninit();
    FreeLibrary(hMag);
    InvalidateRect(NULL, NULL, TRUE);
    return 0;
}
