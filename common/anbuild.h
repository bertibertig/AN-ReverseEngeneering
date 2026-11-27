/*
 * The supported executables: the GOG AN.exe, the Gold Edition's dvge.exe 3.03
 * (DvGeUpd303.exe) and the dvge.exe of the Gold Edition's Flexbox release
 * (March 2001). The sources use the GOG addresses; AT() gives the address in
 * the running program.
 */
#ifndef ANBUILD_H
#define ANBUILD_H

#include <windows.h>
#include <stdint.h>

enum { BUILD_UNKNOWN, BUILD_GOG, BUILD_GOLD, BUILD_FLEXBOX };

static int g_build;

static void an_detect_build(void) {
    const uint8_t *base = (const uint8_t *)GetModuleHandleA(0);
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)base;
    const IMAGE_NT_HEADERS32 *nt = (const IMAGE_NT_HEADERS32 *)(base + dos->e_lfanew);
    g_build = BUILD_UNKNOWN;
    if ((uintptr_t)base == 0x00400000) {
        if (nt->FileHeader.TimeDateStamp == 0x39a25c47) {
            g_build = BUILD_GOG;
        } else if (nt->FileHeader.TimeDateStamp == 0x388ee965) {
            g_build = BUILD_GOLD;
        } else if (nt->FileHeader.TimeDateStamp == 0x3aae5706) {
            g_build = BUILD_FLEXBOX;
        }
    }
}

static const uint32_t g_gold_addresses[][2] = {
#include "addresses.h"
};

static const uint32_t g_flexbox_addresses[][2] = {
#include "addresses_flexbox.h"
};

/* The tables are sorted. */
static int an_search(const uint32_t (*table)[2], int count, uint32_t address, uint32_t *result) {
    int low = 0, high = count - 1;
    while (low <= high) {
        int middle = (low + high) / 2;
        if (table[middle][0] == address) {
            *result = table[middle][1];
            return 1;
        }
        if (table[middle][0] < address) {
            low = middle + 1;
        } else {
            high = middle - 1;
        }
    }
    return 0;
}

/* The address in the running program; 0 if the table has none. */
static int an_lookup(uint32_t address, uint32_t *result) {
    if (g_build == BUILD_GOLD) {
        return an_search(g_gold_addresses, (int)(sizeof(g_gold_addresses) / sizeof(g_gold_addresses[0])), address,
                         result);
    }
    if (g_build == BUILD_FLEXBOX) {
        return an_search(g_flexbox_addresses, (int)(sizeof(g_flexbox_addresses) / sizeof(g_flexbox_addresses[0])),
                         address, result);
    }
    *result = address;
    return 1;
}

/* An address that is missing is a bug of this DLL. */
static uintptr_t an_at(uint32_t address) {
    uint32_t result;
    if (an_lookup(address, &result)) {
        return result;
    }
    OutputDebugStringA("no address for this build");
    return 0;
}

#define AT(address) an_at(address)

#endif
