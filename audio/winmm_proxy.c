/*
 * winmm_proxy.c - the rest of the WinMM API for the winmm.dll build of oggmm.
 *
 * Built together with oggmm.c (-DOGGMM_AS_WINMM) into a DLL named winmm.dll
 * that sits next to an executable which must stay unchanged (the Gold CD's
 * DVGE.EXE).  Windows loads it from the program folder (winmm is no
 * KnownDLL); Wine and Proton need WINEDLLOVERRIDES=winmm=n,b.  Every module of
 * the process that imports winmm.dll (ddraw, msvfw32, dsound, ...) then binds
 * to this DLL, so it exports the whole API: oggmm.c implements the MCI
 * cdaudio device and the CD mixer line, and each other export is a jump
 * through a pointer into the system winmm.dll, loaded by its full path.
 *
 * audio/winmm_exports.h and audio/winmm.def come from
 * tools/make_winmm_proxy.py.
 */
#include <windows.h>

void *winmm_system_module;

/* An export the system winmm.dll does not have (none on Wine or current
 * Windows): fail instead of jumping to address 0. */
static DWORD WINAPI missing_export(void) {
    return 1; /* MMSYSERR_ERROR */
}

/* fwd_NAME: jmp *fwd_ptr_NAME.  The i686 C symbols carry a leading underscore. */
#define FORWARD(name)                                                                   \
    __attribute__((used)) void *fwd_ptr_##name;                                         \
    __asm__(".text\n.globl _fwd_" #name "\n_fwd_" #name ":\n\tjmp *_fwd_ptr_" #name "\n");
#include "winmm_exports.h"
#undef FORWARD

static void append(char *text, unsigned int capacity, const char *tail) {
    unsigned int length = 0;
    while (text[length] != 0) {
        length++;
    }
    while (*tail != 0 && length + 1 < capacity) {
        text[length++] = *tail++;
    }
    text[length] = 0;
}

/* Called from DllMain (DLL_PROCESS_ATTACH) before anything else.  In a 32-bit
 * process on 64-bit Windows the system directory is redirected to SysWOW64. */
int winmm_proxy_attach(HINSTANCE self) {
    char path[MAX_PATH];
    UINT length = GetSystemDirectoryA(path, MAX_PATH - 16);
    HMODULE system = 0;

    if (length != 0 && length < MAX_PATH - 16) {
        append(path, sizeof(path), "\\winmm.dll");
        system = LoadLibraryA(path);
    }
    if (system == (HMODULE)self) {
        system = 0;
    }
    winmm_system_module = system;
#define FORWARD(name)                                                                   \
    fwd_ptr_##name = system ? (void *)GetProcAddress(system, #name) : 0;                \
    if (fwd_ptr_##name == 0) {                                                          \
        fwd_ptr_##name = (void *)missing_export;                                        \
    }
#include "winmm_exports.h"
#undef FORWARD
    return system != 0;
}
