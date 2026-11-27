/*
 * oggmm.dll - WinMM proxy that replaces the Redbook (MCI cdaudio) music of
 * Alien Nations with the OGG tracks shipped in the GOG release.
 *
 * The patched AN.exe imports this DLL instead of WINMM.dll.  Everything the
 * game needs from WinMM that is not music related is forwarded to the system
 * winmm.dll through the export forwarders in oggmm.def.
 *
 * Behaviour required by AN.exe (see notes/audio.md for the evidence):
 *   - MCI_SET time format TMSF, MCI_STATUS length/position/mode/tracks.
 *   - MCI_PLAY with MCI_FROM and MCI_TO (a track range) and MCI_NOTIFY.  When
 *     the range finishes, MM_MCINOTIFY/MCI_NOTIFY_SUCCESSFUL makes the game
 *     restart the range, which is how the music loops.
 *   - Pause is emulated by the game: it reads the TMSF position, sends
 *     MCI_STOP and later plays from the saved position, so seeking inside a
 *     track must work.
 *   - Music volume is the CD line of the mixer (SRC_COMPACTDISC, VOLUME
 *     control).  Modern systems have no such line, so it is emulated here and
 *     applied by scaling the decoded PCM.
 */
#include <windows.h>
#include <mmsystem.h>

#ifdef OGGMM_AS_WINMM
/* winmm.dll build (winmm_proxy.c): this DLL is winmm.dll itself and imports
 * no WinMM, so the waveOut functions go through its forwarding thunks to the
 * system winmm.dll. */
#define OGGMM_WAVE(name) extern __typeof__(name) oggmm_##name __asm__("_fwd_" #name);
OGGMM_WAVE(waveOutOpen)
OGGMM_WAVE(waveOutClose)
OGGMM_WAVE(waveOutPause)
OGGMM_WAVE(waveOutRestart)
OGGMM_WAVE(waveOutReset)
OGGMM_WAVE(waveOutPrepareHeader)
OGGMM_WAVE(waveOutUnprepareHeader)
OGGMM_WAVE(waveOutWrite)
#undef OGGMM_WAVE
#define waveOutOpen oggmm_waveOutOpen
#define waveOutClose oggmm_waveOutClose
#define waveOutPause oggmm_waveOutPause
#define waveOutRestart oggmm_waveOutRestart
#define waveOutReset oggmm_waveOutReset
#define waveOutPrepareHeader oggmm_waveOutPrepareHeader
#define waveOutUnprepareHeader oggmm_waveOutUnprepareHeader
#define waveOutWrite oggmm_waveOutWrite
extern void *winmm_system_module;
int winmm_proxy_attach(HINSTANCE self);
#endif

/* Wine's PE CRT startup expects these constructor/destructor sentinels. */
void (*__xi_a[])(void) = { 0 };
void (*__xi_z[])(void) = { 0 };
void (*__xc_a[])(void) = { 0 };
void (*__xc_z[])(void) = { 0 };
void (*__xt_a[])(void) = { 0 };
void (*__xt_z[])(void) = { 0 };

#define OGG_FILE_BYTES 4096
#define WAVE_BUFFER_COUNT 8
#define WAVE_BUFFER_BYTES 16384
#define MAX_TRACK 99
#define FAKE_DEVICE_ID 0x4f47u
#define FAKE_MIXER_HANDLE ((HMIXER)(ULONG_PTR)0x6f676d78u)
#define FAKE_DEST_LINE_ID 0xffff0000u
#define FAKE_CD_LINE_ID 0x00000000u
#define FAKE_VOLUME_CONTROL_ID 0x00000001u
#define VOLUME_MAX 0xffffu
#define END_SNAP_MS 1000u

typedef struct OggVorbisInfo {
    int version;
    int channels;
    long rate;
    long bitrate_upper;
    long bitrate_nominal;
    long bitrate_lower;
    long bitrate_window;
} OggVorbisInfo;

typedef int (__cdecl *ov_fopen_fn)(const char *, void *);
typedef long (__cdecl *ov_read_fn)(void *, char *, int, int, int, int, int *);
typedef OggVorbisInfo *(__cdecl *ov_info_fn)(void *, int);
typedef int (__cdecl *ov_clear_fn)(void *);
typedef int (__cdecl *ov_pcm_seek_fn)(void *, LONGLONG);
typedef LONGLONG (__cdecl *ov_pcm_total_fn)(void *, int);
typedef MCIERROR (WINAPI *mci_send_command_fn)(MCIDEVICEID, UINT, DWORD_PTR, DWORD_PTR);

typedef struct TrackInfo {
    int probed;
    int present;
    DWORD length_ms;
} TrackInfo;

/* A playback request handed to the decode thread. */
typedef struct PlayRange {
    int from_track;
    DWORD from_ms;
    int to_track;
    DWORD to_ms;
} PlayRange;

typedef struct BufferInfo {
    int track;
    DWORD start_ms;
    DWORD end_ms;
} BufferInfo;

static HMODULE g_module;
static HMODULE g_vorbisfile;
static ov_fopen_fn g_ov_fopen;
static ov_read_fn g_ov_read;
static ov_info_fn g_ov_info;
static ov_clear_fn g_ov_clear;
static ov_pcm_seek_fn g_ov_pcm_seek;
static ov_pcm_total_fn g_ov_pcm_total;
static mci_send_command_fn g_real_mci;

/* g_lock serialises MCI and mixer calls.  The decode thread never takes it,
 * so the MCI side may hold it while joining the thread.  g_pos_lock guards
 * the small amount of state shared with the decode thread. */
static CRITICAL_SECTION g_lock;
static CRITICAL_SECTION g_pos_lock;

static TrackInfo g_tracks[MAX_TRACK + 1];
static int g_last_track;
static int g_device_open;
static DWORD g_time_format = MCI_FORMAT_MSF;

static HANDLE g_thread;
static HANDLE g_wake_event;
static PlayRange g_range;
static volatile LONG g_stop;
static volatile LONG g_playing;
static volatile LONG g_paused;
static volatile LONG g_volume = VOLUME_MAX;
static HWAVEOUT g_wave;          /* guarded by g_pos_lock */
static int g_cur_track;          /* guarded by g_pos_lock */
static DWORD g_cur_ms;           /* guarded by g_pos_lock */

static volatile LONG g_notify_pending;
static HWND g_notify_hwnd;
static volatile LONG g_thread_result; /* MCI_NOTIFY_* value set by the thread */

static unsigned int text_length(const char *text);

/* Tracing to AN-oggmm.log next to the DLL.  Enabled by building with
 * -DAN_OGGMM_TRACE or at run time with the environment variable
 * AN_OGGMM_TRACE=1 (the Linux launcher sets it for --debug). */
static int g_trace;

static void trace_text(const char *text) {
    char path[MAX_PATH];
    unsigned int length;
    char *separator;
    HANDLE file;
    DWORD written;

    if (!g_trace) {
        return;
    }
    length = GetModuleFileNameA(g_module, path, sizeof(path));
    if (length == 0 || length >= sizeof(path) - 16) {
        return;
    }
    separator = path + length;
    while (separator > path && separator[-1] != '\\' && separator[-1] != '/') {
        --separator;
    }
    *separator = 0;
    lstrcatA(path, "AN-oggmm.log");
    file = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, 0, OPEN_ALWAYS,
                       FILE_ATTRIBUTE_NORMAL, 0);
    if (file == INVALID_HANDLE_VALUE) {
        return;
    }
    SetFilePointer(file, 0, 0, FILE_END);
    WriteFile(file, text, text_length(text), &written, 0);
    CloseHandle(file);
}

static void trace_hex(const char *prefix, DWORD value) {
    char line[80];
    const char *digits = "0123456789abcdef";
    unsigned int index;
    unsigned int offset = 0;
    if (!g_trace) {
        return;
    }
    while (prefix[offset] != 0 && offset < 60) {
        line[offset] = prefix[offset];
        ++offset;
    }
    for (index = 0; index < 8; ++index) {
        line[offset + 7 - index] = digits[value & 15];
        value >>= 4;
    }
    offset += 8;
    line[offset++] = '\n';
    line[offset] = 0;
    trace_text(line);
}

static void init_trace(void) {
    char value[8];
    DWORD length;
#ifdef AN_OGGMM_TRACE
    g_trace = 1;
#endif
    length = GetEnvironmentVariableA("AN_OGGMM_TRACE", value, sizeof(value));
    if (length > 0 && length < sizeof(value) && value[0] == '1') {
        g_trace = 1;
    }
}

static void zero_bytes(void *target, unsigned int size) {
    unsigned char *bytes = (unsigned char *)target;
    unsigned int index;
    for (index = 0; index < size; ++index) {
        bytes[index] = 0;
    }
}

static unsigned int text_length(const char *text) {
    unsigned int length = 0;
    while (text[length] != 0) {
        ++length;
    }
    return length;
}

static void text_copy(char *destination, const char *source, unsigned int capacity) {
    unsigned int index = 0;
    if (capacity == 0) {
        return;
    }
    while (index + 1 < capacity && source[index] != 0) {
        destination[index] = source[index];
        ++index;
    }
    destination[index] = 0;
}

static void append_text(char *destination, unsigned int capacity, const char *source) {
    unsigned int offset = text_length(destination);
    unsigned int index = 0;
    while (offset + index + 1 < capacity && source[index] != 0) {
        destination[offset + index] = source[index];
        ++index;
    }
    destination[offset + index] = 0;
}

static int text_equal_nocase(const char *left, const char *right) {
    while (*left != 0 && *right != 0) {
        char a = *left;
        char b = *right;
        if (a >= 'A' && a <= 'Z') {
            a = (char)(a - 'A' + 'a');
        }
        if (b >= 'A' && b <= 'Z') {
            b = (char)(b - 'A' + 'a');
        }
        if (a != b) {
            return 0;
        }
        ++left;
        ++right;
    }
    return *left == *right;
}

/* Directory of this DLL including the trailing separator. */
static void module_directory(char *path, unsigned int capacity) {
    unsigned int length;
    char *separator;

    zero_bytes(path, capacity);
    length = GetModuleFileNameA(g_module, path, capacity);
    if (length == 0 || length >= capacity) {
        path[0] = 0;
        return;
    }
    separator = path + length;
    while (separator > path && separator[-1] != '\\' && separator[-1] != '/') {
        --separator;
    }
    *separator = 0;
}

static void make_track_path(int track, char *path, unsigned int capacity) {
    unsigned int offset;

    module_directory(path, capacity);
    append_text(path, capacity, "music\\Track");
    offset = text_length(path);
    if (offset + 7 < capacity) {
        path[offset] = (char)('0' + ((track / 10) % 10));
        path[offset + 1] = (char)('0' + (track % 10));
        path[offset + 2] = '.';
        path[offset + 3] = 'o';
        path[offset + 4] = 'g';
        path[offset + 5] = 'g';
        path[offset + 6] = 0;
    }
}

static int load_vorbis_functions(void) {
    char path[MAX_PATH];

    if (g_ov_fopen != 0) {
        return 1;
    }
    /* Prefer the copy next to this DLL; its dependencies (libvorbis-0,
     * libogg-0) are then resolved from the same directory. */
    module_directory(path, sizeof(path));
    append_text(path, sizeof(path), "libvorbisfile-3.dll");
    g_vorbisfile = LoadLibraryExA(path, 0, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (g_vorbisfile == 0) {
        g_vorbisfile = LoadLibraryA("libvorbisfile-3.dll");
    }
    if (g_vorbisfile == 0) {
        trace_text("libvorbisfile-3.dll not found\n");
        return 0;
    }
    g_ov_fopen = (ov_fopen_fn)GetProcAddress(g_vorbisfile, "ov_fopen");
    g_ov_read = (ov_read_fn)GetProcAddress(g_vorbisfile, "ov_read");
    g_ov_info = (ov_info_fn)GetProcAddress(g_vorbisfile, "ov_info");
    g_ov_clear = (ov_clear_fn)GetProcAddress(g_vorbisfile, "ov_clear");
    g_ov_pcm_seek = (ov_pcm_seek_fn)GetProcAddress(g_vorbisfile, "ov_pcm_seek");
    g_ov_pcm_total = (ov_pcm_total_fn)GetProcAddress(g_vorbisfile, "ov_pcm_total");
    if (g_ov_fopen == 0 || g_ov_read == 0 || g_ov_info == 0 || g_ov_clear == 0 ||
        g_ov_pcm_seek == 0 || g_ov_pcm_total == 0) {
        trace_text("libvorbisfile-3.dll is missing exports\n");
        FreeLibrary(g_vorbisfile);
        g_vorbisfile = 0;
        g_ov_fopen = 0;
        return 0;
    }
    return 1;
}

static mci_send_command_fn real_mci(void) {
    char path[MAX_PATH];
    unsigned int length;
    HMODULE winmm;

    if (g_real_mci != 0) {
        return g_real_mci;
    }
#ifdef OGGMM_AS_WINMM
    if (winmm_system_module != 0) {
        g_real_mci = (mci_send_command_fn)GetProcAddress((HMODULE)winmm_system_module, "mciSendCommandA");
    }
    return g_real_mci;
#endif
    length = GetSystemDirectoryA(path, sizeof(path) - 16);
    if (length == 0 || length >= sizeof(path) - 16) {
        text_copy(path, "winmm.dll", sizeof(path));
    }
    else {
        append_text(path, sizeof(path), "\\winmm.dll");
    }
    winmm = LoadLibraryA(path);
    if (winmm == 0) {
        winmm = LoadLibraryA("winmm.dll");
    }
    if (winmm != 0 && winmm != g_module) {
        g_real_mci = (mci_send_command_fn)GetProcAddress(winmm, "mciSendCommandA");
    }
    return g_real_mci;
}

/* samples -> milliseconds without 64-bit division helpers. */
static DWORD samples_to_ms(DWORD samples, DWORD rate) {
    if (rate == 0) {
        return 0;
    }
    return (samples / rate) * 1000u + ((samples % rate) * 1000u) / rate;
}

static DWORD ms_to_samples(DWORD milliseconds, DWORD rate) {
    return (milliseconds / 1000u) * rate + ((milliseconds % 1000u) * rate) / 1000u;
}

/* TrackNN.wav (16-bit PCM), for music copied from an audio CD. It lives in the
 * same buffer as a Vorbis file; the magic tells them apart. */
typedef struct WavFile {
    DWORD magic;
    HANDLE file;
    DWORD data, size, position; /* bytes */
    OggVorbisInfo info;
} WavFile;
#define WAV_MAGIC 0x31564157u /* "WAV1", a Vorbis file starts with a pointer */

static int is_wav(const void *source) { return ((const WavFile *)source)->magic == WAV_MAGIC; }

static int wav_open(const char *path, WavFile *wav) {
    DWORD header[3], chunk[2], got, format[4], at = 12;
    zero_bytes(wav, sizeof(*wav));
    wav->file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    if (wav->file == INVALID_HANDLE_VALUE) {
        return 0;
    }
    if (!ReadFile(wav->file, header, 12, &got, 0) || got != 12 || header[0] != 0x46464952u ||
        header[2] != 0x45564157u) {
        goto bad;
    }
    while (SetFilePointer(wav->file, (LONG)at, 0, FILE_BEGIN) == at &&
           ReadFile(wav->file, chunk, 8, &got, 0) && got == 8) {
        if (chunk[0] == 0x20746d66u) { /* "fmt " */
            if (!ReadFile(wav->file, format, 16, &got, 0) || got != 16 || (format[0] & 0xffff) != 1 ||
                (format[3] >> 16) != 16) {
                goto bad;
            }
            wav->info.channels = (int)(format[0] >> 16);
            wav->info.rate = (long)format[1];
        } else if (chunk[0] == 0x61746164u) { /* "data" */
            DWORD available = GetFileSize(wav->file, 0);
            wav->data = at + 8;
            wav->size = available - wav->data < chunk[1] ? available - wav->data : chunk[1];
            if (wav->info.rate <= 0 || (wav->info.channels != 1 && wav->info.channels != 2)) {
                goto bad;
            }
            wav->size -= wav->size % (DWORD)(wav->info.channels * 2);
            wav->magic = WAV_MAGIC;
            return 1;
        }
        if (chunk[1] > 0x7ffffff0u) {
            break;
        }
        at += 8 + ((chunk[1] + 1) & ~1u);
    }
bad:
    CloseHandle(wav->file);
    zero_bytes(wav, sizeof(*wav));
    return 0;
}

static long source_read(void *source, char *buffer, int length, int *stream) {
    WavFile *wav = (WavFile *)source;
    DWORD got = 0;
    if (!is_wav(source)) {
        return g_ov_read(source, buffer, length, 0, 2, 1, stream);
    }
    length -= length % (wav->info.channels * 2);
    if ((DWORD)length > wav->size - wav->position) {
        length = (int)(wav->size - wav->position);
    }
    if (SetFilePointer(wav->file, (LONG)(wav->data + wav->position), 0, FILE_BEGIN) == INVALID_SET_FILE_POINTER ||
        !ReadFile(wav->file, buffer, (DWORD)length, &got, 0)) {
        return 0;
    }
    got -= got % (DWORD)(wav->info.channels * 2);
    wav->position += got;
    return (long)got;
}

static OggVorbisInfo *source_info(void *source) {
    return is_wav(source) ? &((WavFile *)source)->info : g_ov_info(source, -1);
}

static LONGLONG source_total(void *source) {
    WavFile *wav = (WavFile *)source;
    return is_wav(source) ? (LONGLONG)(wav->size / (DWORD)(wav->info.channels * 2)) : g_ov_pcm_total(source, -1);
}

static int source_seek(void *source, DWORD sample) {
    WavFile *wav = (WavFile *)source;
    if (!is_wav(source)) {
        return g_ov_pcm_seek(source, (LONGLONG)sample);
    }
    if (sample > wav->size / (DWORD)(wav->info.channels * 2)) {
        return -1;
    }
    wav->position = sample * (DWORD)(wav->info.channels * 2);
    return 0;
}

static void source_clear(void *source) {
    if (is_wav(source)) {
        CloseHandle(((WavFile *)source)->file);
        ((WavFile *)source)->magic = 0;
    } else {
        g_ov_clear(source);
    }
}

static int open_track(int track, void *vorbis_file) {
    char path[MAX_PATH];
    DWORD attributes;
    if (track < 1 || track > MAX_TRACK) {
        return 0;
    }
    make_track_path(track, path, sizeof(path));
    zero_bytes(vorbis_file, OGG_FILE_BYTES);
    attributes = GetFileAttributesA(path);
    if (attributes != INVALID_FILE_ATTRIBUTES && load_vorbis_functions() && g_ov_fopen(path, vorbis_file) == 0) {
        return 1;
    }
    zero_bytes(vorbis_file, OGG_FILE_BYTES);
    if (text_length(path) > 4) {
        text_copy(path + text_length(path) - 3, "wav", 4);
        return wav_open(path, (WavFile *)vorbis_file);
    }
    return 0;
}

static void probe_track(int track) {
    unsigned char *vorbis_file;
    OggVorbisInfo *info;
    LONGLONG total;
    TrackInfo *entry = &g_tracks[track];

    if (entry->probed) {
        return;
    }
    entry->probed = 1;
    vorbis_file = (unsigned char *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, OGG_FILE_BYTES);
    if (vorbis_file == 0) {
        return;
    }
    if (open_track(track, vorbis_file)) {
        info = source_info(vorbis_file);
        total = source_total(vorbis_file);
        entry->present = 1;
        if (info != 0 && info->rate > 0 && total > 0 && total < 0xffffffffLL) {
            entry->length_ms = samples_to_ms((DWORD)total, (DWORD)info->rate);
        }
        source_clear(vorbis_file);
    }
    HeapFree(GetProcessHeap(), 0, vorbis_file);
}

/* Find the music files once.  Track 1 of the original CD is the data track. */
static void scan_tracks(void) {
    int track;
    if (g_last_track != 0) {
        return;
    }
    for (track = 1; track <= MAX_TRACK; ++track) {
        probe_track(track);
        if (g_tracks[track].present) {
            g_last_track = track;
        }
    }
    if (g_last_track == 0) {
        trace_text("no music tracks found\n");
    }
}

static int track_present(int track) {
    return track >= 1 && track <= MAX_TRACK && g_tracks[track].present;
}

static DWORD track_length_ms(int track) {
    if (!track_present(track)) {
        return 0;
    }
    return g_tracks[track].length_ms;
}

/* Track start on the emulated disc, in milliseconds (track 1 has length 0). */
static DWORD track_start_ms(int track) {
    DWORD start = 0;
    int index;
    for (index = 1; index < track && index <= MAX_TRACK; ++index) {
        start += track_length_ms(index);
    }
    return start;
}

static DWORD disc_length_ms(void) {
    return track_start_ms(g_last_track + 1);
}

static DWORD encode_msf(DWORD milliseconds) {
    DWORD minutes = milliseconds / 60000u;
    DWORD seconds = (milliseconds / 1000u) % 60u;
    DWORD frames = ((milliseconds % 1000u) * 75u) / 1000u;
    if (minutes > 255) {
        minutes = 255;
    }
    return minutes | (seconds << 8) | (frames << 16);
}

static DWORD decode_msf(DWORD value) {
    DWORD minutes = value & 0xff;
    DWORD seconds = (value >> 8) & 0xff;
    DWORD frames = (value >> 16) & 0xff;
    return minutes * 60000u + seconds * 1000u + (frames * 1000u) / 75u;
}

/* Encode a (track, offset) position in the current time format. */
static DWORD encode_position(int track, DWORD offset_ms) {
    switch (g_time_format) {
    case MCI_FORMAT_TMSF: {
        DWORD msf = encode_msf(offset_ms);
        return (DWORD)(track & 0xff) | (msf << 8);
    }
    case MCI_FORMAT_MILLISECONDS:
        return track_start_ms(track) + offset_ms;
    default:
        return encode_msf(track_start_ms(track) + offset_ms);
    }
}

/* Encode a duration (lengths are MSF in both MSF and TMSF mode). */
static DWORD encode_duration(DWORD milliseconds) {
    if (g_time_format == MCI_FORMAT_MILLISECONDS) {
        return milliseconds;
    }
    return encode_msf(milliseconds);
}

static void absolute_to_track(DWORD absolute_ms, int *track, DWORD *offset_ms) {
    int index;
    DWORD start = 0;
    for (index = 1; index <= g_last_track; ++index) {
        DWORD length = track_length_ms(index);
        if (absolute_ms < start + length) {
            *track = index;
            *offset_ms = absolute_ms - start;
            return;
        }
        start += length;
    }
    *track = g_last_track;
    *offset_ms = track_length_ms(g_last_track);
}

static void decode_position(DWORD value, int *track, DWORD *offset_ms) {
    switch (g_time_format) {
    case MCI_FORMAT_TMSF:
        *track = (int)(value & 0xff);
        *offset_ms = decode_msf(value >> 8);
        break;
    case MCI_FORMAT_MILLISECONDS:
        absolute_to_track(value, track, offset_ms);
        break;
    default:
        absolute_to_track(decode_msf(value), track, offset_ms);
        break;
    }
}

static void set_position(int track, DWORD offset_ms) {
    EnterCriticalSection(&g_pos_lock);
    g_cur_track = track;
    g_cur_ms = offset_ms;
    LeaveCriticalSection(&g_pos_lock);
}

static void get_position(int *track, DWORD *offset_ms) {
    EnterCriticalSection(&g_pos_lock);
    *track = g_cur_track;
    *offset_ms = g_cur_ms;
    LeaveCriticalSection(&g_pos_lock);
}

static void post_notify(HWND window, WPARAM result) {
    trace_hex("notify=0x", (DWORD)result);
    if (window != 0 && IsWindow(window)) {
        PostMessageA(window, MM_MCINOTIFY, result, (LPARAM)FAKE_DEVICE_ID);
    }
}

/* Called by whoever ends a notifying request first. */
static void finish_notify(WPARAM result) {
    if (InterlockedExchange(&g_notify_pending, 0) != 0) {
        post_notify(g_notify_hwnd, result);
    }
}

static void scale_pcm(short *samples, unsigned int count) {
    LONG volume = InterlockedCompareExchange(&g_volume, 0, 0);
    unsigned int index;
    if (volume >= (LONG)VOLUME_MAX) {
        return;
    }
    for (index = 0; index < count; ++index) {
        samples[index] = (short)(((LONG)samples[index] * volume) / (LONG)VOLUME_MAX);
    }
}

typedef struct DecodeContext {
    unsigned char *vorbis_file;
    int file_open;
    int track;
    DWORD rate;
    DWORD channels;
    DWORD sample;      /* next sample frame to decode within the track */
    DWORD end_sample;  /* stop decoding the track at this frame */
} DecodeContext;

static int stop_requested(void) {
    return InterlockedCompareExchange(&g_stop, 0, 0) != 0;
}

/* Opens the next present track in [track, to_track] and seeks if needed. */
static int decode_open(DecodeContext *context, int track, DWORD offset_ms, const PlayRange *range) {
    OggVorbisInfo *info;
    LONGLONG total;

    while (track <= range->to_track) {
        if (track_present(track) && open_track(track, context->vorbis_file)) {
            context->file_open = 1;
            context->track = track;
            info = source_info(context->vorbis_file);
            context->rate = (info != 0 && info->rate > 0) ? (DWORD)info->rate : 44100u;
            context->channels = (info != 0 && (info->channels == 1 || info->channels == 2))
                                    ? (DWORD)info->channels : 2u;
            total = source_total(context->vorbis_file);
            context->end_sample = (total > 0 && total < 0xffffffffLL) ? (DWORD)total : 0xffffffffu;
            if (track == range->to_track) {
                DWORD limit = ms_to_samples(range->to_ms, context->rate);
                if (limit < context->end_sample) {
                    context->end_sample = limit;
                }
            }
            context->sample = 0;
            if (offset_ms != 0) {
                DWORD start = ms_to_samples(offset_ms, context->rate);
                if (start >= context->end_sample) {
                    source_clear(context->vorbis_file);
                    context->file_open = 0;
                    ++track;
                    offset_ms = 0;
                    continue;
                }
                if (source_seek(context->vorbis_file, start) == 0) {
                    context->sample = start;
                }
            }
            return 1;
        }
        trace_hex("skip missing track ", (DWORD)track);
        ++track;
        offset_ms = 0;
    }
    return 0;
}

static void decode_close(DecodeContext *context) {
    if (context->file_open) {
        source_clear(context->vorbis_file);
        context->file_open = 0;
    }
}

/* Fill one wave buffer.  Returns the number of bytes, 0 at the end of range. */
static DWORD decode_fill(DecodeContext *context, const PlayRange *range, char *buffer,
                         BufferInfo *info, int *format_changed) {
    DWORD filled = 0;
    DWORD frame_bytes;
    int bitstream = 0;

    *format_changed = 0;
    while (context->file_open) {
        frame_bytes = context->channels * 2u;
        info->track = context->track;
        info->start_ms = samples_to_ms(context->sample, context->rate);
        while (filled + frame_bytes <= WAVE_BUFFER_BYTES && context->sample < context->end_sample) {
            DWORD want = WAVE_BUFFER_BYTES - filled;
            DWORD left = (context->end_sample - context->sample) * frame_bytes;
            long decoded;
            if (want > left) {
                want = left;
            }
            decoded = source_read(context->vorbis_file, buffer + filled, (int)want, &bitstream);
            if (decoded == -3) { /* OV_HOLE: recoverable gap in the stream */
                continue;
            }
            if (decoded <= 0) {
                context->end_sample = context->sample;
                break;
            }
            filled += (DWORD)decoded;
            context->sample += (DWORD)decoded / frame_bytes;
        }
        info->end_ms = samples_to_ms(context->sample, context->rate);
        if (filled != 0) {
            scale_pcm((short *)buffer, filled / 2u);
            return filled;
        }
        /* Track finished: continue with the next one of the range. */
        {
            DWORD old_rate = context->rate;
            DWORD old_channels = context->channels;
            int next = context->track + 1;
            decode_close(context);
            if (next > range->to_track || !decode_open(context, next, 0, range)) {
                return 0;
            }
            if (context->rate != old_rate || context->channels != old_channels) {
                *format_changed = 1;
                return 0;
            }
        }
    }
    return 0;
}

static MMRESULT open_wave(HWAVEOUT *wave, const DecodeContext *context, HANDLE event) {
    WAVEFORMATEX format;
    zero_bytes(&format, sizeof(format));
    format.wFormatTag = WAVE_FORMAT_PCM;
    format.nChannels = (WORD)context->channels;
    format.nSamplesPerSec = context->rate;
    format.wBitsPerSample = 16;
    format.nBlockAlign = (WORD)(context->channels * 2u);
    format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;
    return waveOutOpen(wave, WAVE_MAPPER, &format, (DWORD_PTR)event, 0, CALLBACK_EVENT);
}

static DWORD WINAPI decode_thread(void *parameter) {
    PlayRange range = *(PlayRange *)parameter;
    DecodeContext context;
    WAVEHDR headers[WAVE_BUFFER_COUNT];
    BufferInfo infos[WAVE_BUFFER_COUNT];
    char *pcm = 0;
    HWAVEOUT wave = 0;
    int queued[WAVE_BUFFER_COUNT];
    int index;
    int finished = 0;
    int played_any = 0;
    LONG result = MCI_NOTIFY_FAILURE;

    zero_bytes(&context, sizeof(context));
    zero_bytes(headers, sizeof(headers));
    zero_bytes(infos, sizeof(infos));
    zero_bytes(queued, sizeof(queued));
    trace_text("decode thread start\n");

    context.vorbis_file = (unsigned char *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, OGG_FILE_BYTES);
    pcm = (char *)HeapAlloc(GetProcessHeap(), 0, WAVE_BUFFER_COUNT * WAVE_BUFFER_BYTES);
    if (context.vorbis_file == 0 || pcm == 0 ||
        !decode_open(&context, range.from_track, range.from_ms, &range)) {
        trace_text("vorbis open failed\n");
        goto done;
    }

    while (!finished && !stop_requested()) {
        int format_changed = 0;
        MMRESULT wave_result = open_wave(&wave, &context, g_wake_event);
        if (wave_result != MMSYSERR_NOERROR) {
            trace_hex("waveOutOpen=0x", (DWORD)wave_result);
            wave = 0;
            goto done;
        }
        EnterCriticalSection(&g_pos_lock);
        g_wave = wave;
        LeaveCriticalSection(&g_pos_lock);
        if (InterlockedCompareExchange(&g_paused, 0, 0) != 0) {
            waveOutPause(wave);
        }

        for (;;) {
            int any_queued = 0;
            int wrote = 0;
            if (stop_requested()) {
                break;
            }
            for (index = 0; index < WAVE_BUFFER_COUNT; ++index) {
                WAVEHDR *header = &headers[index];
                if (queued[index] && (header->dwFlags & WHDR_DONE) != 0) {
                    waveOutUnprepareHeader(wave, header, sizeof(*header));
                    queued[index] = 0;
                    set_position(infos[index].track, infos[index].end_ms);
                    played_any = 1;
                }
                if (!queued[index] && !finished && !format_changed) {
                    DWORD bytes = decode_fill(&context, &range, pcm + index * WAVE_BUFFER_BYTES,
                                              &infos[index], &format_changed);
                    if (bytes == 0) {
                        if (!format_changed) {
                            finished = 1;
                        }
                        continue;
                    }
                    zero_bytes(header, sizeof(*header));
                    header->lpData = pcm + index * WAVE_BUFFER_BYTES;
                    header->dwBufferLength = bytes;
                    if (waveOutPrepareHeader(wave, header, sizeof(*header)) != MMSYSERR_NOERROR ||
                        waveOutWrite(wave, header, sizeof(*header)) != MMSYSERR_NOERROR) {
                        trace_text("waveOutWrite failed\n");
                        waveOutUnprepareHeader(wave, header, sizeof(*header));
                        finished = 1;
                        continue;
                    }
                    queued[index] = 1;
                    wrote = 1;
                }
            }
            for (index = 0; index < WAVE_BUFFER_COUNT; ++index) {
                if (queued[index]) {
                    any_queued = 1;
                }
            }
            if (!any_queued && (finished || format_changed)) {
                break;
            }
            if (!wrote) {
                WaitForSingleObject(g_wake_event, 100);
            }
        }

        EnterCriticalSection(&g_pos_lock);
        g_wave = 0;
        LeaveCriticalSection(&g_pos_lock);
        waveOutReset(wave);
        for (index = 0; index < WAVE_BUFFER_COUNT; ++index) {
            if (queued[index]) {
                waveOutUnprepareHeader(wave, &headers[index], sizeof(headers[index]));
                queued[index] = 0;
            }
        }
        waveOutClose(wave);
        wave = 0;
        if (!format_changed) {
            break;
        }
    }

    if (!stop_requested() && finished && played_any) {
        result = MCI_NOTIFY_SUCCESSFUL;
        set_position(range.to_track, range.to_ms);
    }
    else if (stop_requested()) {
        result = MCI_NOTIFY_ABORTED;
    }

done:
    decode_close(&context);
    if (pcm != 0) {
        HeapFree(GetProcessHeap(), 0, pcm);
    }
    if (context.vorbis_file != 0) {
        HeapFree(GetProcessHeap(), 0, context.vorbis_file);
    }
    InterlockedExchange(&g_thread_result, result);
    InterlockedExchange(&g_playing, 0);
    InterlockedExchange(&g_paused, 0);
    /* Natural end: report it.  A stop request reports from the MCI side. */
    if (result != MCI_NOTIFY_ABORTED) {
        finish_notify((WPARAM)result);
    }
    trace_hex("decode thread end result=0x", (DWORD)result);
    return 0;
}

static void join_thread(void) {
    if (g_thread == 0) {
        return;
    }
    WaitForSingleObject(g_thread, INFINITE);
    CloseHandle(g_thread);
    g_thread = 0;
}

/* Stop playback; a pending notification is answered with `reason`. */
static void stop_playback(WPARAM reason) {
    HWAVEOUT wave;
    if (g_thread != 0) {
        InterlockedExchange(&g_stop, 1);
        EnterCriticalSection(&g_pos_lock);
        wave = g_wave;
        if (wave != 0) {
            waveOutReset(wave);
        }
        LeaveCriticalSection(&g_pos_lock);
        SetEvent(g_wake_event);
        join_thread();
        InterlockedExchange(&g_stop, 0);
    }
    InterlockedExchange(&g_playing, 0);
    InterlockedExchange(&g_paused, 0);
    finish_notify(reason);
}

static void prepare_notify(DWORD flags, DWORD_PTR callback) {
    if ((flags & MCI_NOTIFY) == 0) {
        return;
    }
    g_notify_hwnd = (HWND)callback;
    InterlockedExchange(&g_notify_pending, 1);
}

static void notify_now(DWORD flags, DWORD_PTR parameters) {
    if ((flags & MCI_NOTIFY) != 0 && parameters != 0) {
        post_notify((HWND)((MCI_GENERIC_PARMS *)parameters)->dwCallback, MCI_NOTIFY_SUCCESSFUL);
    }
}

static MCIERROR command_play(DWORD flags, MCI_PLAY_PARMS *play) {
    PlayRange range;
    int track;
    DWORD offset;

    scan_tracks();
    if (g_last_track == 0) {
        return MCIERR_HARDWARE;
    }
    get_position(&track, &offset);
    if ((flags & MCI_FROM) != 0 && play != 0) {
        decode_position(play->dwFrom, &track, &offset);
    }
    if (!track_present(track)) {
        /* Data track or missing file: start at the next audio track. */
        int next = track < 1 ? 1 : track;
        while (next <= g_last_track && !track_present(next)) {
            ++next;
        }
        if (next > g_last_track) {
            return MCIERR_OUTOFRANGE;
        }
        track = next;
        offset = 0;
    }
    range.from_track = track;
    range.from_ms = offset;
    range.to_track = g_last_track;
    range.to_ms = track_length_ms(g_last_track);
    if ((flags & MCI_TO) != 0 && play != 0) {
        decode_position(play->dwTo, &range.to_track, &range.to_ms);
        if (range.to_track > g_last_track) {
            range.to_track = g_last_track;
            range.to_ms = track_length_ms(g_last_track);
        }
        /* The game asks for "end of track" as whole seconds; do not cut the
         * last fraction of a second. */
        if (range.to_ms + END_SNAP_MS >= track_length_ms(range.to_track)) {
            range.to_ms = track_length_ms(range.to_track);
        }
    }
    if (range.to_track < range.from_track ||
        (range.to_track == range.from_track && range.to_ms <= range.from_ms)) {
        return MCIERR_OUTOFRANGE;
    }

    stop_playback(MCI_NOTIFY_SUPERSEDED);
    trace_hex("play from track ", (DWORD)range.from_track);
    trace_hex("play to track ", (DWORD)range.to_track);
    g_range = range;
    set_position(range.from_track, range.from_ms);
    ResetEvent(g_wake_event);
    InterlockedExchange(&g_stop, 0);
    InterlockedExchange(&g_paused, 0);
    InterlockedExchange(&g_playing, 1);
    prepare_notify(flags, play != 0 ? play->dwCallback : 0);
    g_thread = CreateThread(0, 0, decode_thread, &g_range, 0, 0);
    if (g_thread == 0) {
        InterlockedExchange(&g_playing, 0);
        InterlockedExchange(&g_notify_pending, 0);
        return MCIERR_OUT_OF_MEMORY;
    }
    return 0;
}

static MCIERROR command_seek(DWORD flags, MCI_SEEK_PARMS *seek) {
    int track = 1;
    DWORD offset = 0;

    scan_tracks();
    stop_playback(MCI_NOTIFY_ABORTED);
    if ((flags & MCI_SEEK_TO_END) != 0) {
        track = g_last_track;
        offset = track_length_ms(g_last_track);
    }
    else if ((flags & MCI_TO) != 0 && seek != 0) {
        decode_position(seek->dwTo, &track, &offset);
    }
    set_position(track, offset);
    return 0;
}

static DWORD status_value(DWORD flags, DWORD item, DWORD track_parameter, MCIERROR *error) {
    int track;
    DWORD offset;

    scan_tracks();
    *error = 0;
    switch (item) {
    case MCI_STATUS_LENGTH:
        if ((flags & MCI_TRACK) != 0) {
            if ((int)track_parameter < 1 || (int)track_parameter > g_last_track) {
                *error = MCIERR_OUTOFRANGE;
                return 0;
            }
            return encode_duration(track_length_ms((int)track_parameter));
        }
        return encode_duration(disc_length_ms());
    case MCI_STATUS_POSITION:
        if ((flags & MCI_TRACK) != 0) {
            if ((int)track_parameter < 1 || (int)track_parameter > g_last_track) {
                *error = MCIERR_OUTOFRANGE;
                return 0;
            }
            return encode_position((int)track_parameter, 0);
        }
        if ((flags & MCI_STATUS_START) != 0) {
            return encode_position(1, 0);
        }
        get_position(&track, &offset);
        return encode_position(track, offset);
    case MCI_STATUS_NUMBER_OF_TRACKS:
        return (DWORD)g_last_track;
    case MCI_STATUS_MODE:
        if (!g_device_open) {
            return MCI_MODE_NOT_READY;
        }
        if (InterlockedCompareExchange(&g_playing, 0, 0) == 0) {
            return MCI_MODE_STOP;
        }
        if (InterlockedCompareExchange(&g_paused, 0, 0) != 0) {
            return MCI_MODE_PAUSE;
        }
        return MCI_MODE_PLAY;
    case MCI_STATUS_MEDIA_PRESENT:
    case MCI_STATUS_READY:
        return g_last_track != 0;
    case MCI_STATUS_TIME_FORMAT:
        return g_time_format;
    case MCI_STATUS_CURRENT_TRACK:
        get_position(&track, &offset);
        return (DWORD)track;
    case MCI_CDA_STATUS_TYPE_TRACK:
        if ((flags & MCI_TRACK) == 0 || (int)track_parameter < 1 ||
            (int)track_parameter > g_last_track) {
            *error = MCIERR_OUTOFRANGE;
            return 0;
        }
        return track_present((int)track_parameter) ? MCI_CDA_TRACK_AUDIO : MCI_CDA_TRACK_OTHER;
    default:
        *error = MCIERR_UNSUPPORTED_FUNCTION;
        return 0;
    }
}

static int open_targets_cdaudio(DWORD flags, MCI_OPEN_PARMSA *open) {
    if (open == 0) {
        return 0;
    }
    if ((flags & MCI_OPEN_TYPE) != 0) {
        if ((flags & MCI_OPEN_TYPE_ID) != 0) {
            return LOWORD((DWORD_PTR)open->lpstrDeviceType) == MCI_DEVTYPE_CD_AUDIO;
        }
        return open->lpstrDeviceType != 0 && text_equal_nocase(open->lpstrDeviceType, "cdaudio");
    }
    /* Element only: a drive letter such as "D:" opens the CD player. */
    if ((flags & MCI_OPEN_ELEMENT) != 0 && open->lpstrElementName != 0) {
        const char *name = open->lpstrElementName;
        return name[0] != 0 && name[1] == ':' && (name[2] == 0 || name[2] == '\\');
    }
    return 0;
}

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Winconsistent-dllimport"
MCIERROR WINAPI mciSendCommandA(MCIDEVICEID device, UINT command, DWORD_PTR flags_value, DWORD_PTR parameters) {
    DWORD flags = (DWORD)flags_value;
    MCIERROR result = 0;
    mci_send_command_fn forward;

    trace_hex("mci command=0x", command);
    trace_hex("    flags=0x", flags);

    if (command == MCI_OPEN) {
        if (!open_targets_cdaudio(flags, (MCI_OPEN_PARMSA *)parameters)) {
            forward = real_mci();
            return forward != 0 ? forward(device, command, flags_value, parameters) : MCIERR_DEVICE_NOT_INSTALLED;
        }
    }
    else if (device != FAKE_DEVICE_ID) {
        if (device == MCI_ALL_DEVICE_ID && command == MCI_CLOSE) {
            EnterCriticalSection(&g_lock);
            stop_playback(MCI_NOTIFY_ABORTED);
            g_device_open = 0;
            LeaveCriticalSection(&g_lock);
        }
        forward = real_mci();
        return forward != 0 ? forward(device, command, flags_value, parameters) : MCIERR_INVALID_DEVICE_ID;
    }

    EnterCriticalSection(&g_lock);
    switch (command) {
    case MCI_OPEN: {
        MCI_OPEN_PARMSA *open = (MCI_OPEN_PARMSA *)parameters;
        scan_tracks();
        if (!g_device_open) {
            g_device_open = 1;
            g_time_format = MCI_FORMAT_MSF;
            set_position(1, 0);
        }
        open->wDeviceID = FAKE_DEVICE_ID;
        notify_now(flags, parameters);
        break;
    }
    case MCI_CLOSE:
        stop_playback(MCI_NOTIFY_ABORTED);
        g_device_open = 0;
        notify_now(flags, parameters);
        break;
    case MCI_STOP:
        stop_playback(MCI_NOTIFY_ABORTED);
        notify_now(flags, parameters);
        break;
    case MCI_SET: {
        MCI_SET_PARMS *set = (MCI_SET_PARMS *)parameters;
        if ((flags & MCI_SET_TIME_FORMAT) != 0 && set != 0) {
            if (set->dwTimeFormat == MCI_FORMAT_MSF || set->dwTimeFormat == MCI_FORMAT_TMSF ||
                set->dwTimeFormat == MCI_FORMAT_MILLISECONDS) {
                g_time_format = set->dwTimeFormat;
            }
            else {
                result = MCIERR_BAD_TIME_FORMAT;
            }
        }
        if (result == 0) {
            notify_now(flags, parameters);
        }
        break;
    }
    case MCI_PLAY:
        result = command_play(flags, (MCI_PLAY_PARMS *)parameters);
        if (result == 0 && (flags & MCI_WAIT) != 0 && g_thread != 0) {
            HANDLE thread = 0;
            DuplicateHandle(GetCurrentProcess(), g_thread, GetCurrentProcess(), &thread, SYNCHRONIZE, FALSE, 0);
            LeaveCriticalSection(&g_lock);
            if (thread != 0) {
                WaitForSingleObject(thread, INFINITE);
                CloseHandle(thread);
            }
            return 0;
        }
        break;
    case MCI_PAUSE:
        if (InterlockedCompareExchange(&g_playing, 0, 0) != 0) {
            EnterCriticalSection(&g_pos_lock);
            if (g_wave != 0) {
                waveOutPause(g_wave);
            }
            InterlockedExchange(&g_paused, 1);
            LeaveCriticalSection(&g_pos_lock);
        }
        notify_now(flags, parameters);
        break;
    case MCI_RESUME:
        EnterCriticalSection(&g_pos_lock);
        if (g_wave != 0) {
            waveOutRestart(g_wave);
        }
        InterlockedExchange(&g_paused, 0);
        LeaveCriticalSection(&g_pos_lock);
        notify_now(flags, parameters);
        break;
    case MCI_SEEK:
        result = command_seek(flags, (MCI_SEEK_PARMS *)parameters);
        notify_now(flags, parameters);
        break;
    case MCI_STATUS: {
        MCI_STATUS_PARMS *status = (MCI_STATUS_PARMS *)parameters;
        if (status == 0 || (flags & MCI_STATUS_ITEM) == 0) {
            result = MCIERR_MISSING_PARAMETER;
            break;
        }
        status->dwReturn = status_value(flags, status->dwItem, status->dwTrack, &result);
        if (result == 0) {
            notify_now(flags, parameters);
        }
        break;
    }
    case MCI_GETDEVCAPS: {
        MCI_GETDEVCAPS_PARMS *caps = (MCI_GETDEVCAPS_PARMS *)parameters;
        if (caps == 0) {
            result = MCIERR_MISSING_PARAMETER;
            break;
        }
        switch (caps->dwItem) {
        case MCI_GETDEVCAPS_HAS_AUDIO:
        case MCI_GETDEVCAPS_CAN_PLAY:
        case MCI_GETDEVCAPS_CAN_EJECT:
            caps->dwReturn = TRUE;
            break;
        case MCI_GETDEVCAPS_DEVICE_TYPE:
            caps->dwReturn = MCI_DEVTYPE_CD_AUDIO;
            break;
        default:
            caps->dwReturn = FALSE;
            break;
        }
        notify_now(flags, parameters);
        break;
    }
    default:
        trace_hex("unhandled mci command=0x", command);
        notify_now(flags, parameters);
        break;
    }
    LeaveCriticalSection(&g_lock);
    trace_hex("    result=0x", result);
    return result;
}

/* ---- Virtual mixer: one destination with a CD audio source line ---- */

static void fill_line(MIXERLINEA *line, int destination) {
    DWORD size = line->cbStruct;
    zero_bytes(line, size < sizeof(*line) ? size : sizeof(*line));
    line->cbStruct = size;
    line->dwDestination = 0;
    line->Target.dwType = MIXERLINE_TARGETTYPE_UNDEFINED;
    text_copy(line->Target.szPname, "OGG CD Audio", sizeof(line->Target.szPname));
    if (destination) {
        line->dwSource = 0;
        line->dwLineID = FAKE_DEST_LINE_ID;
        line->fdwLine = MIXERLINE_LINEF_ACTIVE;
        line->dwComponentType = MIXERLINE_COMPONENTTYPE_DST_SPEAKERS;
        line->cChannels = 2;
        line->cConnections = 1;
        line->cControls = 0;
        text_copy(line->szShortName, "Speakers", sizeof(line->szShortName));
        text_copy(line->szName, "Speakers", sizeof(line->szName));
    }
    else {
        line->dwSource = 0;
        line->dwLineID = FAKE_CD_LINE_ID;
        line->fdwLine = MIXERLINE_LINEF_ACTIVE | MIXERLINE_LINEF_SOURCE;
        line->dwComponentType = MIXERLINE_COMPONENTTYPE_SRC_COMPACTDISC;
        line->cChannels = 2;
        line->cConnections = 0;
        line->cControls = 1;
        text_copy(line->szShortName, "CD Audio", sizeof(line->szShortName));
        text_copy(line->szName, "CD Audio", sizeof(line->szName));
    }
}

static void fill_volume_control(MIXERCONTROLA *control, DWORD size) {
    zero_bytes(control, size < sizeof(*control) ? size : sizeof(*control));
    control->cbStruct = sizeof(*control);
    control->dwControlID = FAKE_VOLUME_CONTROL_ID;
    control->dwControlType = MIXERCONTROL_CONTROLTYPE_VOLUME;
    control->fdwControl = MIXERCONTROL_CONTROLF_UNIFORM;
    control->cMultipleItems = 0;
    text_copy(control->szShortName, "CD Volume", sizeof(control->szShortName));
    text_copy(control->szName, "CD Volume", sizeof(control->szName));
    control->Bounds.dwMinimum = 0;
    control->Bounds.dwMaximum = VOLUME_MAX;
    control->Metrics.cSteps = VOLUME_MAX;
}

static int is_fake_mixer(HMIXEROBJ object, DWORD flags) {
    DWORD kind = flags & 0xf0000000u;
    if (kind == MIXER_OBJECTF_HMIXER) {
        return (HMIXER)object == FAKE_MIXER_HANDLE;
    }
    if (kind == MIXER_OBJECTF_MIXER) {
        return (UINT_PTR)object == 0;
    }
    return 0;
}

UINT WINAPI mixerGetNumDevs(void) {
    return 1;
}

MMRESULT WINAPI mixerOpen(LPHMIXER mixer, UINT id, DWORD_PTR callback, DWORD_PTR instance, DWORD flags) {
    (void)callback;
    (void)instance;
    if (mixer == 0) {
        return MMSYSERR_INVALPARAM;
    }
    if (id != 0 || (flags & 0xf0000000u) != MIXER_OBJECTF_MIXER) {
        *mixer = 0;
        return MMSYSERR_BADDEVICEID;
    }
    *mixer = FAKE_MIXER_HANDLE;
    return MMSYSERR_NOERROR;
}

MMRESULT WINAPI mixerClose(HMIXER mixer) {
    return mixer == FAKE_MIXER_HANDLE ? MMSYSERR_NOERROR : MMSYSERR_INVALHANDLE;
}

MMRESULT WINAPI mixerGetLineInfoA(HMIXEROBJ object, LPMIXERLINEA line, DWORD flags) {
    if (!is_fake_mixer(object, flags)) {
        return MMSYSERR_INVALHANDLE;
    }
    if (line == 0 || line->cbStruct < sizeof(*line)) {
        return MMSYSERR_INVALPARAM;
    }
    switch (flags & MIXER_GETLINEINFOF_QUERYMASK) {
    case MIXER_GETLINEINFOF_DESTINATION:
        if (line->dwDestination != 0) {
            return MIXERR_INVALLINE;
        }
        fill_line(line, 1);
        return MMSYSERR_NOERROR;
    case MIXER_GETLINEINFOF_SOURCE:
        if (line->dwDestination != 0 || line->dwSource != 0) {
            return MIXERR_INVALLINE;
        }
        fill_line(line, 0);
        return MMSYSERR_NOERROR;
    case MIXER_GETLINEINFOF_LINEID:
        if (line->dwLineID == FAKE_DEST_LINE_ID) {
            fill_line(line, 1);
            return MMSYSERR_NOERROR;
        }
        if (line->dwLineID == FAKE_CD_LINE_ID) {
            fill_line(line, 0);
            return MMSYSERR_NOERROR;
        }
        return MIXERR_INVALLINE;
    case MIXER_GETLINEINFOF_COMPONENTTYPE:
        if (line->dwComponentType == MIXERLINE_COMPONENTTYPE_SRC_COMPACTDISC) {
            fill_line(line, 0);
            return MMSYSERR_NOERROR;
        }
        if (line->dwComponentType == MIXERLINE_COMPONENTTYPE_DST_SPEAKERS) {
            fill_line(line, 1);
            return MMSYSERR_NOERROR;
        }
        return MIXERR_INVALLINE;
    default:
        return MMSYSERR_NOTSUPPORTED;
    }
}

MMRESULT WINAPI mixerGetLineControlsA(HMIXEROBJ object, LPMIXERLINECONTROLSA controls, DWORD flags) {
    if (!is_fake_mixer(object, flags)) {
        return MMSYSERR_INVALHANDLE;
    }
    if (controls == 0 || controls->cbStruct < sizeof(*controls) || controls->pamxctrl == 0 ||
        controls->cbmxctrl < sizeof(MIXERCONTROLA)) {
        return MMSYSERR_INVALPARAM;
    }
    switch (flags & MIXER_GETLINECONTROLSF_QUERYMASK) {
    case MIXER_GETLINECONTROLSF_ALL:
        if (controls->dwLineID != FAKE_CD_LINE_ID) {
            return MIXERR_INVALLINE;
        }
        if (controls->cControls < 1) {
            return MMSYSERR_INVALPARAM;
        }
        break;
    case MIXER_GETLINECONTROLSF_ONEBYID:
        if (controls->dwControlID != FAKE_VOLUME_CONTROL_ID) {
            return MIXERR_INVALCONTROL;
        }
        controls->dwLineID = FAKE_CD_LINE_ID;
        break;
    case MIXER_GETLINECONTROLSF_ONEBYTYPE:
        if (controls->dwLineID != FAKE_CD_LINE_ID) {
            return MIXERR_INVALLINE;
        }
        if (controls->dwControlType != MIXERCONTROL_CONTROLTYPE_VOLUME) {
            return MIXERR_INVALCONTROL;
        }
        break;
    default:
        return MMSYSERR_NOTSUPPORTED;
    }
    fill_volume_control(controls->pamxctrl, controls->cbmxctrl);
    return MMSYSERR_NOERROR;
}

static MMRESULT check_details(HMIXEROBJ object, LPMIXERCONTROLDETAILS details, DWORD flags) {
    if (!is_fake_mixer(object, flags)) {
        return MMSYSERR_INVALHANDLE;
    }
    if (details == 0 || details->paDetails == 0 ||
        details->cbDetails < sizeof(MIXERCONTROLDETAILS_UNSIGNED)) {
        return MMSYSERR_INVALPARAM;
    }
    if (details->dwControlID != FAKE_VOLUME_CONTROL_ID) {
        return MIXERR_INVALCONTROL;
    }
    if ((flags & MIXER_GETCONTROLDETAILSF_QUERYMASK) != MIXER_GETCONTROLDETAILSF_VALUE) {
        return MMSYSERR_NOTSUPPORTED;
    }
    return MMSYSERR_NOERROR;
}

MMRESULT WINAPI mixerGetControlDetailsA(HMIXEROBJ object, LPMIXERCONTROLDETAILS details, DWORD flags) {
    MMRESULT result = check_details(object, details, flags);
    DWORD channels;
    DWORD index;
    if (result != MMSYSERR_NOERROR) {
        return result;
    }
    channels = details->cChannels == 0 ? 1 : details->cChannels;
    for (index = 0; index < channels; ++index) {
        MIXERCONTROLDETAILS_UNSIGNED *value = (MIXERCONTROLDETAILS_UNSIGNED *)(
            (char *)details->paDetails + index * details->cbDetails);
        value->dwValue = (DWORD)InterlockedCompareExchange(&g_volume, 0, 0);
    }
    return MMSYSERR_NOERROR;
}

MMRESULT WINAPI mixerSetControlDetails(HMIXEROBJ object, LPMIXERCONTROLDETAILS details, DWORD flags) {
    MMRESULT result = check_details(object, details, flags);
    DWORD channels;
    DWORD index;
    DWORD volume = 0;
    if (result != MMSYSERR_NOERROR) {
        return result;
    }
    channels = details->cChannels == 0 ? 1 : details->cChannels;
    for (index = 0; index < channels; ++index) {
        const MIXERCONTROLDETAILS_UNSIGNED *value = (const MIXERCONTROLDETAILS_UNSIGNED *)(
            (const char *)details->paDetails + index * details->cbDetails);
        if (value->dwValue > volume) {
            volume = value->dwValue;
        }
    }
    if (volume > VOLUME_MAX) {
        volume = VOLUME_MAX;
    }
    InterlockedExchange(&g_volume, (LONG)volume);
    trace_hex("volume=0x", volume);
    return MMSYSERR_NOERROR;
}
#pragma clang diagnostic pop

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = instance;
#ifdef OGGMM_AS_WINMM
        winmm_proxy_attach(instance);
#endif
        init_trace();
        DisableThreadLibraryCalls(instance);
        InitializeCriticalSection(&g_lock);
        InitializeCriticalSection(&g_pos_lock);
        g_wake_event = CreateEventA(0, FALSE, FALSE, 0);
        g_cur_track = 1;
    }
    else if (reason == DLL_PROCESS_DETACH) {
        /* On FreeLibrary (reserved == NULL) the thread is still alive and can
         * be told to stop; during process exit it is already gone.  The
         * thread cannot be joined from DllMain because of the loader lock. */
        InterlockedExchange(&g_stop, 1);
        if (reserved == 0 && g_wake_event != 0) {
            SetEvent(g_wake_event);
        }
    }
    return TRUE;
}
