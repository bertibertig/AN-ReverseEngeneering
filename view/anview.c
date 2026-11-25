/*
 * anvid.dll - UI scale and closer map zoom for AN.exe (GOG build, with the
 * patches of tools/patch_resolution.py).
 *
 * The game zooms the map out by itself (mouse wheel, tile size 64..16 pixels,
 * 0x004afb54). This DLL continues beyond its closest step and scales the side
 * panel. The game keeps drawing at 1:1 into its back buffer, which has the
 * size of the display mode, but with a smaller map view and a shorter panel:
 *
 *   back buffer:  | map view (screen size / zoom) | unused | side panel 192 |
 *
 * The one Blt that shows the buffer (0x004886f0) is replaced by a version that
 * scales the map view and the panel separately, and the window procedure maps
 * the mouse back. Nothing is changed in the 800x600 mode and the menus.
 *
 * Mouse wheel over the map: zoom towards the cursor. Ctrl + wheel or Ctrl +
 * plus/minus: UI scale. Ctrl + Page Up/Down: zoom. Saved in
 * savegames\an-view.ini.
 */
#include <windows.h>
#include <stdint.h>

void (*__xi_a[])(void) = { 0 };
void (*__xi_z[])(void) = { 0 };
void (*__xc_a[])(void) = { 0 };
void (*__xc_z[])(void) = { 0 };
void (*__xt_a[])(void) = { 0 };
void (*__xt_z[])(void) = { 0 };

#define THISCALL __attribute__((thiscall))
#define I32(address) (*(volatile int32_t *)(uintptr_t)(address))
#define PTR(address) (*(void *volatile *)(uintptr_t)(address))
#define U8(address) (*(volatile uint8_t *)(uintptr_t)(address))

enum { PANEL = 192, PANEL_MIN_HEIGHT = 600, MAP_MIN_WIDTH = 640, MAP_MIN_HEIGHT = 480, CLOSEST_TILE = 0x400000 };

#define SAVED_WIDTH I32(0x004af3a4)
#define SAVED_HEIGHT I32(0x004af3a8)
#define MAP_OBJECT PTR(0x004b38ec)
#define MAP_RENDERER PTR(0x004b44d0)
#define SIDE_PANEL PTR(0x004b56a0)
#define TILE_SIZE I32(0x004afb54) /* 16.16, the game's own zoom */

static const int g_zoom_steps[] = { 100, 115, 130, 150, 175, 200, 250, 300 };
static const int g_ui_steps[] = { 100, 125, 150, 175, 200, 250, 300 };
#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

static char g_ini[MAX_PATH];
static int g_wanted_zoom = 100, g_wanted_ui = 100; /* percent, as saved */
static int g_active;                               /* scaled mode is on screen */
static int g_width, g_height;                      /* physical mode */
static int g_zoom, g_ui;                           /* percent, limited to the mode */
static int g_map_width, g_map_height;              /* logical size of the map view */
static int g_map_screen;                           /* physical width of the map view */
static int g_raw_x, g_raw_y;

static int imin(int a, int b) { return a < b ? a : b; }
static int imax(int a, int b) { return a > b ? a : b; }

/* ---------------------------------------------------------------- layout */

static int ui_limit(int width, int height) {
    int limit = imin(height * 100 / PANEL_MIN_HEIGHT, (width - 800) * 100 / PANEL + 100);
    int i, best = 100;
    for (i = 0; i < COUNT(g_ui_steps); ++i) {
        if (g_ui_steps[i] <= limit) {
            best = g_ui_steps[i];
        }
    }
    return best;
}

static int zoom_limit(int width, int height) {
    return imax(100, imin(width * 100 / MAP_MIN_WIDTH, height * 100 / MAP_MIN_HEIGHT));
}

/* Map view, panel and layout globals for the current mode and settings. */
static void compute_layout(int width, int height) {
    int panel_height;
    g_width = width;
    g_height = height;
    g_ui = imin(g_wanted_ui, ui_limit(width, height));
    g_map_screen = width - PANEL * g_ui / 100;
    g_zoom = imin(g_wanted_zoom, zoom_limit(g_map_screen, height));
    g_map_width = (g_map_screen * 100 + g_zoom - 1) / g_zoom;
    g_map_height = (height * 100 + g_zoom - 1) / g_zoom;
    panel_height = height * 100 / g_ui;

    /* Same values as 0x00486a30, with separate sizes for map and panel. */
    I32(0x004b38ac) = g_map_width;
    I32(0x004b38b4) = g_map_width;
    I32(0x004b3890) = g_map_width;
    I32(0x004b3894) = g_map_height;
    I32(0x004b3898) = g_map_height;
    I32(0x004b389c) = g_map_height;
    I32(0x004b3878) = panel_height;
    I32(0x004b3880) = panel_height;
    I32(0x004b3870) = panel_height - 335;
    I32(0x004b385c) = panel_height;
    I32(0x004b3860) = panel_height;
}

static int is_game_mode(int width, int height) {
    return width > 800 && width == SAVED_WIDTH && height == SAVED_HEIGHT;
}

static void to_logical(int *x, int *y) {
    if (*x >= g_map_screen) {
        *x = g_width - PANEL + imin((*x - g_map_screen) * 100 / g_ui, PANEL - 1);
        *y = *y * 100 / g_ui;
    } else {
        *x = imin(imax(*x, 0) * 100 / g_zoom, g_map_width - 1);
        *y = imin(imax(*y, 0) * 100 / g_zoom, g_map_height - 1);
    }
}

/* ------------------------------------------------------- scaled drawing */

typedef HRESULT(WINAPI *blt_fn)(void *, RECT *, void *, RECT *, DWORD, void *);
typedef HRESULT(WINAPI *lock_fn)(void *, RECT *, uint32_t *, DWORD, HANDLE);
typedef HRESULT(WINAPI *unlock_fn)(void *, void *);
typedef HRESULT(WINAPI *create_fn)(void *, uint32_t *, void **, void *);
typedef HRESULT(WINAPI *unary_fn)(void *);
typedef HRESULT(WINAPI *describe_fn)(void *, uint32_t *);
#define METHOD(object, offset, type) ((type)(*(void ***)(object))[(offset) / 4])

static void *g_frame; /* system memory surface of the physical size */
static void *g_frame_owner;

static uint32_t *g_rows[2]; /* horizontally scaled source rows, spread */
static int g_row_index[2];
static int *g_source_x;
static uint8_t *g_weight_x;
static int g_row_capacity;

static void release_frame(void) {
    if (g_frame != 0) {
        METHOD(g_frame, 8, unary_fn)(g_frame);
        g_frame = 0;
    }
}

static int ensure_frame(void *draw, void *back, int is_draw4) {
    uint32_t desc[31], format[31];
    int i;
    if (g_frame != 0 && g_frame_owner == draw) {
        return 1;
    }
    release_frame();
    for (i = 0; i < 31; ++i) {
        desc[i] = format[i] = 0;
    }
    desc[0] = format[0] = is_draw4 ? 124 : 108;
    if (FAILED(METHOD(back, 0x58, describe_fn)(back, format)) || format[21] != 16) {
        return 0;
    }
    desc[1] = 0x1007; /* pixel format, caps, height, width */
    desc[2] = (uint32_t)g_height;
    desc[3] = (uint32_t)g_width;
    for (i = 18; i < 26; ++i) {
        desc[i] = format[i]; /* same pixel format as the back buffer */
    }
    desc[26] = 0x840; /* off-screen plain, system memory */
    if (FAILED(METHOD(draw, 0x18, create_fn)(draw, desc, &g_frame, 0))) {
        g_frame = 0;
        return 0;
    }
    g_frame_owner = draw;
    return 1;
}

/* 16-bit pixel spread over 32 bits so that all channels scale at once. */
static uint32_t g_spread_mask;
static uint32_t spread(uint16_t pixel) { return (pixel | ((uint32_t)pixel << 16)) & g_spread_mask; }

/* Sample position of destination pixel i (centres aligned) with a weight of
 * 0..32. When enlarging, the blend is limited to about one screen pixel at
 * each source pixel border, which keeps text and edges sharp. */
static void sample(int i, int percent, int size, int *index, int *weight) {
    int step = (100 << 16) / percent;
    int position = i * step + step / 2 - 32768; /* 16.16 */
    int fraction, w;
    if (position < 0) {
        position = 0;
    }
    *index = position >> 16;
    fraction = position & 0xffff;
    if (*index >= size - 1) {
        *index = size - 1;
        *weight = 0;
        return;
    }
    fraction = imax(0, imin(65536, (fraction - 32768) * percent / 100 + 32768));
    w = (fraction + 1024) >> 11;
    *weight = imin(w, 32);
}

static int ensure_rows(int width) {
    if (width <= g_row_capacity) {
        return 1;
    }
    /* Allocated once for the widest mode; freed with the process. */
    width = imax(width, 4096);
    g_rows[0] = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)width * 4);
    g_rows[1] = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)width * 4);
    g_source_x = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)width * sizeof(int));
    g_weight_x = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)width);
    if (!g_rows[0] || !g_rows[1] || !g_source_x || !g_weight_x) {
        return 0;
    }
    g_row_capacity = width;
    return 1;
}

static void scale_row(uint32_t *to, const uint16_t *from, int width, int last) {
    uint32_t mask = g_spread_mask;
    int x;
    for (x = 0; x < width; ++x) {
        int index = g_source_x[x];
        uint32_t a = spread(from[index]);
        uint32_t b = spread(from[imin(index + 1, last)]);
        to[x] = (a + (((b - a) * g_weight_x[x]) >> 5)) & mask;
    }
}

static const uint32_t *cached_row(const uint8_t *source, int pitch, int y, int width, int last, int keep) {
    int slot;
    if (g_row_index[0] == y) {
        return g_rows[0];
    }
    if (g_row_index[1] == y) {
        return g_rows[1];
    }
    slot = g_row_index[0] == keep ? 1 : 0;
    scale_row(g_rows[slot], (const uint16_t *)(source + (intptr_t)y * pitch), width, last);
    g_row_index[slot] = y;
    return g_rows[slot];
}

static void scale_area(uint8_t *target, int target_pitch, int width, int height, const uint8_t *source,
                       int source_pitch, int source_width, int source_height, int percent) {
    uint32_t mask = g_spread_mask;
    int x, y;
    if (percent == 100) {
        int columns = imin(width, source_width);
        for (y = 0; y < imin(height, source_height); ++y) {
            const uint32_t *from = (const uint32_t *)(source + (intptr_t)y * source_pitch);
            uint32_t *to = (uint32_t *)(target + (intptr_t)y * target_pitch);
            for (x = 0; x < columns / 2; ++x) {
                to[x] = from[x];
            }
            if (columns & 1) {
                ((uint16_t *)to)[columns - 1] = ((const uint16_t *)from)[columns - 1];
            }
        }
        return;
    }
    if (!ensure_rows(width)) {
        return;
    }
    for (x = 0; x < width; ++x) {
        int weight;
        sample(x, percent, source_width, &g_source_x[x], &weight);
        g_weight_x[x] = (uint8_t)weight;
    }
    g_row_index[0] = g_row_index[1] = -1;
    for (y = 0; y < height; ++y) {
        uint16_t *to = (uint16_t *)(target + (intptr_t)y * target_pitch);
        const uint32_t *a, *b;
        int index;
        int weight;
        sample(y, percent, source_height, &index, &weight);
        a = cached_row(source, source_pitch, index, width, source_width - 1, index + 1);
        b = weight ? cached_row(source, source_pitch, index + 1, width, source_width - 1, index) : a;
        for (x = 0; x < width; ++x) {
            uint32_t p = (a[x] + (((b[x] - a[x]) * (uint32_t)weight) >> 5)) & mask;
            to[x] = (uint16_t)(p | (p >> 16));
        }
    }
}

static int compose(void *back, int desc_size) {
    uint32_t from[31], to[31];
    const uint8_t *source;
    uint8_t *target;
    int i, source_pitch, target_pitch;
    for (i = 0; i < 31; ++i) {
        from[i] = to[i] = 0;
    }
    from[0] = to[0] = (uint32_t)desc_size;
    if (FAILED(METHOD(back, 0x64, lock_fn)(back, 0, from, 0x11, 0))) { /* wait, read only */
        return 0;
    }
    if (FAILED(METHOD(g_frame, 0x64, lock_fn)(g_frame, 0, to, 0x1, 0))) {
        METHOD(back, 0x80, unlock_fn)(back, 0);
        return 0;
    }
    /* Green mask of the pixel format: 565 or 555. */
    g_spread_mask = from[23] == 0x3e0 ? 0x03e07c1fu : 0x07e0f81fu;
    source = (const uint8_t *)(uintptr_t)from[9];
    target = (uint8_t *)(uintptr_t)to[9];
    source_pitch = (int)from[4];
    target_pitch = (int)to[4];
    if ((int)from[3] >= g_width && (int)from[2] >= g_height) {
        scale_area(target, target_pitch, g_map_screen, g_height, source, source_pitch, g_map_width,
                   g_map_height, g_zoom);
        scale_area(target + g_map_screen * 2, target_pitch, g_width - g_map_screen, g_height,
                   source + (g_width - PANEL) * 2, source_pitch, PANEL, g_height * 100 / g_ui, g_ui);
    }
    METHOD(g_frame, 0x80, unlock_fn)(g_frame, 0);
    METHOD(back, 0x80, unlock_fn)(back, 0);
    return 1;
}

typedef void(THISCALL *present_fn)(uint8_t *);
static present_fn g_original_present;

static void THISCALL hook_present(uint8_t *screen) {
    int is_draw4 = *(void **)(screen + 0x58) != 0;
    void *draw = *(void **)(screen + (is_draw4 ? 0x50 : 0x4c));
    void *primary = *(void **)(screen + (is_draw4 ? 0x58 : 0x64));
    void *back = *(void **)(screen + (is_draw4 ? 0x5c : 0x68));
    RECT rect;
    if (!g_active || draw == 0 || primary == 0 || back == 0) {
        g_original_present(screen);
        return;
    }
    if (METHOD(primary, 0x60, unary_fn)(primary) == (HRESULT)0x887601c2) { /* surface lost */
        METHOD(primary, 0x6c, unary_fn)(primary);
        METHOD(back, 0x6c, unary_fn)(back);
    }
    if (!ensure_frame(draw, back, is_draw4)) {
        return;
    }
    if (METHOD(g_frame, 0x60, unary_fn)(g_frame) == (HRESULT)0x887601c2) {
        METHOD(g_frame, 0x6c, unary_fn)(g_frame);
    }
    if (!compose(back, is_draw4 ? 124 : 108)) {
        return;
    }
    GetClientRect(*(HWND *)(screen + 0xc), &rect);
    MapWindowPoints(*(HWND *)(screen + 0xc), 0, (POINT *)&rect, 2);
    METHOD(primary, 0x14, blt_fn)(primary, &rect, g_frame, 0, 0x1000000, 0); /* wait */
}

/* --------------------------------------------------------- display setup */

/* 0x00488280: create the surfaces for a mode. */
typedef char(THISCALL *surfaces_fn)(void *, int, int, int, HWND, int);
static surfaces_fn g_original_surfaces;

static char THISCALL hook_surfaces(void *screen, int width, int height, int depth, HWND window, int flag) {
    release_frame();
    g_active = is_game_mode(width, height);
    if (g_active) {
        compute_layout(width, height);
    }
    return g_original_surfaces(screen, width, height, depth, window, flag);
}

/* 0x00486a30: set the layout globals (and the mode, if flag is set). */
typedef char(__cdecl *init_mode_fn)(int, int, int, int);
static init_mode_fn g_original_init_mode;

static char __cdecl hook_init_mode(int width, int height, int depth, int flag) {
    char result = g_original_init_mode(width, height, depth, flag);
    if (is_game_mode(width, height)) {
        compute_layout(width, height);
    }
    return result;
}

/* ------------------------------------------------------- changing the view */

typedef void(THISCALL *state_fn)(void *, int);
typedef void *(THISCALL *new_map_fn)(void *, int, int);
typedef void(THISCALL *load_art_fn)(void *, const char *);
typedef void(THISCALL *method_fn)(void *);
typedef void(THISCALL *set_rect_fn)(void *, int, int, int, int);

static void save_settings(void) {
    char text[16];
    wsprintfA(text, "%d", g_wanted_zoom);
    WritePrivateProfileStringA("View", "Zoom", text, g_ini);
    wsprintfA(text, "%d", g_wanted_ui);
    WritePrivateProfileStringA("View", "UIScale", text, g_ini);
}

static int can_change(void) {
    /* Not while the game menu is open, a button is held or no map is shown. */
    return g_active && MAP_OBJECT != 0 && MAP_RENDERER != 0 && SIDE_PANEL != 0 && U8(0x004b393e) == 0 &&
           U8(0x004b56e0) == 0 && U8(0x004b56e1) == 0;
}

/* Recreate the map view with the new size, as the game does when its menu is
 * closed (0x00429979), so that the world point under (x, y) stays there. The
 * map view is positioned by the tile in its centre; a step of one tile along
 * x and y moves the picture by (-32, 22) and (32, 22) pixels. */
static void change_view(int x, int y) {
    int32_t *map = MAP_OBJECT;
    int old_ui = g_ui, offset_x, offset_y, tile_x, tile_y;
    int tile_width = imax(TILE_SIZE >> 16, 1), tile_height = imax(tile_width * 44 / 64, 1);
    void *memory;
    x = imax(0, imin(x, g_map_screen - 1));
    offset_x = x * 100 / g_zoom - g_map_width / 2;
    offset_y = y * 100 / g_zoom - g_map_height / 2;
    compute_layout(g_width, g_height);
    x = imin(x, g_map_screen - 1);
    offset_x -= x * 100 / g_zoom - g_map_width / 2;
    offset_y -= y * 100 / g_zoom - g_map_height / 2;
    tile_x = offset_y / tile_height - offset_x / tile_width;
    tile_y = offset_y / tile_height + offset_x / tile_width;
    tile_x += map[9];
    tile_y += map[10];
    METHOD(map, 0xc, method_fn)(map);
    ((state_fn)0x0043b050)(MAP_RENDERER, 0);
    if (old_ui != g_ui) {
        void *panel = SIDE_PANEL;
        ((set_rect_fn)0x0048b520)(panel, g_width - PANEL, I32(0x004b3884), PANEL, I32(0x004b3878));
        ((load_art_fn)0x00416060)(panel, I32(0x004b3878) > 600 ? "INTERFACE1024" : "INTERFACE800");
    }
    memory = ((void *(__cdecl *)(unsigned int))0x00493031)(0x2c);
    MAP_OBJECT = memory ? ((new_map_fn)0x00443520)(memory, tile_x, tile_y) : 0;
    save_settings();
}

static int step(const int *steps, int count, int value, int direction, int limit) {
    int i;
    if (direction > 0) {
        for (i = 0; i < count; ++i) {
            if (steps[i] > value) {
                return imin(steps[i], limit);
            }
        }
    } else {
        for (i = count - 1; i >= 0; --i) {
            if (steps[i] < value) {
                return steps[i];
            }
        }
    }
    return value;
}

static void change_zoom(int direction, int x, int y) {
    if (TILE_SIZE < CLOSEST_TILE && direction > 0) {
        return;
    }
    int value = step(g_zoom_steps, COUNT(g_zoom_steps), g_zoom, direction, zoom_limit(g_map_screen, g_height));
    if (value != g_zoom) {
        g_wanted_zoom = value;
        change_view(x, y);
    }
}

static void change_ui(int direction) {
    int value = step(g_ui_steps, COUNT(g_ui_steps), g_ui, direction, ui_limit(g_width, g_height));
    if (value != g_ui) {
        g_wanted_ui = value;
        change_view(g_map_screen / 2, g_height / 2);
    }
}

/* ------------------------------------------------------------------ input */

typedef LRESULT(WINAPI *window_fn)(HWND, UINT, WPARAM, LPARAM);
static window_fn g_original_window;

static LRESULT WINAPI hook_window(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (g_active && message >= WM_MOUSEFIRST && message <= 0x20a) {
        int x = (int16_t)LOWORD(lparam), y = (int16_t)HIWORD(lparam);
        g_raw_x = x;
        g_raw_y = y;
        if (message == 0x20a) { /* WM_MOUSEWHEEL */
            int direction = (int16_t)HIWORD(wparam) > 0 ? 1 : -1;
            int control = (wparam & MK_CONTROL) != 0;
            /* The game's own zoom takes over below 100 percent. */
            int ours = control || (direction > 0 ? TILE_SIZE >= CLOSEST_TILE : g_zoom > 100);
            if (control || (x < g_map_screen && ours)) {
                if (can_change()) {
                    if (control) {
                        change_ui(direction);
                    } else {
                        change_zoom(direction, x, y);
                    }
                }
                return 0;
            }
        }
        to_logical(&x, &y);
        lparam = MAKELPARAM(x, y);
    } else if (g_active && message == WM_KEYDOWN && (GetKeyState(VK_CONTROL) & 0x8000) != 0) {
        int zoom = wparam == VK_PRIOR ? 1 : wparam == VK_NEXT ? -1 : 0;
        int ui = wparam == VK_ADD || wparam == 0xbb ? 1 : wparam == VK_SUBTRACT || wparam == 0xbd ? -1 : 0;
        if (zoom || ui) {
            if (can_change()) {
                if (zoom) {
                    change_zoom(zoom, g_map_screen / 2, g_height / 2);
                } else {
                    change_ui(ui);
                }
            }
            return 0;
        }
    }
    return g_original_window(window, message, wparam, lparam);
}

/* 0x004867e0: mouse moved. Finds the tile under the cursor (logical
 * coordinates) and sets the edge scrolling speed, which has to look at the
 * screen edges instead. */
typedef void(__cdecl *mouse_moved_fn)(int, int);
static mouse_moved_fn g_original_mouse_moved;

static int edge_speed(int position, int size, int current, int speed) {
    if (position < 2) {
        speed = -speed;
    } else if (position < size - 2) {
        return 0;
    }
    /* Keep a faster speed in the same direction, as the game does. */
    return speed < 0 ? imin(current, speed) : imax(current, speed);
}

static void __cdecl hook_mouse_moved(int x, int y) {
    int speed_x = I32(0x004b44e8), speed_y = I32(0x004b44ec);
    g_original_mouse_moved(x, y);
    if (!g_active) {
        return;
    }
    speed_x = edge_speed(g_raw_x, g_width, speed_x, I32(0x004afc08));
    speed_y = edge_speed(g_raw_y, g_height, speed_y, I32(0x004afc0c));
    if (U8(0x004b393e) != 0 || (U8(0x004af87c) == 0 && g_raw_x > g_map_screen && g_raw_x < g_width - 10 &&
                                g_raw_y >= g_height - 2)) {
        speed_x = speed_y = 0;
    }
    I32(0x004b44e8) = speed_x;
    I32(0x004b44ec) = speed_y;
}

/* ------------------------------------------------------------ installation */

struct hook {
    uint32_t address;
    int size; /* whole instructions, position independent */
    uint8_t original[10];
    void *replacement;
    void **trampoline;
};

static struct hook g_hooks[] = {
    { 0x004886f0, 6, { 0x81, 0xec, 0x84, 0, 0, 0 }, (void *)hook_present, (void **)&g_original_present },
    { 0x00488280, 10, { 0x8b, 0x44, 0x24, 0x10, 0x81, 0xec, 0x94, 0x03, 0, 0 }, (void *)hook_surfaces,
      (void **)&g_original_surfaces },
    { 0x00486a30, 5, { 0x8a, 0x44, 0x24, 0x10, 0x53 }, (void *)hook_init_mode, (void **)&g_original_init_mode },
    { 0x0048a6a0, 6, { 0x55, 0x8b, 0xec, 0x83, 0xec, 0x08 }, (void *)hook_window, (void **)&g_original_window },
    { 0x004867e0, 7, { 0x83, 0xec, 0x0c, 0x8b, 0x44, 0x24, 0x10 }, (void *)hook_mouse_moved,
      (void **)&g_original_mouse_moved },
};

static int same(uint32_t address, const uint8_t *bytes, int size) {
    const uint8_t *site = (const uint8_t *)(uintptr_t)address;
    int i;
    for (i = 0; i < size; ++i) {
        if (site[i] != bytes[i]) {
            return 0;
        }
    }
    return 1;
}

static void put_address(uint8_t *to, uint32_t value) {
    int i;
    for (i = 0; i < 4; ++i) {
        to[i] = (uint8_t)(value >> (8 * i));
    }
}

/* All or nothing: an unexpected executable stays untouched. */
static void install(void) {
    uint8_t *code;
    DWORD old;
    int i, k;
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)GetModuleHandleA(0);
    const IMAGE_NT_HEADERS32 *nt = (const IMAGE_NT_HEADERS32 *)((const uint8_t *)dos + dos->e_lfanew);
    if ((uintptr_t)dos != 0x00400000 || nt->FileHeader.TimeDateStamp != 0x39a25c47) {
        return;
    }
    for (i = 0; i < COUNT(g_hooks); ++i) {
        if (!same(g_hooks[i].address, g_hooks[i].original, g_hooks[i].size)) {
            return;
        }
    }
    code = VirtualAlloc(0, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (code == 0 ||
        !VirtualProtect((void *)0x00486000, 0x6000, PAGE_EXECUTE_READWRITE, &old)) {
        return;
    }
    for (i = 0; i < COUNT(g_hooks); ++i) {
        uint8_t *site = (uint8_t *)(uintptr_t)g_hooks[i].address;
        if (g_hooks[i].trampoline != 0) {
            *g_hooks[i].trampoline = code;
            for (k = 0; k < g_hooks[i].size; ++k) {
                code[k] = site[k];
            }
            code += g_hooks[i].size;
            code[0] = 0xe9;
            put_address(code + 1, (uint32_t)(uintptr_t)(site + g_hooks[i].size) - (uint32_t)(uintptr_t)(code + 5));
            code += 5;
        }
        site[0] = 0xe9;
        put_address(site + 1, (uint32_t)(uintptr_t)g_hooks[i].replacement - (uint32_t)(uintptr_t)(site + 5));
    }
    VirtualProtect((void *)0x00486000, 0x6000, old, &old);
    FlushInstructionCache(GetCurrentProcess(), 0, 0);
}

static void load_settings(void) {
    DWORD length = GetModuleFileNameA(0, g_ini, sizeof(g_ini));
    int cut = 0;
    char *p;
    if (length == 0 || length >= sizeof(g_ini) - 32) {
        g_ini[0] = 0;
        return;
    }
    /* <game>\Bin\AN.exe -> <game>\savegames\an-view.ini */
    for (p = g_ini + length; p > g_ini && cut < 2; --p) {
        if (p[-1] == '\\' && ++cut == 2) {
            lstrcpyA(p, "savegames\\an-view.ini");
            break;
        }
    }
    g_wanted_zoom = imax(100, imin(300, GetPrivateProfileIntA("View", "Zoom", 100, g_ini)));
    g_wanted_ui = imax(100, imin(300, GetPrivateProfileIntA("View", "UIScale", 100, g_ini)));
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(instance);
        load_settings();
        install();
    }
    return TRUE;
}
