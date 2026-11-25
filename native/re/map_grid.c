/*
 * Reimplemented AN.exe functions: map grid helpers.
 *
 * Each function here replaces one original function of AN.exe (GOG build,
 * SHA-256 d58e6b89...5e060).  The comment above each function names the
 * original address, its calling convention and the evidence it is based on.
 * This file contains only our own code; nothing is copied from the game.
 */
#include "an_types.h"

/*
 * 0x00435630  __thiscall, 2 stack arguments, ret 8, leaf, 35 bytes.
 *
 * Returns the address of the 8-byte cell (x, y) of a power-of-two map grid:
 *
 *     cells + (((y & mask) << shift) | (x & mask)) * 8
 *
 * Both coordinates wrap with the same mask, so the grid is square and
 * toroidal.  Called from 28 sites in the map/simulation code
 * (0x0044e4b0, 0x004709b0, 0x00472b20, 0x0047df70, 0x00484ba0, ...).
 *
 * The x86 SHL instruction uses only the low five bits of CL, so the shift
 * is masked with 31 to keep the result identical for every input (a plain
 * C shift by >= 32 would be undefined).  The multiply by 8 wraps modulo
 * 2^32 exactly like the original LEA.
 */
void *AN_THISCALL an_tile_address(const struct an_tile_grid *grid, int32_t x, int32_t y)
{
    uint32_t mask = grid->mask;
    uint32_t index = (((uint32_t)y & mask) << (grid->shift & 31u)) | ((uint32_t)x & mask);
    return (void *)(grid->cells + index * 8u);
}
