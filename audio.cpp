// Staunton - audio.cpp
// Music and sound effects. Both play through waveOut on separate
// streams: the music is one looping buffer; effects are
// volume-scaled copies played through a small pool of voices.
// Snd() tries PlayWav if the waveOut path cannot play the effect.
#include "Staunton.h"

// ----------------------------- audio engine (waveOut) -----------------------------
bool musicOn = true;

// ----------------------------- music tracks -----------------------------
// The switcher's single source of truth: (file, display name).
// Selection and persistence work on every platform; only audible
// playback is Windows-only (the waveOut machinery below).
// Batch 4B (D8/D9): the count is the shared MUSIC_TRACK_COUNT
// extent, checked against both tables below. Adding a track
// also means revisiting the Guider's authored "five songs"
// dialogue (pawn.cpp, menu_music_switch / menu_music_loop) -
// that prose is content, deliberately not derived.
static const char* const MUSIC_FILES[] = {
    "sounds/music.wav", "sounds/music2.wav", "sounds/music3.wav",
    "sounds/music4.wav", "sounds/music5.wav"
};
static const char* const MUSIC_NAMES[] = {
    "Staunton Theme", "SchoolDay", "Morning Sky", "ThroughSea", "A New Town"
};
static int g_MusicTrack = 0; // the active track index; on a failed switch it keeps the old value

static_assert((int)(sizeof(MUSIC_FILES) / sizeof(MUSIC_FILES[0])) == MUSIC_TRACK_COUNT, "MUSIC_FILES must hold exactly MUSIC_TRACK_COUNT entries");
static_assert((int)(sizeof(MUSIC_NAMES) / sizeof(MUSIC_NAMES[0])) == MUSIC_TRACK_COUNT, "MUSIC_NAMES must hold exactly MUSIC_TRACK_COUNT entries");
int MusicTrackCount() { return MUSIC_TRACK_COUNT; }
const char* MusicTrackName(int i) {
    if (i < 0) i = 0;
    if (i > MUSIC_TRACK_COUNT - 1) i = MUSIC_TRACK_COUNT - 1;
    return MUSIC_NAMES[i];
}
int MusicActiveTrack() { return g_MusicTrack; }
static const char* MusicTrackFile(int i) {
    if (i < 0) i = 0;
    if (i > MUSIC_TRACK_COUNT - 1) i = MUSIC_TRACK_COUNT - 1;
    return MUSIC_FILES[i];
}
static int MusicClampTrack(int i) {
    if (i < 0) return 0;
    if (i > MUSIC_TRACK_COUNT - 1) return MUSIC_TRACK_COUNT - 1;
    return i;
}

// --- the stream-age guard ---
// Measured on the owner's machine: this driver cannot be trusted
// to release a stream in the first instants after it commits (a
// start -> switch -> switch -> shutdown burst failed to exit
// cleanly 26 times out of 26, while every switch itself
// succeeded; at a 500 ms window 1 run in 40 was still lost, so
// the window is 1000 ms). A switch requested too early is
// DEFERRED - recorded here, executed by MusicAutoPoll once the
// stream is old enough, so the UI never waits. AudioShutdown,
// the one release that cannot defer, waits out the remaining
// age in bounded slices before closing.
static const int MUS_MIN_STREAM_AGE_MS = 1000;
static int g_MusCommitMs = 0;       // GLUT elapsed time of the current stream's commit
static int g_MusPendingTrack = -1;  // a deferred switch's target; -1 = none
static bool g_MusPendingManual = false; // a deferred switch from the menu (its save and failures are reported like a manual switch); false = from the rotation
int MusicPendingTrack() { return g_MusPendingTrack; }

struct MusWfx {
    // fixed-width fields on purpose: the parser memcpys the
    // file's fmt chunk into this struct, so its layout must match
    // the file on every platform (unsigned long is 8 bytes under
    // LP64, which would silently shift the fields). The layout on
    // Windows is unchanged - DWORD is 4 bytes there too.
    unsigned short wFormatTag, nChannels;
    unsigned int nSamplesPerSec, nAvgBytesPerSec;
    unsigned short nBlockAlign, wBitsPerSample, cbSize;
};
struct MusHdr {
    char* lpData;
    unsigned long dwBufferLength, dwBytesRecorded;
    void* dwUser;
    unsigned long dwFlags, dwLoops;
    void* lpNext;
    void* reserved;
};
#ifdef _WIN32
typedef unsigned int (WINAPI *WoOpenFn)(void**, unsigned int, const MusWfx*, void*, void*, unsigned long);
typedef unsigned int (WINAPI *WoHdrFn)(void*, MusHdr*, unsigned int);
typedef unsigned int (WINAPI *WoSimpleFn)(void*);
typedef unsigned int (WINAPI *WoVolFn)(void*, unsigned long);
static WoOpenFn g_WoOpen = nullptr;
static WoHdrFn g_WoPrepare = nullptr, g_WoWrite = nullptr, g_WoUnprepare = nullptr;
static WoSimpleFn g_WoPause = nullptr, g_WoRestart = nullptr, g_WoReset = nullptr;
static WoSimpleFn g_WoClose = nullptr; // for cleaning up a partially initialised music voice
static WoVolFn g_WoSetVol = nullptr;
static bool g_AudioTried = false, g_AudioOk = false;

static bool AudioInitFns() {
    if (g_AudioTried) return g_AudioOk;
    g_AudioTried = true;
    HMODULE h = LoadLibraryA("winmm.dll");
    if (!h) return false;
    g_WoOpen = (WoOpenFn)GetProcAddress(h, "waveOutOpen");
    g_WoPrepare = (WoHdrFn)GetProcAddress(h, "waveOutPrepareHeader");
    g_WoWrite = (WoHdrFn)GetProcAddress(h, "waveOutWrite");
    g_WoUnprepare = (WoHdrFn)GetProcAddress(h, "waveOutUnprepareHeader");
    g_WoPause = (WoSimpleFn)GetProcAddress(h, "waveOutPause");
    g_WoRestart = (WoSimpleFn)GetProcAddress(h, "waveOutRestart");
    g_WoReset = (WoSimpleFn)GetProcAddress(h, "waveOutReset");
    g_WoClose = (WoSimpleFn)GetProcAddress(h, "waveOutClose");
    g_WoSetVol = (WoVolFn)GetProcAddress(h, "waveOutSetVolume");
    g_AudioOk = (g_WoOpen && g_WoPrepare && g_WoWrite);
    return g_AudioOk;
}
#endif

// The WAV parser: platform-neutral file I/O; only playback is
// Windows-only.
static bool ParseWavFile(const char* path, MusWfx& wfx, char*& data, unsigned long& len) {
    data = nullptr; len = 0;
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size < 44) { fclose(f); return false; }
    char* raw = new char[size];
    if (fread(raw, 1, size, f) != (size_t)size) { fclose(f); delete[] raw; return false; }
    fclose(f);
    if (memcmp(raw, "RIFF", 4) != 0 || memcmp(raw + 8, "WAVE", 4) != 0) { delete[] raw; return false; }
    memset(&wfx, 0, sizeof(wfx));
    char* dataPtr = nullptr;
    unsigned long dataLen = 0;
    bool haveFmt = false;
    // every chunk is bounds-checked against the real file size
    // before it is read or skipped, and the walk runs in 64-bit
    // throughout: a declared size above INT_MAX must not wrap
    // negative (32-bit long) and read as fitting.
    unsigned long long fsize = (unsigned long long)size;
    unsigned long long pos = 12;
    while (pos + 8 <= fsize) {
        unsigned long long chunkSize = (unsigned long long)(unsigned char)raw[pos + 4]
            | ((unsigned long long)(unsigned char)raw[pos + 5] << 8)
            | ((unsigned long long)(unsigned char)raw[pos + 6] << 16)
            | ((unsigned long long)(unsigned char)raw[pos + 7] << 24);
        bool overrun = (pos + 8 + chunkSize > fsize); // no narrowing anywhere: the declared size is validated before any use
        if (memcmp(raw + pos, "fmt ", 4) == 0) {
            if (chunkSize < 16 || pos + 8 + 16 > fsize) { delete[] raw; return false; }
            memcpy(&wfx, raw + pos + 8, 16);
            wfx.cbSize = 0;
            haveFmt = true;
        } else if (memcmp(raw + pos, "data", 4) == 0) {
            dataPtr = raw + pos + 8;
            dataLen = (unsigned long)(overrun ? (fsize - (pos + 8)) : chunkSize); // both branches are <= the real file size
            break; // the data chunk is the last one we need
        } else if (overrun) {
            break; // a trailing chunk claiming more than the file holds: stop, keep what parsed cleanly
        }
        pos += 8 + chunkSize + (chunkSize & 1);
    }
    if (!haveFmt || !dataPtr || dataLen == 0) { delete[] raw; return false; }
    // structural sanity the rest of the engine relies on: a real sample
    // rate, 1-2 channels, a block alignment that matches the format, and
    // a data length that ends on a whole frame
    if (wfx.nSamplesPerSec == 0 || wfx.nChannels < 1 || wfx.nChannels > 2) { delete[] raw; return false; }
    if (wfx.wBitsPerSample == 8 || wfx.wBitsPerSample == 16) {
        unsigned short wantAlign = (unsigned short)(wfx.nChannels * (wfx.wBitsPerSample / 8));
        if (wfx.nBlockAlign != wantAlign) { delete[] raw; return false; }
        dataLen -= dataLen % wantAlign;
        if (dataLen == 0) { delete[] raw; return false; }
    }
    data = new char[dataLen];
    memcpy(data, dataPtr, dataLen);
    len = dataLen;
    delete[] raw;
    return true;
}

#ifdef _WIN32
// --- music: one looping buffer, loaded through a checked stream ---
// A stream is released only when the release call proves the
// driver has let go; on refusal everything is retained and the
// state is blocked - no second stream is ever loaded on top of
// an unreleased one. A load commits in the order open -> pause
// (muted only) -> volume -> prepare -> write, so no fragment of
// a new track can sound at the wrong volume, and a muted load is
// held silent by pausing the device BEFORE its first buffer is
// submitted. The load path never calls waveOutRestart: an
// unmuted device plays from the write, a muted one stays paused
// until MusicToggle restarts it.
//
// The release call is waveOutClose, NOT waveOutUnprepareHeader -
// measured on the owner's ZBook: for this driver's looping
// buffer, unprepare returns WAVERR_STILLPLAYING (33) after
// waveOutReset in every state tried (playing, paused, restarted,
// polled for 2 s - the header's INQUEUE flag never clears), and
// a failed unprepare then makes waveOutClose fail with
// INVALHANDLE (5). The sequence reset -> close returns 0 and a
// fresh load plays immediately after. Scope, stated plainly:
// Microsoft's documentation requires unprepare before freeing the
// buffer and does not establish waveOutClose as a general
// substitute - reset -> close is a workaround measured on this
// ZBook driver only, not a proof about every Windows driver. The
// retain-on-refusal rule above is what bounds the risk on a
// driver that behaves otherwise: if close ever refuses, nothing
// is freed and nothing is loaded on top.
struct MusStream {
    void* handle = nullptr;
    MusHdr hdr = {};
    char* data = nullptr;
    unsigned long len = 0;
    bool prepared = false;
};
static MusStream* g_Mus = nullptr; // the active stream (or a retained, blocked one), heap-owned:
// the driver holds &g_Mus->hdr from prepare until release, so a
// committed stream's object must never move or be copied - it is
// allocated once, adopted by pointer, and deleted only after its
// release succeeds
static bool g_MusReady = false; // g_Mus is written and playing (or paused by the mute)
static bool g_MusBlocked = false; // g_Mus holds a stream whose release is unproven

static unsigned long MusicVolPacked() {
    // the Pawn's duck multiplies here, in the one funnel every
    // application path uses (live apply and track commits alike),
    // so a switch inherits the duck and settings.musicVol itself
    // is never overwritten - at gain 1 this is the old value
    unsigned long v = (unsigned long)(settings.musicVol * PawnDuckGain() * 65535.0f / 100.0f);
    return (v << 16) | v;
}

// The one checked release. Returns true only when the stream is
// provably gone (handle closed, buffer freed, struct zeroed).
// The verdict call is waveOutClose after waveOutReset - see the
// measured-driver note above for why unprepare is not used. On
// a close refusal it retains handle, header, buffer and the
// prepared flag and returns false.
static bool MusStreamRelease(MusStream& st) {
    if (st.handle) {
        if (g_WoReset) g_WoReset(st.handle);
        if (!g_WoClose || g_WoClose(st.handle) != 0) return false;
        st.prepared = false;
        st.handle = nullptr;
    }
    delete[] st.data;
    st.data = nullptr;
    st.len = 0;
    return true;
}

// Release the active stream (a switch step, and the blocked-state
// retry). Keeps g_MusReady/g_MusBlocked truthful either way.
static bool MusicReleaseActive() {
    if (!g_Mus || (!g_Mus->handle && !g_Mus->data)) { delete g_Mus; g_Mus = nullptr; g_MusReady = false; g_MusBlocked = false; return true; }
    g_MusReady = false; // the reset inside the release stops playback regardless of the outcome
    bool ok = MusStreamRelease(*g_Mus);
    if (ok) { delete g_Mus; g_Mus = nullptr; }
    g_MusBlocked = !ok;
    return ok;
}

// Close a stream the device never took a prepared buffer from
// (open or pause or prepare failed). Nothing was ever queued on
// it, so close is the sever attempt - but the attempt is still
// CHECKED: if close refuses, the handle is retained and false
// is returned, so the caller treats the stream as retained
// (blocked) instead of dropping the handle and reporting a
// clean failure the next open would build on.
static bool MusStreamAbandon(MusStream& st) {
    if (st.handle) {
        if (!g_WoClose || g_WoClose(st.handle) != 0) return false;
        st.handle = nullptr;
    }
    st.prepared = false;
    delete[] st.data;
    st.data = nullptr;
    st.len = 0;
    return true;
}

// Load outcomes shared by the startup load and the switcher.
enum class MusLoadRc { Ok, ParseFail, CleanFail, RetainedFail };

// The parse phase: read and validate one track file. Runs before
// anything audible is touched, so a failure here leaves the
// playing stream completely alone. The format check validates
// the shipped spec itself rather than letting waveOut discover
// a surprise.
static bool MusParseTrack(int idx, MusWfx& wfx, char*& data, unsigned long& len) {
    data = nullptr;
    len = 0;
    if (!ParseWavFile(MusicTrackFile(idx), wfx, data, len)) return false;
    if (wfx.wFormatTag != 1 || wfx.nSamplesPerSec != 22050 || wfx.nChannels != 1 || wfx.wBitsPerSample != 16) {
        delete[] data;
        data = nullptr;
        len = 0;
        return false;
    }
    return true;
}

// The commit phase: take ownership of a parsed buffer and put it
// on a fresh device, in the order open -> pause (muted only) ->
// volume -> prepare -> write. `out` must start empty. On
// RetainedFail, `out` owns a stream the driver would not
// release - the caller must adopt it as the blocked stream,
// never load over it.
static MusLoadRc MusCommitLoad(const MusWfx& wfx, char* data, unsigned long len, MusStream& out) {
    if (!AudioInitFns()) { delete[] data; return MusLoadRc::CleanFail; }
    out.data = data;
    out.len = len;
    void* handle = nullptr;
    if (g_WoOpen(&handle, 0xFFFFFFFFu, &wfx, nullptr, nullptr, 0) != 0 || !handle) { return MusStreamAbandon(out) ? MusLoadRc::CleanFail : MusLoadRc::RetainedFail; }
    out.handle = handle;
    if (!musicOn) {
        // muted: the device is paused BEFORE the first buffer is
        // submitted, so no fragment can sound. A failed pause is a
        // failed load - never write into an unpaused muted device.
        if (!g_WoPause || g_WoPause(out.handle) != 0) { return MusStreamAbandon(out) ? MusLoadRc::CleanFail : MusLoadRc::RetainedFail; }
    }
    // a failed volume application is a failed load: the ordering
    // above buys nothing if the track would start at a volume
    // other than the configured one
    if (g_WoSetVol && g_WoSetVol(out.handle, MusicVolPacked()) != 0) { return MusStreamAbandon(out) ? MusLoadRc::CleanFail : MusLoadRc::RetainedFail; }
    memset(&out.hdr, 0, sizeof(out.hdr));
    out.hdr.lpData = out.data;
    out.hdr.dwBufferLength = out.len;
    out.hdr.dwFlags = 0x00000004ul | 0x00000008ul; // WHDR_BEGINLOOP | WHDR_ENDLOOP
    out.hdr.dwLoops = 0xFFFFFFFFul;
    if (g_WoPrepare(out.handle, &out.hdr, sizeof(out.hdr)) != 0) { return MusStreamAbandon(out) ? MusLoadRc::CleanFail : MusLoadRc::RetainedFail; }
    out.prepared = true;
    g_MusCommitMs = glutGet(GLUT_ELAPSED_TIME); // the stream-age guard dates the stream from its submission
    if (g_WoWrite(out.handle, &out.hdr, sizeof(out.hdr)) != 0) {
        return MusStreamRelease(out) ? MusLoadRc::CleanFail : MusLoadRc::RetainedFail;
    }
    return MusLoadRc::Ok;
}

// Parse + commit in one call (the startup load, and the switch's
// restore path). The switch itself parses separately, earlier.
static MusLoadRc MusTryLoad(int idx, MusStream& out) {
    MusWfx wfx;
    char* data = nullptr;
    unsigned long len = 0;
    if (!MusParseTrack(idx, wfx, data, len)) return MusLoadRc::ParseFail;
    return MusCommitLoad(wfx, data, len, out);
}
#endif

#ifdef _WIN32
// --- effects: clips + a pool of voices, samples scaled by volume ---
struct WavClip { MusWfx fmt; char* data = nullptr; unsigned long len = 0; bool ok = false; };
static WavClip g_Clips[4];
static bool g_ClipsTried = false;
struct SfxVoice { void* handle = nullptr; MusWfx fmt = {}; MusHdr hdr; char* buf = nullptr; unsigned long bufCap = 0; bool started = false; bool prepared = false; bool generated = false; }; // prepared is tracked separately from started: a written voice is both, a prepare-then-failed-write voice is prepared only; generated marks a voice whose current buffer is a generated blip (the Pawn's stop touches only those)
static SfxVoice g_Voices[6];
static int g_VoiceNext = 0;

static void SfxLoadClips() {
    if (g_ClipsTried) return;
    g_ClipsTried = true;
    const char* files[4] = {"sounds/move.wav", "sounds/capture.wav", "sounds/end.wav", "sounds/check.wav"};
    for (int i = 0; i < 4; i++) {
        // the voice path scales samples as 16-bit PCM: verify the
        // format tag as well as the depth, so a non-PCM file is
        // rejected here instead of being reinterpreted as samples
        bool parsed = ParseWavFile(files[i], g_Clips[i].fmt, g_Clips[i].data, g_Clips[i].len);
        g_Clips[i].ok = parsed && g_Clips[i].fmt.wFormatTag == 1 && g_Clips[i].fmt.wBitsPerSample == 16;
        if (parsed && !g_Clips[i].ok) {
            delete[] g_Clips[i].data;
            g_Clips[i].data = nullptr;
            g_Clips[i].len = 0;
        }
    }
}

static bool PlaySfxWaveOut(int kind) {
    if (kind < 0 || kind > 3) return false;
    if (!AudioInitFns()) return false;
    SfxLoadClips();
    WavClip& c = g_Clips[kind];
    if (!c.ok) return false;
    SfxVoice& v = g_Voices[g_VoiceNext];
    g_VoiceNext = (g_VoiceNext + 1) % 6;
    v.generated = false; // an ordinary clip takes the voice: its content is no longer a generated blip
    if (v.handle) {
        if (v.started) { if (g_WoReset) g_WoReset(v.handle); v.started = false; }
        // the buffer is freed and replaced below, so the device
        // must confirm it has released the header first; on
        // refusal, skip this voice (the caller falls back to the
        // PlaySound path for this effect). This keys on PREPARED,
        // not started: a voice whose write failed is prepared but
        // never started, and its still-prepared header must not
        // survive into this reuse with its buffer freed under it.
        if (v.prepared) {
            if (!g_WoUnprepare || g_WoUnprepare(v.handle, &v.hdr, sizeof(v.hdr)) != 0) return false;
            v.prepared = false;
        }
        if (memcmp(&v.fmt, &c.fmt, sizeof(MusWfx)) != 0) {
            if (g_WoClose) g_WoClose(v.handle);
            v.handle = nullptr;
        }
    }
    if (!v.handle) {
        if (g_WoOpen(&v.handle, 0xFFFFFFFFu, &c.fmt, nullptr, nullptr, 0) != 0 || !v.handle) return false;
        v.fmt = c.fmt;
    }
    if (c.len > v.bufCap) {
        delete[] v.buf;
        v.buf = new char[c.len];
        v.bufCap = c.len;
    }
    float vol = settings.sfxVol / 100.0f;
    const short* in = (const short*)c.data;
    short* out = (short*)v.buf;
    unsigned long n = c.len / 2;
    for (unsigned long i = 0; i < n; i++) {
        int s = (int)(in[i] * vol);
        if (s > 32767) s = 32767; else if (s < -32768) s = -32768;
        out[i] = (short)s;
    }
    memset(&v.hdr, 0, sizeof(v.hdr));
    v.hdr.lpData = v.buf;
    v.hdr.dwBufferLength = c.len;
    if (g_WoPrepare(v.handle, &v.hdr, sizeof(v.hdr)) != 0) return false;
    v.prepared = true; // from here the header is the device's until the reuse path unprepares it - including when the write fails
    if (g_WoWrite(v.handle, &v.hdr, sizeof(v.hdr)) != 0) return false;
    v.started = true;
    return true;
}

// Generated effects (the Pawn's blips): caller-built PCM through
// the same voice pool, under the same preparation/release rules
// as the clips - the samples are copied into the voice's own
// buffer and scaled by the effects volume, and that buffer stays
// owned by the voice until the pool's ordinary reuse path
// unprepares it. Unlike Snd's path there is NO fallback: no
// PlayWav, no MessageBeep - a failure here is silence.
static const MusWfx kGenFmt = { 1, 1, 22050, 44100, 2, 16, 0 }; // PCM, mono, 22050 Hz, 16-bit - the music spec's format
bool PlaySfxGenerated(const short* samples, unsigned long sampleCount) {
    if (!samples || sampleCount == 0) return false;
    if (settings.sfxVol <= 0) return false; // muted: silence, like Snd
    if (!AudioInitFns()) return false;
    SfxVoice& v = g_Voices[g_VoiceNext];
    g_VoiceNext = (g_VoiceNext + 1) % 6;
    if (v.handle) {
        if (v.started) { if (g_WoReset) g_WoReset(v.handle); v.started = false; }
        if (v.prepared) { // same rule as the clip path: the header must be released before its buffer is replaced
            if (!g_WoUnprepare || g_WoUnprepare(v.handle, &v.hdr, sizeof(v.hdr)) != 0) return false;
            v.prepared = false;
        }
        if (memcmp(&v.fmt, &kGenFmt, sizeof(MusWfx)) != 0) {
            if (g_WoClose) g_WoClose(v.handle);
            v.handle = nullptr;
        }
    }
    if (!v.handle) {
        if (g_WoOpen(&v.handle, 0xFFFFFFFFu, &kGenFmt, nullptr, nullptr, 0) != 0 || !v.handle) return false;
        v.fmt = kGenFmt;
    }
    unsigned long bytes = sampleCount * 2;
    if (bytes > v.bufCap) {
        delete[] v.buf;
        v.buf = new char[bytes];
        v.bufCap = bytes;
    }
    float vol = settings.sfxVol / 100.0f;
    short* out = (short*)v.buf;
    for (unsigned long i = 0; i < sampleCount; i++) {
        int s = (int)(samples[i] * vol);
        if (s > 32767) s = 32767; else if (s < -32768) s = -32768;
        out[i] = (short)s;
    }
    memset(&v.hdr, 0, sizeof(v.hdr));
    v.hdr.lpData = v.buf;
    v.hdr.dwBufferLength = bytes;
    if (g_WoPrepare(v.handle, &v.hdr, sizeof(v.hdr)) != 0) return false;
    v.prepared = true; // the header is the device's until the reuse path unprepares it, as with the clips
    if (g_WoWrite(v.handle, &v.hdr, sizeof(v.hdr)) != 0) return false;
    v.started = true;
    v.generated = true;
    return true;
}

// Stop any voice still playing a generated buffer: reset only -
// the safe release; the buffer stays in the voice until the
// reuse path unprepares it, never an early free. A voice since
// reused by an ordinary clip (generated cleared) is untouched.
void StopSfxGenerated() {
    for (int i = 0; i < 6; i++) {
        SfxVoice& v = g_Voices[i];
        if (v.generated && v.started && v.handle) {
            if (g_WoReset) g_WoReset(v.handle);
            v.started = false;
        }
    }
}
#endif

#ifndef _WIN32
// audible playback is Windows-only; the generated path's contract
// (failure is silence) makes the stub simply that
bool PlaySfxGenerated(const short*, unsigned long) { return false; }
void StopSfxGenerated() {}
#endif

// --- auto-play rotation state ---
// A track (re)start ARMS the rotation; the next MusicAutoPoll
// turns the arm into a deadline one interval out, so the clock
// is set by the poll's own time source and a start never needs
// a clock of its own. While auto-play is off or the music is
// muted the poll re-arms instead of firing, so enabling or
// unmuting always starts a fresh full interval.
static const int MUS_AUTO_INTERVAL_MS = 180000; // 3 minutes (owner's figure)
static bool g_MusAutoArm = true;
static int g_MusAutoDueMs = 0;

// The re-arm is part of the state-changing actions themselves
// (a successful MusicToggle, the auto-play toggle), not
// something the poll infers from having observed an
// intermediate off/muted state - the fresh-interval promise
// then holds by construction, whatever the poll cadence is.
void MusicAutoRearm() { g_MusAutoArm = true; }

void MusicStart() {
    // the saved selection is adopted on every platform; the
    // audible load is Windows-only. A muted start commits through
    // the pause-before-write path, so it cannot sound a fragment.
    g_MusicTrack = MusicClampTrack(settings.musicTrack);
    g_MusAutoArm = true;
#ifdef _WIN32
    if (g_MusReady) return;
    if (g_MusBlocked && !MusicReleaseActive()) return; // a retained stream gets one release retry at startup
    MusStream* st = new MusStream();
    MusLoadRc rc = MusTryLoad(g_MusicTrack, *st);
    if (rc == MusLoadRc::Ok) { g_Mus = st; g_MusReady = true; }
    else if (rc == MusLoadRc::RetainedFail) { g_Mus = st; g_MusBlocked = true; }
    else { delete st; }
#endif
}

// The transactional switch. Parse first, while the old track
// keeps playing; release through the checked release; commit;
// only then does the active index move. Every failure path
// leaves the old index displayed and the stream ownership in
// exactly one place. `manual` marks a request from the player
// (the menu arrows) as opposed to the auto-play rotation: it
// decides how a DEFERRED switch's outcome is reported when the
// poll later executes it.
static MusSwitchResult MusSwitchInternal(int idx, bool manual, bool force = false) {
    idx = MusicClampTrack(idx);
#ifndef _WIN32
    // logical switch only: selection and persistence work on
    // every platform; audible playback is Windows-only
    (void)manual; (void)force;
    g_MusicTrack = idx;
    settings.musicTrack = idx;
    g_MusAutoArm = true; // the rotation clock restarts with the track
    return MusSwitchResult::Switched;
#else
    if (idx == g_MusicTrack && g_MusReady) { g_MusPendingTrack = -1; return MusSwitchResult::Switched; } // staying is the newest intent: it cancels a deferred switch
    // the stream-age guard (see the note at g_MusCommitMs): a
    // switch that would release a just-committed stream is
    // deferred to MusicAutoPoll instead of executed now. The
    // poll's deferred-switch service passes force=true: it has
    // already made the age judgement on its own clock read, so
    // the guard is not re-litigated here on a second read.
    if (!force && (g_Mus && (g_Mus->handle || g_Mus->data)) && glutGet(GLUT_ELAPSED_TIME) - g_MusCommitMs < MUS_MIN_STREAM_AGE_MS) {
        g_MusPendingTrack = idx;
        g_MusPendingManual = manual;
        return MusSwitchResult::Deferred;
    }
    g_MusPendingTrack = -1; // an executed switch supersedes any deferred one
    if (g_MusBlocked && !MusicReleaseActive()) return MusSwitchResult::AbortedBlocked;
    MusWfx wfx;
    char* data = nullptr;
    unsigned long len = 0;
    if (!MusParseTrack(idx, wfx, data, len)) return MusSwitchResult::AbortedParse;
    int oldIdx = g_MusicTrack;
    bool hadStream = g_Mus && (g_Mus->handle != nullptr || g_Mus->data != nullptr);
    if (hadStream && !MusicReleaseActive()) { delete[] data; return MusSwitchResult::AbortedBlocked; }
    MusStream* st = new MusStream();
    MusLoadRc rc = MusCommitLoad(wfx, data, len, *st);
    if (rc == MusLoadRc::Ok) {
        g_Mus = st;
        g_MusReady = true;
        g_MusicTrack = idx;
        settings.musicTrack = idx;
        g_MusAutoArm = true; // the rotation clock restarts with the track
        return MusSwitchResult::Switched;
    }
    if (rc == MusLoadRc::RetainedFail) {
        // the replacement's own cleanup could not prove release:
        // it stays owned and blocked, the old index stays
        // displayed, and no restore is attempted over it - the
        // next switch retries this release first
        g_Mus = st;
        g_MusBlocked = true;
        return MusSwitchResult::AbortedBlocked;
    }
    delete st; // CleanFail: the commit's own cleanup already released and emptied it
    // clean commit failure: try to put the old track back
    if (hadStream) {
        MusStream* back = new MusStream();
        MusLoadRc rr = MusTryLoad(oldIdx, *back);
        if (rr == MusLoadRc::Ok) { g_Mus = back; g_MusReady = true; return MusSwitchResult::FailedRestored; }
        if (rr == MusLoadRc::RetainedFail) { g_Mus = back; g_MusBlocked = true; return MusSwitchResult::AbortedBlocked; }
        delete back;
    }
    return MusSwitchResult::FailedSilent;
#endif
}

// The player's switch entry point (the menu arrows, via ui.cpp).
MusSwitchResult MusicSwitchTrack(int idx) { return MusSwitchInternal(idx, true); }
// The transport result is checked, and musicOn moves only when
// the device actually entered the requested state - a refused
// restart leaves the game muted on screen AND in fact, a refused
// pause leaves it playing in both. Returns false on a refusal so
// the caller can surface it; with no ready stream the toggle is
// purely logical.
bool MusicToggle() {
#ifdef _WIN32
    if (g_MusReady) {
        if (!musicOn) {
            if (!g_WoRestart || g_WoRestart(g_Mus->handle) != 0) { glutPostRedisplay(); return false; }
            musicOn = true;
        } else {
            if (!g_WoPause || g_WoPause(g_Mus->handle) != 0) { glutPostRedisplay(); return false; }
            musicOn = false;
        }
        g_MusAutoArm = true; // a successful transport change restarts the rotation interval; a refusal above changed nothing, the arm included
        glutPostRedisplay();
        return true;
    }
#endif
    musicOn = !musicOn;
    g_MusAutoArm = true;
    glutPostRedisplay();
    return true;
}
// The live volume path reports a refusal instead of discarding
// it - the Settings row reverts its value on false, so what the
// player sees (and what gets saved) stays what the device
// actually plays. With no live stream there is nothing to
// refuse: the value applies, checked, at the next track commit.
bool MusicApplyVolume() {
#ifdef _WIN32
    if (g_MusReady && g_WoSetVol) return g_WoSetVol(g_Mus->handle, MusicVolPacked()) == 0;
#endif
    return true;
}

// Persist a switch that happened outside the menu's own
// handling (a rotation, a deferred switch landing). A failed
// save is reported on the status line of the screen the player
// is actually looking at - the switch itself stands, only its
// persistence failed. A successful save clears the message an
// earlier failed save left (only this exact message, never an
// unrelated one).
static void MusSaveAfterSwitch() {
    PawnPostPayload choicePayload; choicePayload.choice = PCHOICE_MUSIC;
    if (!SaveSettings() || PersistenceSaveFailed()) { // incl. published-unconfirmed durability warning
        if (ui == UI_GAME) SetGameStatus(GS_MUSIC_SAVE_FAILED);
        else PawnStatusPost(POST_CHOICE_SAVE_FAILED, choicePayload); // the menu branch posts through the §10 seam - stamped at landing, on the page visit the player is actually on
    } else {
        PawnStatusDismissIfPost(POST_CHOICE_SAVE_FAILED, choicePayload); // a later success clears this function's own note only (identity match), never an unrelated one
        if (gameStatus.code == GS_MUSIC_SAVE_FAILED) SetGameStatus(GS_NONE); // the own-message clear, as a code comparison (spec §4 site 4)
    }
}

// Execute a deferred switch once the stream is old enough to
// release. Runs before everything else in the poll, muted or
// not: a deferred switch is a committed player request, not a
// rotation. A deferred MANUAL switch that fails on execution is
// reported with the manual path's own strings, on the status
// line of the screen active when it lands - the request came
// from the menu, but the player may have entered a game since,
// and the game HUD never draws the menu status line.
// Returns the track a deferred switch completed to in this call,
// or -1; wasManual (out) says whether that completion was a manual
// request or a deferred rotation - the Stage 3 music reactions
// credit the two differently, and only a completion counts.
static int MusServicePending(int nowMs, bool& wasManual) {
    wasManual = false;
#ifdef _WIN32
    if (g_MusPendingTrack < 0) return -1;
    if ((g_Mus && (g_Mus->handle || g_Mus->data)) && nowMs - g_MusCommitMs < MUS_MIN_STREAM_AGE_MS) return -1; // a stream exists and is still too young to release
    int target = g_MusPendingTrack;
    bool manual = g_MusPendingManual;
    g_MusPendingTrack = -1;
    MusSwitchResult r = MusSwitchInternal(target, manual, true); // force: the age judgement was made just above, on this poll's clock
    if (r == MusSwitchResult::Switched) { MusSaveAfterSwitch(); wasManual = manual; return target; }
    if (manual) {
        // one identity per outcome, rendered per channel (spec §6.2):
        // the game channel takes the GameStatusId, the menu channel
        // its PawnPostId twin
        PawnPostId postId = POST_NONE;
        GameStatusId statusId = GS_NONE;
        switch (r) {
            case MusSwitchResult::AbortedParse: postId = POST_TRACK_UNREADABLE; statusId = GS_MUSIC_TRACK_UNREADABLE; break;
            case MusSwitchResult::AbortedBlocked: postId = POST_MUSIC_OUTPUT_STUCK; statusId = GS_MUSIC_OUTPUT_STUCK; break;
            case MusSwitchResult::FailedRestored: postId = POST_MUSIC_SWITCH_RESTORED; statusId = GS_MUSIC_SWITCH_RESTORED; break;
            case MusSwitchResult::FailedSilent: postId = POST_MUSIC_SWITCH_STOPPED; statusId = GS_MUSIC_SWITCH_STOPPED; break;
            default: break;
        }
        if (postId != POST_NONE) {
            if (ui == UI_GAME) SetGameStatus(statusId);
            else PawnStatusPost(postId); // the menu branch posts through the §10 seam, stamped as it lands
        }
    }
    return -1;
#else
    (void)nowMs;
    return -1;
#endif
}

// The auto-play tick, fed by OnTimer's clock. Fires at most one
// rotation per interval through the same transactional switch
// the menu arrows use; a successful rotation persists like a
// manual switch. Any failure simply defers to the next interval
// (a restored failure keeps the old track playing; a blocked one
// waits for the release retry a manual switch would also need).
MusPollResult MusicAutoPoll(int nowMs) {
    MusPollResult out;
    bool pendingManual = false;
    int landed = MusServicePending(nowMs, pendingManual); // a deferred switch lands as soon as the stream is old enough
    if (landed >= 0) {
        if (pendingManual) out.manualTo = landed; // a deferred manual switch completing is a manual completion
        else out.rotatedTo = landed; // a deferred rotation completing is a rotation completing
    }
    if (!settings.musicAuto || !musicOn) { g_MusAutoArm = true; return out; } // off or muted: stay armed, never fire
    if (g_MusAutoArm) { g_MusAutoDueMs = nowMs + MUS_AUTO_INTERVAL_MS; g_MusAutoArm = false; return out; }
    if (nowMs < g_MusAutoDueMs) return out;
#ifdef _WIN32
    if (!g_MusReady || g_MusBlocked) { g_MusAutoDueMs = nowMs + MUS_AUTO_INTERVAL_MS; return out; }
#endif
    int next = (g_MusicTrack + 1) % MusicTrackCount();
    MusSwitchResult r = MusSwitchInternal(next, false);
    g_MusAutoArm = false; // the switch armed itself; the deadline below is the one that counts
    g_MusAutoDueMs = nowMs + MUS_AUTO_INTERVAL_MS;
    if (r == MusSwitchResult::Switched) { MusSaveAfterSwitch(); out.rotatedTo = next; }
    return out;
}
void AudioShutdown() {
#ifdef _WIN32
    if (g_Mus && g_Mus->handle) {
        // the stream-age guard: shutdown is the one release that
        // cannot defer, so it waits out the stream's remaining
        // youth in bounded slices before closing (exit path only)
        for (int waited = 0; glutGet(GLUT_ELAPSED_TIME) - g_MusCommitMs < MUS_MIN_STREAM_AGE_MS && waited < MUS_MIN_STREAM_AGE_MS; waited += 10)
            Sleep(10);
        // exit path only (the switcher never calls this): the
        // release verdict is waveOutClose after reset, as in
        // MusStreamRelease; on a failed close the handle is
        // still dropped, as before - the process is going away
        if (g_WoReset) g_WoReset(g_Mus->handle);
        bool released = g_WoClose && g_WoClose(g_Mus->handle) == 0;
        if (released) {
            delete[] g_Mus->data;
            delete g_Mus;
            g_Mus = nullptr;
        } else {
            g_Mus->handle = nullptr; // dropped, as before; the object is left allocated - the process is going away and a refused driver may still reference its header
        }
        g_MusReady = false;
    }
    for (int i = 0; i < 6; i++) {
        SfxVoice& v = g_Voices[i];
        if (v.handle) {
            if (g_WoReset) g_WoReset(v.handle);
            bool released = !v.prepared || (g_WoUnprepare && g_WoUnprepare(v.handle, &v.hdr, sizeof(v.hdr)) == 0);
            if (released) {
                if (g_WoClose) g_WoClose(v.handle);
                delete[] v.buf;
                v.buf = nullptr;
            }
            v.handle = nullptr;
            v.started = false;
            v.prepared = false;
        }
    }
    for (int i = 0; i < 4; i++) {
        delete[] g_Clips[i].data;
        g_Clips[i].data = nullptr;
        g_Clips[i].ok = false;
    }
#endif
}

void Snd(int kind) {
    if (settings.sfxVol <= 0) return;
#ifdef _WIN32
    if (PlaySfxWaveOut(kind)) return;
    const char* files[4] = {"sounds/move.wav", "sounds/capture.wav", "sounds/end.wav", "sounds/check.wav"};
    if (kind >= 0 && kind < 4 && PlayWav(files[kind])) return;
    if (kind == 2) MessageBeep(MB_ICONEXCLAMATION);
    else if (kind == 1) MessageBeep(MB_ICONASTERISK);
    else MessageBeep(MB_OK);
#else
    (void)kind;
#endif
}
