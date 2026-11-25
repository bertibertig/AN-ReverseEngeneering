/*
 * Structures and conventions shared by the reimplemented AN.exe functions.
 *
 * Layouts are reconstructed from the original machine code; offsets are
 * checked with static asserts so a wrong field order fails at compile time.
 */
#ifndef AN_TYPES_H
#define AN_TYPES_H

#include <stdint.h>

/* MSVC 6 member functions: `this` in ECX, arguments on the stack, callee
 * pops.  clang supports the same convention for i686-windows. */
#define AN_THISCALL __attribute__((thiscall))

/* Map grid object used by 0x00435630.  Only the fields the code reads are
 * named; the object is byte-packed (the pointer sits at offset 9). */
#pragma pack(push, 1)
struct an_tile_grid {
    uint8_t unknown_00[9];
    uintptr_t cells; /* +0x09: first 8-byte cell */
    uint32_t mask;   /* +0x0d: width - 1 (power of two) */
    uint32_t shift;  /* +0x11: log2(width) */
};
#pragma pack(pop)

_Static_assert(__builtin_offsetof(struct an_tile_grid, cells) == 0x09, "cells offset");
_Static_assert(__builtin_offsetof(struct an_tile_grid, mask) == 0x0d, "mask offset");
_Static_assert(__builtin_offsetof(struct an_tile_grid, shift) == 0x11, "shift offset");

void *AN_THISCALL an_tile_address(const struct an_tile_grid *grid, int32_t x, int32_t y);

/* UI element (window, container, widget) with its screen rectangle at
 * +0x18, as read by 0x0048b4e0 and written by 0x0048b500 / 0x0048b520. */
struct an_ui_element {
    uint8_t unknown_00[0x18];
    int32_t left;   /* +0x18 */
    int32_t top;    /* +0x1c */
    int32_t right;  /* +0x20 */
    int32_t bottom; /* +0x24 */
};

_Static_assert(__builtin_offsetof(struct an_ui_element, left) == 0x18, "left offset");
_Static_assert(__builtin_offsetof(struct an_ui_element, bottom) == 0x24, "bottom offset");

void AN_THISCALL an_ui_set_rect_xywh(struct an_ui_element *element, int32_t x, int32_t y,
                                     int32_t width, int32_t height);

#endif
