/*
 * Fingerprints of the original functions that anhook.dll replaces.
 *
 * The repository must not contain code from the game, so a hook site is
 * identified by the length of the original function and the FNV-1a 64-bit
 * hash of its bytes in the user's own AN.exe (GOG build, SHA-256
 * d58e6b89...5e060), not by the bytes themselves.
 */
#ifndef AN_FINGERPRINT_H
#define AN_FINGERPRINT_H

#include <stdint.h>

#define AN_FP_UI_SET_RECT_SIZE 37u
#define AN_FP_UI_SET_RECT_HASH 0x049ca56d28bb6f27ull
#define AN_FP_TILE_ADDRESS_SIZE 35u
#define AN_FP_TILE_ADDRESS_HASH 0x0ccbc5fb4c254f61ull

static inline uint64_t an_fnv1a64(const uint8_t *bytes, uint32_t size)
{
    uint64_t hash = 0xcbf29ce484222325ull;
    while (size-- != 0) {
        hash = (hash ^ *bytes++) * 0x100000001b3ull;
    }
    return hash;
}

#endif
