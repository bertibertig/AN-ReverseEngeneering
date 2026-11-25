/*
 * Test of annet.dll with several processes (tools/test_annet.sh):
 *
 *   test_annet.exe host             wait for two clients, exchange messages
 *   test_annet.exe client N         N = 1, 2
 *   test_annet.exe late             joining a full game fails
 *
 * Every process cuts its TCP connections while the messages run
 * (AnnetTestDrop); all messages have to arrive once and in order.
 */
#include <windows.h>
#include <stdint.h>

enum { MESSAGES = 3000, CLIENTS = 2 };

typedef HRESULT(WINAPI *method1)(void *);
typedef HRESULT(WINAPI *method2)(void *, uint32_t);
typedef HRESULT(WINAPI *open_fn)(void *, uint32_t *, DWORD);
typedef HRESULT(WINAPI *create_fn)(void *, uint32_t *, void *, HANDLE, void *, DWORD, DWORD);
typedef HRESULT(WINAPI *receive_fn)(void *, uint32_t *, uint32_t *, DWORD, void *, DWORD *);
typedef HRESULT(WINAPI *send_fn)(void *, uint32_t, uint32_t, DWORD, void *, DWORD);
typedef HRESULT(WINAPI *chat_fn)(void *, uint32_t, uint32_t, DWORD, void *);
typedef BOOL(WINAPI *session_fn)(uint32_t *, DWORD *, DWORD, void *);
typedef HRESULT(WINAPI *enum_fn)(void *, void *, DWORD, session_fn, void *, DWORD);
typedef HRESULT(WINAPI *init_fn)(void *, void *, DWORD);
#define CALL(offset, type) ((type)(*(void ***)g_dp)[(offset) / 4])

static void *g_dp;
static const char *g_role = "?";
static int g_failures;
static void(WINAPI *g_drop)(void);

static void print(const char *format, ...) {
    char line[512], text[400];
    va_list args;
    DWORD written;
    va_start(args, format);
    wvsprintfA(text, format, args);
    va_end(args);
    wsprintfA(line, "%s: %s\n", g_role, text);
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), line, (DWORD)lstrlenA(line), &written, 0);
}

static void check(int ok, const char *what) {
    print("%s %s", ok ? "ok  " : "FAIL", what);
    g_failures += !ok;
}

static uint8_t g_buffer[70000];
static uint32_t g_from, g_to;

/* 1 = a message for player `to` is in g_buffer, the way the game reads it. */
static int receive(uint32_t to, DWORD *size) {
    HRESULT r;
    g_to = to;
    r = CALL(0x64, receive_fn)(g_dp, &g_from, &g_to, 0xa, 0, size);
    if (r == (HRESULT)0x887700be) {
        return 0;
    }
    if (r != (HRESULT)0x8877001e) {
        check(0, "peek");
        return 0;
    }
    g_to = to;
    r = CALL(0x64, receive_fn)(g_dp, &g_from, &g_to, 2, g_buffer, size);
    if (r != 0) {
        check(0, "receive");
        return 0;
    }
    return 1;
}

static uint32_t word(int offset) { return *(uint32_t *)(g_buffer + offset); }

static uint32_t g_found[4];
static int g_found_count;
static char g_found_name[128];

static BOOL WINAPI on_session(uint32_t *d, DWORD *timeout, DWORD flags, void *context) {
    int i;
    (void)timeout; (void)flags; (void)context;
    for (i = 0; i < 4; ++i) {
        g_found[i] = d[2 + i];
    }
    lstrcpynA(g_found_name, *(char **)(d + 12), sizeof(g_found_name));
    ++g_found_count;
    return TRUE;
}

static HRESULT create(uint32_t *id, const char *name, HANDLE event, DWORD flags) {
    uint32_t dpname[4] = { 16, 0, (uint32_t)(uintptr_t)name, 0 };
    return CALL(0x18, create_fn)(g_dp, id, dpname, event, 0, 0, flags);
}

static void describe(uint32_t *d) {
    int i;
    for (i = 0; i < 20; ++i) {
        d[i] = 0;
    }
    d[0] = 80;
}

/* Contents and length of message i (1..60000 bytes). */
static int length_of(int i) { return i % 500 == 7 ? 60000 : 8 + i * 37 % 300; }

static void fill(uint8_t *data, uint32_t sender, int i) {
    int k, size = length_of(i);
    *(uint32_t *)data = sender;
    *(uint32_t *)(data + 4) = (uint32_t)i;
    for (k = 8; k < size; ++k) {
        data[k] = (uint8_t)(i + k);
    }
}

static int valid(DWORD size, int i) {
    DWORD k;
    if (size != (DWORD)length_of(i) || word(4) != (uint32_t)i) {
        return 0;
    }
    for (k = 8; k < size; ++k) {
        if (g_buffer[k] != (uint8_t)(i + k)) {
            return 0;
        }
    }
    return 1;
}

static uint8_t g_data[70000];

static int host(void) {
    uint32_t d[20], server = 0, self = 0, anna = 0, ids[CLIENTS] = { 0 }, n[CLIENTS] = { 0 };
    int joined = 0, left = 0, next = 0, wrong = 0, own_add = 0, own_delete = 0, i, others = 0;
    DWORD size, begin = GetTickCount(), drop = 0, full = 0;
    HANDLE event = CreateEventA(0, 0, 0, 0);
    describe(d);
    d[10] = CLIENTS + 2;
    d[12] = (uint32_t)(uintptr_t)"Test game";
    check(CALL(0x60, open_fn)(g_dp, d, 2) == 0, "open as host");
    check(create(&server, 0, event, 0x100) == 0 && server == 1, "server player has id 1");
    check(create(&self, "Host", 0, 0) == 0 && self > 1, "own player");
    while (GetTickCount() - begin < 60000 && left < CLIENTS) {
        int got = 0;
        while (receive(1, &size)) {
            got = 1;
            if (g_from == 0 && word(0) == 3) {
                if (word(8) == self) {
                    own_add = 1;
                    check(lstrcmpA(*(char **)(g_buffer + 0x20), "Host") == 0, "own creation message with name");
                } else if (joined < CLIENTS) {
                    ids[joined++] = word(8);
                    if (lstrcmpA(*(char **)(g_buffer + 0x20), "Anna") == 0) {
                        anna = word(8);
                    }
                    print("player %u joined: %s", word(8), *(char **)(g_buffer + 0x20));
                }
            } else if (g_from == 0 && word(0) == 5) {
                for (i = 0; i < CLIENTS; ++i) {
                    left += ids[i] == word(8);
                }
            } else if (g_from != 0) {
                for (i = 0; i < CLIENTS; ++i) {
                    if (ids[i] == g_from) {
                        wrong += !valid(size, (int)n[i]++);
                    }
                }
            }
        }
        while (receive(self, &size)) {
            others += g_from == 1;
        }
        if (joined == CLIENTS && next < MESSAGES && (full == 0 || GetTickCount() - full < 6000)) {
            /* Full for a while: the late process must not find the game. */
            full = full ? full : GetTickCount();
            if (GetTickCount() - full < 5000) {
                Sleep(10);
                continue;
            }
        }
        if (joined == CLIENTS && next < MESSAGES) {
            for (i = 0; i < 20 && next < MESSAGES; ++i, ++next) {
                fill(g_data, 1, next);
                CALL(0x68, send_fn)(g_dp, 1, 0, 1, g_data, (DWORD)length_of(next));
            }
            if (next / 700 != (int)drop) {
                drop = (DWORD)next / 700;
                g_drop();
            }
            if (next == MESSAGES) {
                uint32_t chat[3] = { 12, 0, (uint32_t)(uintptr_t)"hello all" };
                CALL(0xa0, chat_fn)(g_dp, self, 0, 1, chat);
                CALL(0x68, send_fn)(g_dp, 1, anna, 1, "only1", 5);
            }
            got = 1;
            Sleep(10);
        }
        if (!got) {
            Sleep(5);
        }
        (void)own_delete;
    }
    check(WaitForSingleObject(event, 0) == 0, "event set");
    check(own_add, "server player saw the host's player");
    check(joined == CLIENTS, "two clients joined");
    check(n[0] == MESSAGES && n[1] == MESSAGES, "all messages of the clients arrived");
    check(wrong == 0, "in order and unchanged");
    check(others == MESSAGES, "broadcasts reached the host's own player");
    check(left == CLIENTS, "clients left");
    /* Clients return for the second part: host leaves. */
    begin = GetTickCount();
    joined = 0;
    while (GetTickCount() - begin < 20000 && joined < 1) {
        while (receive(1, &size)) {
            joined += g_from == 0 && word(0) == 3;
        }
        Sleep(10);
    }
    check(joined == 1, "client came back");
    Sleep(300);
    CALL(0x24, method2)(g_dp, self);
    check(receive(1, &size) && g_from == 0 && word(0) == 5 && word(8) == self, "server player saw the host leave");
    CALL(0x24, method2)(g_dp, 1);
    CALL(0x10, method1)(g_dp);
    check(!receive(1, &size), "no messages after close");
    return g_failures;
}

static int join(uint32_t *id, const char *name, HANDLE event) {
    uint32_t d[20];
    HRESULT r;
    DWORD begin = GetTickCount();
    g_found_count = 0;
    while (g_found_count == 0 && GetTickCount() - begin < 15000) {
        CALL(0x34, enum_fn)(g_dp, 0, 0, on_session, 0, 0x11);
        Sleep(50);
    }
    check(g_found_count == 1, "found exactly one game");
    print("name: %s", g_found_name);
    describe(d);
    d[2] = g_found[0];
    d[3] = g_found[1];
    d[4] = g_found[2];
    d[5] = g_found[3];
    r = CALL(0x60, open_fn)(g_dp, d, 1);
    check(r == 0, "open");
    return r == 0 && create(id, name, event, 0) == 0;
}

static int client(int number) {
    uint32_t id = 0;
    int next = 0, received = 0, wrong = 0, chat = 0, only = 0, drop = 0, gone = 0;
    DWORD size, begin;
    HANDLE event = CreateEventA(0, 0, 0, 0);
    if (!join(&id, number == 1 ? "Anna" : "Bert", event)) {
        check(0, "join");
        return 1;
    }
    print("joined as %u", id);
    begin = GetTickCount();
    while (GetTickCount() - begin < 50000 && !(received == MESSAGES && next == MESSAGES && chat && (only || number == 2))) {
        while (receive(id, &size)) {
            if (g_from == 0 && word(0) == 0x109) {
                chat += lstrcmpA((*(char ***)(g_buffer + 0x14))[2], "hello all") == 0;
            } else if (g_from == 1 && size == 5) {
                ++only;
            } else if (g_from == 1) {
                wrong += !valid(size, received++);
            }
        }
        if (received > 0 && next < MESSAGES) {
            int i;
            for (i = 0; i < 20 && next < MESSAGES; ++i, ++next) {
                fill(g_data, id, next);
                CALL(0x68, send_fn)(g_dp, id, 1, 1, g_data, (DWORD)length_of(next));
            }
            if (number == 1 && next / 900 != drop) {
                drop = next / 900;
                g_drop();
            }
        }
        Sleep(10);
    }
    check(received == MESSAGES, "all messages of the host arrived");
    check(wrong == 0, "in order and unchanged");
    check(chat == 1, "chat arrived once");
    check(only == (number == 1), "private message only for client 1");
    Sleep(number == 1 ? 500 : 1500); /* let everything arrive at the host */
    CALL(0x24, method2)(g_dp, id);
    CALL(0x10, method1)(g_dp);
    if (number == 1) {
        Sleep(2500);
        check(join(&id, "Anna", event), "join again");
        begin = GetTickCount();
        while (GetTickCount() - begin < 15000 && !gone) {
            while (receive(id, &size)) {
                gone |= g_from == 0 && word(0) == 5 && word(8) == 1;
            }
            Sleep(10);
        }
        check(gone, "end of the host reported");
        print("host left after %u ms", GetTickCount() - begin);
        CALL(0x10, method1)(g_dp);
    }
    return g_failures;
}

static int late(void) {
    int i;
    for (i = 0; i < 4; ++i) {
        CALL(0x34, enum_fn)(g_dp, 0, 0, on_session, 0, 0x11);
        Sleep(300);
    }
    check(g_found_count == 0, "full game is not listed");
    return g_failures;
}

int WINAPI test_entry(void *unused) {
    char *command = GetCommandLineA(), *p = command;
    HRESULT(WINAPI * create_object)(void **);
    HRESULT(WINAPI * lobby)(void *, void **, void *, void *, DWORD);
    void *lobby_object = 0;
    HMODULE dll = LoadLibraryA("annet.dll");
    int result;
    DWORD size = 0;
    (void)unused;
    while (*p) {
        ++p;
    }
    while (p > command && p[-1] != ' ') {
        --p;
    }
    g_role = p;
    if (!dll) {
        check(0, "load annet.dll");
        ExitProcess(1);
    }
    create_object = (void *)GetProcAddress(dll, "AnnetCreate");
    g_drop = (void *)GetProcAddress(dll, "AnnetTestDrop");
    lobby = (void *)GetProcAddress(dll, (const char *)4);
    check(lobby && lobby(0, &lobby_object, 0, 0, 0) == 0, "lobby by ordinal 4");
    if (lobby_object) {
        typedef HRESULT(WINAPI * settings_fn)(void *, DWORD, void *, DWORD *);
        check(((settings_fn)(*(void ***)lobby_object)[8])(lobby_object, 0, 0, &size) == (HRESULT)0x8877042e, "not lobbied");
        check(((method1)(*(void ***)lobby_object)[2])(lobby_object) == 0, "lobby released");
    }
    create_object(&g_dp);
    check(CALL(0x98, init_fn)(g_dp, 0, 0) == 0, "initialize connection");
    if (*p == 'h') {
        result = host();
    } else if (*p == 'l') {
        result = late();
    } else {
        result = client(*p - '0');
    }
    print("%d failure(s)", result);
    ExitProcess((UINT)result);
    return 0;
}
