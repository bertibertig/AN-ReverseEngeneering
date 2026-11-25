/*
 * anhook.dll - incremental reimplementation host for AN.exe (GOG build).
 *
 * The patched executable (tools/patch_native.py) imports anhook.dll instead
 * of comdlg32.dll; the only comdlg32 import, PrintDlgA, is forwarded to the
 * system DLL.  When the DLL is attached, before any code of AN.exe runs, it
 * replaces original functions with our C reimplementations by writing a
 * 5-byte JMP rel32 at their entry.  Every site is checked byte for byte
 * first; on any mismatch that hook is skipped and the original code runs.
 *
 * Environment:
 *   AN_HOOK_DISABLE=1  install nothing (A/B comparison with the same EXE)
 *   AN_HOOK_VERIFY=1   also run a private copy of the original function on
 *                      every call and count results that differ
 *   AN_HOOK_ALL=1      also install hooks that are not on by default (the
 *                      map grid helper: verified offline by
 *                      tools/test_anhook.sh, not yet in a running match)
 *
 * AN-hook.log is written beside the DLL: installed hooks, the first calls,
 * call counts at powers of ten, distinct grid geometries and mismatches.
 *
 * See notes/native-port.md for the plan this belongs to.
 */
#include <windows.h>
#include <stdint.h>

#include "re/an_types.h"

void (*__xi_a[])(void) = { 0 };
void (*__xi_z[])(void) = { 0 };
void (*__xc_a[])(void) = { 0 };
void (*__xc_z[])(void) = { 0 };
void (*__xt_a[])(void) = { 0 };
void (*__xt_z[])(void) = { 0 };

static HINSTANCE g_module;
static char g_log_path[MAX_PATH];
static int g_verify;

/* ------------------------------------------------------------------ log */

static void log_line(const char *text) {
    HANDLE file;
    DWORD written;
    if (g_log_path[0] == 0) {
        return;
    }
    file = CreateFileA(g_log_path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, 0,
                       OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    if (file == INVALID_HANDLE_VALUE) {
        return;
    }
    WriteFile(file, text, lstrlenA(text), &written, 0);
    WriteFile(file, "\r\n", 2, &written, 0);
    CloseHandle(file);
}

static void init_log_path(void) {
    DWORD length = GetModuleFileNameA(g_module, g_log_path, sizeof(g_log_path));
    char *slash = 0;
    char *p;
    if (length == 0 || length >= sizeof(g_log_path) - 16) {
        g_log_path[0] = 0;
        return;
    }
    for (p = g_log_path; *p; ++p) {
        if (*p == '\\' || *p == '/') {
            slash = p;
        }
    }
    lstrcpyA(slash ? slash + 1 : g_log_path, "AN-hook.log");
}

static int env_flag(const char *name) {
    char value[8];
    DWORD length = GetEnvironmentVariableA(name, value, sizeof(value));
    return length > 0 && length < sizeof(value) && value[0] == '1';
}

/* ---------------------------------------------------------- hook wrappers */

typedef void *(AN_THISCALL *tile_address_fn)(const struct an_tile_grid *, int32_t, int32_t);

static tile_address_fn g_original_tile_address; /* private copy, verify mode only */
static volatile LONG g_tile_calls;
static volatile LONG g_tile_mismatches;
static volatile LONG g_geometry_lock;
static uint32_t g_geometries[8][2];
static int g_geometry_count;

static int is_power_of_ten(LONG n) {
    while (n >= 10 && n % 10 == 0) {
        n /= 10;
    }
    return n == 1;
}

static void note_geometry(const struct an_tile_grid *grid) {
    char line[160];
    int i;
    if (g_geometry_count >= 8 || InterlockedExchange(&g_geometry_lock, 1) != 0) {
        return;
    }
    for (i = 0; i < g_geometry_count; ++i) {
        if (g_geometries[i][0] == grid->mask && g_geometries[i][1] == grid->shift) {
            break;
        }
    }
    if (i == g_geometry_count && g_geometry_count < 8) {
        g_geometries[g_geometry_count][0] = grid->mask;
        g_geometries[g_geometry_count][1] = grid->shift;
        ++g_geometry_count;
        wsprintfA(line, "tile_address: grid %08lx mask 0x%lx shift %lu (%lu x %lu cells) cells 0x%08lx",
                  (unsigned long)(uintptr_t)grid, (unsigned long)grid->mask,
                  (unsigned long)grid->shift, (unsigned long)grid->mask + 1,
                  (unsigned long)grid->mask + 1, (unsigned long)grid->cells);
        log_line(line);
    }
    InterlockedExchange(&g_geometry_lock, 0);
}

static void *AN_THISCALL hook_tile_address(const struct an_tile_grid *grid, int32_t x, int32_t y) {
    void *result = an_tile_address(grid, x, y);
    LONG calls = InterlockedIncrement(&g_tile_calls);
    if (g_original_tile_address != 0) {
        void *expected = g_original_tile_address(grid, x, y);
        if (expected != result) {
            LONG bad = InterlockedIncrement(&g_tile_mismatches);
            if (bad <= 16) {
                char line[160];
                wsprintfA(line, "tile_address MISMATCH x=%ld y=%ld ours=%08lx original=%08lx",
                          (long)x, (long)y, (unsigned long)(uintptr_t)result,
                          (unsigned long)(uintptr_t)expected);
                log_line(line);
            }
        }
    }
    if (calls <= 4 || is_power_of_ten(calls)) {
        char line[160];
        note_geometry(grid);
        wsprintfA(line, "tile_address call %ld: x=%ld y=%ld -> %08lx (mismatches %ld)", (long)calls,
                  (long)x, (long)y, (unsigned long)(uintptr_t)result, (long)g_tile_mismatches);
        log_line(line);
    }
    return result;
}

typedef void (AN_THISCALL *ui_set_rect_fn)(struct an_ui_element *, int32_t, int32_t, int32_t, int32_t);

static ui_set_rect_fn g_original_ui_set_rect; /* private copy, verify mode only */
static volatile LONG g_rect_calls;
static volatile LONG g_rect_mismatches;

static void AN_THISCALL hook_ui_set_rect_xywh(struct an_ui_element *element, int32_t x, int32_t y,
                                              int32_t width, int32_t height) {
    LONG calls;
    an_ui_set_rect_xywh(element, x, y, width, height);
    calls = InterlockedIncrement(&g_rect_calls);
    if (g_original_ui_set_rect != 0) {
        /* The original writes only +0x18..+0x27 and reads nothing from the
         * element, so run it on a scratch element and compare. */
        struct an_ui_element scratch;
        g_original_ui_set_rect(&scratch, x, y, width, height);
        if (scratch.left != element->left || scratch.top != element->top ||
            scratch.right != element->right || scratch.bottom != element->bottom) {
            LONG bad = InterlockedIncrement(&g_rect_mismatches);
            if (bad <= 16) {
                char line[200];
                wsprintfA(line, "ui_set_rect MISMATCH (%ld,%ld,%ld,%ld): ours %ld,%ld,%ld,%ld original %ld,%ld,%ld,%ld",
                          (long)x, (long)y, (long)width, (long)height, (long)element->left,
                          (long)element->top, (long)element->right, (long)element->bottom,
                          (long)scratch.left, (long)scratch.top, (long)scratch.right,
                          (long)scratch.bottom);
                log_line(line);
            }
        }
    }
    if (calls <= 8 || is_power_of_ten(calls)) {
        char line[200];
        wsprintfA(line, "ui_set_rect call %ld: element %08lx x=%ld y=%ld w=%ld h=%ld -> %ld,%ld,%ld,%ld (mismatches %ld)",
                  (long)calls, (unsigned long)(uintptr_t)element, (long)x, (long)y, (long)width,
                  (long)height, (long)element->left, (long)element->top, (long)element->right,
                  (long)element->bottom, (long)g_rect_mismatches);
        log_line(line);
    }
}

/* -------------------------------------------------------------- hook table */

struct hook {
    const char *name;
    uint32_t address;            /* entry of the original function in AN.exe */
    const uint8_t *expected;     /* original bytes that must be present */
    uint32_t expected_size;
    int position_independent;    /* expected bytes form the whole function and
                                    contain no relative branches: they can be
                                    copied and run elsewhere (verify mode) */
    void *replacement;
    void **original_copy;
    int on_by_default;           /* otherwise only with AN_HOOK_ALL=1 */
};

static const uint8_t k_tile_address_bytes[35] = {
    0x8b, 0xd1,                   /* mov  edx, ecx            */
    0x56,                         /* push esi                 */
    0x8b, 0x4c, 0x24, 0x0c,       /* mov  ecx, [esp+0xc]  (y) */
    0x8b, 0x42, 0x0d,             /* mov  eax, [edx+0xd]      */
    0x8b, 0xf0,                   /* mov  esi, eax            */
    0x23, 0xf1,                   /* and  esi, ecx            */
    0x8b, 0x4a, 0x11,             /* mov  ecx, [edx+0x11]     */
    0xd3, 0xe6,                   /* shl  esi, cl             */
    0x23, 0x44, 0x24, 0x08,       /* and  eax, [esp+0x8]  (x) */
    0x0b, 0xf0,                   /* or   esi, eax            */
    0x8b, 0x42, 0x09,             /* mov  eax, [edx+0x9]      */
    0x8d, 0x04, 0xf0,             /* lea  eax, [eax+esi*8]    */
    0x5e,                         /* pop  esi                 */
    0xc2, 0x08, 0x00,             /* ret  8                   */
};

static const uint8_t k_ui_set_rect_bytes[37] = {
    0x8b, 0x44, 0x24, 0x04,       /* mov  eax, [esp+0x4]  (x)      */
    0x8b, 0x54, 0x24, 0x08,       /* mov  edx, [esp+0x8]  (y)      */
    0x56,                         /* push esi                      */
    0x8b, 0x74, 0x24, 0x10,       /* mov  esi, [esp+0x10] (width)  */
    0x89, 0x41, 0x18,             /* mov  [ecx+0x18], eax          */
    0x03, 0xc6,                   /* add  eax, esi                 */
    0x89, 0x41, 0x20,             /* mov  [ecx+0x20], eax          */
    0x8b, 0x44, 0x24, 0x14,       /* mov  eax, [esp+0x14] (height) */
    0x89, 0x51, 0x1c,             /* mov  [ecx+0x1c], edx          */
    0x03, 0xd0,                   /* add  edx, eax                 */
    0x89, 0x51, 0x24,             /* mov  [ecx+0x24], edx          */
    0x5e,                         /* pop  esi                      */
    0xc2, 0x10, 0x00,             /* ret  0x10                     */
};

static struct hook g_hooks[] = {
    { "ui_set_rect_xywh", 0x0048b520, k_ui_set_rect_bytes, sizeof(k_ui_set_rect_bytes), 1,
      (void *)hook_ui_set_rect_xywh, (void **)&g_original_ui_set_rect, 1 },
    { "tile_address", 0x00435630, k_tile_address_bytes, sizeof(k_tile_address_bytes), 1,
      (void *)hook_tile_address, (void **)&g_original_tile_address, 0 },
};

static int bytes_equal(const uint8_t *a, const uint8_t *b, uint32_t size) {
    while (size-- != 0) {
        if (*a++ != *b++) {
            return 0;
        }
    }
    return 1;
}

static void copy_bytes(uint8_t *to, const uint8_t *from, uint32_t size) {
    while (size-- != 0) {
        *to++ = *from++;
    }
}

static int install_hook(struct hook *hook) {
    uint8_t *site = (uint8_t *)(uintptr_t)hook->address;
    uint8_t jump[5];
    DWORD old_protect;
    int32_t rel;
    char line[200];

    if (IsBadReadPtr(site, hook->expected_size) ||
        !bytes_equal(site, hook->expected, hook->expected_size)) {
        wsprintfA(line, "skip %s at %08lx: original bytes differ (other AN.exe build?)", hook->name,
                  (unsigned long)hook->address);
        log_line(line);
        return 0;
    }
    if (g_verify && hook->position_independent && hook->original_copy != 0) {
        uint8_t *copy = VirtualAlloc(0, hook->expected_size, MEM_COMMIT | MEM_RESERVE,
                                     PAGE_EXECUTE_READWRITE);
        if (copy != 0) {
            copy_bytes(copy, site, hook->expected_size);
            FlushInstructionCache(GetCurrentProcess(), copy, hook->expected_size);
            *hook->original_copy = copy;
        }
    }
    rel = (int32_t)((uintptr_t)hook->replacement - ((uintptr_t)site + 5));
    jump[0] = 0xe9;
    copy_bytes(jump + 1, (const uint8_t *)&rel, 4);
    if (!VirtualProtect(site, 5, PAGE_EXECUTE_READWRITE, &old_protect)) {
        wsprintfA(line, "skip %s: VirtualProtect failed (%lu)", hook->name,
                  (unsigned long)GetLastError());
        log_line(line);
        return 0;
    }
    copy_bytes(site, jump, 5);
    VirtualProtect(site, 5, old_protect, &old_protect);
    FlushInstructionCache(GetCurrentProcess(), site, 5);
    wsprintfA(line, "hooked %s at %08lx -> %08lx%s", hook->name, (unsigned long)hook->address,
              (unsigned long)(uintptr_t)hook->replacement,
              *hook->original_copy ? " (verify against original copy)" : "");
    log_line(line);
    return 1;
}

static void install_hooks(void) {
    char line[200];
    char exe[MAX_PATH];
    unsigned int i, wanted = 0, installed = 0;
    int all = env_flag("AN_HOOK_ALL");
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)GetModuleHandleA(0);
    const IMAGE_NT_HEADERS32 *nt = (const IMAGE_NT_HEADERS32 *)((const uint8_t *)dos + dos->e_lfanew);

    if (!GetModuleFileNameA(0, exe, sizeof(exe))) {
        exe[0] = 0;
    }
    wsprintfA(line, "anhook attach: exe %s base %08lx timestamp %08lx verify %d", exe,
              (unsigned long)(uintptr_t)dos, (unsigned long)nt->FileHeader.TimeDateStamp, g_verify);
    log_line(line);
    if ((uintptr_t)dos != 0x00400000 || nt->FileHeader.TimeDateStamp != 0x39a25c47) {
        log_line("not the expected AN.exe (base 00400000, timestamp 39a25c47); no hooks installed");
        return;
    }
    if (env_flag("AN_HOOK_DISABLE")) {
        log_line("AN_HOOK_DISABLE=1: no hooks installed");
        return;
    }
    for (i = 0; i < sizeof(g_hooks) / sizeof(g_hooks[0]); ++i) {
        if (!g_hooks[i].on_by_default && !all) {
            continue;
        }
        ++wanted;
        installed += (unsigned int)install_hook(&g_hooks[i]);
    }
    wsprintfA(line, "%u of %u hooks installed%s", installed, wanted,
              all ? " (AN_HOOK_ALL)" : "");
    log_line(line);
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = instance;
        DisableThreadLibraryCalls(instance);
        init_log_path();
        g_verify = env_flag("AN_HOOK_VERIFY");
        install_hooks();
    } else if (reason == DLL_PROCESS_DETACH) {
        char line[160];
        wsprintfA(line, "anhook detach: ui_set_rect calls %ld mismatches %ld, tile_address calls %ld mismatches %ld",
                  (long)g_rect_calls, (long)g_rect_mismatches, (long)g_tile_calls,
                  (long)g_tile_mismatches);
        log_line(line);
    }
    return TRUE;
}
