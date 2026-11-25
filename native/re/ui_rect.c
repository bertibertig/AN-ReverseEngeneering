/*
 * Reimplemented AN.exe functions: UI rectangles.
 * Only our own code; see map_grid.c for the conventions.
 */
#include "an_types.h"

/*
 * 0x0048b520  __thiscall, 4 stack arguments, ret 0x10, leaf, 37 bytes.
 *
 * Sets the screen rectangle of a UI element from position and size:
 * left = x, top = y, right = x + width, bottom = y + height.  Reads nothing
 * from the element and writes only +0x18..+0x27.  Callers include
 * initialize_graphics_resolution (0x00486a30), the main/in-game menu
 * (0x0042eb20), the intro/video screen (0x00486bb0) and
 * apply_game_display_mode (0x00483da0), so it runs during every start.
 *
 * The additions wrap modulo 2^32 like the original ADD instructions, so
 * they are done in unsigned arithmetic (signed overflow is undefined in C).
 */
void AN_THISCALL an_ui_set_rect_xywh(struct an_ui_element *element, int32_t x, int32_t y,
                                     int32_t width, int32_t height)
{
    element->left = x;
    element->right = (int32_t)((uint32_t)x + (uint32_t)width);
    element->top = y;
    element->bottom = (int32_t)((uint32_t)y + (uint32_t)height);
}
