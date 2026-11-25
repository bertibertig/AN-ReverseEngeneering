#include <windows.h>
#include <mmsystem.h>

/* Wine's PE CRT startup expects these constructor/destructor sentinels. */
void (*__xi_a[])(void) = { 0 };
void (*__xi_z[])(void) = { 0 };
void (*__xc_a[])(void) = { 0 };
void (*__xc_z[])(void) = { 0 };
void (*__xt_a[])(void) = { 0 };
void (*__xt_z[])(void) = { 0 };

#define OGG_FILE_BYTES 4096
#define PCM_BUFFER_BYTES 65536
#define FIRST_TRACK 2
#define LAST_TRACK 11
#define FAKE_DEVICE_ID 1

typedef struct OggVorbisInfo {
    int version;
    char *vendor;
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

typedef struct AudioState {
    HANDLE thread;
    HANDLE wave_event;
    HWAVEOUT wave;
    volatile LONG stop;
    volatile LONG playing;
    volatile LONG paused;
    DWORD start_tick;
    DWORD position_ms;
    DWORD duration_ms;
    DWORD time_format;
    int track;
} AudioState;

static HMODULE g_module;
static HMODULE g_vorbisfile;
static ov_fopen_fn g_ov_fopen;
static ov_read_fn g_ov_read;
static ov_info_fn g_ov_info;
static ov_clear_fn g_ov_clear;
static AudioState g_audio;
static CRITICAL_SECTION g_audio_lock;
static unsigned int text_length(const char *text);

#ifdef AN_OGGMM_TRACE
static void trace_text(const char *text) {
    char path[512];
    unsigned int length;
    char *separator;
    HANDLE file;
    DWORD written;

    length = GetModuleFileNameA(g_module, path, sizeof(path));
    if (length == 0 || length >= sizeof(path)) {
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
    char line[64];
    const char *digits = "0123456789abcdef";
    unsigned int index;
    unsigned int offset = 0;
    while (prefix[offset] != 0 && offset + 10 < sizeof(line)) {
        line[offset] = prefix[offset];
        ++offset;
    }
    for (index = 0; index < 8 && offset + index < sizeof(line) - 1; ++index) {
        line[offset + 7 - index] = digits[value & 15];
        value >>= 4;
    }
    offset += 8;
    line[offset++] = '\n';
    line[offset] = 0;
    trace_text(line);
}
#else
#define trace_text(text) ((void)(text))
#define trace_hex(prefix, value) ((void)(prefix), (void)(value))
#endif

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

static void make_track_path(int track, char *path, unsigned int capacity) {
    unsigned int length;
    char *separator;
    int clamped = track;

    if (clamped < FIRST_TRACK || clamped > LAST_TRACK) {
        clamped = FIRST_TRACK;
    }
    zero_bytes(path, capacity);
    length = GetModuleFileNameA(g_module, path, capacity);
    if (length == 0 || length >= capacity) {
        text_copy(path, "music", capacity);
    }
    else {
        separator = path + length;
        while (separator > path && separator[-1] != '\\' && separator[-1] != '/') {
            --separator;
        }
        *separator = 0;
    }
    append_text(path, capacity, "music\\Track");
    {
        unsigned int offset = text_length(path);
        if (offset + 7 < capacity) {
            path[offset] = (char)('0' + (clamped / 10));
            path[offset + 1] = (char)('0' + (clamped % 10));
            path[offset + 2] = '.';
            path[offset + 3] = 'o';
            path[offset + 4] = 'g';
            path[offset + 5] = 'g';
            path[offset + 6] = 0;
        }
    }
}

static DWORD track_duration_ms(int track) {
    static const DWORD durations[] = {
        0, 0, 92707, 154960, 142747, 144120,
        153853, 140480, 147160, 150560, 148347, 137733
    };
    if (track < FIRST_TRACK || track > LAST_TRACK) {
        return 0;
    }
    return durations[track];
}

static DWORD milliseconds_to_msf(DWORD milliseconds) {
    DWORD minutes = milliseconds / 60000;
    DWORD seconds = (milliseconds / 1000) % 60;
    DWORD frames = ((milliseconds % 1000) * 75) / 1000;
    return minutes | (seconds << 8) | (frames << 16);
}

static DWORD current_position_ms(void) {
    DWORD elapsed;
    if (InterlockedCompareExchange(&g_audio.playing, 0, 0) == 0) {
        return g_audio.position_ms;
    }
    elapsed = GetTickCount() - g_audio.start_tick;
    if (g_audio.duration_ms != 0 && elapsed > g_audio.duration_ms) {
        elapsed = g_audio.duration_ms;
    }
    return elapsed;
}

static int load_vorbis_functions(void) {
    if (g_ov_fopen != 0) {
        return 1;
    }
    g_vorbisfile = LoadLibraryA("libvorbisfile-3.dll");
    if (g_vorbisfile == 0) {
        return 0;
    }
    g_ov_fopen = (ov_fopen_fn)GetProcAddress(g_vorbisfile, "ov_fopen");
    g_ov_read = (ov_read_fn)GetProcAddress(g_vorbisfile, "ov_read");
    g_ov_info = (ov_info_fn)GetProcAddress(g_vorbisfile, "ov_info");
    g_ov_clear = (ov_clear_fn)GetProcAddress(g_vorbisfile, "ov_clear");
    if (g_ov_fopen == 0 || g_ov_read == 0 || g_ov_info == 0 || g_ov_clear == 0) {
        FreeLibrary(g_vorbisfile);
        g_vorbisfile = 0;
        g_ov_fopen = 0;
        g_ov_read = 0;
        g_ov_info = 0;
        g_ov_clear = 0;
        return 0;
    }
    return 1;
}

static void CALLBACK wave_event_callback(
    HWAVEOUT wave,
    UINT message,
    DWORD_PTR instance,
    DWORD_PTR parameter1,
    DWORD_PTR parameter2
) {
    (void)wave;
    (void)parameter1;
    (void)parameter2;
    if (message == WOM_DONE && instance != 0) {
        SetEvent((HANDLE)instance);
    }
}

static DWORD WINAPI decode_thread(void *parameter) {
    AudioState *audio = (AudioState *)parameter;
    unsigned char *vorbis_file;
    char *pcm;
    char path[512];
    WAVEFORMATEX format;
    WAVEHDR header;
    OggVorbisInfo *info;
    int bitstream = 0;
    int channels = 2;
    long rate = 44100;
    int opened = 0;
    MMRESULT wave_result;
    void *event = 0;

    zero_bytes(&format, sizeof(format));
    zero_bytes(&header, sizeof(header));
    make_track_path(audio->track, path, sizeof(path));
    trace_text("decode thread start\n");
    vorbis_file = (unsigned char *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, OGG_FILE_BYTES);
    if (vorbis_file == 0 || !load_vorbis_functions() || g_ov_fopen(path, vorbis_file) != 0) {
        trace_text("vorbis open failed\n");
        if (vorbis_file != 0) {
            HeapFree(GetProcessHeap(), 0, vorbis_file);
        }
        InterlockedExchange(&audio->playing, 0);
        return 0;
    }
    pcm = (char *)HeapAlloc(GetProcessHeap(), 0, PCM_BUFFER_BYTES);
    if (pcm == 0) {
        trace_text("pcm allocation failed\n");
        g_ov_clear(vorbis_file);
        HeapFree(GetProcessHeap(), 0, vorbis_file);
        InterlockedExchange(&audio->playing, 0);
        return 0;
    }

    info = g_ov_info(vorbis_file, -1);
    if (info != 0) {
        if (info->channels == 1 || info->channels == 2) {
            channels = info->channels;
        }
        if (info->rate > 0) {
            rate = info->rate;
        }
    }
    format.wFormatTag = WAVE_FORMAT_PCM;
    format.nChannels = (WORD)channels;
    format.nSamplesPerSec = (DWORD)rate;
    format.wBitsPerSample = 16;
    format.nBlockAlign = (WORD)(channels * 2);
    format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;
    format.cbSize = 0;

    event = CreateEventA(0, FALSE, FALSE, 0);
    audio->wave_event = (HANDLE)event;
    wave_result = event == 0 ? MMSYSERR_ERROR : waveOutOpen(&audio->wave, WAVE_MAPPER, &format,
                                                            (DWORD_PTR)event, 0, CALLBACK_FUNCTION);
    if (wave_result != MMSYSERR_NOERROR) {
        trace_hex("waveOutOpen=0x", (DWORD)wave_result);
        if (event != 0) {
            CloseHandle(event);
        }
        audio->wave_event = 0;
        HeapFree(GetProcessHeap(), 0, pcm);
        g_ov_clear(vorbis_file);
        HeapFree(GetProcessHeap(), 0, vorbis_file);
        InterlockedExchange(&audio->playing, 0);
        return 0;
    }
    opened = 1;
    audio->start_tick = GetTickCount();

    while (InterlockedCompareExchange(&audio->stop, 0, 0) == 0) {
        long decoded = g_ov_read(vorbis_file, pcm, sizeof(pcm), 0, 2, 1, &bitstream);
        if (decoded <= 0) {
            trace_hex("ov_read=0x", (DWORD)decoded);
            break;
        }
        zero_bytes(&header, sizeof(header));
        header.lpData = pcm;
        header.dwBufferLength = (DWORD)decoded;
        if (waveOutPrepareHeader(audio->wave, &header, sizeof(header)) != MMSYSERR_NOERROR) {
            break;
        }
        if (waveOutWrite(audio->wave, &header, sizeof(header)) != MMSYSERR_NOERROR) {
            waveOutUnprepareHeader(audio->wave, &header, sizeof(header));
            break;
        }
        while ((header.dwFlags & WHDR_DONE) == 0 &&
               InterlockedCompareExchange(&audio->stop, 0, 0) == 0) {
            WaitForSingleObject(event, 50);
        }
        if (InterlockedCompareExchange(&audio->stop, 0, 0) != 0) {
            waveOutReset(audio->wave);
        }
        waveOutUnprepareHeader(audio->wave, &header, sizeof(header));
        audio->position_ms = current_position_ms();
    }

    if (opened) {
        waveOutReset(audio->wave);
        waveOutClose(audio->wave);
        audio->wave = 0;
    }
    if (event != 0) {
        CloseHandle(event);
    }
    audio->wave_event = 0;
    HeapFree(GetProcessHeap(), 0, pcm);
    g_ov_clear(vorbis_file);
    HeapFree(GetProcessHeap(), 0, vorbis_file);
    audio->position_ms = audio->duration_ms;
    InterlockedExchange(&audio->playing, 0);
    return 0;
}

static void stop_playback(void) {
    HANDLE thread = g_audio.thread;
    if (thread == 0) {
        return;
    }
    InterlockedExchange(&g_audio.stop, 1);
    if (g_audio.wave != 0) {
        waveOutReset(g_audio.wave);
    }
    WaitForSingleObject(thread, 10000);
    CloseHandle(thread);
    g_audio.thread = 0;
    g_audio.wave = 0;
    g_audio.wave_event = 0;
    InterlockedExchange(&g_audio.playing, 0);
}

static int start_track(int track) {
    stop_playback();
    if (track < FIRST_TRACK || track > LAST_TRACK) {
        track = FIRST_TRACK;
    }
    g_audio.track = track;
    g_audio.duration_ms = track_duration_ms(track);
    g_audio.position_ms = 0;
    g_audio.start_tick = GetTickCount();
    InterlockedExchange(&g_audio.stop, 0);
    InterlockedExchange(&g_audio.paused, 0);
    InterlockedExchange(&g_audio.playing, 1);
    g_audio.thread = CreateThread(0, 0, decode_thread, &g_audio, 0, 0);
    if (g_audio.thread == 0) {
        InterlockedExchange(&g_audio.playing, 0);
        return 0;
    }
    return 1;
}

static DWORD status_value(DWORD item, DWORD track) {
    DWORD position;
    if (track < FIRST_TRACK || track > LAST_TRACK) {
        track = (DWORD)g_audio.track;
    }
    switch (item) {
    case MCI_STATUS_LENGTH:
        return milliseconds_to_msf(track_duration_ms((int)track));
    case MCI_STATUS_POSITION:
        position = current_position_ms();
        return milliseconds_to_msf(position);
    case MCI_STATUS_NUMBER_OF_TRACKS:
        return LAST_TRACK - FIRST_TRACK + 1;
    case MCI_STATUS_MODE:
        if (InterlockedCompareExchange(&g_audio.playing, 0, 0) == 0) {
            return MCI_MODE_STOP;
        }
        if (InterlockedCompareExchange(&g_audio.paused, 0, 0) != 0) {
            return MCI_MODE_PAUSE;
        }
        return MCI_MODE_PLAY;
    case MCI_STATUS_MEDIA_PRESENT:
    case MCI_STATUS_READY:
        return 1;
    case MCI_STATUS_TIME_FORMAT:
        return MCI_FORMAT_MSF;
    case MCI_STATUS_CURRENT_TRACK:
        return (DWORD)g_audio.track;
    default:
        return 0;
    }
}

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Winconsistent-dllimport"
MCIERROR WINAPI mciSendCommandA(MCIDEVICEID device, UINT command, DWORD flags, DWORD_PTR parameters) {
    (void)flags;
    trace_hex("mci command=0x", command);
    EnterCriticalSection(&g_audio_lock);
    switch (command) {
    case MCI_OPEN: {
        MCI_OPEN_PARMSA *open = (MCI_OPEN_PARMSA *)parameters;
        stop_playback();
        g_audio.track = FIRST_TRACK;
        g_audio.time_format = MCI_FORMAT_MSF;
        g_audio.position_ms = 0;
        if (open != 0) {
            open->wDeviceID = FAKE_DEVICE_ID;
        }
        LeaveCriticalSection(&g_audio_lock);
        return 0;
    }
    case MCI_CLOSE:
    case MCI_STOP:
        stop_playback();
        LeaveCriticalSection(&g_audio_lock);
        return 0;
    case MCI_SET: {
        MCI_SET_PARMS *set = (MCI_SET_PARMS *)parameters;
        if (set != 0 && set->dwTimeFormat != 0) {
            g_audio.time_format = set->dwTimeFormat;
        }
        LeaveCriticalSection(&g_audio_lock);
        return 0;
    }
    case MCI_PLAY: {
        MCI_PLAY_PARMS *play = (MCI_PLAY_PARMS *)parameters;
        DWORD track = (DWORD)g_audio.track;
        if ((flags & MCI_TRACK) != 0 && play != 0 && play->dwFrom != 0) {
            track = play->dwFrom & 0xff;
        }
        if (!start_track((int)track)) {
            LeaveCriticalSection(&g_audio_lock);
            return MCIERR_DEVICE_NOT_READY;
        }
        LeaveCriticalSection(&g_audio_lock);
        return 0;
    }
    case MCI_PAUSE:
        if (g_audio.wave != 0) {
            waveOutPause(g_audio.wave);
        }
        InterlockedExchange(&g_audio.paused, 1);
        LeaveCriticalSection(&g_audio_lock);
        return 0;
    case MCI_RESUME:
        if (g_audio.wave != 0) {
            waveOutRestart(g_audio.wave);
        }
        InterlockedExchange(&g_audio.paused, 0);
        LeaveCriticalSection(&g_audio_lock);
        return 0;
    case MCI_STATUS: {
        MCI_STATUS_PARMS *status = (MCI_STATUS_PARMS *)parameters;
        if (status != 0) {
            status->dwReturn = status_value(status->dwItem, status->dwTrack);
        }
        LeaveCriticalSection(&g_audio_lock);
        return 0;
    }
    case MCI_GETDEVCAPS: {
        MCI_GETDEVCAPS_PARMS *caps = (MCI_GETDEVCAPS_PARMS *)parameters;
        if (caps != 0) {
            switch (caps->dwItem) {
            case MCI_GETDEVCAPS_HAS_AUDIO:
            case MCI_GETDEVCAPS_CAN_PLAY:
                caps->dwReturn = 1;
                break;
            case MCI_GETDEVCAPS_DEVICE_TYPE:
                caps->dwReturn = MCI_DEVTYPE_CD_AUDIO;
                break;
            default:
                caps->dwReturn = 0;
                break;
            }
        }
        LeaveCriticalSection(&g_audio_lock);
        return 0;
    }
    case MCI_SEEK:
        stop_playback();
        LeaveCriticalSection(&g_audio_lock);
        return 0;
    default:
        LeaveCriticalSection(&g_audio_lock);
        return 0;
    }
}
#pragma clang diagnostic pop

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = instance;
        InitializeCriticalSection(&g_audio_lock);
        g_audio.track = FIRST_TRACK;
        g_audio.time_format = MCI_FORMAT_MSF;
    }
    return TRUE;
}
