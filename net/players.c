/*
 * Up to six players, every race up to twice (GOG AN.exe only).
 *
 * The game identifies a player, the race and the category of the object types
 * by one number from 0 to 2. The tables for types and graphics have room for
 * eight categories, of which 3 to 5 are unused. This file turns these into a
 * second set of Amazons, Pimmons and Sajikis: slot s plays race s % 3. Types
 * and graphics of slots 3 to 5 are copies of slots 0 to 2, arrays with three
 * entries get six, and places that need the race take slot % 3.
 *
 * All patches are checked first and applied together or not at all. In single
 * player the three-player behaviour and the savegame format stay.
 */

enum { RACES = 3, SLOTS = 6, RECORD = 0x3c, PLAYER_DATA = 0x154, WORLD_DATA = 0xf18, TYPE_DATA = 0x18c };

#define PTR(address) (*(uint8_t **)(address))
/* The first value for the GOG AN.exe, the second for the Flexbox dvge.exe */
/* An address of the Flexbox dvge.exe itself (not mapped from GOG) */
#define FLEXBOX_ADDRESS(address) ((uintptr_t)(address))
#define FLEX(gog, flexbox) (g_build == BUILD_FLEXBOX ? (flexbox) : (gog))
#define GAME32(address) (*(int32_t *)(address))

/* Keys of places that only the Flexbox dvge.exe has (g_flexbox_code) */
enum { FLEXBOX_ONLY = 0xf0000000 };

static uint32_t g_race_of[8] = { 0, 1, 2, 0, 1, 2, 6, 7 };
static void *g_slot_objects[8];      /* replaces 0x4b50c8 */
static const char *g_slot_pictures[SLOTS]; /* replaces 0x4af4b8 */
/* Names for the three places that show them; "player (race)" in multiplayer */
static const char *g_slot_names[SLOTS], *g_slot_relations[SLOTS], *g_slot_cities[SLOTS];
static char g_slot_text[SLOTS][96];
static uint32_t g_zero;
static struct { uint32_t unused, head, size; } g_cities[SLOTS];
static uint8_t *g_cities_base;       /* g_cities as seen from the city panel */
static int g_players_patched;
static uint8_t *g_code, *g_code_end;

static void *game_new(uint32_t size) { return ((void *(__cdecl *)(uint32_t))AT(0x00493031))(size); }
static void game_delete(void *p) { ((void(__cdecl *)(void *))AT(0x00490680))(p); }
static const char *game_text(int offset) { return *(const char **)(PTR(PTR(AT(0x004b3908)) + 4) + offset); }
static uint8_t *session(void) { return PTR(AT(0x004b3b1c)); }
static uint8_t *session_record(int slot) { return session() + 0x98 + slot * RECORD; }
static int record_free(int slot) { return GAME32(session_record(slot)) == 0; }

/* ---------------------------------------------------------------- patching */

static int hex_digit(char c) { return c <= '9' ? c - '0' : c - 'a' + 10; }

/* The patterns are written for the GOG AN.exe. In the Gold Edition's
 * executables the addresses in them (absolute, and the targets of call/jmp
 * rel32) become theirs through the address table, and the nation object is
 * 0x34 bytes bigger: its fields from 0x25c on move by that much. */
enum { NATION_FIELDS = 0x25c, NATION_END = 0x280 };
static uint32_t g_nation_shift;

static uint32_t port_value(uint32_t value) {
    uint32_t result;
    if (value >= 0x00401000 && value < 0x00540000 && an_lookup(value, &result)) {
        return result;
    }
    return value;
}

/* A field of the nation object (GOG offset). */
static int nation(int offset) { return offset >= NATION_FIELDS ? offset + (int)g_nation_shift : offset; }

static void port_bytes(uint8_t *bytes, const uint8_t *literal, int n, uintptr_t from, uintptr_t at) {
    int i;
    for (i = 0; g_build != BUILD_GOG && i + 4 <= n; ++i) {
        uint32_t v, result;
        if (!(literal[i] && literal[i + 1] && literal[i + 2] && literal[i + 3])) {
            continue;
        }
        copy(&v, bytes + i, 4);
        if (from && i > 0 && literal[i - 1] && (bytes[i - 1] == 0xe8 || bytes[i - 1] == 0xe9) &&
            an_lookup((uint32_t)(from + i + 4 + v), &result) && result) {
            v = result - (uint32_t)(at + i + 4);
        } else if (v >= 0x00401000 && v < 0x00540000 && an_lookup(v, &result) && result) {
            v = result;
        } else if (v - NATION_FIELDS <= NATION_END - NATION_FIELDS) {
            v += g_nation_shift;
        } else if (0u - v - NATION_FIELDS <= NATION_END - NATION_FIELDS) {
            v -= g_nation_shift;
        } else {
            continue;
        }
        copy(bytes + i, &v, 4);
        i += 3;
    }
}

/* Hex digits; '*' is the next argument as 32 bits, '@' the same relative to
 * the byte after it. Written at "at"; "from" is the GOG address of the
 * pattern (0: not in the game). The literal bytes are ported to the running
 * build unless "native" (written for it). Returns the length. */
static int assemble_ported(uint8_t *out, uintptr_t at, uintptr_t from, const char *hex, const uintptr_t *values,
                           int native) {
    uint8_t literal[128];
    int n = 0;
    while (*hex && n < 124) {
        if (*hex == ' ') {
            ++hex;
        } else if (*hex == '*' || *hex == '@') {
            uint32_t v = port_value((uint32_t)*values++);
            if (*hex == '@') {
                v -= (uint32_t)(at + n + 4);
            }
            copy(out + n, &v, 4);
            zero(literal + n, 4);
            n += 4;
            ++hex;
        } else {
            literal[n] = 1;
            out[n++] = (uint8_t)(hex_digit(hex[0]) * 16 + hex_digit(hex[1]));
            hex += 2;
        }
    }
    if (!native) {
        port_bytes(out, literal, n, from, at);
    }
    return n;
}

static int assemble(uint8_t *out, uintptr_t at, const char *hex, const uintptr_t *values) {
    return assemble_ported(out, at, 0, hex, values, 0);
}

/* Places where the Flexbox dvge.exe has other code than the GOG AN.exe: its
 * address and patterns (in its own terms). No "is": the patch's own, as it is.
 * No "was": nothing to do in that build. */
struct other_code {
    uint32_t gog, address;
    const char *was, *is;
};
static const struct other_code *g_other_code;
static int g_other_count;

static const struct other_code *other_code(uint32_t gog) {
    int i;
    for (i = 0; i < g_other_count; ++i) {
        if (g_other_code[i].gog == gog) {
            return &g_other_code[i];
        }
    }
    return 0;
}

/* The address of a place in the running program (0: unknown). */
static uintptr_t place(uint32_t gog) {
    const struct other_code *other = other_code(gog);
    uint32_t result;
    if (other) {
        return other->address;
    }
    return an_lookup(gog, &result) ? result : 0;
}

static void *stub(const char *hex, uintptr_t a, uintptr_t b, uintptr_t c) {
    uintptr_t values[3] = { a, b, c };
    void *result = g_code_end;
    g_code_end += assemble(g_code_end, (uintptr_t)g_code_end, hex, values);
    return result;
}

struct patch {
    uint32_t address;
    const char *was, *is; /* a shorter "is" is filled with nops */
    uintptr_t values[2];
};

static int apply_patch(const struct patch *p, int write) {
    uint8_t was[128], is[128];
    const struct other_code *other = other_code(p->address);
    uint8_t *at = (uint8_t *)place(p->address);
    const char *was_hex = other ? other->was : p->was, *is_hex = other && other->is ? other->is : p->is;
    uintptr_t from = other ? 0 : p->address;
    int length, n, i;
    DWORD old;
    if (other && !other->was) {
        return 1; /* not needed in this build */
    }
    if (!at) {
        return 0;
    }
    length = assemble_ported(was, (uintptr_t)at, from, was_hex, 0, other != 0);
    if (!write) {
        return equal(at, was, length);
    }
    n = assemble_ported(is, (uintptr_t)at, from, is_hex, p->values, other != 0);
    for (i = n; i < length; ++i) {
        is[i] = 0x90;
    }
    if (!VirtualProtect(at, (SIZE_T)length, PAGE_EXECUTE_READWRITE, &old)) {
        return 0;
    }
    copy(at, is, length);
    VirtualProtect(at, (SIZE_T)length, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, (SIZE_T)length);
    return n <= length;
}

/* Jump to "hook"; the result calls the original. The prologue has no relative
 * addresses. */
static void *detour_stub(uint32_t address, const char *prologue) {
    void *result = g_code_end;
    const struct other_code *other = other_code(address);
    uintptr_t back;
    int n = assemble_ported(g_code_end, 0, 0, other ? other->was : prologue, 0, other != 0);
    g_code_end += n;
    back = place(address) + (uint32_t)n;
    g_code_end += assemble(g_code_end, (uintptr_t)g_code_end, "e9@", &back);
    return result;
}

/* ------------------------------------------------------------ list helpers */

static void push_back(uint8_t *list, const void *value, int size) { /* {-, head, size} */
    uint32_t **head = *(uint32_t ***)(list + 4);
    uint32_t **node = game_new(8 + (uint32_t)size);
    node[0] = (uint32_t *)head;
    node[1] = head[1];
    copy(node + 2, value, size);
    *(uint32_t ***)head[1] = node;
    head[1] = (uint32_t *)node;
    ++*(int32_t *)(list + 8);
}

/* --------------------------------------------------- types, graphics, maps */

/* 0x40e770 loads the object types at every start of a game. */
static void __fastcall load_types(uint8_t *db, int unused, const char *path) {
    int slot, id, kind;
    ((void(__thiscall *)(void *, const char *))AT(0x0040e770))(db, path);
    if (!session()) {
        return;
    }
    for (slot = RACES; slot < SLOTS; ++slot) {
        int base = (int)g_race_of[slot], count = GAME32(AT(0x004b377c));
        uint8_t **from = *(uint8_t ***)(db + base * 0x10 + 4);
        uint8_t **to = *(uint8_t ***)(db + slot * 0x10 + 4);
        for (id = 0; id < count; ++id) {
            if (from[id] && !to[id]) {
                to[id] = game_new(TYPE_DATA);
                copy(to[id], from[id], TYPE_DATA);
                *(int32_t *)(to[id] + 0xa0) = slot;
            }
        }
        for (kind = 0; kind < 2; ++kind) {
            uint8_t *source = db + (kind ? 0x80 : 0xe0) + base * 0xc;
            uint8_t *target = db + (kind ? 0x80 : 0xe0) + slot * 0xc;
            uint32_t **head = *(uint32_t ***)(source + 4), **node;
            for (node = (uint32_t **)head[0]; node != head; node = (uint32_t **)node[0]) {
                uint8_t *clone = to[((uint32_t *)node[2])[0xa8 / 4]];
                push_back(target, &clone, 4);
            }
        }
    }
}

/* Slots 3 to 5 show the graphics of slots 0 to 2. The table has graphics of
 * its own there (pictures of the menus) that are only used through their file
 * names; they come back before the table is freed. A category has 0x3e
 * graphics (GOG; 0x44 in the Flexbox dvge.exe, room for eight there too). */
enum { MOST_GRAPHICS = RACES * 0x44 };
static uint32_t g_own_graphics[MOST_GRAPHICS], *g_shared_table;

static void __cdecl load_graphics(void) {
    int i, shared = RACES * FLEX(0x3e, 0x44);
    ((void(__cdecl *)(void))AT(0x00486050))();
    g_shared_table = session() ? *(uint32_t **)AT(0x004b3914) : 0;
    for (i = 0; g_shared_table && i < shared; ++i) {
        g_own_graphics[i] = g_shared_table[shared + i];
        g_shared_table[shared + i] = g_shared_table[i];
    }
}

static void __fastcall free_graphics(uint32_t *table) {
    int i, shared = RACES * FLEX(0x3e, 0x44);
    for (i = 0; table == g_shared_table && i < shared; ++i) {
        table[shared + i] = g_own_graphics[i];
    }
    g_shared_table = 0;
    ((void(__fastcall *)(void *))AT(0x0043ca00))(table);
}

/* 0x411000 reads a file of world records, which now have room for six players
 * (the allocation is patched). */
static void *__fastcall load_worlds(uint8_t *list, int unused, const char *path) {
    uint8_t **record, **end;
    ((void *(__thiscall *)(void *, const char *))AT(0x00411000))(list, path);
    end = *(uint8_t ***)(list + 8);
    for (record = *(uint8_t ***)(list + 4); record && record < end; ++record) {
        if (*record) {
            copy(*record + 0xb1c + RACES * PLAYER_DATA, *record + 0xb1c, RACES * PLAYER_DATA);
        }
    }
    return list;
}

static void *__cdecl new_world(uint32_t size) { return game_new(size + RACES * PLAYER_DATA); }

/* The Flexbox dvge.exe has a second way to find start positions on add-on
 * maps (0x49131c, world +0xa50 > 0): it collects candidates {x, y, z} in the
 * list 0x4c0a68 and takes the first three (0x4918b9). Those lie in the three
 * biggest land regions (or far enough apart on one); the ones after them are
 * random places in the biggest region, without a distance between them. For
 * more players the collecting goes on until there is one per player
 * (0x491c4b, 0x491f54), and this decides what is taken: the first three, then
 * each time the candidate farthest from the ones taken (the world wraps).
 * Too few candidates, or none far enough: give up (0x491f5f, the game's own
 * way out) and the game makes another map. Called from the stub with the
 * registers of pushad; frame[0] is edi, frame[8] the return address. */
static void *g_draw_stub;

static uint32_t wrapped(int32_t a, int32_t b, int32_t edge) {
    int32_t d = a - b;
    if (d < 0) {
        d = -d;
    }
    if (edge > 0) {
        d %= edge;
        if (edge - d < d) {
            d = edge - d;
        }
    }
    return (uint32_t)d;
}

static void __cdecl draw_positions(uint32_t *frame) {
    enum { MOST = 256 };
    int32_t *place_of[MOST];
    int players = GAME32(AT(0x004af878)), count = 0, taken, i, j;
    int32_t edge = GAME32(PTR(FLEXBOX_ADDRESS(0x004c0c6c)) + 0x1a);
    uint32_t enough = (uint32_t)(edge / 10) * (uint32_t)(edge / 10);
    uint32_t **head = *(uint32_t ***)FLEXBOX_ADDRESS(0x004c0a6c), **node;
    for (node = (uint32_t **)head[0]; node != head && count < MOST; node = (uint32_t **)node[0]) {
        place_of[count++] = (int32_t *)(node + 2);
    }
    for (taken = RACES; taken < players && count >= players; ++taken) {
        uint32_t best = 0;
        int farthest = -1;
        for (j = taken; j < count; ++j) {
            uint32_t nearest = 0xffffffff;
            for (i = 0; i < taken; ++i) {
                uint32_t dx = wrapped(place_of[j][0], place_of[i][0], edge);
                uint32_t dy = wrapped(place_of[j][1], place_of[i][1], edge);
                if (dx * dx + dy * dy < nearest) {
                    nearest = dx * dx + dy * dy;
                }
            }
            if (nearest > best) {
                best = nearest;
                farthest = j;
            }
        }
        if (farthest < 0 || best < enough) {
            break;
        }
        for (i = 0; i < 3; ++i) {
            int32_t swap = place_of[taken][i];
            place_of[taken][i] = place_of[farthest][i];
            place_of[farthest][i] = swap;
        }
    }
    if (count < players || taken < players) {
        trace("add-on map: %d places for %d players, %d far enough apart", count, players, taken);
        frame[8] = FLEXBOX_ADDRESS(0x00491f5f);
    } else {
        for (i = 0; i < players; ++i) {
            trace("start position %d: %d, %d", i, place_of[i][0], place_of[i][1]);
        }
        frame[0] = (uint32_t)players;
    }
}

static void addon_positions(int players) {
    static char count[16];
    struct patch now[] = {
        { FLEXBOX_ONLY + 2, "", "e8@", { (uintptr_t)g_draw_stub } },
        { FLEXBOX_ONLY + 3, "", count, { 0 } },
        { FLEXBOX_ONLY + 4, "", count, { 0 } },
    };
    int i;
    if (players > RACES) {
        wsprintfA(count, "837c2418%02x", players);
    } else {
        now[0].is = "bf03000000";
        lstrcpyA(count, "837c241803");
    }
    for (i = 0; g_build == BUILD_FLEXBOX && i < 3; ++i) {
        apply_patch(&now[i], 1);
    }
}

/* Finds the start positions (list at +4, count at +8). The result 0 makes the
 * game try another map. */
static int __cdecl find_positions(uint8_t *list) {
    static const uint32_t thirds[] = { 0x55555556, 0x40000000, 0x33333334, 0x2aaaaaab };
    static int attempt;
    int players = session() ? GAME32(AT(0x004af878)) : 0, found;
    if (players > RACES) {
        /* More tries and a smaller distance, the smaller the longer it takes. */
        int step = 1 + attempt / 6;
        struct patch tries[] = {
            { 0x0048579c, "8d4104", FLEX("8d417f", "8d427f"), { 0 } },
            { 0x004857a7, "8d441206", FLEX("8d44127f", "8d44007f"), { 0 } },
            { 0x00485944, "b856555555", "b8*", { thirds[step > 3 ? 3 : step] } },
        };
        struct patch original[] = {
            { 0x0048579c, "8d4104", FLEX("8d4104", "8d4204"), { 0 } },
            { 0x004857a7, "8d441206", FLEX("8d441206", "8d440006"), { 0 } },
            { 0x00485944, "b856555555", "b856555555", { 0 } },
        };
        int i;
        for (i = 0; i < 3; ++i) {
            apply_patch(&tries[i], 1);
        }
        addon_positions(players);
        ((int(__cdecl *)(void *))AT(0x00485770))(list);
        addon_positions(0);
        for (i = 0; i < 3; ++i) {
            apply_patch(&original[i], 1);
        }
    } else {
        found = ((int(__cdecl *)(void *))AT(0x00485770))(list) & 0xff;
        if (!found || !players) {
            return found;
        }
    }
    found = *(int32_t *)(list + 8);
    trace("map attempt %d: %d start positions for %d players", attempt, found, players);
    if (found < players) {
        ++attempt;
        return 0;
    }
    attempt = 0;
    return 1;
}

/* 0x484330 starts a game; nations exist already in multiplayer. */
static void __cdecl start_game(void *argument) {
    int slot;
    uint8_t *nations = PTR(AT(0x004b38bc));
    /* The number of nations is part of the savegames. */
    PTR(AT(0x004b38c0)) = PTR(AT(0x004b38c4)) = nations + 4 * (session() ? SLOTS : RACES);
    GAME32(AT(0x004af4a8)) = -1;
    GAME32(AT(0x004af4ac)) = -1;
    for (slot = 0; slot < SLOTS; ++slot) {
        int race = (int)g_race_of[slot] * 4;
        g_slot_names[slot] = game_text(0x1d0 + race);
        g_slot_relations[slot] = game_text(0x3b0 + race);
        g_slot_cities[slot] = game_text(0xd4 + race);
        if (session() && !record_free(slot)) {
            wsprintfA(g_slot_text[slot], "%.40s (%.40s)", (char *)session_record(slot) + 4, g_slot_names[slot]);
            g_slot_names[slot] = g_slot_relations[slot] = g_slot_cities[slot] = g_slot_text[slot];
        }
    }
    ((void(__cdecl *)(void *))AT(0x00484330))(argument);
}

/* -------------------------------------------------------------- the nation */

typedef void *(__thiscall *nation_constructor)(void *, int, char, int);
static nation_constructor g_nation;
typedef void(__cdecl *race_path)(int, const char *, char *);
static race_path g_race_path;

static void __cdecl hook_race_path(int slot, const char *file, char *out) {
    g_race_path(slot >= RACES && slot < SLOTS ? slot - RACES : slot, file, out);
}

/* "dv.idb"; the Flexbox dvge.exe takes "ao.idb" when the world says so
 * (+0xa50, as at 0x4325aa there). */
static const char *inventions_file(void) {
    if (g_build == BUILD_FLEXBOX) {
        return (const char *)(GAME32(PTR(FLEXBOX_ADDRESS(0x4c0c4c)) + 0xa50) > 0 ? FLEXBOX_ADDRESS(0x4bcb00)
                                                                              : FLEXBOX_ADDRESS(0x4bcaf8));
    }
    return (const char *)AT(0x004afa64);
}

/* The constructor looks for the inventions of the player's race; with a slot
 * from 3 on that has to be done before. */
static void *__fastcall hook_nation(uint8_t *self, int unused, int slot, char computer, int level) {
    if (slot >= RACES && slot < SLOTS && !g_slot_objects[slot]) {
        char *path = (char *)AT(0x004b5470);
        uint8_t *inventions = game_new(0x1c);
        PTR(PTR(AT(0x004b38bc)) + slot * 4) = self;
        self[nation(0x260)] = (uint8_t)computer;
        *(uint32_t *)(self + nation(0x25c)) = 0;
        hook_race_path(slot, inventions_file(), path);
        ((void *(__thiscall *)(void *, const char *, int))AT(0x004100f0))(inventions, path, slot);
        g_slot_objects[slot] = inventions;
    }
    return g_nation(self, slot, computer, level);
}

/* --------------------------------------------------------------- the lobby */

static void set_local_slot(int slot) {
    GAME32(AT(0x004af3cc)) = slot;
    GAME32(AT(0x004af3d0)) = slot % RACES + 3;
    ((void(__cdecl *)(int, int))AT(0x00426e90))(4, slot % RACES);
    ((void(__cdecl *)(void))AT(0x0042e1c0))();
}


/* Callback of the three race buttons. */
static void __cdecl choose_race(void *button, int race) {
    uint8_t wish = (uint8_t)race;
    GAME32(AT(0x004af8a0)) = 4;
    if (session() && !record_free(race) && record_free(race + RACES)) {
        wish = (uint8_t)(race + RACES);
    }
    trace("race %d, slot %d", race, wish);
    set_local_slot(wish);
    if (session() && ((int(__thiscall *)(void *, int, int, void *, int, void *))AT(0x0044f880))(session(), 1, 0, &wish, 1, 0) < 0) {
        ((void(__cdecl *)(const char *, void *))AT(0x00426890))(game_text(0x1c8), 0);
    }
}

/* The screen with the race buttons (this) and new records. */
typedef void(__thiscall *race_screen)(void *, void *);
static race_screen g_race_screen;
static uint8_t g_screen_records[SLOTS * RECORD];
static void __fastcall hook_race_screen(void *screen, int unused, uint8_t *records) {
    int race;
    copy(g_screen_records, records, SLOTS * RECORD);
    for (race = 0; race < RACES; ++race) {
        if (GAME32(g_screen_records + (race + RACES) * RECORD) == 0) {
            GAME32(g_screen_records + race * RECORD) = 0;
        }
    }
    g_race_screen(screen, g_screen_records);
}

/* Replaces 0x42e7c0: compares the records with the current ones and writes
 * the differences to the lobby. */
static void __cdecl announce(const uint8_t *records) {
    char *text = (char *)AT(0x004b39e8);
    int slot;
    for (slot = 0; slot < SLOTS; ++slot) {
        const uint8_t *now_ = records + slot * RECORD, *before = session_record(slot);
        if (GAME32(now_ + 0x38) == GAME32(before + 0x38)) {
            continue;
        }
        if (GAME32(now_) == 0) {
            wsprintfA(text, game_text(0x1e0), before + 4);
        } else {
            wsprintfA(text, game_text(0x1dc), now_ + 4, game_text(0x1d0 + (int)g_race_of[slot] * 4));
        }
        ((void(__cdecl *)(char *, int))AT(0x00412f40))(text, 0);
        ((void(__thiscall *)(void *, int, int))AT(0x004302d0))(PTR(AT(0x004b5634)), 0, 0);
    }
}

/* The host may have given us another slot than we asked for. */
static void follow_host(void) {
    int slot, own = GAME32(session() + 0x10), mine = GAME32(AT(0x004af3cc));
    if (mine == -1 || own == 0) {
        return;
    }
    for (slot = 0; slot < SLOTS; ++slot) {
        if (GAME32(session_record(slot)) == own && slot != mine) {
            trace("the host gave us slot %d instead of %d", slot, mine);
            set_local_slot(slot);
        }
    }
}

/* Message ff 02: the records of all players (client). */
static void __cdecl records_received(const uint8_t *message) {
    static uint8_t shown[SLOTS * RECORD];
    int index = message[2];
    if (index == 0xff) {
        announce(message + 3);
    }
    copy(session() + 0x98, message + 3, SLOTS * RECORD);
    follow_host();
    if (PTR(AT(0x004b3b10))) {
        return;
    }
    copy(shown, message + 3, SLOTS * RECORD);
    if (index < SLOTS) {
        GAME32(shown + index * RECORD) = index;
    }
    hook_race_screen(PTR(AT(0x004b3b0c)), 0, shown);
}

/* Host: a player (its record) has chosen a slot. */
static void __cdecl slot_requested(uint8_t *record, uint8_t *wish) {
    static uint8_t records[SLOTS * RECORD];
    int slot = *wish % SLOTS, i;
    if (!record_free(slot)) {
        for (i = 0; i < SLOTS; ++i) {
            static const uint8_t order[SLOTS] = { 3, 1, 2, 4, 5, 0 };
            int other = (slot + order[i]) % SLOTS;
            if (record_free(other)) {
                slot = other;
                break;
            }
        }
    }
    trace("player %u asked for slot %d, gets %d", *(uint32_t *)record, *wish, slot);
    *wish = (uint8_t)slot;
    *(int32_t *)(record + 0x38) = slot;
    copy(records, session() + 0x98, SLOTS * RECORD);
    copy(records + slot * RECORD, record, RECORD);
    announce(records);
}

/* -------------------------------------------------------- names of the cities */

/* The city panel keeps a list of {name, id} per nation. Ours has six; list 0
 * of the panel only keeps the number of own cities. */
static void city_changed(uint8_t *panel, int slot) {
    if (slot == GAME32(AT(0x004af3cc))) {
        GAME32(panel + 0x4c) = (int32_t)g_cities[slot].size;
    }
}

static void init_cities(void) {
    int i;
    for (i = 0; i < SLOTS; ++i) {
        uint32_t *head = game_new(16);
        head[0] = head[1] = (uint32_t)(uintptr_t)head;
        g_cities[i].head = (uint32_t)(uintptr_t)head;
        g_cities[i].size = 0;
    }
}

static uint32_t *find_city(int slot, int id) {
    uint32_t *head, *node;
    if (slot < 0 || slot >= SLOTS || !g_cities[slot].head) {
        return 0;
    }
    head = (uint32_t *)(uintptr_t)g_cities[slot].head;
    for (node = (uint32_t *)(uintptr_t)head[0]; node != head; node = (uint32_t *)(uintptr_t)node[0]) {
        if ((int)node[3] == id) {
            return node;
        }
    }
    return 0;
}

static void remove_city(int slot, int id) {
    uint32_t *node = find_city(slot, id);
    if (node) {
        *(uint32_t *)(uintptr_t)node[1] = node[0];
        ((uint32_t *)(uintptr_t)node[0])[1] = node[1];
        game_delete(node);
        --g_cities[slot].size;
    }
}

/* The Flexbox dvge.exe keeps three more values per city (fourth argument). */
static void city_added(uint8_t *panel, const char *name, int id, int slot, const uint32_t *more) {
    void *list = PTR(panel + 0x78);
    uint32_t value[5], *head, *node;
    int length = lstrlenA(name) + 1;
    char *own;
    if (slot < 0 || slot >= SLOTS) {
        return;
    }
    remove_city(slot, id);
    own = game_new((uint32_t)length);
    copy(own, name, length);
    value[0] = (uint32_t)(uintptr_t)own;
    value[1] = (uint32_t)id;
    if (more) {
        copy(value + 2, more, 12);
    }
    push_back((uint8_t *)&g_cities[slot], value, more ? 20 : 8);
    city_changed(panel, slot);
    if (slot != GAME32(AT(0x004af3cc))) {
        return;
    }
    ((void(__fastcall *)(void *))AT(0x00421ec0))(list);
    head = (uint32_t *)(uintptr_t)g_cities[slot].head;
    for (node = (uint32_t *)(uintptr_t)head[0]; node != head; node = (uint32_t *)(uintptr_t)node[0]) {
        ((void(__thiscall *)(void *, uint32_t, uint32_t, int))AT(0x00422d10))(list, node[2], node[3], 1);
    }
    ((void(__thiscall *)(void *, int))AT(0x00422110))(list, id);
    ((void(__fastcall *)(void *))AT(0x004221b0))(list);
}

static void __fastcall add_city(uint8_t *panel, int unused, const char *name, int id, int slot) {
    city_added(panel, name, id, slot, 0);
}

static void __fastcall add_city_flexbox(uint8_t *panel, int unused, const char *name, int id, int slot,
                                        const uint32_t *more) {
    city_added(panel, name, id, slot, more);
}

static void __fastcall drop_city(uint8_t *panel, int unused, int id, int slot) {
    void *list = PTR(panel + 0x78);
    remove_city(slot, id);
    city_changed(panel, slot);
    if (slot == GAME32(AT(0x004af3cc))) {
        ((void(__thiscall *)(void *, int))AT(0x00422890))(list, id);
        ((void(__fastcall *)(void *))AT(0x004221b0))(list);
    }
}

static const char *__fastcall city_name(uint8_t *panel, int unused, int slot, int id) {
    uint32_t *node = find_city(slot, id);
    return node ? (const char *)(uintptr_t)node[2] : 0;
}

static void __cdecl city_panel_created(void) { init_cities(); }

/* ------------------------------------------------- diplomacy and trade panels */

typedef void *(__thiscall *panel_constructor)(void *, int, int, int, int, int);
typedef void(__fastcall *panel_destructor)(uint8_t *);
static panel_constructor g_trade_panel, g_diplomacy_panel;
static panel_destructor g_trade_panel_end, g_diplomacy_panel_end;

static void end_buttons(uint8_t *panel, int offset) {
    int i;
    for (i = 0; i < SLOTS; ++i) {
        void **button = *(void ***)(panel + offset + i * 4);
        if (button) {
            (*(void(__thiscall **)(void *, int))*button)(button, 1);
        }
        GAME32(panel + offset + i * 4) = 0;
    }
}
static void *__fastcall hook_trade_panel(uint8_t *self, int unused, int a, int b, int c, int d, int e) {
    zero(self + 0x50, SLOTS * 4);
    return g_trade_panel(self, a, b, c, d, e);
}
static void __fastcall hook_trade_panel_end(uint8_t *self) {
    end_buttons(self, 0x50);
    g_trade_panel_end(self);
}
static void *__fastcall hook_diplomacy_panel(uint8_t *self, int unused, int a, int b, int c, int d, int e) {
    zero(self + 0x58, SLOTS * 4);
    return g_diplomacy_panel(self, a, b, c, d, e);
}
static void __fastcall hook_diplomacy_panel_end(uint8_t *self) {
    end_buttons(self, 0x58);
    g_diplomacy_panel_end(self);
}

/* The heading of the diplomacy panel is right of the buttons; with more than
 * two buttons it moves below the rest of the panel. */
static const char *__cdecl diplomacy_heading(RECT *place) {
    const uint8_t *panel = PTR(AT(0x004b3a8c));
    int slot = GAME32(AT(0x004af4ac)), i, buttons = 0;
    for (i = 0; panel && i < SLOTS; ++i) {
        buttons += *(void *const *)(panel + 0x58 + i * 4) != 0;
    }
    if (buttons > 2) {
        OffsetRect(place, -0x46, 0xe0);
        place->right += 0x40;
    }
    return slot >= 0 && slot < SLOTS ? g_slot_relations[slot] : "";
}

/* ------------------------------------------------------------ installation */

#define RACE_TABLE (uintptr_t) g_race_of

/* The Flexbox dvge.exe (March 2001) where its code differs (see
 * notes/players.md). */
static const struct other_code g_flexbox_code[] = {
    /* Start of a multiplayer game: the world is loaded by 0x42a8c0 (= GOG
     * 0x426e90, patched there), and 0x4324f0 starts the game (patched at
     * 0x432695). */
    { 0x42e57e, 0, 0, 0 },
    { 0x42e5a5, 0, 0, 0 },
    { 0x42bfe1, 0, 0, 0 },
    { 0x426f1a, 0x42a971, "8b51048b0482", 0 },
    { 0x42e69c, 0x432680, "81f9fc030000", "81f9f8070000" },
    { 0x424700, 0x427e60, "83ec14538b5c2424", 0 },
    { 0x45e3e6, 0x464533, "b868fdffff8dbb98020000", "b85cfdffff8dbba4020000" },
    { 0x45e3f7, 0x464544, "8a4ffd", "8a4ff8" },
    { 0x4570e4, 0x45cde2, "83f908", "83f914" },
    { 0x457177, 0x45ce78, "66c743092900", "66c743094700" },
    { 0x4624c2, 0x46884e, "83b8a000000002", "83b8a000000005" },
    { 0x48579c, 0x4910d8, "8d4204", 0 },
    { 0x4857a7, 0x4910e2, "8d440006", 0 },
    { 0x485f8f, 0x4927d7, "83fb0c", "83fb18" },
    /* Only in this build: another "is this a player" test */
    { FLEXBOX_ONLY + 1, 0x4687bf, "83b8a000000002", "83b8a000000005" },
    /* Only in this build: start positions on add-on maps (see find_positions) */
    { FLEXBOX_ONLY + 2, 0x4918b9, "bf03000000", 0 },
    { FLEXBOX_ONLY + 3, 0x491c4b, "837c241803", 0 },
    { FLEXBOX_ONLY + 4, 0x491f54, "837c241803", 0 },
};

static int install_players(void) {
    int i, n = 0, bad = 0;
    /* Static: too big for the stack without a C runtime. */
    static struct patch patches[260];
#define PATCH(address_, was_, is_, value_, value2_) \
    do { \
        patches[n].address = (address_); \
        patches[n].was = (was_); \
        patches[n].is = (is_); \
        patches[n].values[0] = (uintptr_t)(value_); \
        patches[n++].values[1] = (uintptr_t)(value2_); \
    } while (0)
#define BYTES(address_, was_, is_) PATCH(address_, was_, is_, 0, 0)
    static const uint32_t slot_sites[] = {
        0x40f321, 0x40f341, 0x41a201, 0x41a271, 0x41a367, 0x41a451, 0x41aad4, 0x41ac0c, 0x42e615, 0x4560d7,
        0x457198, 0x459b9d, 0x45a5d7, 0x45a6de, 0x45a744, 0x45a783, 0x45cf48, 0x45cf4f, 0x45d11a, 0x45d138,
        0x45d80a, 0x45d81d, 0x45e3dd, 0x45e8a7, 0x45e8b1, 0x45fbda, 0x45fbf1, 0x46f4cd };
    static const uint32_t city_sites[] = { 0x41e792, 0x41e7cf, 0x41eecd, 0x41ef0a, 0x41ef81, 0x41efbe };
    static const uint32_t record_sites[] = { 0x42c8aa, 0x42d3bb, 0x44f645, 0x44f73d, 0x44f761, 0x454606, 0x454859,
                                             0x454a16 };
    static const uint32_t three_sites[] = { 0x42c8c8, 0x42d3d9, 0x44f663, 0x44f74e, 0x44f76e };
    static const uint32_t message_sites[] = { 0x4545ef, 0x454629, 0x454842, 0x45487c, 0x4549d8, 0x454a1b };
    static const uint32_t session_sites[] = { 0x42c824, 0x42c883, 0x42d318, 0x42d395 };
    static const uint32_t nation_sites[] = { 0x42b85d, 0x45495f, 0x45eb77, 0x485cae };
    static const uint32_t resource_sites[] = { 0x42dea6, 0x42df8c, 0x42e07c, 0x42e16c, 0x42e228 };

    if (g_build == BUILD_FLEXBOX) {
        g_other_code = g_flexbox_code;
        g_other_count = (int)(sizeof(g_flexbox_code) / sizeof(g_flexbox_code[0]));
        g_nation_shift = 0x34;
    } else if (g_build != BUILD_GOG) {
        return 0;
    }
    g_code = g_code_end = VirtualAlloc(0, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!g_code) {
        return 0;
    }
    for (i = 0; i < SLOTS; ++i) {
        g_slot_pictures[i] = ((const char **)AT(0x004af4b8))[i % RACES];
    }
    g_cities_base = (uint8_t *)((uintptr_t)g_cities - 0x44);

    /* Arrays indexed by the slot */
    for (i = 0; i < (int)(sizeof(slot_sites) / 4); ++i) {
        PATCH(slot_sites[i], "c8504b00", "*", g_slot_objects, 0);
    }
    for (i = 0; i < (int)(sizeof(city_sites) / 4); ++i) {
        PATCH(city_sites[i], "a0564b00", "*", &g_cities_base, 0);
    }
    /* The pointers to the nations */
    BYTES(0x40e2e5, "6a0c", "6a18");
    BYTES(0x40e2f9, "b903000000", "b906000000");
    BYTES(0x40e319, "8d410c", "8d4118");
    /* The session object, its records and the messages with them */
    for (i = 0; i < 4; ++i) {
        BYTES(session_sites[i], "684c010000", "6800020000");
    }
    for (i = 0; i < (int)(sizeof(record_sites) / 4); ++i) {
        BYTES(record_sites[i], "b92d000000", "b95a000000");
    }
    for (i = 0; i < 5; ++i) {
        BYTES(three_sites[i], "b903000000", "b906000000");
    }
    for (i = 0; i < 6; ++i) {
        BYTES(message_sites[i], "68b7000000", "686b010000");
    }
    BYTES(0x453161, "81feb4000000", "81fe68010000");
    PATCH(0x454dd9, "8a45028d75033cff754656e8d799fdff", "55e8@83c404e9@", records_received, 0x454f74);
    /* One argument stays on the stack; the code at the target removes it. */
    PATCH(0x45490a, "33c98dbc24a80000008a0b894838", "5350e8@83c404eb3d", slot_requested, 0);
    PATCH(0x42e7c0, "81ecb8000000", "e9@", announce, 0);
    PATCH(0x412e50, "8b442408c705a0f84a0004000000", "e9@", choose_race, 0);
    PATCH(0x4131a0, "64a100000000", "e9@", hook_race_screen, 0);
    BYTES(0x42cf7d, "83f803", "83f806");
    BYTES(0x40c989, "833dccf34a0003", "833dccf34a0006");

    /* The nation object: two arrays with three flags */
    for (i = 0; i < 4; ++i) {
        BYTES(nation_sites[i], "6868020000", "6880020000");
    }
    BYTES(0x452ce1, "8d840261020000", "8d840268020000");
    BYTES(0x452cf4, "8d840264020000", "8d840270020000");
    BYTES(0x458175, "8a940e61020000", "8a940e68020000");
    BYTES(0x458180, "8a840e64020000", "8a840e70020000");
    BYTES(0x45d033, "b99cfdffff8d8564020000", "b990fdffff8d8570020000");
    BYTES(0x45d040, "c640fd01", "c640f801");
    BYTES(0x45d04b, "83fa03", "83fa06");
    BYTES(0x45e3e6, "b89cfdffff8dbe64020000", "b890fdffff8dbe70020000");
    BYTES(0x45e3f7, "8a47fd", "8a47f8");
    BYTES(0x45e8ba, "bf9cfdffff8db364020000", "bf90fdffff8db370020000");
    BYTES(0x45e8d4, "8d56fd", "8d56f8");
    BYTES(0x46886f, "c684386102000001", "c684386802000001");
    BYTES(0x46887c, "c684386402000001", "c684387002000001");
    BYTES(0x468896, "c684386102000000", "c684386802000000");
    BYTES(0x4688a3, "c684386402000000", "c684387002000000");
    BYTES(0x4688b5, "c684386402000001", "c684387002000001");
    BYTES(0x478965, "8a8c1861020000", "8a8c1868020000");
    BYTES(0x478996, "8a941864020000", "8a941870020000");

    /* World records, players in them, start positions */
    PATCH(0x4110ff, "55e82c1f0800", "55e8@", new_world, 0);
    for (i = 0; i < 5; ++i) {
        BYTES(resource_sites[i], "81f9fc030000", "81f9f8070000");
    }
    BYTES(0x42e69c, "81fafc030000", "81faf8070000");
    PATCH(0x426f1a, "8b4a048b1481", "e8@90",
          g_build == BUILD_FLEXBOX ? stub("8b5104 833d1c3b4b0000 7407 8b0485* 8b0482 c3", RACE_TABLE, 0, 0)
                                   : stub("8b4a04 50 833d1c3b4b0000 7407 8b0485* 8b1481 58 c3", RACE_TABLE, 0, 0),
          0);
    PATCH(0x42e5a5, "8b40048b0cb8", "e8@90",
          stub("8b4004 89f9 833d1c3b4b0000 7407 8b0c8d* 8b0c88 c3", RACE_TABLE, 0, 0), 0);
    PATCH(0x426ef5, "e806a1feff", "e8@", load_worlds, 0);
    PATCH(0x42e57e, "e87d2afeff", "e8@", load_worlds, 0);
    PATCH(0x485bff, "e86cfbffff", "e8@", find_positions, 0);
    /* find_positions changes these while it runs: only checked here */
    BYTES(0x48579c, "8d4104", FLEX("8d4104", "8d4204"));
    BYTES(0x4857a7, "8d441206", FLEX("8d441206", "8d440006"));
    BYTES(0x485944, "b856555555", "b856555555");

    /* The size of the world in the menu: 1024 x 1024 after 512 x 512. The
     * Flexbox dvge.exe names the sizes (klein, mittel, groß). */
    BYTES(0x42d78e, "83f80a", "83f80b");
    PATCH(0x42d858, "8bb6a0040000", "e8@",
          stub("8bb6a0040000 833d2c004b000a 7505 be* c3", (uintptr_t)FLEX("1024", "riesig"), 0, 0), 0);

    /* Types, graphics, start of the game */
    PATCH(0x484672, "e8f9a0f8ff", "e8@", load_types, 0);
    PATCH(0x40ef85, "e876da0200", "e8@", free_graphics, 0);
    PATCH(0x483e7b, "e8d0210000", "e8@", load_graphics, 0);
    PATCH(0x42b858, "e8d38a0500", "e8@", start_game, 0);
    PATCH(0x42bfe1, "e84a830500", "e8@", start_game, 0);
    PATCH(0x42e6b0, "e87b5c0500", "e8@", start_game, 0);

    /* Loops over the nations */
    BYTES(0x40ead7, "83fe0c", "83fe18");
    BYTES(0x40ec51, "83fd0c", "83fd18");
    BYTES(0x485f8f, "83f80c", "83f818");
    BYTES(0x45ff08, "83fb02", "83fb05");
    BYTES(0x4601f9, "83fb02", "83fb05");
    BYTES(0x45de6a, "c744241002000000", "c744241005000000");
    BYTES(0x461df1, "83f902", "83f905");
    BYTES(0x4624c2, "83baa000000002", "83baa000000005");
    BYTES(0x465495, "83fe02", "83fe05");
    BYTES(0x466548, "83ff02", "83ff05");
    BYTES(0x4666fb, "83ff02", "83ff05");
    BYTES(0x466eea, "83ff02", "83ff05");
    PATCH(0x484479, "c7450003000000", "e8@",
          stub("c7450003000000 833d1c3b4b0000 7407 c7450006000000 c3", 0, 0, 0), 0);

    /* Places that need the race */
    PATCH(0x41808c, "8b8fa0000000", "e8@", stub("8b8fa0000000 8b0c8d* c3", RACE_TABLE, 0, 0), 0);
    PATCH(0x418892, "8b97a0000000", "e8@", stub("8b97a0000000 8b1495* c3", RACE_TABLE, 0, 0), 0);
    PATCH(0x418c81, "8b87a0000000", "e8@", stub("8b87a0000000 8b0485* c3", RACE_TABLE, 0, 0), 0);
    PATCH(0x418e02, "8b87a0000000", "e8@", stub("8b87a0000000 8b0485* c3", RACE_TABLE, 0, 0), 0);
    PATCH(0x4192f5, "8b91a0000000", "e8@", stub("8b91a0000000 8b1495* c3", RACE_TABLE, 0, 0), 0);
    PATCH(0x420044, "8b87a0000000", "e8@", stub("8b87a0000000 8b0485* c3", RACE_TABLE, 0, 0), 0);
    PATCH(0x41ba5b, "8b15ccf34a00", "e8@", stub("8b15ccf34a00 8b1495* c3", RACE_TABLE, 0, 0), 0);
    PATCH(0x41bb37, "8b0dccf34a00", "e8@", stub("8b0dccf34a00 8b0c8d* c3", RACE_TABLE, 0, 0), 0);
    PATCH(0x41bc0f, "8b15ccf34a00", "e8@", stub("8b15ccf34a00 8b1495* c3", RACE_TABLE, 0, 0), 0);
    PATCH(0x41bd9b, "8b15ccf34a00", "e8@", stub("8b15ccf34a00 8b1495* c3", RACE_TABLE, 0, 0), 0);
    PATCH(0x477a27, "8b81a0000000", "e8@", stub("8b81a0000000 8b0485* c3", RACE_TABLE, 0, 0), 0);
    PATCH(0x47c8ca, "8b80a0000000", "e8@", stub("8b80a0000000 8b0485* c3", RACE_TABLE, 0, 0), 0);
    PATCH(0x434d16, "8b89a000000083c10b", "e8@", stub("8b89a0000000 8b0c8d* 83c10b c3", RACE_TABLE, 0, 0), 0);
    PATCH(0x463623, "8b96a000000083c20a", "e8@", stub("8b96a0000000 8b1495* 83c20a c3", RACE_TABLE, 0, 0), 0);
    PATCH(0x45fe02, "8d561083c044", "e8@", stub("8d5610 8b0485* 83c044 c3", RACE_TABLE, 0, 0), 0);
    PATCH(0x45d2eb, "8b56105383c217", "53e8@", stub("8b5610 8b1495* 83c217 c3", RACE_TABLE, 0, 0), 0);
    PATCH(0x458e40, "8b42108b1508394b00", "e8@", stub("8b4210 8b0485* 8b1508394b00 c3", RACE_TABLE, 0, 0), 0);
    PATCH(0x427c41, "8b0dccf34a00", "e8@", stub("8b0dccf34a00 8b0c8d* c3", RACE_TABLE, 0, 0), 0);
    PATCH(0x45cd40, "535657bf6c534b00", "e9@", hook_race_path, 0);
    /* Nations with the same race read the same file of inventions, which stays
     * open: allow it to be shared. */
    BYTES(0x41012d, "5368800000006a035353", "53536a03536a01");
    PATCH(0x45cdf0, "6aff68b8204a00", "e9@", hook_nation, 0);

    /* Names of the cities */
    PATCH(0x424700, "83ec08538b5c2418", "e9@", FLEX((void *)add_city, (void *)add_city_flexbox), 0);
    PATCH(0x424810, "55568b742410", "e9@", drop_city, 0);
    PATCH(0x424ef0, "8b4424048d444012", "e9@", city_name, 0);
    PATCH(0x423983, "a1ccf34a00", "a1*", &g_zero, 0);
    PATCH(0x4230c0, "6aff689b0c4a00", "e9@", stub("51 e8@ 59 6aff689b0c4a00 e9@", (uintptr_t)city_panel_created, 0x4230c7, 0), 0);

    /* Event 0x25 (diplomacy): three arrays of three become arrays of six */
    BYTES(0x45816a, "83c8ff", "33c090");
    BYTES(0x45817c, "88543e12", "88543e15");
    BYTES(0x458187, "88443e15", "88443e1b");
    BYTES(0x45818c, "83fe03", "83fe06");
    BYTES(0x458193, "884718", "884721");
    BYTES(0x458196, "884719", "884722");
    BYTES(0x4581d4, "884f18", "884f21");
    BYTES(0x4581da, "885719", "885722");
    BYTES(0x4581e1, "66c747091200", "66c747091b00");
    BYTES(0x4539a0, "6a1a", "6a23");
    BYTES(0x4504af, "6a1a", "6a23");
    BYTES(0x41fa7e, "8a4c1a15", "8a4c1a1b");
    BYTES(0x41faef, "8a541912", "8a541915");
    BYTES(0x41f679, "8a4118", "8a4121");
    BYTES(0x41f736, "8a4119", "8a4122");
    BYTES(0x41fc7a, "807818ff", "807821ff");
    /* ... and its panel: buttons at +0x58 */
    BYTES(0x413e06, "6a58", "6a70");
    PATCH(0x41f379, "c7442414b8f44a00", "c7442414*", g_slot_pictures, 0);
    BYTES(0x41f381, "8d7e44", "8d7e58");
    PATCH(0x41f471, "3dc4f44a00", "3d*", g_slot_pictures + SLOTS, 0);
    PATCH(0x41f422, "8b4a048d143b8b0c0a", "8b0cad*", g_slot_relations, 0);
    BYTES(0x41f985, "8d4e44", "8d4e58");
    BYTES(0x41f994, "83f803", "83f806");
    BYTES(0x41f99b, "8b448644", "8b448658");
    PATCH(0x41fa16, "8b49048b8c91b0030000", "e8@",
          stub("60 8d442444 50 e8@ 83c404 89442418 61 c3", (uintptr_t)diplomacy_heading, 0, 0), 0);
    PATCH(0x41f72d, "8bbc82d0010000", "8b3c85*", g_slot_names, 0);
    PATCH(0x41f130, "a1a0564b00", "e9@", hook_diplomacy_panel, 0);
    PATCH(0x41f1c0, "6aff68780a4a00", "e9@", hook_diplomacy_panel_end, 0);

    /* Event 0x35 (trade): ten cities for each of six nations */
    BYTES(0x4570e4, "83fb08", "83fb14");
    BYTES(0x457177, "66c745092900", "66c745094700");
    BYTES(0x450475, "6a31", "6a4f");
    BYTES(0x453be0, "6a31", "6a4f");
    /* ... and its panel: buttons at +0x50 */
    BYTES(0x413d86, "6a50", "6a68");
    BYTES(0x41e745, "8d5744", "8d5750");
    BYTES(0x41e766, "83f803", "83f806");
    BYTES(0x41efec, "8d7e44", "8d7e50");
    BYTES(0x41eff2, "bb03000000", "bb06000000");
    PATCH(0x41f01c, "bfb8f44a00", "bf*", g_slot_pictures, 0);
    BYTES(0x41f090, "89bc2e70ffffff", "89bc2e7cffffff");
    PATCH(0x41f097, "a108394b006a00c7442428ffffffff8b48048b1429", "6a00c7442428ffffffff8b149d*", g_slot_cities, 0);
    BYTES(0x41f0e2, "81fddc000000", "81fde8000000");
    PATCH(0x41e4d0, "6aff680e0a4a00", "e9@", hook_trade_panel, 0);
    PATCH(0x41e610, "6aff68280a4a00", "e9@", hook_trade_panel_end, 0);

    g_race_path = (race_path)(uintptr_t)detour_stub(0x45cd40, "535657bf6c534b00");
    g_nation = (nation_constructor)(uintptr_t)detour_stub(0x45cdf0, "6aff68b8204a00");
    g_race_screen = (race_screen)(uintptr_t)detour_stub(0x4131a0, "64a100000000");
    g_trade_panel = (panel_constructor)(uintptr_t)detour_stub(0x41e4d0, "6aff680e0a4a00");
    g_trade_panel_end = (panel_destructor)(uintptr_t)detour_stub(0x41e610, "6aff68280a4a00");
    g_diplomacy_panel = (panel_constructor)(uintptr_t)detour_stub(0x41f130, "a1a0564b00");
    g_diplomacy_panel_end = (panel_destructor)(uintptr_t)detour_stub(0x41f1c0, "6aff68780a4a00");

    if (g_build == BUILD_FLEXBOX) {
        static const struct patch addon[] = {
            { FLEXBOX_ONLY + 2, "", "", { 0 } },
            { FLEXBOX_ONLY + 3, "", "", { 0 } },
            { FLEXBOX_ONLY + 4, "", "", { 0 } },
        };
        BYTES(FLEXBOX_ONLY + 1, "", "");
        /* changed only while find_positions runs: only checked here */
        for (i = 0; i < 3; ++i) {
            if (!apply_patch(&addon[i], 0)) {
                trace("six players: unexpected bytes at %p", (void *)place(addon[i].address));
                ++bad;
            }
        }
        g_draw_stub = stub("60 54 e8@ 83c404 61 c3", (uintptr_t)draw_positions, 0, 0);
    }
    for (i = 0; i < n; ++i) {
        if (!apply_patch(&patches[i], 0)) {
            trace("six players: unexpected bytes at %p (here %p)", (void *)(uintptr_t)patches[i].address,
                  (void *)place(patches[i].address));
            ++bad;
        }
    }
    if (bad) {
        return 0;
    }
    for (i = 0; i < n; ++i) {
        apply_patch(&patches[i], 1);
    }
    g_players_patched = 1;
    return n;
}
