/*
 * Wine/Windows test harness for oggmm.dll.
 *
 * Replays the MCI and mixer call sequence that AN.exe uses (see
 * notes/audio.md) and checks the replies.  Build with tools/build_oggmm.sh
 * (it also produces test_oggmm.exe) and run it from a directory containing
 * oggmm.dll, the Vorbis DLLs and music/TrackNN.ogg:
 *
 *     sh tools/test_oggmm.sh
 *
 * The process exit code is the number of failed checks.
 */
#include <windows.h>
#include <mmsystem.h>

void (*__xi_a[])(void) = { 0 };
void (*__xi_z[])(void) = { 0 };
void (*__xc_a[])(void) = { 0 };
void (*__xc_z[])(void) = { 0 };
void (*__xt_a[])(void) = { 0 };
void (*__xt_z[])(void) = { 0 };

typedef MCIERROR (WINAPI *mci_fn)(MCIDEVICEID, UINT, DWORD_PTR, DWORD_PTR);
typedef UINT (WINAPI *mixer_num_fn)(void);
typedef MMRESULT (WINAPI *mixer_open_fn)(LPHMIXER, UINT, DWORD_PTR, DWORD_PTR, DWORD);
typedef MMRESULT (WINAPI *mixer_close_fn)(HMIXER);
typedef MMRESULT (WINAPI *mixer_line_fn)(HMIXEROBJ, LPMIXERLINEA, DWORD);
typedef MMRESULT (WINAPI *mixer_controls_fn)(HMIXEROBJ, LPMIXERLINECONTROLSA, DWORD);
typedef MMRESULT (WINAPI *mixer_details_fn)(HMIXEROBJ, LPMIXERCONTROLDETAILS, DWORD);

static mci_fn mci;
static int failures;
static HWND window;

static void out(const char *text) {
    DWORD written;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), text, lstrlenA(text), &written, 0);
}

static void check(int condition, const char *name, DWORD value) {
    char line[256];
    wsprintfA(line, "%s %s (0x%lx)\r\n", condition ? "PASS" : "FAIL", name, (unsigned long)value);
    out(line);
    if (!condition) {
        ++failures;
    }
}

static void zero(void *target, unsigned int size) {
    unsigned char *bytes = (unsigned char *)target;
    while (size-- != 0) {
        *bytes++ = 0;
    }
}

/* Pump messages until MM_MCINOTIFY arrives or the timeout expires. */
static int wait_notify(DWORD timeout_ms, WPARAM *result) {
    DWORD start = GetTickCount();
    MSG message;
    while (GetTickCount() - start < timeout_ms) {
        while (PeekMessageA(&message, 0, 0, 0, PM_REMOVE)) {
            if (message.message == MM_MCINOTIFY) {
                *result = message.wParam;
                return 1;
            }
            DispatchMessageA(&message);
        }
        Sleep(20);
    }
    return 0;
}

static DWORD status(MCIDEVICEID device, DWORD flags, DWORD item, DWORD track, MCIERROR *error) {
    MCI_STATUS_PARMS parameters;
    zero(&parameters, sizeof(parameters));
    parameters.dwItem = item;
    parameters.dwTrack = track;
    *error = mci(device, MCI_STATUS, flags, (DWORD_PTR)&parameters);
    return parameters.dwReturn;
}

/* Play like AN.exe's FUN_00431260: TMSF from/to plus MCI_NOTIFY. */
static MCIERROR play(MCIDEVICEID device, DWORD from, DWORD to) {
    MCI_PLAY_PARMS parameters;
    zero(&parameters, sizeof(parameters));
    parameters.dwCallback = (DWORD_PTR)window;
    parameters.dwFrom = from;
    parameters.dwTo = to;
    return mci(device, MCI_PLAY, MCI_NOTIFY | MCI_FROM | MCI_TO, (DWORD_PTR)&parameters);
}

static void drain_messages(void) {
    MSG message;
    while (PeekMessageA(&message, 0, 0, 0, PM_REMOVE)) {
    }
}

static void test_mixer(HMODULE module) {
    mixer_num_fn num = (mixer_num_fn)GetProcAddress(module, "mixerGetNumDevs");
    mixer_open_fn open = (mixer_open_fn)GetProcAddress(module, "mixerOpen");
    mixer_close_fn close = (mixer_close_fn)GetProcAddress(module, "mixerClose");
    mixer_line_fn line_info = (mixer_line_fn)GetProcAddress(module, "mixerGetLineInfoA");
    mixer_controls_fn controls = (mixer_controls_fn)GetProcAddress(module, "mixerGetLineControlsA");
    mixer_details_fn get = (mixer_details_fn)GetProcAddress(module, "mixerGetControlDetailsA");
    mixer_details_fn set = (mixer_details_fn)GetProcAddress(module, "mixerSetControlDetails");
    HMIXER mixer = 0;
    MIXERLINEA line;
    MIXERLINECONTROLSA line_controls;
    MIXERCONTROLA control;
    MIXERCONTROLDETAILS details;
    DWORD value;
    MMRESULT result;

    check(num != 0 && open != 0 && close != 0 && line_info != 0 && controls != 0 && get != 0 && set != 0,
          "mixer exports present", 0);
    if (failures != 0) {
        return;
    }
    check(num() >= 1, "mixerGetNumDevs >= 1", num());
    result = open(&mixer, 0, 0, 0, 0);
    check(result == 0 && mixer != 0, "mixerOpen(0)", result);

    zero(&line, sizeof(line));
    line.cbStruct = sizeof(line);
    line.dwComponentType = MIXERLINE_COMPONENTTYPE_SRC_COMPACTDISC;
    result = line_info((HMIXEROBJ)mixer, &line, MIXER_OBJECTF_HMIXER | MIXER_GETLINEINFOF_COMPONENTTYPE);
    check(result == 0, "CD line by component type", result);

    zero(&line_controls, sizeof(line_controls));
    zero(&control, sizeof(control));
    line_controls.cbStruct = sizeof(line_controls);
    line_controls.dwLineID = line.dwLineID;
    line_controls.dwControlType = MIXERCONTROL_CONTROLTYPE_VOLUME;
    line_controls.cControls = 1;
    line_controls.cbmxctrl = sizeof(control);
    line_controls.pamxctrl = &control;
    result = controls((HMIXEROBJ)mixer, &line_controls, MIXER_OBJECTF_HMIXER | MIXER_GETLINECONTROLSF_ONEBYTYPE);
    check(result == 0 && control.Bounds.dwMaximum != 0, "CD volume control", control.Bounds.dwMaximum);

    zero(&details, sizeof(details));
    details.cbStruct = sizeof(details);
    details.dwControlID = control.dwControlID;
    details.cChannels = 1;
    details.cbDetails = sizeof(value);
    details.paDetails = &value;
    value = 0;
    result = get((HMIXEROBJ)mixer, &details, MIXER_OBJECTF_HMIXER);
    check(result == 0 && value == control.Bounds.dwMaximum, "initial volume is maximum", value);

    value = control.Bounds.dwMaximum / 4;
    result = set((HMIXEROBJ)mixer, &details, MIXER_OBJECTF_HMIXER);
    value = 0;
    get((HMIXEROBJ)mixer, &details, MIXER_OBJECTF_HMIXER);
    check(result == 0 && value == control.Bounds.dwMaximum / 4, "volume set/get round trip", value);

    line.dwComponentType = MIXERLINE_COMPONENTTYPE_SRC_LINE;
    result = line_info((HMIXEROBJ)mixer, &line, MIXER_OBJECTF_HMIXER | MIXER_GETLINEINFOF_COMPONENTTYPE);
    check(result == MIXERR_INVALLINE, "unknown line rejected", result);

    value = control.Bounds.dwMaximum;
    set((HMIXEROBJ)mixer, &details, MIXER_OBJECTF_HMIXER);
    check(close(mixer) == 0, "mixerClose", 0);
}

static void test_mci(void) {
    MCI_OPEN_PARMSA open;
    MCI_SET_PARMS set;
    MCIERROR error;
    MCIDEVICEID device;
    DWORD tracks;
    DWORD length;
    DWORD mode;
    DWORD position;
    DWORD start_tick;
    WPARAM notify = 0;
    int got;

    zero(&open, sizeof(open));
    open.lpstrDeviceType = (LPCSTR)(DWORD_PTR)MCI_DEVTYPE_CD_AUDIO;
    error = mci(0, MCI_OPEN, MCI_OPEN_TYPE | MCI_OPEN_TYPE_ID | MCI_WAIT, (DWORD_PTR)&open);
    device = open.wDeviceID;
    check(error == 0 && device != 0, "open cdaudio by type id", error);

    zero(&set, sizeof(set));
    set.dwTimeFormat = MCI_FORMAT_TMSF;
    error = mci(device, MCI_SET, MCI_SET_TIME_FORMAT | MCI_WAIT, (DWORD_PTR)&set);
    check(error == 0, "set TMSF", error);
    check(status(device, MCI_STATUS_ITEM, MCI_STATUS_TIME_FORMAT, 0, &error) == MCI_FORMAT_TMSF,
          "status time format TMSF", 0);

    tracks = status(device, MCI_STATUS_ITEM | MCI_WAIT, MCI_STATUS_NUMBER_OF_TRACKS, 0, &error);
    check(error == 0 && tracks == 11, "number of tracks is 11", tracks);

    length = status(device, MCI_STATUS_ITEM | MCI_TRACK, MCI_STATUS_LENGTH, 2, &error);
    check(error == 0 && (length & 0xff) == 1 && ((length >> 8) & 0xff) == 32, "track 2 length 1:32", length);
    length = status(device, MCI_STATUS_ITEM | MCI_TRACK, MCI_STATUS_LENGTH, 11, &error);
    check(error == 0 && (length & 0xffff) != 0, "track 11 length", length);
    status(device, MCI_STATUS_ITEM | MCI_TRACK, MCI_STATUS_LENGTH, 12, &error);
    check(error == MCIERR_OUTOFRANGE, "track 12 out of range", error);

    mode = status(device, MCI_STATUS_ITEM, MCI_STATUS_MODE, 0, &error);
    check(mode == MCI_MODE_STOP, "mode stopped after open", mode);

    /* Track end -> MCI_NOTIFY_SUCCESSFUL.  Start 3 s before the end of track 2
     * and stop at "end of track 2" given as whole seconds like the game does. */
    drain_messages();
    start_tick = GetTickCount();
    error = play(device, 2 | (1 << 8) | (29 << 16), 2 | (1 << 8) | (32 << 16));
    check(error == 0, "play tail of track 2 with notify", error);
    Sleep(300);
    mode = status(device, MCI_STATUS_ITEM, MCI_STATUS_MODE, 0, &error);
    check(mode == MCI_MODE_PLAY, "mode playing", mode);
    position = status(device, MCI_STATUS_ITEM, MCI_STATUS_POSITION, 0, &error);
    check((position & 0xff) == 2 && ((position >> 8) & 0xff) == 1 && ((position >> 16) & 0xff) >= 29,
          "position TMSF inside track 2 at 1:29+", position);
    got = wait_notify(10000, &notify);
    check(got && notify == MCI_NOTIFY_SUCCESSFUL, "notify successful at range end", notify);
    check(GetTickCount() - start_tick >= 2500, "range played for about 3 s", GetTickCount() - start_tick);
    mode = status(device, MCI_STATUS_ITEM, MCI_STATUS_MODE, 0, &error);
    check(mode == MCI_MODE_STOP, "mode stopped after range end", mode);

    /* Game-style loop: replay the range from the notify handler. */
    error = play(device, 2 | (1 << 8) | (30 << 16), 2 | (1 << 8) | (32 << 16));
    got = wait_notify(10000, &notify);
    check(error == 0 && got && notify == MCI_NOTIFY_SUCCESSFUL, "replay after notify loops", notify);

    /* Cross-track range: last second of track 2 into the start of track 3. */
    error = play(device, 2 | (1 << 8) | (31 << 16), 3 | (0 << 8) | (2 << 16));
    Sleep(2000);
    position = status(device, MCI_STATUS_ITEM, MCI_STATUS_POSITION, 0, &error);
    check((position & 0xff) == 3, "range continues into track 3", position);
    got = wait_notify(10000, &notify);
    check(got && notify == MCI_NOTIFY_SUCCESSFUL, "cross-track range notifies", notify);

    /* Emulated pause (AN.exe flags 3): position, stop, play from position. */
    error = play(device, 4, 11 | (2 << 8) | (17 << 16));
    Sleep(2300);
    position = status(device, MCI_STATUS_ITEM, MCI_STATUS_POSITION, 0, &error);
    check((position & 0xff) == 4 && ((position >> 16) & 0xff) >= 1, "position advances in track 4", position);
    error = mci(device, MCI_STOP, 0, 0);
    got = wait_notify(2000, &notify);
    check(error == 0 && got && notify == MCI_NOTIFY_ABORTED, "stop aborts notify", notify);
    error = play(device, position, 11 | (2 << 8) | (17 << 16));
    Sleep(300);
    mode = status(device, MCI_STATUS_ITEM, MCI_STATUS_MODE, 0, &error);
    {
        DWORD resumed = status(device, MCI_STATUS_ITEM, MCI_STATUS_POSITION, 0, &error);
        check(error == 0 && mode == MCI_MODE_PLAY && (resumed & 0xff) == 4 &&
              ((resumed >> 16) & 0xff) >= ((position >> 16) & 0xff),
              "resume from saved TMSF position", resumed);
    }

    /* A new play supersedes the pending notification. */
    error = play(device, 5, 6);
    got = wait_notify(2000, &notify);
    check(error == 0 && got && notify == MCI_NOTIFY_SUPERSEDED, "new play supersedes notify", notify);

    /* Native pause/resume. */
    error = mci(device, MCI_PAUSE, 0, 0);
    mode = status(device, MCI_STATUS_ITEM, MCI_STATUS_MODE, 0, &error);
    check(mode == MCI_MODE_PAUSE, "mode paused", mode);
    position = status(device, MCI_STATUS_ITEM, MCI_STATUS_POSITION, 0, &error);
    Sleep(800);
    check(status(device, MCI_STATUS_ITEM, MCI_STATUS_POSITION, 0, &error) == position,
          "position frozen while paused", position);
    error = mci(device, MCI_RESUME, 0, 0);
    mode = status(device, MCI_STATUS_ITEM, MCI_STATUS_MODE, 0, &error);
    check(error == 0 && mode == MCI_MODE_PLAY, "resume", mode);

    /* The game's own music flow (CDAudio.ini MENU=2 FIRST=3 LAST=11). */
    {
        DWORD menu_length = status(device, MCI_STATUS_ITEM | MCI_TRACK, MCI_STATUS_LENGTH, 2, &error);
        DWORD last_length = status(device, MCI_STATUS_ITEM | MCI_TRACK, MCI_STATUS_LENGTH, 11, &error);
        DWORD menu_end = 2 | ((menu_length & 0xffff) << 8);
        DWORD game_end = 11 | ((last_length & 0xffff) << 8);
        DWORD saved;

        /* Main menu (FUN_00431670/FUN_00431530): Track02 only. */
        error = play(device, 2, menu_end);
        got = wait_notify(2000, &notify);
        check(error == 0 && got && notify == MCI_NOTIFY_SUPERSEDED, "menu music replaces previous play", notify);
        Sleep(1200);
        position = status(device, MCI_STATUS_ITEM, MCI_STATUS_POSITION, 0, &error);
        check((position & 0xff) == 2, "menu plays Track02", position);

        /* New game (FUN_00483da0): Track03 .. end of Track11. */
        error = play(device, 3, game_end);
        got = wait_notify(2000, &notify);
        check(error == 0 && got && notify == MCI_NOTIFY_SUPERSEDED, "game music replaces menu music", notify);
        Sleep(2300);
        saved = status(device, MCI_STATUS_ITEM, MCI_STATUS_POSITION, 0, &error);
        check((saved & 0xff) == 3 && ((saved >> 16) & 0xff) >= 1, "game plays Track03", saved);

        /* In-game menu (FUN_0042eb20) saves the position and plays Track02 ... */
        error = play(device, 2, menu_end);
        got = wait_notify(2000, &notify);
        check(got && notify == MCI_NOTIFY_SUPERSEDED, "game notify superseded by menu", notify);
        Sleep(500);
        position = status(device, MCI_STATUS_ITEM, MCI_STATUS_CURRENT_TRACK, 0, &error);
        check(error == 0 && position == 2, "in-game menu switches to Track02", position);

        /* ... and closing it (0x0042ee57) resumes Track03 at the saved spot. */
        error = play(device, saved & 0x00ffffff, game_end);
        got = wait_notify(2000, &notify);
        check(got && notify == MCI_NOTIFY_SUPERSEDED, "menu notify superseded by game", notify);
        Sleep(300);
        position = status(device, MCI_STATUS_ITEM, MCI_STATUS_POSITION, 0, &error);
        check(error == 0 && (position & 0xff) == 3 &&
              ((position >> 8) & 0xffff) >= ((saved >> 8) & 0xffff),
              "closing menu resumes Track03 at saved position", position);

        /* Savegame load (FUN_0040ce90) resumes the stored track. */
        error = play(device, 7, game_end);
        Sleep(300);
        position = status(device, MCI_STATUS_ITEM, MCI_STATUS_CURRENT_TRACK, 0, &error);
        check(error == 0 && position == 7, "savegame resumes stored track", position);
        got = wait_notify(2000, &notify);
        check(got && notify == MCI_NOTIFY_SUPERSEDED, "pending notify superseded", notify);
    }

    /* Data track 1 starts at the first audio track. */
    error = play(device, 1, 2 | (0 << 8) | (1 << 16));
    position = status(device, MCI_STATUS_ITEM, MCI_STATUS_CURRENT_TRACK, 0, &error);
    check(position == 2, "play from data track starts at track 2", position);
    got = wait_notify(2000, &notify);
    check(got && notify == MCI_NOTIFY_SUPERSEDED, "previous play superseded", notify);

    error = mci(device, MCI_SEEK, MCI_SEEK_TO_START, 0);
    check(error == 0, "seek to start", error);

    error = mci(device, MCI_CLOSE, 0, 0);
    check(error == 0, "close", error);
    got = wait_notify(2000, &notify);
    check(got && notify == MCI_NOTIFY_ABORTED, "close aborts pending notify", notify);
    mode = status(device, MCI_STATUS_ITEM, MCI_STATUS_MODE, 0, &error);
    check(mode == MCI_MODE_NOT_READY, "not ready after close", mode);
}

/* "volume" mode: the same 2.5 s passage of Track03 at full volume and then at
 * 25 %, separated by silence, for an external recorder
 * (tools/test_oggmm.sh --volume) to compare the levels. */
static void volume_probe(HMODULE module) {
    mixer_open_fn open = (mixer_open_fn)GetProcAddress(module, "mixerOpen");
    mixer_details_fn set = (mixer_details_fn)GetProcAddress(module, "mixerSetControlDetails");
    HMIXER mixer = 0;
    MIXERCONTROLDETAILS details;
    DWORD value;
    MCI_OPEN_PARMSA parameters;
    MCI_SET_PARMS set_format;

    zero(&parameters, sizeof(parameters));
    parameters.lpstrDeviceType = (LPCSTR)(DWORD_PTR)MCI_DEVTYPE_CD_AUDIO;
    mci(0, MCI_OPEN, MCI_OPEN_TYPE | MCI_OPEN_TYPE_ID, (DWORD_PTR)&parameters);
    zero(&set_format, sizeof(set_format));
    set_format.dwTimeFormat = MCI_FORMAT_TMSF;
    mci(parameters.wDeviceID, MCI_SET, MCI_SET_TIME_FORMAT, (DWORD_PTR)&set_format);
    open(&mixer, 0, 0, 0, 0);
    zero(&details, sizeof(details));
    details.cbStruct = sizeof(details);
    details.dwControlID = 1;
    details.cChannels = 1;
    details.cbDetails = sizeof(value);
    details.paDetails = &value;

    value = 0xffff;
    set((HMIXEROBJ)mixer, &details, MIXER_OBJECTF_HMIXER);
    play(parameters.wDeviceID, 3 | (0 << 8) | (20 << 16), 3 | (0 << 8) | (22 << 16));
    Sleep(3500);
    mci(parameters.wDeviceID, MCI_STOP, 0, 0);
    Sleep(1500);
    value = 0xffff / 4;
    set((HMIXEROBJ)mixer, &details, MIXER_OBJECTF_HMIXER);
    play(parameters.wDeviceID, 3 | (0 << 8) | (20 << 16), 3 | (0 << 8) | (22 << 16));
    Sleep(3500);
    mci(parameters.wDeviceID, MCI_CLOSE, 0, 0);
    out("volume probe done\r\n");
}

/* Entry point (no CRT): see -Wl,--entry in tools/test_oggmm.sh. */
DWORD WINAPI test_entry(void *unused) {
    HINSTANCE instance = GetModuleHandleA(0);
    HMODULE module;
    char line[64];
    (void)unused;

    char dll[32];
    window = CreateWindowExA(0, "STATIC", "oggmm test", 0, 0, 0, 10, 10, HWND_MESSAGE, 0, instance, 0);
    /* AN_TEST_DLL=winmm.dll: the winmm.dll build (tools/test_oggmm.sh --winmm). */
    if (GetEnvironmentVariableA("AN_TEST_DLL", dll, sizeof(dll)) == 0 || dll[0] == 0) {
        lstrcpyA(dll, "oggmm.dll");
    }
    module = LoadLibraryA(dll);
    check(module != 0 && window != 0, "load the proxy DLL and create window", GetLastError());
    if (module == 0) {
        return 1;
    }
    if (lstrcmpiA(dll, "winmm.dll") == 0) {
        typedef DWORD (WINAPI *time_fn)(void);
        typedef UINT (WINAPI *count_fn)(void);
        char path[MAX_PATH];
        time_fn get_time = (time_fn)GetProcAddress(module, "timeGetTime");
        count_fn wave_devices = (count_fn)GetProcAddress(module, "waveOutGetNumDevs");
        DWORD first;
        GetModuleFileNameA(module, path, sizeof(path));
        check(GetModuleHandleA("winmm.dll") == module, "winmm.dll is the proxy from the program folder", 0);
        check(get_time != 0 && wave_devices != 0, "forwarded exports present", 0);
        if (get_time != 0 && wave_devices != 0) {
            first = get_time();
            Sleep(50);
            check(get_time() - first >= 40, "timeGetTime forwarded to the system winmm.dll", get_time() - first);
            check(wave_devices() >= 1, "waveOutGetNumDevs forwarded", wave_devices());
        }
    }
    mci = (mci_fn)GetProcAddress(module, "mciSendCommandA");
    check(mci != 0, "mciSendCommandA exported", 0);
    if (mci != 0 && lstrlenA(GetCommandLineA()) > 0) {
        const char *command = GetCommandLineA();
        int index;
        for (index = 0; command[index] != 0; ++index) {
            if (lstrcmpA(command + index, "volume") == 0) {
                volume_probe(module);
                ExitProcess(0);
            }
        }
    }
    check(GetProcAddress(module, "timeGetTime") != 0, "timeGetTime forwarded", 0);
    test_mixer(module);
    if (mci != 0) {
        test_mci();
    }
    wsprintfA(line, "%d failure(s)\r\n", failures);
    out(line);
    ExitProcess((UINT)failures);
    return failures;
}
