/*
 * anrip.exe - copies the audio tracks of a CD image to TrackNN.wav, the files
 * oggmm.dll plays instead of the CD (Gold Edition: tracks 2-11).
 *
 *   anrip IMAGE.cue|IMAGE.ccd OUTPUT_FOLDER
 *
 * - CUE sheets with one image (CD01.img/.bin) or one file per track
 *   ("Track 02.bin"); BINARY, MOTOROLA (big-endian audio, swapped) and WAVE
 *   (copied as they are).
 * - CloneCD (.ccd beside .img).
 * Reads in 1 MiB blocks, so it needs little memory; Unicode paths.
 *
 * Plain Win32 without a C runtime (kernel32, user32, shell32), Windows XP
 * and later; tools/build_anrip.sh builds it, tools/test_anrip.sh tests it.
 */
#include <windows.h>
#include <shellapi.h>
#include <stdarg.h>

#define SECTOR 2352u
#define MAX_TRACKS 100
#define MAX_FILES 100
#define BLOCK (1u << 20) /* multiple of 4: whole stereo samples */

enum { KIND_BINARY, KIND_MOTOROLA, KIND_WAVE, KIND_OTHER };

typedef struct Track {
    int number;
    int audio;
    int file;
    DWORD start; /* sector in its file */
} Track;

static WCHAR g_files[MAX_FILES][MAX_PATH];
static int g_kinds[MAX_FILES];
static int g_file_count;
static Track g_tracks[MAX_TRACKS];
static int g_track_count;
static WCHAR g_folder[MAX_PATH]; /* of the sheet, with backslash */
static char g_raw[1 << 20];      /* the sheet as read */
static WCHAR g_text[1 << 20];    /* the sheet as text */
static unsigned char *g_buffer;

/* ---- output ---- */

static void say(const WCHAR *format, ...) {
    static WCHAR text[1024];
    static char bytes[3072];
    DWORD done, mode;
    int length;
    va_list args;
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    va_start(args, format);
    length = wvsprintfW(text, format, args);
    va_end(args);
    if (length < 0) {
        return;
    }
    text[length++] = L'\r';
    text[length++] = L'\n';
    if (GetConsoleMode(out, &mode)) {
        WriteConsoleW(out, text, (DWORD)length, &done, 0);
    } else {
        int size = WideCharToMultiByte(GetConsoleOutputCP() ? GetConsoleOutputCP() : CP_OEMCP, 0, text, length,
                                       bytes, sizeof(bytes), 0, 0);
        if (size > 0) {
            WriteFile(out, bytes, (DWORD)size, &done, 0);
        }
    }
}

/* ---- small helpers (no C runtime) ---- */

static WCHAR lower(WCHAR c) { return c >= L'A' && c <= L'Z' ? (WCHAR)(c + 32) : c; }

static int starts_with(const WCHAR *text, const WCHAR *word) {
    while (*word) {
        if (lower(*text++) != lower(*word++)) {
            return 0;
        }
    }
    return 1;
}

static int ends_with(const WCHAR *text, const WCHAR *suffix) {
    int a = lstrlenW(text), b = lstrlenW(suffix);
    return a >= b && starts_with(text + a - b, suffix);
}

static const WCHAR *skip_space(const WCHAR *p) {
    while (*p == L' ' || *p == L'\t') {
        p++;
    }
    return p;
}

static const WCHAR *read_number(const WCHAR *p, DWORD *value) {
    int digits = 0;
    *value = 0;
    while (*p >= L'0' && *p <= L'9') {
        *value = *value * 10 + (DWORD)(*p++ - L'0');
        digits++;
    }
    return digits ? p : 0;
}

static int full_path(const WCHAR *name, WCHAR *path) {
    if (name[0] == L'\\' || (name[0] && name[1] == L':')) {
        if (lstrlenW(name) >= MAX_PATH) return 0;
        lstrcpyW(path, name);
    } else {
        if (lstrlenW(g_folder) + lstrlenW(name) >= MAX_PATH) return 0;
        lstrcpyW(path, g_folder);
        lstrcatW(path, name);
    }
    return 1;
}

static int file_sectors(const WCHAR *path, DWORD *sectors) {
    LARGE_INTEGER size;
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    if (file == INVALID_HANDLE_VALUE) {
        return 0;
    }
    size.QuadPart = 0;
    GetFileSizeEx(file, &size);
    CloseHandle(file);
    if (size.HighPart != 0) { /* a CD image is far below 4 GiB */
        return 0;
    }
    *sectors = size.LowPart / SECTOR;
    return 1;
}

/* ---- reading the sheet ---- */

static int read_sheet(const WCHAR *path) {
    DWORD got = 0;
    int length, start = 0;
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    if (file == INVALID_HANDLE_VALUE) {
        say(L"Error: cannot open %s", path);
        return 0;
    }
    ReadFile(file, g_raw, sizeof(g_raw) - 1, &got, 0);
    CloseHandle(file);
    if (got >= 3 && (unsigned char)g_raw[0] == 0xef && (unsigned char)g_raw[1] == 0xbb &&
        (unsigned char)g_raw[2] == 0xbf) {
        start = 3;
    }
    /* UTF-8 when it is valid UTF-8, otherwise the ANSI code page. */
    length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, g_raw + start, (int)got - start, g_text,
                                 (int)(sizeof(g_text) / sizeof(WCHAR)) - 1);
    if (length <= 0 && got > (DWORD)start) {
        length = MultiByteToWideChar(CP_ACP, 0, g_raw + start, (int)got - start, g_text,
                                     (int)(sizeof(g_text) / sizeof(WCHAR)) - 1);
    }
    g_text[length > 0 ? length : 0] = 0;
    return 1;
}

/* Next line of g_text; replaces the line end with 0. */
static WCHAR *next_line(WCHAR **cursor) {
    WCHAR *line = *cursor, *p = line;
    if (!*line) {
        return 0;
    }
    while (*p && *p != L'\r' && *p != L'\n') {
        p++;
    }
    if (*p) {
        *p++ = 0;
        if (*p == L'\n') p++;
    }
    *cursor = p;
    return line;
}

static int add_file(const WCHAR *name, int kind) {
    if (g_file_count >= MAX_FILES || !full_path(name, g_files[g_file_count])) {
        say(L"Error: too many or too long file names in the sheet");
        return 0;
    }
    g_kinds[g_file_count] = kind;
    return ++g_file_count;
}

static int parse_cue(void) {
    WCHAR *cursor = g_text, *line;
    int number = 0, audio = 0;
    while ((line = next_line(&cursor)) != 0) {
        const WCHAR *p = skip_space(line);
        if (starts_with(p, L"FILE ")) {
            WCHAR name[MAX_PATH];
            int n = 0, kind;
            p = skip_space(p + 5);
            if (*p == L'"') {
                p++;
                while (*p && *p != L'"' && n < MAX_PATH - 1) name[n++] = *p++;
                if (*p == L'"') p++;
            } else {
                while (*p && *p != L' ' && *p != L'\t' && n < MAX_PATH - 1) name[n++] = *p++;
            }
            name[n] = 0;
            p = skip_space(p);
            kind = starts_with(p, L"BINARY") ? KIND_BINARY : starts_with(p, L"MOTOROLA") ? KIND_MOTOROLA
                 : starts_with(p, L"WAVE") ? KIND_WAVE : KIND_OTHER;
            if (!n || !add_file(name, kind)) {
                return 0;
            }
        } else if (starts_with(p, L"TRACK ")) {
            DWORD value;
            p = read_number(skip_space(p + 6), &value);
            if (!p) continue;
            number = (int)value;
            audio = starts_with(skip_space(p), L"AUDIO");
        } else if (starts_with(p, L"INDEX ")) {
            DWORD index, minutes, seconds, frames;
            p = read_number(skip_space(p + 6), &index);
            if (!p || index != 1) continue;
            p = read_number(skip_space(p), &minutes);
            if (!p || *p++ != L':' || !(p = read_number(p, &seconds)) || *p++ != L':' ||
                !(p = read_number(p, &frames))) {
                continue;
            }
            if (!g_file_count || g_track_count >= MAX_TRACKS) {
                say(L"Error: INDEX before FILE, or too many tracks");
                return 0;
            }
            g_tracks[g_track_count].number = number;
            g_tracks[g_track_count].audio = audio;
            g_tracks[g_track_count].file = g_file_count - 1;
            g_tracks[g_track_count].start = (minutes * 60 + seconds) * 75 + frames;
            g_track_count++;
        }
    }
    return 1;
}

/* CloneCD: [TRACK n] sections with MODE=0 for audio and INDEX 1=sector. */
static int parse_ccd(const WCHAR *sheet) {
    WCHAR *cursor = g_text, *line, image[MAX_PATH];
    int number = -1, audio = 0, length = lstrlenW(sheet);
    if (length >= MAX_PATH) return 0;
    lstrcpyW(image, sheet);
    lstrcpyW(image + length - 3, L"img");
    g_file_count = 0;
    if (!add_file(image, KIND_BINARY)) return 0;
    while ((line = next_line(&cursor)) != 0) {
        const WCHAR *p = skip_space(line);
        DWORD value;
        if (starts_with(p, L"[TRACK ")) {
            number = read_number(p + 7, &value) ? (int)value : -1;
            audio = 0;
        } else if (*p == L'[') {
            number = -1;
        } else if (number >= 0 && starts_with(p, L"MODE=")) {
            audio = read_number(p + 5, &value) && value == 0;
        } else if (number >= 0 && starts_with(p, L"INDEX 1=") && read_number(p + 8, &value)) {
            if (g_track_count >= MAX_TRACKS) return 0;
            g_tracks[g_track_count].number = number;
            g_tracks[g_track_count].audio = audio;
            g_tracks[g_track_count].file = 0;
            g_tracks[g_track_count].start = value;
            g_track_count++;
        }
    }
    return 1;
}

/* ---- writing ---- */

static int write_all(HANDLE file, const void *data, DWORD size) {
    DWORD done;
    return WriteFile(file, data, size, &done, 0) && done == size;
}

static int copy_track(const Track *track, DWORD end, const WCHAR *target) {
    const WCHAR *source = g_files[track->file];
    int kind = g_kinds[track->file];
    HANDLE in, out;
    LARGE_INTEGER at;
    DWORD left, header[11], seconds;
    int ok = 1;

    in = CreateFileW(source, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, 0);
    if (in == INVALID_HANDLE_VALUE) {
        say(L"Error: cannot open %s", source);
        return 0;
    }
    out = CreateFileW(target, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
    if (out == INVALID_HANDLE_VALUE) {
        say(L"Error: cannot write %s", target);
        CloseHandle(in);
        return 0;
    }
    if (kind == KIND_WAVE) {
        LARGE_INTEGER size;
        GetFileSizeEx(in, &size);
        left = (DWORD)size.QuadPart;
        seconds = left / 176400u;
    } else {
        left = (end - track->start) * SECTOR;
        seconds = left / 176400u;
        header[0] = 0x46464952u;             /* RIFF */
        header[1] = 36 + left;
        header[2] = 0x45564157u;             /* WAVE */
        header[3] = 0x20746d66u;             /* fmt  */
        header[4] = 16;
        header[5] = 1u | (2u << 16);         /* PCM, stereo */
        header[6] = 44100;
        header[7] = 176400;
        header[8] = 4u | (16u << 16);        /* block 4, 16 bit */
        header[9] = 0x61746164u;             /* data */
        header[10] = left;
        at.QuadPart = (LONGLONG)track->start * SECTOR;
        ok = write_all(out, header, sizeof(header)) && SetFilePointerEx(in, at, 0, FILE_BEGIN);
    }
    while (ok && left) {
        DWORD want = left < BLOCK ? left : BLOCK, got = 0, i;
        if (!ReadFile(in, g_buffer, want, &got, 0) || got == 0) {
            say(L"Error: %s ends early", source);
            ok = 0;
            break;
        }
        if (kind == KIND_MOTOROLA) {
            for (i = 0; i + 1 < got; i += 2) {
                unsigned char t = g_buffer[i];
                g_buffer[i] = g_buffer[i + 1];
                g_buffer[i + 1] = t;
            }
        }
        ok = write_all(out, g_buffer, got);
        if (!ok) say(L"Error: writing %s failed (disk full?)", target);
        left -= got;
    }
    CloseHandle(in);
    CloseHandle(out);
    if (!ok) {
        DeleteFileW(target);
        return 0;
    }
    say(L"  %s (%d:%02d)", target, (int)(seconds / 60), (int)(seconds % 60));
    return 1;
}

static int run(int argc, WCHAR **argv) {
    static WCHAR sheet[MAX_PATH];
    WCHAR *slash, target[MAX_PATH];
    int i, written = 0, length;
    if (argc != 3) {
        say(L"Usage: anrip IMAGE.cue|IMAGE.ccd OUTPUT_FOLDER");
        say(L"Writes the audio tracks of a CD image as OUTPUT_FOLDER\\TrackNN.wav.");
        return 2;
    }
    length = (int)GetFullPathNameW(argv[1], MAX_PATH, sheet, 0);
    if (length <= 0 || length >= MAX_PATH) {
        say(L"Error: bad file name %s", argv[1]);
        return 1;
    }
    lstrcpyW(g_folder, sheet);
    slash = g_folder;
    for (i = 0; g_folder[i]; i++) {
        if (g_folder[i] == L'\\' || g_folder[i] == L'/') slash = g_folder + i + 1;
    }
    *slash = 0;
    if (!read_sheet(sheet)) {
        return 1;
    }
    if (ends_with(sheet, L".ccd") || starts_with(skip_space(g_text), L"[CloneCD]")) {
        if (!parse_ccd(sheet)) return 1;
    } else if (!parse_cue()) {
        return 1;
    }
    length = lstrlenW(argv[2]);
    if (length + 16 >= MAX_PATH) {
        say(L"Error: output folder name too long");
        return 1;
    }
    CreateDirectoryW(argv[2], 0);
    g_buffer = (unsigned char *)VirtualAlloc(0, BLOCK, MEM_COMMIT, PAGE_READWRITE);
    if (!g_buffer) {
        return 1;
    }
    for (i = 0; i < g_track_count; i++) {
        const Track *track = &g_tracks[i];
        DWORD end;
        if (!track->audio || track->number < 1 || track->number > 99) {
            continue;
        }
        if (g_kinds[track->file] == KIND_OTHER) {
            say(L"Skipped track %d: only BINARY, MOTOROLA and WAVE files are supported", track->number);
            continue;
        }
        if (g_kinds[track->file] == KIND_WAVE) {
            if (track->start != 0 || (i + 1 < g_track_count && g_tracks[i + 1].file == track->file)) {
                say(L"Skipped track %d: several tracks in one WAVE file", track->number);
                continue;
            }
            end = 0;
        } else {
            if (!file_sectors(g_files[track->file], &end)) {
                say(L"Error: image not found: %s", g_files[track->file]);
                return 1;
            }
            if (i + 1 < g_track_count && g_tracks[i + 1].file == track->file && g_tracks[i + 1].start < end) {
                end = g_tracks[i + 1].start;
            }
            if (end <= track->start) {
                continue;
            }
        }
        wsprintfW(target, L"%s%sTrack%02d.wav", argv[2],
                  (argv[2][length - 1] == L'\\' || argv[2][length - 1] == L'/') ? L"" : L"\\", track->number);
        if (!copy_track(track, end, target)) {
            return 1;
        }
        written++;
    }
    if (!written) {
        say(L"Error: no audio tracks in %s", sheet);
        return 1;
    }
    say(L"%d audio track(s) written.", written);
    return 0;
}

void __stdcall entry(void) {
    int argc = 0;
    WCHAR **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    ExitProcess(argv ? (UINT)run(argc, argv) : 1u);
}
