/*
 * Equivalence test: reimplemented functions against the original machine
 * code of the user's own AN.exe.
 *
 *     test_equivalence.exe path\to\AN.exe
 *
 * For every reimplemented function whose original body is position
 * independent, the original bytes are read from the given AN.exe (after
 * checking them against the bytes the hook DLL expects), copied into
 * executable memory and run side by side with the C version on edge cases
 * and pseudo-random inputs.  The exit code is the number of failed checks.
 * Run through tools/test_anhook.sh.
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

static int failures;

static void out(const char *text) {
    DWORD written;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), text, lstrlenA(text), &written, 0);
}

static void check(int condition, const char *name, unsigned long value) {
    char line[256];
    wsprintfA(line, "%s %s (%lu)\r\n", condition ? "PASS" : "FAIL", name, value);
    out(line);
    if (!condition) {
        ++failures;
    }
}

static uint32_t g_rng = 0x2545f491u;
static uint32_t next_random(void) {
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 17;
    g_rng ^= g_rng << 5;
    return g_rng;
}

/* Copy `size` bytes at file offset `offset` of AN.exe into executable memory. */
static void *load_original(const char *exe, DWORD offset, DWORD size, const uint8_t *expected) {
    HANDLE file = CreateFileA(exe, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    uint8_t *code;
    DWORD got = 0, i;
    if (file == INVALID_HANDLE_VALUE) {
        return 0;
    }
    code = VirtualAlloc(0, size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (code == 0 || SetFilePointer(file, (LONG)offset, 0, FILE_BEGIN) != offset ||
        !ReadFile(file, code, size, &got, 0) || got != size) {
        CloseHandle(file);
        return 0;
    }
    CloseHandle(file);
    for (i = 0; i < size; ++i) {
        if (code[i] != expected[i]) {
            return 0;
        }
    }
    FlushInstructionCache(GetCurrentProcess(), code, size);
    return code;
}

typedef void *(AN_THISCALL *tile_address_fn)(const struct an_tile_grid *, int32_t, int32_t);

/* Same bytes as in anhook.c; AN.exe maps .text 1:1 (file offset = VA - 0x400000). */
static const uint8_t k_tile_address_bytes[35] = {
    0x8b, 0xd1, 0x56, 0x8b, 0x4c, 0x24, 0x0c, 0x8b, 0x42, 0x0d, 0x8b, 0xf0,
    0x23, 0xf1, 0x8b, 0x4a, 0x11, 0xd3, 0xe6, 0x23, 0x44, 0x24, 0x08, 0x0b,
    0xf0, 0x8b, 0x42, 0x09, 0x8d, 0x04, 0xf0, 0x5e, 0xc2, 0x08, 0x00,
};

static void test_tile_address(const char *exe) {
    tile_address_fn original = (tile_address_fn)load_original(
        exe, 0x00435630 - 0x00400000, sizeof(k_tile_address_bytes), k_tile_address_bytes);
    struct an_tile_grid grid;
    unsigned long same = 0, total = 0;
    int i, shift;
    char line[200];

    check(original != 0, "tile_address: original bytes found at 0x00435630", 0);
    if (original == 0) {
        return;
    }
    for (i = 0; i < 9; ++i) {
        grid.unknown_00[i] = (uint8_t)i;
    }
    /* Realistic geometries: square power-of-two grids, every coordinate edge. */
    for (shift = 0; shift <= 12; ++shift) {
        static const int32_t edges[] = { 0, 1, -1, 2, -2, 63, 64, 255, 256, 4095, 4096,
                                         0x7fffffff, (int32_t)0x80000000 };
        unsigned int a, b;
        grid.cells = 0x01230000u + (uint32_t)shift * 0x40;
        grid.mask = (1u << shift) - 1u;
        grid.shift = (uint32_t)shift;
        for (a = 0; a < sizeof(edges) / sizeof(edges[0]); ++a) {
            for (b = 0; b < sizeof(edges) / sizeof(edges[0]); ++b) {
                ++total;
                same += original(&grid, edges[a], edges[b]) == an_tile_address(&grid, edges[a], edges[b]);
            }
        }
    }
    /* Arbitrary field values, including shifts >= 32 and wrapping pointers. */
    for (i = 0; i < 2000000; ++i) {
        int32_t x = (int32_t)next_random(), y = (int32_t)next_random();
        grid.cells = next_random();
        grid.mask = (i & 1) ? next_random() : ((1u << (next_random() & 15)) - 1u);
        grid.shift = (i & 2) ? next_random() : (next_random() & 15);
        ++total;
        same += original(&grid, x, y) == an_tile_address(&grid, x, y);
    }
    wsprintfA(line, "tile_address: %lu of %lu inputs identical", same, total);
    check(same == total, line, total - same);
}

typedef void (AN_THISCALL *ui_set_rect_fn)(struct an_ui_element *, int32_t, int32_t, int32_t, int32_t);

static const uint8_t k_ui_set_rect_bytes[37] = {
    0x8b, 0x44, 0x24, 0x04, 0x8b, 0x54, 0x24, 0x08, 0x56, 0x8b, 0x74, 0x24, 0x10,
    0x89, 0x41, 0x18, 0x03, 0xc6, 0x89, 0x41, 0x20, 0x8b, 0x44, 0x24, 0x14, 0x89,
    0x51, 0x1c, 0x03, 0xd0, 0x89, 0x51, 0x24, 0x5e, 0xc2, 0x10, 0x00,
};

static int same_bytes(const void *a, const void *b, unsigned int size) {
    const uint8_t *x = a, *y = b;
    while (size-- != 0) {
        if (*x++ != *y++) {
            return 0;
        }
    }
    return 1;
}

/* Compares the whole element (not only the rectangle), so a stray write
 * anywhere in it is detected as well. */
static void test_ui_set_rect(const char *exe) {
    ui_set_rect_fn original = (ui_set_rect_fn)load_original(
        exe, 0x0048b520 - 0x00400000, sizeof(k_ui_set_rect_bytes), k_ui_set_rect_bytes);
    static const int32_t edges[] = { 0, 1, -1, 240, 600, 800, 1080, 1920, 0x7fffffff,
                                     (int32_t)0x80000000 };
    struct an_ui_element ours, theirs;
    unsigned long same = 0, total = 0;
    unsigned int i, a, b;
    char line[200];

    check(original != 0, "ui_set_rect: original bytes found at 0x0048b520", 0);
    if (original == 0) {
        return;
    }
    for (i = 0; i < 1000000; ++i) {
        int32_t v[4];
        unsigned int k;
        uint8_t *o = (uint8_t *)&ours, *t = (uint8_t *)&theirs;
        for (k = 0; k < sizeof(ours); ++k) {
            o[k] = t[k] = (uint8_t)next_random();
        }
        for (k = 0; k < 4; ++k) {
            v[k] = (i < 10000) ? edges[next_random() % (sizeof(edges) / sizeof(edges[0]))]
                               : (int32_t)next_random();
        }
        original(&theirs, v[0], v[1], v[2], v[3]);
        an_ui_set_rect_xywh(&ours, v[0], v[1], v[2], v[3]);
        ++total;
        same += same_bytes(&ours, &theirs, sizeof(ours));
    }
    for (a = 0; a < sizeof(edges) / sizeof(edges[0]); ++a) {
        for (b = 0; b < sizeof(edges) / sizeof(edges[0]); ++b) {
            original(&theirs, edges[a], edges[b], edges[b], edges[a]);
            an_ui_set_rect_xywh(&ours, edges[a], edges[b], edges[b], edges[a]);
            ++total;
            same += same_bytes(&ours, &theirs, sizeof(ours));
        }
    }
    wsprintfA(line, "ui_set_rect: %lu of %lu inputs identical (whole element compared)", same, total);
    check(same == total, line, total - same);
}

static int parse_args(char *exe, int capacity) {
    const char *cmd = GetCommandLineA();
    int n = 0;
    if (*cmd == '"') {
        ++cmd;
        while (*cmd && *cmd != '"') ++cmd;
        if (*cmd) ++cmd;
    } else {
        while (*cmd && *cmd != ' ') ++cmd;
    }
    while (*cmd == ' ') ++cmd;
    if (*cmd == '"') {
        ++cmd;
        while (*cmd && *cmd != '"' && n < capacity - 1) exe[n++] = *cmd++;
    } else {
        while (*cmd && n < capacity - 1) exe[n++] = *cmd++;
    }
    exe[n] = 0;
    return n;
}

DWORD WINAPI test_entry(void *unused) {
    char exe[MAX_PATH];
    char line[64];
    (void)unused;
    if (parse_args(exe, sizeof(exe)) == 0) {
        out("usage: test_equivalence.exe path\\to\\AN.exe\r\n");
        ExitProcess(100);
    }
    test_ui_set_rect(exe);
    test_tile_address(exe);
    wsprintfA(line, "%d failure(s)\r\n", failures);
    out(line);
    ExitProcess((UINT)failures);
    return 0;
}
