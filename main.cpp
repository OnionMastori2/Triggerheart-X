//-----------------------------------------------------------------------------
// TriggerheartXbox entry point (docs/design.md).
//
// Loads the game executable from your own disc's files into guest RAM (the English
// version from D:\\data\\xbox\\en unless the console is set to Japanese) and runs the
// recompiled code from its entry point, on top of the native SDK layer in sdk/.
//-----------------------------------------------------------------------------
#include <xtl.h>
#include <stdint.h>
#include <string.h>
#include <math.h>

#include <xmmintrin.h>                      // before the C headers, which use it
extern "C" {
#include "runtime/sh4rt.h"
#include "sdk/sdk.h"
#include "sdk/platform.h"
#include "sdk/render.h"
#include "sdk/ta.h"
#include "sdk/game_addrs.h"
extern int g_alt;                           // 1 = running the English version (tools/recomp/recomp.py --alt)
int  sh4_init(const void *image, uint32_t size, uint32_t load_addr);
const char *loading_last_error(void);       // sdk/loading.c
unsigned loading_retries(void);
void sh4_set_fault_hook(void (*hook)(const char *, uint32_t, uint32_t));
void SH4_CALL f_8C010000(Sh4Ctx *c);
}

// No printf family here: with VS's headers it needs the Universal CRT,
// which RXDK's libcmt doesn't provide. Messages are built by hand.
static void Hex8(char *out, uint32_t v)
{
    for (int i = 7; i >= 0; i--) { out[i] = "0123456789ABCDEF"[v & 15]; v >>= 4; }
    out[8] = 0;
}

static void ScreenLine(const char *text);   // status screen, below

static void Log(const char *a, const char *b = "", const char *c = "")
{
    char buf[512];
    buf[0] = 0;
    strncat(buf, "THX: ", sizeof(buf) - 1);
    strncat(buf, a, sizeof(buf) - strlen(buf) - 1);
    strncat(buf, b, sizeof(buf) - strlen(buf) - 1);
    strncat(buf, c, sizeof(buf) - strlen(buf) - 1);
    ScreenLine(buf);
    strncat(buf, "\n", sizeof(buf) - strlen(buf) - 1);
    OutputDebugStringA(buf);
}

// ---------------------------------------------------------------------------
// Status screen: xemu doesn't show OutputDebugString, so progress and faults
// are also drawn on screen with a small built-in 5x7 font.
// ---------------------------------------------------------------------------
static const struct { char ch; unsigned char rows[7]; } s_font[] = {
    { ' ', { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 } },
    { '!', { 0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04 } },
    { '(', { 0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02 } },
    { ')', { 0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08 } },
    { ',', { 0x00, 0x00, 0x00, 0x00, 0x0C, 0x04, 0x08 } },
    { '-', { 0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00 } },
    { '.', { 0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C } },
    { '/', { 0x01, 0x01, 0x02, 0x04, 0x08, 0x10, 0x10 } },
    { '0', { 0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E } },
    { '1', { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E } },
    { '2', { 0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F } },
    { '3', { 0x1E, 0x01, 0x01, 0x0E, 0x01, 0x01, 0x1E } },
    { '4', { 0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02 } },
    { '5', { 0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E } },
    { '6', { 0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E } },
    { '7', { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 } },
    { '8', { 0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E } },
    { '9', { 0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C } },
    { ':', { 0x00, 0x04, 0x04, 0x00, 0x04, 0x04, 0x00 } },
    { '=', { 0x00, 0x00, 0x1F, 0x00, 0x1F, 0x00, 0x00 } },
    { '?', { 0x0E, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04 } },
    { 'A', { 0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 } },
    { 'B', { 0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E } },
    { 'C', { 0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E } },
    { 'D', { 0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E } },
    { 'E', { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F } },
    { 'F', { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10 } },
    { 'G', { 0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F } },
    { 'H', { 0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 } },
    { 'I', { 0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E } },
    { 'J', { 0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C } },
    { 'K', { 0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11 } },
    { 'L', { 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F } },
    { 'M', { 0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11 } },
    { 'N', { 0x11, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11 } },
    { 'O', { 0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E } },
    { 'P', { 0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10 } },
    { 'Q', { 0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D } },
    { 'R', { 0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11 } },
    { 'S', { 0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E } },
    { 'T', { 0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04 } },
    { 'U', { 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E } },
    { 'V', { 0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04 } },
    { 'W', { 0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A } },
    { 'X', { 0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11 } },
    { 'Y', { 0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04 } },
    { 'Z', { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F } },
    { '\\', { 0x10, 0x10, 0x08, 0x04, 0x02, 0x01, 0x01 } },
    { '_', { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1F } },
};

static LPDIRECT3DDEVICE8 s_dev;
static char  s_lines[24][80];
static int   s_nlines;
static DWORD s_bg = 0xFF101830;
static char  s_status[4][80];              // live lines near the bottom (frames, files, TA, messages)
static unsigned long s_opens, s_openFails; // disc files opened (shown on the status screen)
static char  s_lastFile[48], s_lastFail[48];
static unsigned long s_shortReads, s_lastReadErr, s_lastShortWant, s_lastShortGot;   // failed disc reads

static const unsigned char *Glyph(char ch)
{
    if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
    for (unsigned i = 0; i < sizeof(s_font) / sizeof(s_font[0]); i++)
        if (s_font[i].ch == ch) return s_font[i].rows;
    return s_font[0].rows;                  // unknown -> blank (sorted: ' ' is first)
}

static void InitVideo()
{
    LPDIRECT3D8 d3d = Direct3DCreate8(D3D_SDK_VERSION);
    if (!d3d) return;
    D3DPRESENT_PARAMETERS pp;
    ZeroMemory(&pp, sizeof(pp));
    pp.BackBufferWidth = 640;
    pp.BackBufferHeight = 480;
    pp.BackBufferFormat = D3DFMT_LIN_A8R8G8B8;               // alpha kept: destination-alpha blends, render to texture
    pp.BackBufferCount = 2;                                 // a late frame doesn't halve the rate
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.EnableAutoDepthStencil = TRUE;                       // the game's polygons are depth tested
    pp.AutoDepthStencilFormat = D3DFMT_LIN_D24S8;
    pp.FullScreen_PresentationInterval = D3DPRESENT_INTERVAL_ONE;   // flip at the vertical blank: a frame finished late must not tear
    if (FAILED(d3d->CreateDevice(0, D3DDEVTYPE_HAL, NULL, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &s_dev)))
        s_dev = NULL;
}

static void DrawScreen()
{
    if (!s_dev) return;
    s_dev->Clear(0, NULL, D3DCLEAR_TARGET, s_bg, 1.0f, 0);
    LPDIRECT3DSURFACE8 bb = NULL;
    D3DLOCKED_RECT lr;
    if (SUCCEEDED(s_dev->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &bb)) &&
        SUCCEEDED(bb->LockRect(&lr, NULL, 0))) {
        const int scale = 2, x0 = 48, y0 = 40;
        for (int ln = 0; ln < s_nlines; ln++) {
            for (int i = 0; s_lines[ln][i]; i++) {
                const unsigned char *g = Glyph(s_lines[ln][i]);
                for (int gy = 0; gy < 7; gy++)
                    for (int gx = 0; gx < 5; gx++) {
                        if (!(g[gy] & (0x10 >> gx))) continue;
                        for (int sy = 0; sy < scale; sy++) {
                            int px = x0 + (i * 6 + gx) * scale, py = y0 + (ln * 10 + gy) * scale + sy;
                            if (py >= 480 || px + scale > 640) continue;
                            DWORD *row = (DWORD *)((BYTE *)lr.pBits + py * lr.Pitch);
                            for (int sx = 0; sx < scale; sx++) row[px + sx] = 0xFFFFFFFF;
                        }
                    }
            }
        }
        for (int ln = 0; ln < 4; ln++)                     // status lines, rows 18-21
        for (int i = 0; s_status[ln][i]; i++) {
            const unsigned char *g = Glyph(s_status[ln][i]);
            for (int gy = 0; gy < 7; gy++)
                for (int gx = 0; gx < 5; gx++) {
                    if (!(g[gy] & (0x10 >> gx))) continue;
                    for (int sy = 0; sy < scale; sy++) {
                        int px = x0 + (i * 6 + gx) * scale, py = y0 + ((18 + ln) * 10 + gy) * scale + sy;
                        if (py >= 480 || px + scale > 640) continue;
                        DWORD *row = (DWORD *)((BYTE *)lr.pBits + py * lr.Pitch);
                        for (int sx = 0; sx < scale; sx++) row[px + sx] = 0xFF80FF80;
                    }
                }
        }
        bb->UnlockRect();
    }
    if (bb) bb->Release();
    s_dev->Present(NULL, NULL, NULL, NULL);
}

static void ScreenLine(const char *text)
{
    // 2x-scaled 5x7 glyphs on a 6-pixel pitch: 45 characters fit between the margins.
    const int maxc = (640 - 2 * 48) / (6 * 2);
    if (strncmp(text, "THX: ", 5) == 0) text += 5;     // prefix is for the debugger log only
    do {
        if (s_nlines >= 24) { memmove(s_lines[0], s_lines[1], sizeof(s_lines[0]) * 23); s_nlines = 23; }
        int n = (int)strlen(text);
        if (n > maxc) {                                    // wrap at the last space that fits
            n = maxc;
            for (int k = maxc; k > maxc / 2; k--) if (text[k] == ' ') { n = k; break; }
        }
        memcpy(s_lines[s_nlines], text, (size_t)n);
        s_lines[s_nlines][n] = 0;
        s_nlines++;
        text += n;
        while (*text == ' ') text++;
    } while (*text);
    DrawScreen();
}

static void Halt() { for (;;) { DrawScreen(); Sleep(500); } }   // keep showing the state

// ---------------------------------------------------------------------------
// Platform interface for the native SDK layer (sdk/platform.h)
// ---------------------------------------------------------------------------
/* Controller (README §5.6.1): the Duke pad in Dreamcast terms. A, B, X, Y and Start
 * as labelled; D-pad; left stick = analog stick; triggers = L/R; Black and White are the
 * arcade stick's C and Z, which the game's button config offers. */
static HANDLE s_pads[4];
static void PadsInit()
{
    XInitDevices(0, NULL);
}
static void PadsUpdate()
{
    DWORD ins = 0, outs = 0;
    if (XGetDeviceChanges(XDEVICE_TYPE_GAMEPAD, &ins, &outs)) {
        for (int i = 0; i < 4; i++) {
            if ((outs & (1u << i)) && s_pads[i]) { XInputClose(s_pads[i]); s_pads[i] = NULL; }
            if ((ins & (1u << i)) && !s_pads[i]) s_pads[i] = XInputOpen(XDEVICE_TYPE_GAMEPAD, i, XDEVICE_NO_SLOT, NULL);
        }
    }
}
static void SpToggle();                     // speed readout, below
static void SpTest();
static volatile unsigned long s_padReads, s_vblankWaits;   // guest activity (freeze report)
extern "C" void plat_pad_read(int port, PlatPad *out)
{
    XINPUT_STATE st;
    s_padReads++;
    out->buttons = 0; out->ltrig = out->rtrig = 0; out->x = out->y = 0x80;
    if (port < 0 || port > 3) return;
    if (port == 0) PadsUpdate();
    if (!s_pads[port] || XInputGetState(s_pads[port], &st) != ERROR_SUCCESS) return;
    const XINPUT_GAMEPAD &g = st.Gamepad;
    unsigned short b = 0;
    {
        static bool was;
        bool now = (g.wButtons & XINPUT_GAMEPAD_BACK) && g.bAnalogButtons[XINPUT_GAMEPAD_Y] > 30;
        static bool wasX;
        bool nowX = (g.wButtons & XINPUT_GAMEPAD_BACK) && g.bAnalogButtons[XINPUT_GAMEPAD_X] > 30;
        if (port == 0) { if (now && !was) SpToggle(); was = now; if (nowX && !wasX) SpTest(); wasX = nowX; }
        if (now || nowX) return;
    }
    if (g.bAnalogButtons[XINPUT_GAMEPAD_A] > 30) b |= 0x0004;      // A
    if (g.bAnalogButtons[XINPUT_GAMEPAD_B] > 30) b |= 0x0002;      // B
    if (g.bAnalogButtons[XINPUT_GAMEPAD_X] > 30) b |= 0x0400;      // X
    if (g.bAnalogButtons[XINPUT_GAMEPAD_Y] > 30) b |= 0x0200;      // Y
    if (g.bAnalogButtons[XINPUT_GAMEPAD_BLACK] > 30) b |= 0x0001;  // C (arcade stick) = Black
    if (g.bAnalogButtons[XINPUT_GAMEPAD_WHITE] > 30) b |= 0x0100;  // Z (arcade stick) = White
    if (g.wButtons & XINPUT_GAMEPAD_START)      b |= 0x0008;
    if (g.wButtons & XINPUT_GAMEPAD_DPAD_UP)    b |= 0x0010;
    if (g.wButtons & XINPUT_GAMEPAD_DPAD_DOWN)  b |= 0x0020;
    if (g.wButtons & XINPUT_GAMEPAD_DPAD_LEFT)  b |= 0x0040;
    if (g.wButtons & XINPUT_GAMEPAD_DPAD_RIGHT) b |= 0x0080;
    out->buttons = b;
    out->ltrig = g.bAnalogButtons[XINPUT_GAMEPAD_LEFT_TRIGGER];
    out->rtrig = g.bAnalogButtons[XINPUT_GAMEPAD_RIGHT_TRIGGER];
    out->x = (unsigned char)((g.sThumbLX >> 8) + 128);
    out->y = (unsigned char)(127 - (g.sThumbLY >> 8));            // Dreamcast: down is positive
}

/* Monotonic microseconds for the guest's timers (TMU). File-scope state only: a
 * function-local static would need thread-local storage for MSVC's thread-safe
 * initialisation, which the Xbox runtime lacks (the project also sets
 * /Zc:threadSafeInit-). */
static LARGE_INTEGER s_clockFreq;
static unsigned long long ClockUs()
{
    LARGE_INTEGER &freq = s_clockFreq;
    LARGE_INTEGER now;
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&now);
    return (unsigned long long)(now.QuadPart / freq.QuadPart) * 1000000ull +
           (unsigned long long)(now.QuadPart % freq.QuadPart) * 1000000ull / (unsigned long long)freq.QuadPart;
}

/* ---- audio (README §5.7) ------------------------------------------------------
 * One looping DirectSound buffer, 44,100 Hz stereo 16-bit. A high-priority thread
 * keeps SND_AHEAD frames of mix written ahead of the play cursor, pulling it from
 * the SDK's mixer (sdk/mwsnd.c: CRI's sound ports), so the game's streaming follows
 * the audio hardware's clock. */
#define SND_FRAMES   8192                   // ring: ~186 ms
#define SND_CHUNK    512                    // frames mixed per step (~11.6 ms)
#define SND_AHEAD    (SND_CHUNK * 6)        // ~70 ms of latency
static LPDIRECTSOUND8       s_ds;
static LPDIRECTSOUNDBUFFER8 s_dsb;
static short               *s_sndMem;
static CRITICAL_SECTION     s_sndLock;
static bool                 s_sndLockInit;
static volatile unsigned long s_sndUnderruns;

extern "C" void plat_audio_lock(void)   { if (s_sndLockInit) EnterCriticalSection(&s_sndLock); }
extern "C" void plat_audio_unlock(void) { if (s_sndLockInit) LeaveCriticalSection(&s_sndLock); }

static DWORD WINAPI SoundThread(LPVOID)
{
    const DWORD bytes = SND_FRAMES * 4, chunk = SND_CHUNK * 4, ahead = SND_AHEAD * 4;
    DWORD wr = ahead;                       // next byte to write; [0, ahead) starts silent
    for (;;) {
        DWORD play = 0, dummy = 0;
        s_dsb->GetCurrentPosition(&play, &dummy);
        DWORD lead = (wr + bytes - play) % bytes;
        if (lead > bytes - 2 * chunk) {     // the cursor passed us: restart just ahead of it
            s_sndUnderruns++;
            wr = (play / chunk + 1) * chunk % bytes;
            lead = (wr + bytes - play) % bytes;
        }
        while (lead < ahead) {
            snd_mix(s_sndMem + wr / 2, SND_CHUNK);
            wr = (wr + chunk) % bytes;
            lead += chunk;
        }
        DirectSoundDoWork();
        Sleep(4);
    }
}

static void SoundInit()
{
    InitializeCriticalSection(&s_sndLock);
    s_sndLockInit = true;
    if (FAILED(DirectSoundCreate(NULL, &s_ds, NULL))) { Log("audio: DirectSoundCreate failed"); return; }
    WAVEFORMATEX wf;
    memset(&wf, 0, sizeof wf);
    wf.wFormatTag = WAVE_FORMAT_PCM;
    wf.nChannels = 2;
    wf.nSamplesPerSec = 44100;
    wf.wBitsPerSample = 16;
    wf.nBlockAlign = 4;
    wf.nAvgBytesPerSec = 44100 * 4;
    DSBUFFERDESC bd;
    memset(&bd, 0, sizeof bd);
    bd.dwSize = sizeof bd;
    bd.dwBufferBytes = SND_FRAMES * 4;
    bd.lpwfxFormat = &wf;
    if (FAILED(s_ds->CreateSoundBuffer(&bd, &s_dsb, NULL))) { Log("audio: CreateSoundBuffer failed"); return; }
    LPVOID p1 = NULL, p2 = NULL;
    DWORD n1 = 0, n2 = 0;
    if (FAILED(s_dsb->Lock(0, SND_FRAMES * 4, &p1, &n1, &p2, &n2, DSBLOCK_ENTIREBUFFER)) || !p1 || n1 < SND_FRAMES * 4) {
        Log("audio: Lock failed");
        return;
    }
    s_sndMem = (short *)p1;
    memset(s_sndMem, 0, SND_FRAMES * 4);
    s_dsb->Unlock(p1, n1, p2, n2);
    snd_mixer_attach();                     // from now on the ports' play positions follow this thread
    s_dsb->Play(0, 0, DSBPLAY_LOOPING);
    HANDLE t = CreateThread(NULL, 0, SoundThread, NULL, 0, NULL);
    if (t) { SetThreadPriority(t, THREAD_PRIORITY_TIME_CRITICAL); CloseHandle(t); }
}

/* The display's vertical blank drives the guest's VBlank interrupts. */
static volatile unsigned long s_vblanks;
static void __cdecl OnVBlank(D3DVBLANKDATA *)
{
    s_vblanks++;
    sh4_vblank_tick();
}

/* ---- renderer back-end (README §5.5) ------------------------------------------
 * sdk/render.c turns each frame's TA lists into strips of pre-transformed vertices
 * whose layout is D3D's XYZRHW | DIFFUSE | SPECULAR | TEX1; this draws them. */
#define RFVF (D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_SPECULAR | D3DFVF_TEX1)
static unsigned long s_frames;
static bool s_gameShown;                    // the game has drawn: stop showing the status screen
static void Dec(char *out, unsigned long v)
{
    char t[12]; int n = 0;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v && n < 11);
    while (n) *out++ = t[--n];
    *out = 0;
}

// Xbox swizzled layout: Morton order, x in the low bit of each pair; the larger side's
// extra bits above.
static DWORD Swz(DWORD x, DWORD y, DWORD w, DWORD h)
{
    DWORD r = 0, bit = 0;
    for (DWORD mw = w >> 1, mh = h >> 1, xs = x, ys = y; mw || mh; ) {
        if (mw) { r |= (xs & 1) << bit; bit++; xs >>= 1; mw >>= 1; }
        if (mh) { r |= (ys & 1) << bit; bit++; ys >>= 1; mh >>= 1; }
    }
    return r;
}
/* Textures keep the precision of their Dreamcast source: 16-bit formats stay 16-bit
 * (half the memory of 8888; the 64 MB console has little to spare after the guest's
 * RAM and VRAM). A failed create returns NULL: sdk/render.c evicts and retries.
 * Written in 8x8 blocks: 64 texels in a row in the swizzled order, which suits the
 * write-combined texture memory, and the order inside a block is always the same. */
template <class Pix> static void Swizzle(Pix *dst, const Pix *src, int w, int h)
{
    BYTE in[64];                            // texel of the block at each place: y << 3 | x
    for (DWORD i = 0; i < 64; i++) in[Swz(i & 7, i >> 3, 8, 8)] = (BYTE)i;
    for (int by = 0; by < h; by += 8)
        for (int bx = 0; bx < w; bx += 8) {
            Pix blk[64];
            const Pix *s = src + by * w + bx;
            for (int i = 0; i < 64; i++) blk[i] = s[(in[i] >> 3) * w + (in[i] & 7)];
            memcpy(dst + Swz(bx, by, w, h), blk, sizeof blk);
        }
}
static void *TexCreate(int w, int h, const void *px, int store)     // w, h: 8 to 1024
{
    static const D3DFORMAT fmts[4] = { D3DFMT_A8R8G8B8, D3DFMT_A1R5G5B5, D3DFMT_R5G6B5, D3DFMT_A4R4G4B4 };
    LPDIRECT3DTEXTURE8 t = NULL;
    D3DLOCKED_RECT lr;
    if (store < 0 || store > 3) store = 0;
    if (!s_dev || FAILED(s_dev->CreateTexture(w, h, 1, 0, fmts[store], 0, &t)) || !t) return NULL;
    if (SUCCEEDED(t->LockRect(0, &lr, NULL, 0))) {
        if (store == RTEX_8888) Swizzle((DWORD *)lr.pBits, (const DWORD *)px, w, h);
        else Swizzle((WORD *)lr.pBits, (const WORD *)px, w, h);
        t->UnlockRect(0);
    }
    return t;
}
/* The GPU may still be drawing last frame with it: wait before freeing. */
static void TexDestroy(void *t)
{
    if (!t) return;
    ((LPDIRECT3DTEXTURE8)t)->BlockUntilNotBusy();
    ((LPDIRECT3DTEXTURE8)t)->Release();
}

static DWORD BlendOf(int f, bool src)
{
    switch (f) {
    case RB_ZERO: return D3DBLEND_ZERO;
    case RB_ONE: return D3DBLEND_ONE;
    case RB_OTHER: return src ? D3DBLEND_DESTCOLOR : D3DBLEND_SRCCOLOR;
    case RB_INV_OTHER: return src ? D3DBLEND_INVDESTCOLOR : D3DBLEND_INVSRCCOLOR;
    case RB_SRC_ALPHA: return D3DBLEND_SRCALPHA;
    case RB_INV_SRC_ALPHA: return D3DBLEND_INVSRCALPHA;
    case RB_DST_ALPHA: return D3DBLEND_DESTALPHA;
    default: return D3DBLEND_INVDESTALPHA;
    }
}
static DWORD ZFuncOf(int f)
{
    static const DWORD m[8] = { D3DCMP_NEVER, D3DCMP_LESS, D3DCMP_EQUAL, D3DCMP_LESSEQUAL,
                                D3DCMP_GREATER, D3DCMP_NOTEQUAL, D3DCMP_GREATEREQUAL, D3DCMP_ALWAYS };
    return m[f & 7];
}

/* Draw-call cost dominates on the Xbox (and far more in xemu, which emulates every
 * push-buffer method): a frame has ~900 strips. Render states are cached so only
 * changes reach D3D, and consecutive strips with the same state are drawn as one
 * triangle list (order kept, which the sorted translucent list needs). */
static DWORD s_rsVal[512], s_tssVal[64];
static unsigned char s_rsOk[512], s_tssOk[64];
static LPDIRECT3DTEXTURE8 s_curTex;
static void StateCacheReset()
{
    memset(s_rsOk, 0, sizeof s_rsOk);
    memset(s_tssOk, 0, sizeof s_tssOk);
    s_curTex = (LPDIRECT3DTEXTURE8)(INT_PTR)-1;
}
static void RS(D3DRENDERSTATETYPE st, DWORD v)
{
    unsigned i = (unsigned)st;
    if (i < 512) { if (s_rsOk[i] && s_rsVal[i] == v) return; s_rsOk[i] = 1; s_rsVal[i] = v; }
    s_dev->SetRenderState(st, v);
}
static void TSS0(D3DTEXTURESTAGESTATETYPE st, DWORD v)
{
    unsigned i = (unsigned)st;
    if (i < 64) { if (s_tssOk[i] && s_tssVal[i] == v) return; s_tssOk[i] = 1; s_tssVal[i] = v; }
    s_dev->SetTextureStageState(0, st, v);
}
static bool SameState(const RStrip *a, const RStrip *b)
{
    if (a->gid == b->gid && a->gid) return true;
    return a->tex == b->tex && a->list == b->list &&
           a->blend_src == b->blend_src && a->blend_dst == b->blend_dst && a->zfunc == b->zfunc &&
           a->zwrite == b->zwrite && a->shading == b->shading && a->use_alpha == b->use_alpha &&
           a->ignore_tex_alpha == b->ignore_tex_alpha && a->offset == b->offset && a->filter == b->filter &&
           a->clamp_u == b->clamp_u && a->clamp_v == b->clamp_v && a->flip_u == b->flip_u && a->flip_v == b->flip_v &&
           a->alpha_test == b->alpha_test && a->fog == b->fog && (!a->fog || a->fog_color == b->fog_color);
}
/* A frame's vertices are all copied to a vertex buffer before its first draw, which then
 * only sends 16-bit indices. Two things matter for the speed:
 *   - not inline (three whole 32-byte vertices per triangle was over 1 MB of push buffer a
 *     frame, which xemu handles word by word);
 *   - not a bit at a time between the draws: xemu keeps a copy of vertex memory, and when a
 *     draw finds a page changed that this frame has already used, it stops and waits for the
 *     PC's GPU. A screen full of particles (1,000 draws) took a third of a second that way.
 * The buffers are used in turn, each only after the GPU has passed the fence set behind its
 * last draw. A frame with more vertices than one holds is drawn in several parts. */
#define VB_VERTS  32768                     // 1 MB each
#define VB_COUNT  3
#define BATCH_IDX 6000                      // a multiple of 3
static LPDIRECT3DVERTEXBUFFER8 s_vb[VB_COUNT];
static RVertex *s_vbMem[VB_COUNT];
static DWORD s_vbFence[VB_COUNT];
static bool s_vbFenced[VB_COUNT];
static int s_vbN = -1, s_vbCur;             // s_vbN: buffers made, -1 = not tried yet
static int s_partEnd;                       // strips up to here are in the current buffer ...
static WORD s_vbAt[TA_MAX_STRIPS + 1];      // ... each at this vertex
static WORD s_idx[BATCH_IDX];
static void VbInit()
{
    for (s_vbN = 0; s_vbN < VB_COUNT; s_vbN++) {
        BYTE *p = NULL;
        if (FAILED(s_dev->CreateVertexBuffer(VB_VERTS * sizeof(RVertex), D3DUSAGE_WRITEONLY, RFVF, D3DPOOL_DEFAULT, &s_vb[s_vbN]))) break;
        if (FAILED(s_vb[s_vbN]->Lock(0, 0, &p, 0)) || !p) { s_vb[s_vbN]->Release(); break; }
        s_vb[s_vbN]->Unlock();              // (the memory stays where it is on the Xbox)
        s_vbMem[s_vbN] = (RVertex *)p;
    }
    if (s_vbN < 2) s_vbN = 0;               // no memory: draw inline
}
static void DrawStripUP(const RVertex *v, int count)
{
    s_dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, count - 2, v, sizeof(RVertex));
}
/* The draws from the current buffer are all sent. */
static void VbDone()
{
    s_vbFence[s_vbCur] = s_dev->InsertFence(); s_vbFenced[s_vbCur] = true;
}
/* Copy the vertices of strips from `from` on, as many as fit, to the next buffer. */
static void VbFill(const RFrame *f, int from)
{
    int pos = 0, i = from;
    s_vbCur = (s_vbCur + 1) % s_vbN;
    if (s_vbFenced[s_vbCur]) { s_dev->BlockOnFence(s_vbFence[s_vbCur]); s_vbFenced[s_vbCur] = false; }
    while (i < f->ns && pos + f->s[i].count <= VB_VERTS) {
        int first = f->s[i].first, end = first, at = pos;     // strips that follow each other go in one copy
        while (i < f->ns && f->s[i].first == end && pos + f->s[i].count <= VB_VERTS) {
            s_vbAt[i] = (WORD)pos;
            pos += f->s[i].count; end += f->s[i].count; i++;
        }
        memcpy(&s_vbMem[s_vbCur][at], &f->v[first], (size_t)(end - first) * sizeof(RVertex));
    }
    s_partEnd = i;
    s_dev->FlushVertexCache();              // it may still hold this buffer's old vertices
    s_dev->SetStreamSource(0, s_vb[s_vbCur], sizeof(RVertex));
}
static void DrawBatch(const RFrame *f, int from, int to)
{
    while (from < to) {
        if (from >= s_partEnd && s_vbN) {
            if (s_partEnd) VbDone();
            VbFill(f, from);
        }
        if (!s_vbN || from >= s_partEnd) {  // no buffers, or a strip too long for one
            DrawStripUP(&f->v[f->s[from].first], f->s[from].count);
            from++;
            if (s_vbN) s_partEnd = from;
            continue;
        }
        int end = to < s_partEnd ? to : s_partEnd, n = 0;
        // always lists, also for a lone strip: another primitive type is another set of shaders in xemu
        for (; from < end; from++) {
            int at = s_vbAt[from];
            for (int t = f->s[from].count - 2; t > 0; t--, at++) {
                if (n + 3 > BATCH_IDX) { s_dev->DrawIndexedVertices(D3DPT_TRIANGLELIST, n, s_idx); n = 0; }
                s_idx[n] = (WORD)at; s_idx[n + 1] = (WORD)(at + 1); s_idx[n + 2] = (WORD)(at + 2);
                n += 3;
            }
        }
        if (n) s_dev->DrawIndexedVertices(D3DPT_TRIANGLELIST, n, s_idx);
    }
}

/* ---- speed readout (Back + Y) ----------------------------------------------------
 * Where a frame's time goes, averaged over about a second, in milliseconds:
 * GAME the game's own code, IDLE its waiting, BUILD sdk/render.c, DRAW the D3D calls,
 * SHOW waiting in Present for the GPU and the vertical blank; TOP the most GAME + BUILD +
 * DRAW any one frame took in the last five seconds or so. */
enum { SP_GAME, SP_IDLE, SP_BUILD, SP_DRAW, SP_SHOW, SP_N };
static LARGE_INTEGER s_spLast, s_spFreq;
static unsigned long s_spSum[SP_N], s_spFrames, s_spVerts, s_spDraws;
static unsigned long s_spWork, s_spTop[5];  // this frame's work; the worst frame in each of the last seconds
static int s_spTopN;
static bool s_spOn;
/* Back + X, with the readout on: leave something out, to see what the time goes into.
 * 1 nothing is drawn, 2 no translucent shapes, 3 all shapes in one state (no textures, no
 * blending, a single draw call or two). 0 the game as it is. */
static int s_spTest;
static LPDIRECT3DTEXTURE8 s_spTex[2];
static int s_spCur;
#define SP_W 192
#define SP_H 30
/* The time since the last mark belongs to `what`. */
static void SpMark(int what)
{
    LARGE_INTEGER now;
    if (!s_spOn) return;
    QueryPerformanceCounter(&now);
    unsigned long d = (unsigned long)(now.QuadPart - s_spLast.QuadPart);
    s_spSum[what] += d;
    if (what == SP_GAME || what == SP_BUILD || what == SP_DRAW) s_spWork += d;
    s_spLast = now;
}
static void SpTest() { if (s_spOn) s_spTest = (s_spTest + 1) & 3; }
static void SpToggle()
{
    s_spOn = !s_spOn; s_spTest = 0;
    memset(s_spSum, 0, sizeof s_spSum); s_spFrames = s_spVerts = s_spDraws = 0;
    memset(s_spTop, 0, sizeof s_spTop); s_spWork = 0;
    QueryPerformanceFrequency(&s_spFreq); QueryPerformanceCounter(&s_spLast);
}
static void SpTenths(char *line, const char *name, unsigned long tenths)
{
    char num[12];
    strcat(line, name); strcat(line, " "); Dec(num, tenths / 10); strcat(line, num);
    strcat(line, "."); Dec(num, tenths % 10); strcat(line, num); strcat(line, " ");
}
static void SpText()                        // a new text about once a second
{
    static const char *const name[SP_N] = { "GAME", "IDLE", "BUILD", "DRAW", "SHOW" };
    char line[3][64], num[12];
    unsigned long total = 0, n = s_spFrames;
    double per;
    D3DLOCKED_RECT lr;
    for (int i = 0; i < SP_N; i++) total += s_spSum[i];
    if (!n || !s_spFreq.QuadPart || (s_spTex[s_spCur] && total < (unsigned long)s_spFreq.QuadPart)) return;
    per = 10000.0 / ((double)s_spFreq.QuadPart * n);        // counts -> tenths of a millisecond per frame
    line[0][0] = line[1][0] = line[2][0] = 0;
    SpTenths(line[0], "FPS", (unsigned long)(10.0 * n * (double)s_spFreq.QuadPart / total + 0.5));
    SpTenths(line[0], name[SP_GAME], (unsigned long)(s_spSum[SP_GAME] * per + 0.5));
    SpTenths(line[1], name[SP_BUILD], (unsigned long)(s_spSum[SP_BUILD] * per + 0.5));
    SpTenths(line[1], name[SP_DRAW], (unsigned long)(s_spSum[SP_DRAW] * per + 0.5));
    SpTenths(line[2], name[SP_IDLE], (unsigned long)(s_spSum[SP_IDLE] * per + 0.5));
    SpTenths(line[2], name[SP_SHOW], (unsigned long)(s_spSum[SP_SHOW] * per + 0.5));
    {
        unsigned long top = 0;
        for (int i = 0; i < 5; i++) if (s_spTop[i] > top) top = s_spTop[i];
        SpTenths(line[2], "TOP", (unsigned long)(top * per * n + 0.5));
        s_spTopN = (s_spTopN + 1) % 5; s_spTop[s_spTopN] = 0;
    }
    strcat(line[0], "V "); Dec(num, s_spVerts / n); strcat(line[0], num);
    strcat(line[1], "D "); Dec(num, s_spDraws / n); strcat(line[1], num);
    if (s_spTest) { strcat(line[1], " T"); Dec(num, (unsigned long)s_spTest); strcat(line[1], num); }
    memset(s_spSum, 0, sizeof s_spSum); s_spFrames = s_spVerts = s_spDraws = 0;
    s_spCur ^= 1;
    LPDIRECT3DTEXTURE8 &t = s_spTex[s_spCur];
    if (!t && FAILED(s_dev->CreateTexture(SP_W, SP_H, 1, 0, D3DFMT_LIN_X8R8G8B8, 0, &t))) { t = NULL; return; }
    if (FAILED(t->LockRect(0, &lr, NULL, 0))) return;
    for (int y = 0; y < SP_H; y++) memset((BYTE *)lr.pBits + y * lr.Pitch, 0, SP_W * 4);
    for (int ln = 0; ln < 3; ln++)
        for (int i = 0; line[ln][i] && i * 6 + 6 <= SP_W; i++) {
            const unsigned char *g = Glyph(line[ln][i]);
            for (int gy = 0; gy < 7; gy++)
                for (int gx = 0; gx < 5; gx++)
                    if (g[gy] & (0x10 >> gx)) ((DWORD *)((BYTE *)lr.pBits + (ln * 10 + 1 + gy) * lr.Pitch))[i * 6 + gx] = 0xFFFFFF60;
        }
    t->UnlockRect(0);
}
static void SpDraw()
{
    LPDIRECT3DTEXTURE8 t = s_spTex[s_spCur];
    if (!t) return;
    const float x0 = 639.5f - SP_W * 2, x1 = 639.5f, y0 = 479.5f - SP_H * 2, y1 = 479.5f;
    const RVertex q[4] = {
        { x0, y0, 0.5f, 1, 0xFFFFFFFF, 0xFF000000, 0, 0 },    { x1, y0, 0.5f, 1, 0xFFFFFFFF, 0xFF000000, SP_W, 0 },
        { x0, y1, 0.5f, 1, 0xFFFFFFFF, 0xFF000000, 0, SP_H }, { x1, y1, 0.5f, 1, 0xFFFFFFFF, 0xFF000000, SP_W, SP_H } };
    RS(D3DRS_ZENABLE, D3DZB_FALSE); RS(D3DRS_ZWRITEENABLE, FALSE);
    RS(D3DRS_ALPHABLENDENABLE, FALSE); RS(D3DRS_ALPHATESTENABLE, FALSE); RS(D3DRS_SPECULARENABLE, FALSE); RS(D3DRS_FOGENABLE, FALSE);
    s_dev->SetTexture(0, t); s_curTex = t;
    TSS0(D3DTSS_COLOROP, D3DTOP_SELECTARG1); TSS0(D3DTSS_COLORARG1, D3DTA_TEXTURE);
    TSS0(D3DTSS_ALPHAOP, D3DTOP_SELECTARG1); TSS0(D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    TSS0(D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP); TSS0(D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
    TSS0(D3DTSS_MINFILTER, D3DTEXF_POINT); TSS0(D3DTSS_MAGFILTER, D3DTEXF_POINT); TSS0(D3DTSS_MIPFILTER, D3DTEXF_NONE);
    DrawStripUP(q, 4);
}

static void DrawFrame(const RFrame *f, bool present = true)
{
    s_dev->Clear(0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, f->clear_color, 1.0f, 0);
    s_dev->BeginScene();
    StateCacheReset();
    s_dev->SetVertexShader(RFVF);
    s_dev->SetIndices(NULL, 0);
    if (s_vbN < 0) VbInit();
    s_partEnd = 0;
    RS(D3DRS_CULLMODE, D3DCULL_NONE);
    RS(D3DRS_LIGHTING, FALSE);
    RS(D3DRS_ZENABLE, D3DZB_TRUE);
    RS(D3DRS_ALPHAFUNC, D3DCMP_GREATEREQUAL);
    RS(D3DRS_TEXTUREFACTOR, 0xFFFFFFFF);
    // PowerVR fog (sdk/render.c): the fog factor comes in the specular alpha of the
    // pre-transformed vertices (255 = none), so table fog is off: D3D vertex fog.
    RS(D3DRS_FOGTABLEMODE, D3DFOG_NONE);
    s_dev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    s_dev->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    for (int i = 0; i < f->ns; ) {
        const RStrip *s = &f->s[i];
        int j = i + 1;
        while (j < f->ns && (s_spTest == 3 || SameState(s, &f->s[j]))) j++;
        LPDIRECT3DTEXTURE8 t = (LPDIRECT3DTEXTURE8)s->tex;
        bool trans = s->list == TA_TRANS;
        if (s_spTest == 1 || (s_spTest == 2 && trans)) { i = j; continue; }
        if (s_spTest == 3) t = NULL;
        RS(D3DRS_ZFUNC, ZFuncOf(s->zfunc));
        RS(D3DRS_ZWRITEENABLE, s->zwrite ? TRUE : FALSE);
        RS(D3DRS_ALPHABLENDENABLE, trans ? TRUE : FALSE);
        if (trans) {
            RS(D3DRS_SRCBLEND, BlendOf(s->blend_src, true));
            RS(D3DRS_DESTBLEND, BlendOf(s->blend_dst, false));
        }
        RS(D3DRS_ALPHATESTENABLE, s->alpha_test ? TRUE : FALSE);
        if (s->alpha_test) RS(D3DRS_ALPHAREF, s->alpha_test);
        RS(D3DRS_SPECULARENABLE, s->offset ? TRUE : FALSE);
        RS(D3DRS_FOGENABLE, s->fog ? TRUE : FALSE);
        if (s->fog) RS(D3DRS_FOGCOLOR, 0xFF000000 | s->fog_color);
        if (t != s_curTex) { s_dev->SetTexture(0, t); s_curTex = t; }
        if (t) {
            DWORD ca = D3DTA_TEXTURE, aa = s->ignore_tex_alpha ? D3DTA_TFACTOR : D3DTA_TEXTURE;
            switch (s->shading) {
            case RS_DECAL:
                TSS0(D3DTSS_COLOROP, D3DTOP_SELECTARG1);
                TSS0(D3DTSS_COLORARG1, ca);
                TSS0(D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
                TSS0(D3DTSS_ALPHAARG1, aa);
                break;
            case RS_MODULATE:
                TSS0(D3DTSS_COLOROP, D3DTOP_MODULATE);
                TSS0(D3DTSS_COLORARG1, ca);
                TSS0(D3DTSS_COLORARG2, D3DTA_DIFFUSE);
                TSS0(D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
                TSS0(D3DTSS_ALPHAARG1, aa);
                break;
            case RS_DECAL_ALPHA:
                TSS0(D3DTSS_COLOROP, s->ignore_tex_alpha ? D3DTOP_SELECTARG1 : D3DTOP_BLENDTEXTUREALPHA);
                TSS0(D3DTSS_COLORARG1, ca);
                TSS0(D3DTSS_COLORARG2, D3DTA_DIFFUSE);
                TSS0(D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
                TSS0(D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
                break;
            default:   // modulate alpha
                TSS0(D3DTSS_COLOROP, D3DTOP_MODULATE);
                TSS0(D3DTSS_COLORARG1, ca);
                TSS0(D3DTSS_COLORARG2, D3DTA_DIFFUSE);
                TSS0(D3DTSS_ALPHAOP, s->ignore_tex_alpha ? D3DTOP_SELECTARG1 : D3DTOP_MODULATE);
                TSS0(D3DTSS_ALPHAARG1, s->ignore_tex_alpha ? D3DTA_DIFFUSE : D3DTA_TEXTURE);
                TSS0(D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
                break;
            }
            TSS0(D3DTSS_ADDRESSU, s->clamp_u ? D3DTADDRESS_CLAMP : s->flip_u ? D3DTADDRESS_MIRROR : D3DTADDRESS_WRAP);
            TSS0(D3DTSS_ADDRESSV, s->clamp_v ? D3DTADDRESS_CLAMP : s->flip_v ? D3DTADDRESS_MIRROR : D3DTADDRESS_WRAP);
            DWORD filt = s->filter ? D3DTEXF_LINEAR : D3DTEXF_POINT;
            TSS0(D3DTSS_MINFILTER, filt);
            TSS0(D3DTSS_MAGFILTER, filt);
            TSS0(D3DTSS_MIPFILTER, D3DTEXF_NONE);
        } else {
            TSS0(D3DTSS_COLOROP, D3DTOP_SELECTARG1);
            TSS0(D3DTSS_COLORARG1, D3DTA_DIFFUSE);
            TSS0(D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
            TSS0(D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
        }
        DrawBatch(f, i, j);
        s_spDraws++;
        i = j;
    }
    if (s_partEnd && s_vbN) VbDone();
    if (s_spOn && present) { s_spFrames++; s_spVerts += (unsigned long)f->nv; SpText(); SpDraw(); }
    s_dev->EndScene();
    SpMark(SP_DRAW);
    if (present) { if (s_spWork > s_spTop[s_spTopN]) s_spTop[s_spTopN] = s_spWork; s_spWork = 0; }
    if (present) { s_dev->Present(NULL, NULL, NULL, NULL); SpMark(SP_SHOW); }
}

/* Each guest frame (STARTRENDER): draw what the game sent, then start a new list.
 * Until the game draws something, the status screen shows what it is doing. */
static void Status()
{
    char num[12];
    const TaFrame *ta = ta_frame();
    strcpy(s_status[0], "FRAMES "); Dec(num, s_frames); strcat(s_status[0], num);
    strcat(s_status[0], " VBLANKS "); Dec(num, s_vblanks); strcat(s_status[0], num);
    {
        MEMORYSTATUS ms;
        GlobalMemoryStatus(&ms);
        strcat(s_status[0], " FREE "); Dec(num, (unsigned long)(ms.dwAvailPhys >> 10)); strcat(s_status[0], num); strcat(s_status[0], "K");
    }
    strcpy(s_status[1], "FILES "); Dec(num, s_opens); strcat(s_status[1], num);
    strcat(s_status[1], " "); strncat(s_status[1], s_lastFile, 30);
    if (s_openFails) { strcat(s_status[1], " FAIL "); strncat(s_status[1], s_lastFail, 20); }
    if (s_shortReads) {
        strcat(s_status[1], " BADREAD "); Dec(num, s_shortReads); strcat(s_status[1], num);
        strcat(s_status[1], " ERR "); Dec(num, s_lastReadErr); strcat(s_status[1], num);
        strcat(s_status[1], " "); Dec(num, s_lastShortGot); strcat(s_status[1], num);
        strcat(s_status[1], "/"); Dec(num, s_lastShortWant); strcat(s_status[1], num);
    }
    strcpy(s_status[2], "TA BLOCKS "); Dec(num, ta->blocks); strcat(s_status[2], num);
    strcat(s_status[2], " STRIPS "); Dec(num, (unsigned long)ta->nstrips); strcat(s_status[2], num);
    strcat(s_status[2], " VERTS "); Dec(num, (unsigned long)ta->nverts); strcat(s_status[2], num);
    strcpy(s_status[3], g_alt ? "ENGLISH" : "JAPANESE");
}
/* Render to texture (sdk/render.h): draw into the back buffer without showing it,
 * then copy the clip rectangle into emulated VRAM in the game's format. */
static uint32_t *s_rttPix;                  // 1.2 MB, only if the game ever renders to a texture
static void RenderToTexture(const RFrame *f, int w, int h)
{
    LPDIRECT3DSURFACE8 bb = NULL;
    D3DLOCKED_RECT lr;
    DrawFrame(f, false);
    if (!s_rttPix) s_rttPix = (uint32_t *)HeapAlloc(GetProcessHeap(), 0, 640 * 480 * 4);
    if (!s_rttPix) return;
    s_dev->BlockUntilIdle();
    if (FAILED(s_dev->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb) return;
    if (SUCCEEDED(bb->LockRect(&lr, NULL, D3DLOCK_READONLY))) {
        for (int y = 0; y < h; y++) memcpy(&s_rttPix[y * w], (const BYTE *)lr.pBits + y * lr.Pitch, (size_t)w * 4);
        bb->UnlockRect();
        render_rtt_store(s_rttPix, w, w, h);
    }
    bb->Release();
}
static volatile unsigned long s_emptyRun;   // frames in a row with nothing drawn (FreezeThread)
static void OnRender(void)
{
    s_frames++;
    if (!ta_scene_ready()) return;          // nothing new in that buffer (a late frame): keep the picture
    if (s_dev) {
        SpMark(SP_GAME);
        const RFrame *f = render_build(ta_frame());
        int rw, rh;
        SpMark(SP_BUILD);
        if (render_rtt(&rw, &rh)) RenderToTexture(f, rw, rh);
        else if (f->ns) { s_gameShown = true; s_emptyRun = 0; DrawFrame(f); }
        else if (s_gameShown) s_emptyRun++;     // rendering, but nothing in the frame
        else if (!s_gameShown && s_frames % 30 == 0) { Status(); DrawScreen(); }
    }
    ta_frame_reset();
}

/* ---- movies (sdk/movie.c) ------------------------------------------------------ */
static LPDIRECT3DTEXTURE8 s_mvTex[4];
static int s_mvW, s_mvH, s_mvN;
static void MovieClear()
{
    if (!s_dev) return;
    for (int i = 0; i < 3; i++) {           // every buffer of the swap chain
        s_dev->Clear(0, NULL, D3DCLEAR_TARGET, 0xFF000000, 1.0f, 0);
        s_dev->Present(NULL, NULL, NULL, NULL);
    }
}
extern "C" int plat_movie_open(int w, int h, int slots)
{
    s_mvN = 0;
    if (!s_dev) return 0;
    for (; s_mvN < slots && s_mvN < 4; s_mvN++) {
        s_mvTex[s_mvN] = NULL;
        for (int t = 0; t < 2 && !s_mvTex[s_mvN]; t++) {
            if (FAILED(s_dev->CreateTexture(w, h, 1, 0, D3DFMT_LIN_X8R8G8B8, 0, &s_mvTex[s_mvN]))) s_mvTex[s_mvN] = NULL;
            if (!s_mvTex[s_mvN] && !render_trim((unsigned long)(w * h * 4))) break;   // cached game textures make room
        }
        if (!s_mvTex[s_mvN]) break;
    }
    s_mvW = w; s_mvH = h;
    s_gameShown = true; s_emptyRun = 0;
    MovieClear();
    return s_mvN;
}
extern "C" void *plat_movie_lock(int slot, int *pitch)
{
    D3DLOCKED_RECT lr;
    if (FAILED(s_mvTex[slot]->LockRect(0, &lr, NULL, 0))) return NULL;     // waits until the GPU is done with it
    *pitch = lr.Pitch;
    return lr.pBits;
}
extern "C" void plat_movie_unlock(int slot) { s_mvTex[slot]->UnlockRect(0); }
extern "C" void plat_movie_show(int slot, int top, int bottom)
{
    s_frames++;                             // FreezeThread: still alive
    const float y0 = (float)top, y1 = (float)bottom, u = (float)s_mvW, v = (float)s_mvH;
    const RVertex q[4] = {
        { -0.5f,  y0 - 0.5f, 0.5f, 1, 0xFFFFFFFF, 0xFF000000, 0, 0 }, { 639.5f, y0 - 0.5f, 0.5f, 1, 0xFFFFFFFF, 0xFF000000, u, 0 },
        { -0.5f,  y1 - 0.5f, 0.5f, 1, 0xFFFFFFFF, 0xFF000000, 0, v }, { 639.5f, y1 - 0.5f, 0.5f, 1, 0xFFFFFFFF, 0xFF000000, u, v } };
    s_dev->Clear(0, NULL, D3DCLEAR_TARGET, 0xFF000000, 1.0f, 0);
    s_dev->BeginScene();
    StateCacheReset();
    s_dev->SetVertexShader(RFVF);
    RS(D3DRS_CULLMODE, D3DCULL_NONE); RS(D3DRS_LIGHTING, FALSE); RS(D3DRS_ZENABLE, D3DZB_FALSE);
    RS(D3DRS_ALPHABLENDENABLE, FALSE); RS(D3DRS_ALPHATESTENABLE, FALSE); RS(D3DRS_SPECULARENABLE, FALSE); RS(D3DRS_FOGENABLE, FALSE);
    s_dev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    s_dev->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    s_dev->SetTexture(0, s_mvTex[slot]);
    TSS0(D3DTSS_COLOROP, D3DTOP_SELECTARG1); TSS0(D3DTSS_COLORARG1, D3DTA_TEXTURE);
    TSS0(D3DTSS_ALPHAOP, D3DTOP_SELECTARG1); TSS0(D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    TSS0(D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP); TSS0(D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);   // linear textures only clamp
    TSS0(D3DTSS_MINFILTER, D3DTEXF_LINEAR); TSS0(D3DTSS_MAGFILTER, D3DTEXF_LINEAR); TSS0(D3DTSS_MIPFILTER, D3DTEXF_NONE);
    s_dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, sizeof(RVertex));
    s_dev->EndScene();
    s_dev->Present(NULL, NULL, NULL, NULL);
}
extern "C" void plat_movie_close(void)
{
    MovieClear();
    s_dev->SetTexture(0, NULL);
    s_dev->BlockUntilIdle();
    for (int i = 0; i < s_mvN; i++) if (s_mvTex[i]) { s_mvTex[i]->Release(); s_mvTex[i] = NULL; }
    s_mvN = 0;
}


/* Fibers for Shinobi's guest threads (sdk/thread.c). The running fiber is tracked
 * here rather than read with GetCurrentFiber(), which reads thread-local storage
 * that the Xbox runtime cannot initialise the way modern MSVC expects. */
static LPVOID s_mainFiber, s_curFiber;
struct FiberStart { void (*fn)(void *); void *arg; };
static VOID WINAPI FiberMain(LPVOID p)
{
    FiberStart *fs = (FiberStart *)p;
    fs->fn(fs->arg);
    for (;;) Sleep(1000);              /* guest threads never return; thread.c reports it */
}
static void FibersInit()
{
    if (!s_mainFiber) s_curFiber = s_mainFiber = ConvertThreadToFiber(NULL);
}
extern "C" plat_fiber plat_fiber_self(void)
{
    FibersInit();
    return s_curFiber;
}
extern "C" void sh4_report(const char *what, uint32_t a, uint32_t b);
static unsigned long s_fibers;          // live fibers (freeze/stop screens)
extern "C" plat_fiber plat_fiber_create(void (*fn)(void *), void *arg)
{
    FiberStart *fs = new FiberStart;
    fs->fn = fn; fs->arg = arg;
    FibersInit();
    LPVOID f = CreateFiber(256 * 1024, FiberMain, fs);
    if (!f) {                           // memory is short: give back cached textures (they reload on demand)
        render_trim(8ul << 20);
        f = CreateFiber(256 * 1024, FiberMain, fs);
    }
    if (!f) {
        MEMORYSTATUS ms;
        GlobalMemoryStatus(&ms);
        sh4_report("fiber: CreateFiber failed, free KB / live fibers", (uint32_t)(ms.dwAvailPhys >> 10), s_fibers);
    }
    s_fibers++;
    return f;
}
// A guest task or thread set up again in the same buffer gets a new fiber; the old one
// is never resumed, so its stack is given back (each is 256 KB of a 64 MB console).
extern "C" void plat_fiber_delete(plat_fiber f)
{
    if (!f || f == s_curFiber || f == s_mainFiber) return;
    DeleteFiber(f);
    s_fibers--;
}
extern "C" void plat_fiber_switch(plat_fiber to)
{
    s_curFiber = to;
    SwitchToFiber(to);
}

extern "C" void plat_idle(void) { SpMark(SP_GAME); Sleep(0); SpMark(SP_IDLE); }
extern "C" void plat_wait_vblank(void)
{
    s_vblankWaits++;
    SpMark(SP_GAME);
    if (s_dev) s_dev->BlockUntilVerticalBlank();
    SpMark(SP_IDLE);
}

// Disc files: the extracted disc lives in D:\data\disc (Media\data\disc in the repo).
static HANDLE s_files[64];
static void DiscPath(const char *path, char *full, size_t max)
{
    full[0] = 0;
    strncat(full, "D:\\data\\disc\\", max - 1);
    strncat(full, path, max - strlen(full) - 1);
    size_t n = strlen(full);
    if (n && full[n - 1] == '\\') full[n - 1] = 0;
}
// Xbox replacement files (D:\data\xbox, same layout as the disc; D:\data\xbox\en first
// when the text is English): the English font, the Duke controller and Memory Unit icons
// (README §7.1, §7.2). Textures inside PVM archives are spliced in by sdk/gdfs.c.
// The replacement files are listed once at boot (about a hundred with the Enhanced extras), so the many lookups the
// PVM splice makes (one per texture in each archive) don't each hit the DVD. If the list
// ever gets full, files not on it are looked for on the disc.
#define MAX_OVR 512
static char s_ovr[MAX_OVR][64];         // "EN\COMMON\M_FONT.PVR", "COMMON\PAD.PVR" (upper case)
static int  s_novr = -1;
static bool s_ovrFull;
static void OvrScan(const char *dir, const char *rel)
{
    char pat[300];
    WIN32_FIND_DATAA fd;
    strcpy(pat, dir); strcat(pat, "*");
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        char sub[300], subrel[200];
        if (fd.cFileName[0] == '.') continue;
        if (strlen(rel) + strlen(fd.cFileName) + 2 >= sizeof subrel) continue;
        strcpy(subrel, rel); strcat(subrel, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            strcpy(sub, dir); strcat(sub, fd.cFileName); strcat(sub, "\\");
            strcat(subrel, "\\");
            OvrScan(sub, subrel);
        } else if (s_novr == MAX_OVR || strlen(subrel) >= sizeof s_ovr[0]) {
            s_ovrFull = true;
        } else {
            for (char *q = subrel; *q; q++) if (*q >= 'a' && *q <= 'z') *q -= 32;
            strcpy(s_ovr[s_novr++], subrel);
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}
static bool OvrHas(const char *rel)
{
    if (s_novr < 0) { s_novr = 0; OvrScan("D:\\data\\xbox\\", ""); }
    for (int i = 0; i < s_novr; i++) if (!_stricmp(s_ovr[i], rel)) return true;
    return s_ovrFull;
}
static HANDLE OpenOverride(const char *path)
{
    char full[512];
    HANDLE f = INVALID_HANDLE_VALUE;
    for (int pass = g_alt ? 0 : 1; pass < 2 && f == INVALID_HANDLE_VALUE; pass++) {
        char rel[200];
        rel[0] = 0;
        if (pass == 0) strcpy(rel, "EN\\");
        strncat(rel, path, sizeof(rel) - strlen(rel) - 1);
        if (!OvrHas(rel)) continue;
        full[0] = 0;
        strncat(full, pass == 0 ? "D:\\data\\xbox\\en\\" : "D:\\data\\xbox\\", sizeof(full) - 1);
        strncat(full, path, sizeof(full) - strlen(full) - 1);
        f = CreateFileA(full, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    }
    return f;
}
extern "C" int plat_file_open_override(const char *path)
{
    int h;
    for (h = 0; h < 64 && s_files[h]; h++) {}
    if (h == 64) return -1;
    HANDLE f = OpenOverride(path);
    if (f == INVALID_HANDLE_VALUE) return -1;
    s_files[h] = f;
    return h;
}
extern "C" int plat_file_open(const char *path)
{
    char full[512];
    int h;
    for (h = 0; h < 64 && s_files[h]; h++) {}
    if (h == 64) { s_openFails++; strncpy(s_lastFail, "(NO FREE HANDLE)", sizeof s_lastFail - 1); return -1; }
    HANDLE f = OpenOverride(path);
    if (f == INVALID_HANDLE_VALUE) {
        DiscPath(path, full, sizeof(full));
        f = CreateFileA(full, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    }
    if (f == INVALID_HANDLE_VALUE) { s_openFails++; strncpy(s_lastFail, path, sizeof s_lastFail - 1); return -1; }
    s_files[h] = f;
    s_opens++;
    strncpy(s_lastFile, path, sizeof s_lastFile - 1);
    return h;
}
extern "C" long plat_file_size(int h) { return (long)GetFileSize(s_files[h], NULL); }
// The last reads, for the stop screen: handle, offset, wanted, got, first word, error.
struct IoRec { int h; long off, want, got; DWORD first, err; };
static IoRec s_io[4];
static unsigned s_ioN, s_ioRetries;
extern "C" long plat_file_read(int h, long offset, void *dst, long n)
{
    if (h < 0 || h >= 64 || !s_files[h] || n <= 0) return 0;
    DWORD size = GetFileSize(s_files[h], NULL), got = 0, err = 0;
    long expect = size == INVALID_FILE_SIZE ? n : (DWORD)offset >= size ? 0 : (long)(size - (DWORD)offset) < n ? (long)(size - (DWORD)offset) : n;
    for (int t = 0; t < 6; t++) {           // a failed or short read (a disc hiccup) is tried again
        got = 0; err = 0;
        if (SetFilePointer(s_files[h], offset, NULL, FILE_BEGIN) == INVALID_SET_FILE_POINTER) err = GetLastError();
        else if (!ReadFile(s_files[h], dst, (DWORD)n, &got, NULL)) err = GetLastError();
        if (!err && (long)got >= expect) break;
        s_shortReads++; s_lastReadErr = err; s_lastShortWant = (unsigned long)n; s_lastShortGot = got;
        s_ioRetries++;
        Sleep(20 << t);
    }
    IoRec &r = s_io[s_ioN++ & 3];
    r.h = h; r.off = offset; r.want = n; r.got = (long)got; r.err = err; r.first = 0;
    if (got >= 4) memcpy(&r.first, dst, 4);
    return (long)got;
}
extern "C" void plat_file_close(int h)
{
    if (h >= 0 && h < 64 && s_files[h]) { CloseHandle(s_files[h]); s_files[h] = NULL; }
}
extern "C" int plat_dir_exists(const char *path)
{
    char full[512];
    DiscPath(path, full, sizeof(full));
    DWORD a = GetFileAttributesA(full);
    return a != 0xFFFFFFFF && (a & FILE_ATTRIBUTE_DIRECTORY);
}

// Local time as seconds since 1950-01-01, the Dreamcast RTC format.
extern "C" unsigned long plat_rtc_seconds(void)
{
    FILETIME utc, local;
    GetSystemTimeAsFileTime(&utc);
    FileTimeToLocalFileTime(&utc, &local);
    ULARGE_INTEGER t;
    t.LowPart = local.dwLowDateTime;
    t.HighPart = local.dwHighDateTime;
    // FILETIME counts 100 ns since 1601-01-01; 1601 -> 1950 is 127469 days.
    return (unsigned long)(t.QuadPart / 10000000ull - 127469ull * 86400ull);
}

static void OnFault(const char *what, uint32_t a, uint32_t b)
{
    char ha[9], hb[9], hpr[9], hsp[9], tail[64];
    Hex8(ha, a); Hex8(hb, b); Hex8(hpr, g_ctx.pr); Hex8(hsp, g_ctx.r[15]);
    tail[0] = 0;
    strcat(tail, " "); strcat(tail, ha); strcat(tail, " "); strcat(tail, hb);
    strcat(tail, " (PR "); strcat(tail, hpr); strcat(tail, ", r15 "); strcat(tail, hsp); strcat(tail, ")");
    s_bg = 0xFF501010;
    Log("stopped: ", what, tail);
    {   // CRI's last error message and the last disc reads
        char line[96], h[9];
        if (loading_last_error()[0]) { line[0] = 0; strncat(line, "CRI: ", 6); strncat(line, loading_last_error(), 80); ScreenLine(line); }
        for (unsigned i = s_ioN > 4 ? s_ioN - 4 : 0; i < s_ioN; i++) {
            const IoRec &r = s_io[i & 3];
            strcpy(line, "READ "); Hex8(h, (uint32_t)r.off); strcat(line, h);
            strcat(line, " N "); Hex8(h, (uint32_t)r.want); strcat(line, h + 2);
            strcat(line, " GOT "); Hex8(h, (uint32_t)r.got); strcat(line, h + 2);
            strcat(line, " = "); Hex8(h, r.first); strcat(line, h);
            if (r.err) { strcat(line, " E"); Hex8(h, r.err); strcat(line, h + 4); }
            ScreenLine(line);
        }
        strcpy(line, "RETRIES: READ "); Dec(h, s_ioRetries); strcat(line, h); strcat(line, " LOAD "); Dec(h, loading_retries()); strcat(line, h);
        ScreenLine(line);
    }
#if defined(SH4_CALLSTACK)
    {   // guest call chain, innermost last (Debug builds)
        char line[80], h[9];
        int first = g_callstack_depth > 8 ? g_callstack_depth - 8 : 0;
        line[0] = 0;
        strcat(line, "CALLS:");
        for (int i = first; i < g_callstack_depth && i < SH4_CALLSTACK_MAX; i++) {
            Hex8(h, g_callstack[i]); strcat(line, " "); strcat(line, h);
        }
        ScreenLine(line);
    }
#endif
    for (int i = 0; i < 16; i += 2) {
        char line[80], h[9];
        line[0] = 0;
        for (int k = 0; k < 2; k++) {
            char reg[8] = "R";
            int n = i + k;
            if (n >= 10) { reg[1] = '1'; reg[2] = (char)('0' + n - 10); reg[3] = 0; }
            else { reg[1] = (char)('0' + n); reg[2] = ' '; reg[3] = 0; }
            Hex8(h, g_ctx.r[n]);
            strcat(line, reg); strcat(line, " "); strcat(line, h); strcat(line, "  ");
        }
        ScreenLine(line);
    }
    Halt();
}


/* ---- saves (README §5.6.2) --------------------------------------------------------
 * The emulated VMU's image and the play-log record are files in one Xbox save game
 * ("Save Data"), on the hard disk (U:) by default or on a memory unit chosen at boot.
 * They show up in the dashboard's memory manager under the game. */
static char  s_saveRoot = 'U';             // drive: U = hard disk, or a mounted memory unit
static char  s_saveDir[MAX_PATH];
static bool  s_saveOpen, s_saveFailed;
static char  s_saveWhere[40] = "HARD DISK";
static bool SaveOpen()
{
    if (s_saveOpen) return true;
    if (s_saveFailed) return false;
    char root[4] = { s_saveRoot, ':', '\\', 0 };
    if (XCreateSaveGame(root, L"Save Data", OPEN_ALWAYS, 0, s_saveDir, MAX_PATH) != ERROR_SUCCESS) {
        if (s_saveRoot != 'U') {           // memory unit full or gone: fall back to the hard disk
            s_saveRoot = 'U'; strcpy(s_saveWhere, "HARD DISK");
            root[0] = 'U';
            if (XCreateSaveGame(root, L"Save Data", OPEN_ALWAYS, 0, s_saveDir, MAX_PATH) == ERROR_SUCCESS) { s_saveOpen = true; return true; }
        }
        s_saveFailed = true;
        Log("saves: could not open the save game on ", s_saveWhere);
        return false;
    }
    s_saveOpen = true;
    return true;
}
static void SavePath(char *out, const char *name)
{
    out[0] = 0;
    strncat(out, s_saveDir, MAX_PATH - 1);
    strncat(out, name, MAX_PATH - 1 - strlen(out));
}
extern "C" int plat_save_on_mu(void) { return s_saveRoot != 'U'; }
// Text language (README §7.2): Japanese when the console is set to Japanese, English otherwise.
extern "C" int plat_language_english(void) { return XGetLanguage() != XC_LANGUAGE_JAPANESE; }
extern "C" long plat_save_load(const char *name, void *buf, long size)
{
    char p[MAX_PATH];
    if (!SaveOpen()) return -1;
    SavePath(p, name);
    HANDLE f = CreateFileA(p, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return -1;
    DWORD got = 0;
    BOOL ok = ReadFile(f, buf, (DWORD)size, &got, NULL);
    CloseHandle(f);
    return ok ? (long)got : -1;
}
extern "C" void plat_save_store(const char *name, const void *buf, long size)
{
    char p[MAX_PATH];
    if (!SaveOpen()) return;
    SavePath(p, name);
    HANDLE f = CreateFileA(p, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD wr = 0;
    WriteFile(f, buf, (DWORD)size, &wr, NULL);
    FlushFileBuffers(f);
    CloseHandle(f);
}
/* If a memory unit is plugged in at boot, offer it (A = hard disk, B = memory unit);
 * the hard disk is the default and is taken after 5 seconds. */
static void SaveSelect()
{
    DWORD mus = XGetDevices(XDEVICE_TYPE_MEMORY_UNIT), t0 = GetTickCount();
    while (!mus && GetTickCount() - t0 < 1000) { Sleep(50); mus = XGetDevices(XDEVICE_TYPE_MEMORY_UNIT); }   // enumeration takes a moment
    if (!mus) return;
    DWORD port = 0, slot = XDEVICE_TOP_SLOT;
    for (DWORD i = 0; i < 4; i++) {
        if (mus & (1u << i))         { port = i; slot = XDEVICE_TOP_SLOT; break; }
        if (mus & (1u << (i + 16)))  { port = i; slot = XDEVICE_BOTTOM_SLOT; break; }
    }
    char line[64];
    strcpy(line, "MEMORY UNIT IN CONTROLLER ");
    { char d[2] = { (char)('1' + port), 0 }; strcat(line, d); }
    strcat(line, slot == XDEVICE_TOP_SLOT ? " (TOP SLOT)" : " (BOTTOM SLOT)");
    Log("SAVE TO:");
    Log("  A = HARD DISK (DEFAULT)");
    Log("  B = ", line);
    DrawScreen();
    DWORD start = GetTickCount();
    bool mu = false;
    while (GetTickCount() - start < 5000) {
        PadsUpdate();
        bool a = false, b = false;
        for (int i = 0; i < 4; i++) {
            XINPUT_STATE st;
            if (!s_pads[i] || XInputGetState(s_pads[i], &st) != ERROR_SUCCESS) continue;
            if (st.Gamepad.bAnalogButtons[XINPUT_GAMEPAD_A] > 30) a = true;
            if (st.Gamepad.bAnalogButtons[XINPUT_GAMEPAD_B] > 30) b = true;
        }
        if (a) break;
        if (b) { mu = true; break; }
        Sleep(30);
    }
    if (mu) {
        CHAR drive = 0;
        if (XMountMU(port, slot, &drive) == ERROR_SUCCESS && drive) {
            s_saveRoot = drive;
            strcpy(s_saveWhere, line);
        } else Log("saves: memory unit could not be mounted, using the hard disk");
    }
    Log("saves: ", s_saveWhere);
}

/* ---- freeze report --------------------------------------------------------------
 * If the game stops starting renders for 3 s while vblanks keep coming, this thread
 * samples what the guest is doing, shows it on the status screen and writes it to
 * D:\freeze.txt (or E:\), so a hang can be located without a debugger. Counters
 * that still move (pad reads, vblank waits, TA blocks) tell a busy loop from a stop. */
static char  s_freeze[2048];
static int   s_freezeLen;
static void FzAdd(const char *a, const char *b = "", const char *c = "")
{
    const char *p[3] = { a, b, c };
    for (int k = 0; k < 3; k++)
        for (const char *q = p[k]; *q && s_freezeLen < (int)sizeof s_freeze - 3; q++) s_freeze[s_freezeLen++] = *q;
}
static void FzLine(const char *a, const char *b = "", const char *c = "")
{
    char line[80];
    line[0] = 0; strncat(line, a, 79); strncat(line, b, 79 - strlen(line)); strncat(line, c, 79 - strlen(line));
    ScreenLine(line);
    FzAdd(a, b, c); FzAdd("\r\n");
}
static void FzHex(const char *label, uint32_t v)
{
    char h[9]; Hex8(h, v); FzLine(label, h);
}
static DWORD WINAPI FreezeThread(LPVOID)
{
    unsigned long lastFrames = s_frames, still = 0;
    for (;;) {
        Sleep(500);
        // A black screen with the game still running (frames with nothing in them for 8 s,
        // e.g. stuck waiting in a scene that draws nothing) is reported the same way.
        bool empty = s_emptyRun > 8 * 60;
        if (!empty && (s_frames != lastFrames || !s_frames)) { lastFrames = s_frames; still = 0; continue; }
        if (!empty && ++still < 6) continue;
        // frozen for 3 s: sample the guest
        unsigned long pad0 = s_padReads, vbw0 = s_vblankWaits, vb0 = s_vblanks, ta0 = ta_frame()->blocks;
        uint32_t pcs[6];
        for (int i = 0; i < 6; i++) { pcs[i] = g_ctx.pr; Sleep(100); }
        char num[12], h[9];
        s_freezeLen = 0;
        s_bg = 0xFF503010;
        s_gameShown = false;
        s_nlines = 0;                       // a screen of its own: 18 white rows above the 4 status rows
        FzLine(empty ? "BLACK: empty frames for 8 s" : "FROZEN: no render for 3 s");
        {
            char line[80];
            Dec(num, s_frames); strcpy(line, "frames "); strcat(line, num);
            Dec(num, s_vblanks - vb0); strcat(line, " vbl/0.6s "); strcat(line, num);
            Dec(num, s_vblankWaits - vbw0); strcat(line, " waits "); strcat(line, num);
            FzLine(line);
            Dec(num, s_padReads - pad0); strcpy(line, "pads "); strcat(line, num);
            Dec(num, ta_frame()->blocks - ta0); strcat(line, " TA "); strcat(line, num);
            Dec(num, s_sndUnderruns); strcat(line, " underruns "); strcat(line, num);
            FzLine(line);
        }
        {
            char line[80]; line[0] = 0;
            strcat(line, "PR");
            for (int i = 0; i < 4; i++) { Hex8(h, pcs[i]); strcat(line, " "); strcat(line, h); }   // one row
            FzLine(line);
        }
        FzHex("thread ", RD32(GA_CUR_THREAD) ? RD32(RD32(GA_CUR_THREAD)) : 0);
#if defined(SH4_CALLSTACK)
        for (int pass = 0; pass < 2; pass++) {   // snapshots of the guest call chain
            char line[80];
            int d = g_callstack_depth, first = d > 5 ? d - 5 : 0;
            Dec(num, (unsigned long)d);
            strcpy(line, "CALLS("); strcat(line, num); strcat(line, "):");
            for (int i = first; i < d && i < SH4_CALLSTACK_MAX; i++) { Hex8(h, g_callstack[i]); strcat(line, " "); strcat(line, h); }
            FzLine(line);
            Sleep(150);
        }
#endif
        for (int i = 0; i < 16; i += 3) {       // 3 per row: fits the 45-column screen
            char line[80]; line[0] = 0;
            for (int k = 0; k < 3 && i + k < 16; k++) {
                Dec(num, (unsigned long)(i + k)); strcat(line, "R"); strcat(line, num); strcat(line, "=");
                Hex8(h, g_ctx.r[i + k]); strcat(line, h); strcat(line, " ");
            }
            FzLine(line);
        }
        {   // KAMUI2 request queues (8C16FE40) polled by 8C028E4C while a load is pending
            char line[80];
            const uint32_t q = GA_KM_QUEUE;
            strcpy(line, "REQ "); Hex8(h, RD32(GA_KM_REQ)); strcat(line, h);
            strcat(line, " SVC7 "); Hex8(h, RD32(GA_KM_Q + 56)); strcat(line, h);
            strcat(line, " "); Hex8(h, RD32(GA_KM_Q + 60)); strcat(line, h);
            FzLine(line);
            strcpy(line, "Q");
            for (int k = 0; k < 6; k++) {
                static const uint32_t off[6] = { 0x2E, 0x30, 0x34, 0x36, 0x3A, 0x3C };
                Dec(num, (unsigned long)(RD16(q + off[k]) & 0xFFFF)); strcat(line, " "); strcat(line, num);
            }
            FzLine(line);
        }
        {   // the transfers KAMUI2's queue is waiting on, the interrupt state, event counts
            char line[80];
            const uint32_t q = GA_KM_QUEUE;
            for (int k = 0; k < 2; k++) {
                uint32_t e = RD32(q + 24u + 4u * (uint32_t)k);
                strcpy(line, k ? "C2 " : "PV "); Hex8(h, e); strcat(line, h);
                if (SH4_IS_RAM(e)) {
                    strcat(line, " T"); Dec(num, RD32(e + 8)); strcat(line, num);
                    strcat(line, " W"); Hex8(h, (RD16(e + 28) & 0xFFFF) | (RD16(e + 30) << 16)); strcat(line, h);
                    strcat(line, " N"); Dec(num, RD32(e + 48)); strcat(line, num);
                }
                FzLine(line);
            }
            strcpy(line, "IST "); Hex8(h, RD32(0xA05F6900u)); strcat(line, h);
            strcat(line, " M6 "); Hex8(h, RD32(0xA05F6930u)); strcat(line, h);
            strcat(line, " SR "); Hex8(h, sh4_get_sr(&g_ctx)); strcat(line, h);
            FzLine(line);
            strcpy(line, "LK "); Dec(num, RD32(q + 8u)); strcat(line, num);     // queue lock count
            for (int k = 0; k < 3; k++) { strcat(line, " "); Hex8(h, RD32(q + 32u + 4u * (uint32_t)k)); strcat(line, h); }   // in flight per queue
            FzLine(line);
            strcpy(line, "EV19 "); Dec(num, g_holly_count[19]); strcat(line, num);
            strcat(line, " 11 "); Dec(num, g_holly_count[11]); strcat(line, num);
            strcat(line, " 6 "); Dec(num, g_holly_count[6]); strcat(line, num);
            strcat(line, " 12 "); Dec(num, g_holly_count[12]); strcat(line, num);
            FzLine(line);
        }
        Status();
        for (int i = 0; i < 4; i++) { FzAdd(s_status[i]); FzAdd("\r\n"); }   // on screen as the green rows
        {
            static const char *paths[2] = { "D:\\freeze.txt", "E:\\freeze.txt" };
            for (int i = 0; i < 2; i++) {
                HANDLE f = CreateFileA(paths[i], GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
                if (f == INVALID_HANDLE_VALUE) continue;
                DWORD wr = 0; WriteFile(f, s_freeze, (DWORD)s_freezeLen, &wr, NULL); CloseHandle(f);
                ScreenLine(i ? "written to E:\\freeze.txt" : "written to D:\\freeze.txt");
                break;
            }
        }
        DrawScreen();                       // the game isn't drawing: safe to use the device here
        if (empty) {                        // it presents nothing while its frames are empty
            while (s_emptyRun) { Sleep(1000); if (s_emptyRun) DrawScreen(); }
            lastFrames = s_frames; still = 0;
            continue;
        }
        while (s_frames == lastFrames) { Sleep(1000); DrawScreen(); }
        lastFrames = s_frames; still = 0;   // it came back: keep watching
    }
}

void __cdecl main()
{
    InitVideo();
    if (s_dev) s_dev->SetVerticalBlankCallback(OnVBlank);
    sh4_set_clock(ClockUs);
    PadsInit();
    SaveSelect();
    SoundInit();
    {
        static const RTexHooks hooks = { TexCreate, TexDestroy };
        render_init(&hooks);
        render_set_tex_budget(6ul << 20);   // what's left on a 64 MB console; failures still evict and retry
    }
    sh4_set_render_hook(OnRender);
    Log("TriggerheartXbox");
    // English: the patched executable (its changed functions are compiled in next to the
    // Japanese ones, chosen by g_alt) and DATA00.BIN, both in D:\\data\\xbox\\en.
    const char *exe = "D:\\data\\disc\\1ST_READ.BIN", *en = "D:\\data\\xbox\\en\\1ST_READ.BIN";
    HANDLE f = INVALID_HANDLE_VALUE;
    if (plat_language_english()) {
        f = CreateFileA(en, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f != INVALID_HANDLE_VALUE) g_alt = 1;
        else Log("English files not found, running in Japanese");
    }
    if (f == INVALID_HANDLE_VALUE) f = CreateFileA(exe, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) { s_bg = 0xFF501010; Log(exe, " not found"); Halt(); }
    DWORD size = GetFileSize(f, NULL), got = 0;
    void *image = HeapAlloc(GetProcessHeap(), 0, size);
    if (!image || !ReadFile(f, image, size, &got, NULL) || got != size) { Log("could not read 1ST_READ.BIN"); Halt(); }
    CloseHandle(f);

    if (sh4_init(image, (uint32_t)size, 0x8C010000u) != 0) { Log("out of memory"); Halt(); }
    HeapFree(GetProcessHeap(), 0, image);
    sh4_set_fault_hook(OnFault);
    sdk_init();
    {
        HANDLE t = CreateThread(NULL, 0, FreezeThread, NULL, 0, NULL);
        if (t) CloseHandle(t);
    }

    char hs[9];
    Hex8(hs, size);
    Log("loaded 0x", hs, " bytes, starting at 8C010000");
    f_8C010000(&g_ctx);
    s_bg = 0xFF104010;
    Log("entry point returned");
    Halt();
}
