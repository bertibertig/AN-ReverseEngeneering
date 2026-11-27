/*
 * annet.dll - replaces DirectPlay in AN.exe by plain TCP/UDP sockets.
 *
 * The game uses a small part of IDirectPlay4A: one session with a server
 * player (id 1, on the host) and one player per machine. This DLL implements
 * that part. It needs neither the DirectPlay feature of Windows nor Wine's
 * incomplete implementation.
 *
 *  - Star topology: every client has one TCP connection to the host, which
 *    relays. Numbered messages are kept until the peer has acknowledged them,
 *    so a broken connection is reopened and continues without loss.
 *  - Finding games: UDP queries to the broadcast address of every adapter, a
 *    multicast group, this computer, and the addresses in
 *    savegames\an-net.ini ([Network] Hosts=, Recent=). The host only answers.
 *  - Network I/O runs in its own thread; the game's calls never wait for the
 *    network, except for joining and the first search.
 *
 * Ports: 47630 (next free up to 47637), TCP and UDP.
 */
#include <winsock2.h>
#include <windows.h>
#include <stdint.h>
#include "../common/anbuild.h"

void (*__xi_a[])(void) = { 0 };
void (*__xi_z[])(void) = { 0 };
void (*__xc_a[])(void) = { 0 };
void (*__xc_z[])(void) = { 0 };
void (*__xt_a[])(void) = { 0 };
void (*__xt_z[])(void) = { 0 };

/* From ws2tcpip.h, which does not compile with every toolchain here. */
#define OPTION_MULTICAST_IF 9
#define OPTION_ADD_MEMBERSHIP 12
#define FLAG_UP 1
#define FLAG_LOOPBACK 4
#define FLAG_MULTICAST 16
union interface_address {
    struct sockaddr_in in;
    uint8_t room[24];
};
struct interface_entry { /* INTERFACE_INFO */
    uint32_t flags;
    union interface_address address, broadcast, mask;
};
struct membership { /* ip_mreq */
    struct in_addr group, adapter;
};
#ifndef SIO_GET_INTERFACE_LIST
#define SIO_GET_INTERFACE_LIST 0x4004747f
#endif
#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET 0x9800000c
#endif

/* GOG, Gold 3.03 and Flexbox do not see each other's games: their object
 * types differ (Gold) or have not been compared (Flexbox v3.0 vs 3.03). */
#define PROTOCOL ((uint8_t)((g_players_patched ? 3 : 2) + (g_build == BUILD_GOLD ? 64 : 0) + \
                            (g_build == BUILD_FLEXBOX ? 128 : 0)))

#define I32(address) (*(volatile int32_t *)AT(address))
#define U8(address) (*(volatile uint8_t *)AT(address))

enum {

    PORT_FIRST = 47630,
    PORT_COUNT = 8,
    MAX_LINKS = 8,
    MAX_PLAYERS = 16,
    MAX_SESSIONS = 32,
    MAX_ADDRESSES = 4,
    MAX_HOSTS = 16,
    MAX_FRAME = 1 << 20,
    MAX_QUEUED = 32 << 20,
    NAME_SIZE = 64,
    PING_MS = 2000,
    SILENCE_MS = 10000,   /* no data: the connection is dead */
    GRACE_GAME_MS = 30000, /* time to reconnect during a game */
    GRACE_LOBBY_MS = 8000,
    CONNECT_MS = 2500,
    JOIN_MS = 10000,
    QUERY_MS = 1000,
    EXPIRE_MS = 4500,
    BROWSE_MS = 600000
};

#define MAGIC 0x314e4e41u /* "ANN1" */
#define DP_FAIL(code) ((HRESULT)(0x88770000u | (code)))
#define DPERR_BUFFERTOOSMALL_ DP_FAIL(30)
#define DPERR_UNSUPPORTED_ ((HRESULT)0x80004001)
#define DPERR_CANTCREATEPLAYER_ DP_FAIL(60)
#define DPERR_NOMESSAGES_ DP_FAIL(190)
#define DPERR_NOSESSIONS_ DP_FAIL(220)
#define DPERR_NOTLOBBIED_ DP_FAIL(1070)
#define DPERR_INVALIDPARAMS_ ((HRESULT)0x80070057)

enum { /* frame types; those from FRAME_NUMBERED on are kept until acknowledged */
    FRAME_HELLO = 1, FRAME_WELCOME, FRAME_REFUSE, FRAME_PING, FRAME_ACK,
    FRAME_NUMBERED = 16,
    FRAME_CREATE = 16, FRAME_CREATED, FRAME_ADD, FRAME_DELETE, FRAME_MESSAGE, FRAME_CHAT, FRAME_BYE, FRAME_TERRAIN
};
enum { KIND_DATA, KIND_CHAT, KIND_ADD, KIND_DELETE };

/* ---------------------------------------------------------------- helpers */

static void copy(void *to, const void *from, int size) {
    uint8_t *t = to;
    const uint8_t *f = from;
    while (size-- > 0) {
        *t++ = *f++;
    }
}

static void zero(void *to, int size) {
    uint8_t *t = to;
    while (size-- > 0) {
        *t++ = 0;
    }
}

static int equal(const void *a, const void *b, int size) {
    const uint8_t *x = a, *y = b;
    while (size-- > 0) {
        if (*x++ != *y++) {
            return 0;
        }
    }
    return 1;
}

static void *allocate(int size) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, (SIZE_T)size); }
static void release(void *p) {
    if (p) {
        HeapFree(GetProcessHeap(), 0, p);
    }
}
static int imin(int a, int b) { return a < b ? a : b; }
static DWORD now(void) { return GetTickCount(); }
/* now(), never 0 and never in the future */
static DWORD stamp(void) { return now() ? now() : 0xffffffffu; }
static int elapsed(DWORD since, DWORD ms) { return now() - since >= ms; }

static uint32_t get32(const uint8_t *p) {
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}
/* Copies a string with a length limit; always terminated. */
static int copy_name(char *to, const char *from, int length) {
    int i;
    length = imin(length, NAME_SIZE - 1);
    for (i = 0; i < length && from[i]; ++i) {
        to[i] = from[i];
    }
    to[i] = 0;
    return i;
}

static CRITICAL_SECTION g_lock;
static uint32_t g_terrain; /* checksum of this machine's terrain, 0 = none */
static char g_ini[MAX_PATH], g_log[MAX_PATH];
static int g_trace, g_in_game;

static void trace(const char *format, ...) {
    char line[600], text[512];
    va_list args;
    HANDLE file;
    DWORD written;
    if (!g_trace) {
        return;
    }
    va_start(args, format);
    wvsprintfA(text, format, args);
    va_end(args);
    wsprintfA(line, "%u [%u] %s\r\n", now(), GetCurrentThreadId(), text);
    file = CreateFileA(g_log, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_ALWAYS, 0, 0);
    if (file != INVALID_HANDLE_VALUE) {
        WriteFile(file, line, (DWORD)lstrlenA(line), &written, 0);
        CloseHandle(file);
    }
}

#include "players.c"

/* ------------------------------------------------------------------- state */

struct message {
    struct message *next;
    int kind;
    uint32_t from, to; /* ADD/DELETE: player in from */
    int size;
    uint8_t data[1];
};

struct link;

struct player {
    int used, local, dead;
    uint32_t id;
    struct link *link; /* host: owner of a remote player */
    HANDLE event;
    char name[NAME_SIZE];
    struct message *first, *last;
};

struct frame {
    struct frame *next;
    int size;
    uint8_t data[1]; /* length, type, payload */
};

struct link {
    int used, up, greeted, lost, bye;
    SOCKET socket;
    uint32_t token;
    uint32_t sent, received, acked, ack_sent; /* numbered frames */
    struct frame *first, *last; /* kept until acknowledged */
    int queued;
    uint8_t *out, *in;
    int out_size, out_room, in_size, in_room;
    DWORD heard, spoke, down_since;
};

struct session {
    int used;
    uint8_t guid[16];
    struct sockaddr_in addresses[MAX_ADDRESSES];
    int address_count;
    int current, max;
    char name[NAME_SIZE];
    DWORD seen;
};

static struct player g_players[MAX_PLAYERS];
static struct link g_links[MAX_LINKS]; /* client: only [0] */
static struct session g_sessions[MAX_SESSIONS];
static int g_open, g_host, g_ended;
static uint8_t g_guid[16];
static char g_session_name[NAME_SIZE];
static int g_max_players;
static uint32_t g_next_id, g_next_token;
static SOCKET g_listen = INVALID_SOCKET, g_answer = INVALID_SOCKET, g_query = INVALID_SOCKET;
static int g_tcp_port;
static HANDLE g_reply_event;
static uint32_t g_created_id;
static int g_create_done, g_refused;
static DWORD g_browse, g_last_query;
static int g_browsing;
static struct in_addr g_hosts[MAX_HOSTS];
static int g_host_count;

/* client: connecting in the network thread */
static struct sockaddr_in g_targets[MAX_ADDRESSES];
static int g_target_count, g_target, g_connecting, g_refusals;
static DWORD g_connect_since, g_next_attempt;

static int game_running(void) { return g_in_game && U8(0x004b3b34) != 0; }

static void set_nonblocking(SOCKET s) {
    u_long on = 1;
    ioctlsocket(s, FIONBIO, &on);
}

static void close_socket(SOCKET *s) {
    if (*s != INVALID_SOCKET) {
        closesocket(*s);
        *s = INVALID_SOCKET;
    }
}

/* -------------------------------------------------------- players, inbox */

static struct player *find_player(uint32_t id) {
    int i;
    for (i = 0; i < MAX_PLAYERS; ++i) {
        if (g_players[i].used && !g_players[i].dead && g_players[i].id == id) {
            return &g_players[i];
        }
    }
    return 0;
}

static int player_count(void) {
    int i, count = 0;
    for (i = 0; i < MAX_PLAYERS; ++i) {
        count += g_players[i].used && !g_players[i].dead;
    }
    return count;
}

static struct player *add_player(uint32_t id, const char *name, int length, struct link *link, int local) {
    int i;
    for (i = 0; i < MAX_PLAYERS; ++i) {
        struct player *p = &g_players[i];
        if (!p->used) {
            zero(p, sizeof(*p));
            p->used = 1;
            p->id = id;
            p->link = link;
            p->local = local;
            copy_name(p->name, name, length);
            return p;
        }
    }
    return 0;
}

static void clear_player(struct player *p) {
    while (p->first) {
        struct message *m = p->first;
        p->first = m->next;
        release(m);
    }
    if (p->event) {
        CloseHandle(p->event);
    }
    zero(p, sizeof(*p));
}

static void enqueue(struct player *p, int kind, uint32_t from, uint32_t to, const void *data, int size) {
    struct message *m = allocate((int)sizeof(*m) + size + 1);
    if (!m) {
        return;
    }
    m->kind = kind;
    m->from = from;
    m->to = to;
    m->size = size;
    copy(m->data, data, size);
    if (p->last) {
        p->last->next = m;
    } else {
        p->first = m;
    }
    p->last = m;
    if (p->event) {
        SetEvent(p->event);
    }
}

/* To every local player that the message is meant for. */
static void deliver(int kind, uint32_t from, uint32_t to, const void *data, int size) {
    int i;
    for (i = 0; i < MAX_PLAYERS; ++i) {
        struct player *p = &g_players[i];
        if (p->used && p->local && !p->dead && (to ? p->id == to : p->id != from)) {
            enqueue(p, kind, from, to, data, size);
        }
    }
}

/* ------------------------------------------------------------------ links */

static void link_down(struct link *l, const char *why) {
    if (l->socket != INVALID_SOCKET) {
        trace("link %d down: %s (error %d)", (int)(l - g_links), why, WSAGetLastError());
        close_socket(&l->socket);
    }
    if (l->up || l->down_since == 0) {
        l->down_since = stamp();
    }
    l->up = l->greeted = 0;
    l->in_size = l->out_size = 0;
    if (!g_host) {
        g_connecting = 0;
        g_next_attempt = now() + 500;
    }
}

static void free_link(struct link *l) {
    close_socket(&l->socket);
    while (l->first) {
        struct frame *f = l->first;
        l->first = f->next;
        release(f);
    }
    release(l->out);
    release(l->in);
    zero(l, sizeof(*l));
    l->socket = INVALID_SOCKET;
}

static int reserve(uint8_t **buffer, int *room, int size) {
    uint8_t *bigger;
    int wanted = *room ? *room : 65536;
    if (size <= *room) {
        return 1;
    }
    while (wanted < size) {
        wanted *= 2;
    }
    bigger = *buffer ? HeapReAlloc(GetProcessHeap(), 0, *buffer, (SIZE_T)wanted)
                     : HeapAlloc(GetProcessHeap(), 0, (SIZE_T)wanted);
    if (!bigger) {
        return 0;
    }
    *buffer = bigger;
    *room = wanted;
    return 1;
}

static void flush(struct link *l) {
    while (l->up && l->out_size > 0) {
        int n = send(l->socket, (char *)l->out, l->out_size, 0);
        if (n > 0) {
            copy(l->out, l->out + n, l->out_size - n); /* moves down, so forward copying is safe */
            l->out_size -= n;
            l->spoke = now();
        } else {
            if (WSAGetLastError() != WSAEWOULDBLOCK) {
                link_down(l, "send");
            }
            return;
        }
    }
}

static void put_out(struct link *l, const uint8_t *data, int size) {
    if (!l->up) {
        return;
    }
    if (l->out_size + size > MAX_QUEUED || !reserve(&l->out, &l->out_room, l->out_size + size)) {
        link_down(l, "send buffer full");
        return;
    }
    copy(l->out + l->out_size, data, size);
    l->out_size += size;
}

/* payload = head followed by body */
static void send_frame(struct link *l, int type, const void *head, int head_size, const void *body, int body_size) {
    int size = 5 + head_size + body_size;
    struct frame *f;
    if (!l->used || l->lost) {
        return;
    }
    f = allocate((int)sizeof(*f) + size);
    if (!f) {
        return;
    }
    f->size = size;
    put32(f->data, (uint32_t)(size - 4));
    f->data[4] = (uint8_t)type;
    copy(f->data + 5, head, head_size);
    copy(f->data + 5 + head_size, body, body_size);
    if (type >= FRAME_NUMBERED) {
        l->sent++;
        l->queued += size;
        if (l->last) {
            l->last->next = f;
        } else {
            l->first = f;
        }
        l->last = f;
        if (l->queued > MAX_QUEUED) {
            l->lost = 1; /* the peer does not read any more */
        }
        /* Until the greeting is done, the resend of the greeting sends it. */
        if (l->greeted) {
            put_out(l, f->data, size);
            flush(l);
        }
    } else {
        put_out(l, f->data, size);
        flush(l);
        release(f);
    }
}

static void acknowledged(struct link *l, uint32_t count) {
    while (l->first && l->acked < count) {
        struct frame *f = l->first;
        l->first = f->next;
        if (!l->first) {
            l->last = 0;
        }
        l->queued -= f->size;
        l->acked++;
        release(f);
    }
}

/* After (re)connecting: repeat what the peer has not received. */
static void resend(struct link *l) {
    struct frame *f;
    l->greeted = 1;
    for (f = l->first; f; f = f->next) {
        put_out(l, f->data, f->size);
    }
    flush(l);
}

static void to_links(int type, const void *head, int head_size, const void *body, int body_size, struct link *except) {
    int i;
    for (i = 0; i < MAX_LINKS; ++i) {
        if (g_links[i].used && &g_links[i] != except) {
            send_frame(&g_links[i], type, head, head_size, body, body_size);
        }
    }
}

/* Message or chat: from a local player (origin = 0) or received. */
static void route(int type, uint32_t from, uint32_t to, const void *data, int size, struct link *origin) {
    uint8_t head[8];
    put32(head, from);
    put32(head + 4, to);
    deliver(type == FRAME_CHAT ? KIND_CHAT : KIND_DATA, from, to, data, size);
    if (!g_host) {
        if (!origin && !(to && find_player(to) && find_player(to)->local)) {
            send_frame(&g_links[0], type, head, 8, data, size);
        }
    } else if (to == 0) {
        to_links(type, head, 8, data, size, origin);
    } else {
        struct player *p = find_player(to);
        if (p && !p->local && p->link) {
            send_frame(p->link, type, head, 8, data, size);
        }
    }
}

/* Player removed. Local players get the system message; the host tells all. */
static void remove_player(struct player *p, struct link *origin, int tell_itself) {
    uint8_t id[4];
    uint32_t value = p->id;
    put32(id, value);
    trace("player %u (%s) removed", value, p->name);
    if (p->local && tell_itself) {
        enqueue(p, KIND_DELETE, value, 0, p->name, lstrlenA(p->name));
    }
    if (p->local) {
        p->dead = !tell_itself;
    }
    deliver(KIND_DELETE, value, 0, p->name, lstrlenA(p->name));
    if (g_host || p->local) {
        to_links(FRAME_DELETE, id, 4, 0, 0, origin);
    }
    if (p->local) {
        p->dead = 1; /* messages stay readable until Close */
    } else {
        clear_player(p);
    }
}

static void link_lost(struct link *l) {
    int i;
    trace("link %d lost", (int)(l - g_links));
    if (g_host) {
        for (i = 0; i < MAX_PLAYERS; ++i) {
            if (g_players[i].used && !g_players[i].local && g_players[i].link == l) {
                remove_player(&g_players[i], l, 0);
            }
        }
        free_link(l);
    } else {
        g_ended = 1;
        /* Everybody else is gone; the server player last. */
        for (i = 0; i < MAX_PLAYERS; ++i) {
            if (g_players[i].used && !g_players[i].local && g_players[i].id != 1) {
                remove_player(&g_players[i], l, 0);
            }
        }
        if (find_player(1)) {
            remove_player(find_player(1), l, 0);
        }
        free_link(l);
        SetEvent(g_reply_event);
    }
}

/* --------------------------------------------------------------- protocol */

static void send_add(struct link *l, const struct player *p) {
    uint8_t id[4];
    put32(id, p->id);
    send_frame(l, FRAME_ADD, id, 4, p->name, lstrlenA(p->name));
}

static void announce_player(struct player *p, struct link *owner) {
    int i;
    trace("player %u (%s) added", p->id, p->name);
    for (i = 0; i < MAX_LINKS; ++i) {
        if (g_links[i].used && &g_links[i] != owner) {
            send_add(&g_links[i], p);
        }
    }
    deliver(KIND_ADD, p->id, 0, p->name, lstrlenA(p->name));
}

static void refuse(struct link *l, const char *why) {
    trace("connection refused: %s", why);
    send_frame(l, FRAME_REFUSE, 0, 0, 0, 0);
    free_link(l);
}

/* The host got a greeting on the new connection l. */
static void host_greeting(struct link *l, const uint8_t *p, int size) {
    uint8_t reply[12];
    uint32_t token, has;
    int i;
    if (size < 32 || get32(p) != MAGIC || get32(p + 4) != PROTOCOL || !equal(p + 8, g_guid, 16)) {
        refuse(l, "other session or version");
        return;
    }
    token = get32(p + 24);
    has = get32(p + 28); /* p is gone when the link is replaced */
    if (token) {
        struct link *old = 0;
        for (i = 0; i < MAX_LINKS; ++i) {
            if (g_links[i].used && &g_links[i] != l && g_links[i].token == token) {
                old = &g_links[i];
            }
        }
        if (!old) {
            refuse(l, "unknown token");
            return;
        }
        /* Continue the old link on the new socket. */
        close_socket(&old->socket);
        old->socket = l->socket;
        l->socket = INVALID_SOCKET;
        free_link(l);
        l = old;
        l->in_size = l->out_size = 0;
        l->up = 1;
        l->down_since = 0;
        l->heard = l->spoke = now();
    } else {
        if (g_ended || game_running() || player_count() >= g_max_players) {
            refuse(l, "game full or running");
            return;
        }
        l->token = ++g_next_token * 2654435761u ^ now();
        if (!l->token) {
            l->token = 1;
        }
        for (i = 0; i < MAX_PLAYERS; ++i) {
            if (g_players[i].used && !g_players[i].dead) {
                send_add(l, &g_players[i]);
            }
        }
    }
    trace("link %d greeted, token %u, peer has %u", (int)(l - g_links), l->token, has);
    acknowledged(l, has);
    put32(reply, l->token);
    put32(reply + 4, l->received);
    put32(reply + 8, (uint32_t)g_max_players);
    send_frame(l, FRAME_WELCOME, reply, 12, 0, 0);
    l->ack_sent = l->received;
    resend(l);
}

static void client_greeting(struct link *l) {
    uint8_t hello[32];
    put32(hello, MAGIC);
    put32(hello + 4, PROTOCOL);
    copy(hello + 8, g_guid, 16);
    put32(hello + 24, l->token);
    put32(hello + 28, l->received);
    send_frame(l, FRAME_HELLO, hello, 32, 0, 0);
}

static void handle_frame(struct link *l, int type, const uint8_t *p, int size) {
    if (!l->greeted) {
        if (g_host && type == FRAME_HELLO) {
            host_greeting(l, p, size);
        } else if (!g_host && type == FRAME_WELCOME && size >= 12) {
            l->token = get32(p);
            acknowledged(l, get32(p + 4));
            g_max_players = (int)get32(p + 8);
            l->down_since = 0;
            g_refusals = 0;
            trace("connected to the host, token %u", l->token);
            resend(l);
            SetEvent(g_reply_event);
        } else if (!g_host && type == FRAME_REFUSE) {
            trace("host refused");
            g_refused = 1;
            l->lost = 1;
        } else {
            link_down(l, "unexpected frame");
        }
        return;
    }
    if (type >= FRAME_NUMBERED) {
        l->received++;
    }
    switch (type) {
    case FRAME_ACK:
        if (size >= 4) {
            acknowledged(l, get32(p));
        }
        break;
    case FRAME_CREATE:
        if (g_host) {
            uint8_t id[4];
            struct player *player = 0;
            if (!g_ended && player_count() < g_max_players && !game_running()) {
                player = add_player(g_next_id++, (const char *)p, size, l, 0);
            }
            put32(id, player ? player->id : 0);
            send_frame(l, FRAME_CREATED, id, 4, 0, 0);
            if (player) {
                announce_player(player, l);
            }
        }
        break;
    case FRAME_CREATED:
        if (!g_host && size >= 4) {
            /* Added here, so that no message for it can arrive too early. */
            g_created_id = get32(p);
            if (g_created_id) {
                int i;
                for (i = 0; i < MAX_PLAYERS; ++i) {
                    if (g_players[i].used && g_players[i].local && g_players[i].id == 0) {
                        g_players[i].id = g_created_id;
                        g_players[i].dead = 0;
                        break;
                    }
                }
            }
            g_create_done = 1;
            SetEvent(g_reply_event);
        }
        break;
    case FRAME_ADD:
        if (!g_host && size >= 4 && !find_player(get32(p))) {
            struct player *player = add_player(get32(p), (const char *)p + 4, size - 4, l, 0);
            if (player) {
                announce_player(player, l);
            }
        }
        break;
    case FRAME_DELETE:
        if (size >= 4) {
            struct player *player = find_player(get32(p));
            if (player && (!g_host || player->link == l)) {
                remove_player(player, l, 1);
            }
        }
        break;
    case FRAME_MESSAGE:
    case FRAME_CHAT:
        if (size >= 8) {
            route(type, get32(p), get32(p + 4), p + 8, size - 8, l);
        }
        break;
    case FRAME_TERRAIN:
        if (g_host && size >= 4) {
            if (get32(p) != g_terrain) {
                trace("DESYNC: terrain of link %d is %08x, ours is %08x", (int)(l - g_links), get32(p), g_terrain);
            } else {
                trace("terrain of link %d is the same", (int)(l - g_links));
            }
        }
        break;
    case FRAME_BYE:
        l->bye = l->lost = 1;
        break;
    }
}

static void read_link(struct link *l) {
    SOCKET s = l->socket;
    int rounds;
    for (rounds = 0; rounds < 16 && l->up && l->socket == s; ++rounds) {
        int n, at = 0;
        if (!reserve(&l->in, &l->in_room, l->in_size + 65536)) {
            link_down(l, "memory");
            return;
        }
        n = recv(l->socket, (char *)l->in + l->in_size, 65536, 0);
        if (n == 0) {
            link_down(l, "closed by peer");
            return;
        }
        if (n < 0) {
            if (WSAGetLastError() != WSAEWOULDBLOCK) {
                link_down(l, "receive");
            }
            return;
        }
        l->heard = now();
        l->in_size += n;
        while (l->in_size - at >= 5) {
            uint32_t size = get32(l->in + at);
            if (size < 1 || size > MAX_FRAME) {
                link_down(l, "bad frame");
                return;
            }
            if ((uint32_t)(l->in_size - at) < 4 + size) {
                break;
            }
            if (!l->greeted && g_host && l->in[at + 4] == FRAME_HELLO) {
                /* May continue as another link; nothing follows a greeting
                 * before the answer, so the rest of the buffer is empty. */
                handle_frame(l, FRAME_HELLO, l->in + at + 5, (int)size - 1);
                l->in_size = 0;
                return;
            }
            handle_frame(l, l->in[at + 4], l->in + at + 5, (int)size - 1);
            if (!l->up || l->lost || l->socket != s) {
                return;
            }
            at += 4 + (int)size;
        }
        copy(l->in, l->in + at, l->in_size - at); /* moves down, so forward copying is safe */
        l->in_size -= at;
        if (l->received - l->ack_sent >= 32) {
            uint8_t count[4];
            put32(count, l->received);
            l->ack_sent = l->received;
            send_frame(l, FRAME_ACK, count, 4, 0, 0);
        }
        if (n < 65536) {
            return;
        }
    }
}

static void prepare_socket(SOCKET s) {
    BOOL on = TRUE;
    set_nonblocking(s);
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (char *)&on, sizeof(on));
    setsockopt(s, SOL_SOCKET, SO_KEEPALIVE, (char *)&on, sizeof(on));
}

static void accept_links(void) {
    SOCKET s;
    while ((s = accept(g_listen, 0, 0)) != INVALID_SOCKET) {
        int i;
        prepare_socket(s);
        for (i = 0; i < MAX_LINKS && g_links[i].used; ++i) {
        }
        if (i == MAX_LINKS) {
            closesocket(s);
            continue;
        }
        free_link(&g_links[i]);
        g_links[i].used = g_links[i].up = 1;
        g_links[i].socket = s;
        g_links[i].heard = g_links[i].spoke = now();
        trace("link %d accepted", i);
    }
}

/* Client: keep the one connection to the host. */
static void start_connect(void) {
    struct link *l = &g_links[0];
    struct sockaddr_in *to = &g_targets[g_target % g_target_count];
    SOCKET s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == INVALID_SOCKET) {
        g_next_attempt = now() + 500;
        return;
    }
    prepare_socket(s);
    trace("connecting to %s:%d", inet_ntoa(to->sin_addr), ntohs(to->sin_port));
    l->socket = s;
    g_connecting = 1;
    g_connect_since = now();
    if (connect(s, (struct sockaddr *)to, sizeof(*to)) != 0 && WSAGetLastError() != WSAEWOULDBLOCK) {
        link_down(l, "connect");
        g_target++;
    }
}

static void maintain_links(void) {
    int i;
    for (i = 0; i < MAX_LINKS; ++i) {
        struct link *l = &g_links[i];
        if (!l->used) {
            continue;
        }
        if (l->up && elapsed(l->heard, SILENCE_MS)) {
            link_down(l, "silence");
        }
        if (l->up && l->greeted) {
            if (l->received != l->ack_sent || elapsed(l->spoke, PING_MS)) {
                uint8_t count[4];
                put32(count, l->received);
                l->ack_sent = l->received;
                send_frame(l, FRAME_ACK, count, 4, 0, 0);
            }
            flush(l);
        }
        if (!l->up && !l->lost && l->down_since) {
            DWORD grace = game_running() ? GRACE_GAME_MS : GRACE_LOBBY_MS;
            if (l->token == 0) {
                grace = g_host ? 0 : JOIN_MS;
            }
            if (elapsed(l->down_since, grace) || (!g_host && l->token && g_refusals >= 8)) {
                l->lost = 1;
            }
        }
        if (l->lost) {
            link_lost(l);
            continue;
        }
        if (!g_host && !l->up && !g_ended) {
            if (g_connecting && elapsed(g_connect_since, CONNECT_MS)) {
                link_down(l, "connect timeout");
                g_target++;
            } else if (!g_connecting && (int)(now() - g_next_attempt) >= 0) {
                start_connect();
            }
        }
    }
}

/* ------------------------------------------------------------------ search */

static void add_host(const char *name) {
    struct in_addr address;
    struct hostent *entry;
    int i;
    address.s_addr = inet_addr(name);
    if (address.s_addr == INADDR_NONE) {
        entry = gethostbyname(name);
        if (!entry || entry->h_addrtype != AF_INET) {
            trace("cannot resolve %s", name);
            return;
        }
        copy(&address, entry->h_addr_list[0], 4);
    }
    EnterCriticalSection(&g_lock);
    for (i = 0; i < g_host_count && g_hosts[i].s_addr != address.s_addr; ++i) {
    }
    if (i == g_host_count && g_host_count < MAX_HOSTS) {
        g_hosts[g_host_count++] = address;
    }
    LeaveCriticalSection(&g_lock);
}

/* Addresses from the settings; may wait for DNS, hence a thread of its own. */
static DWORD WINAPI load_hosts(LPVOID unused) {
    static const char *const keys[] = { "Hosts", "Recent" };
    int k;
    (void)unused;
    for (k = 0; k < 2; ++k) {
        char text[512], *p = text;
        GetPrivateProfileStringA("Network", keys[k], "", text, sizeof(text), g_ini);
        while (*p) {
            char *start;
            char end;
            while (*p == ' ' || *p == ',' || *p == ';') {
                ++p;
            }
            start = p;
            while (*p && *p != ' ' && *p != ',' && *p != ';') {
                ++p;
            }
            end = *p;
            *p = 0;
            if (*start) {
                add_host(start);
            }
            if (end) {
                ++p;
            }
        }
    }
    return 0;
}

/* Remember the host, so that it is found where broadcasts do not arrive. */
static void remember_host(const struct sockaddr_in *address) {
    char text[512], name[32];
    int length, size;
    char *p;
    if ((ntohl(address->sin_addr.s_addr) >> 24) == 127) {
        return;
    }
    lstrcpynA(name, inet_ntoa(address->sin_addr), sizeof(name));
    length = lstrlenA(name);
    lstrcpyA(text, name);
    size = length;
    {
        char old[256];
        int count = 1;
        GetPrivateProfileStringA("Network", "Recent", "", old, sizeof(old), g_ini);
        for (p = old; *p && count < 5;) {
            char *start = p;
            int n;
            while (*p && *p != ',') {
                ++p;
            }
            n = (int)(p - start);
            if (*p) {
                ++p;
            }
            if (n > 0 && !(n == length && equal(start, name, n))) {
                text[size++] = ',';
                copy(text + size, start, n);
                size += n;
                text[size] = 0;
                ++count;
            }
        }
    }
    WritePrivateProfileStringA("Network", "Recent", text, g_ini);
}

static void query_to(uint32_t address_net) {
    uint8_t packet[8];
    struct sockaddr_in to;
    int i;
    put32(packet, MAGIC);
    packet[4] = 'Q';
    packet[5] = PROTOCOL;
    packet[6] = packet[7] = 0;
    zero(&to, sizeof(to));
    to.sin_family = AF_INET;
    to.sin_addr.s_addr = address_net;
    for (i = 0; i < PORT_COUNT; ++i) {
        to.sin_port = htons((u_short)(PORT_FIRST + i));
        sendto(g_query, (char *)packet, 8, 0, (struct sockaddr *)&to, sizeof(to));
    }
}

#define GROUP_ADDRESS 0xeffd2f0eu /* 239.253.47.14 */

static int interface_list(struct interface_entry *list, int count, SOCKET s) {
    DWORD size = 0;
    if (WSAIoctl(s, SIO_GET_INTERFACE_LIST, 0, 0, list, (DWORD)(count * (int)sizeof(*list)), &size, 0, 0) != 0) {
        return 0;
    }
    return (int)(size / sizeof(*list));
}

static void send_queries(void) {
    static struct interface_entry list[32];
    int i, count;
    if (g_query == INVALID_SOCKET) {
        BOOL on = TRUE, off = FALSE;
        DWORD size;
        struct sockaddr_in any;
        g_query = socket(AF_INET, SOCK_DGRAM, 0);
        if (g_query == INVALID_SOCKET) {
            return;
        }
        zero(&any, sizeof(any));
        any.sin_family = AF_INET;
        bind(g_query, (struct sockaddr *)&any, sizeof(any));
        set_nonblocking(g_query);
        setsockopt(g_query, SOL_SOCKET, SO_BROADCAST, (char *)&on, sizeof(on));
        WSAIoctl(g_query, SIO_UDP_CONNRESET, &off, sizeof(off), 0, 0, &size, 0, 0);
    }
    query_to(htonl(0x7f000001));
    query_to(0xffffffffu);
    /* Windows sends 255.255.255.255 through one adapter only. */
    count = interface_list(list, 32, g_query);
    for (i = 0; i < count; ++i) {
        uint32_t address = list[i].address.in.sin_addr.s_addr;
        uint32_t mask = list[i].mask.in.sin_addr.s_addr;
        if (!(list[i].flags & FLAG_UP) || (list[i].flags & FLAG_LOOPBACK) || address == 0) {
            continue;
        }
        if (mask != 0xffffffffu && mask != 0) {
            query_to(address | ~mask);
        }
        if (list[i].flags & FLAG_MULTICAST) {
            setsockopt(g_query, IPPROTO_IP, OPTION_MULTICAST_IF, (char *)&address, 4);
            query_to(htonl(GROUP_ADDRESS));
        }
    }
    for (i = 0; i < g_host_count; ++i) {
        query_to(g_hosts[i].s_addr);
    }
}

static void open_answer_socket(void) {
    static struct interface_entry list[32];
    struct sockaddr_in address;
    BOOL on = TRUE, off = FALSE;
    DWORD size;
    int i, count;
    zero(&address, sizeof(address));
    address.sin_family = AF_INET;
    g_answer = socket(AF_INET, SOCK_DGRAM, 0);
    g_listen = socket(AF_INET, SOCK_STREAM, 0);
    setsockopt(g_answer, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (char *)&on, sizeof(on));
    setsockopt(g_listen, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (char *)&on, sizeof(on));
    for (i = 0; i < PORT_COUNT; ++i) {
        address.sin_port = htons((u_short)(PORT_FIRST + i));
        if (bind(g_answer, (struct sockaddr *)&address, sizeof(address)) == 0) {
            break;
        }
    }
    if (i == PORT_COUNT) {
        trace("no free UDP port");
        close_socket(&g_answer);
        i = 0;
    }
    /* Same number for TCP; a higher or any free one while that is taken. */
    for (; i <= PORT_COUNT; ++i) {
        address.sin_port = i < PORT_COUNT ? htons((u_short)(PORT_FIRST + i)) : 0;
        if (bind(g_listen, (struct sockaddr *)&address, sizeof(address)) == 0) {
            break;
        }
    }
    {
        int length = sizeof(address);
        getsockname(g_listen, (struct sockaddr *)&address, &length);
        g_tcp_port = ntohs(address.sin_port);
    }
    if (i > PORT_COUNT || listen(g_listen, 8) != 0) {
        trace("cannot listen: %d", WSAGetLastError());
        close_socket(&g_listen);
        close_socket(&g_answer);
        return;
    }
    set_nonblocking(g_listen);
    if (g_answer != INVALID_SOCKET) {
        set_nonblocking(g_answer);
        WSAIoctl(g_answer, SIO_UDP_CONNRESET, &off, sizeof(off), 0, 0, &size, 0, 0);
        count = interface_list(list, 32, g_answer);
        for (i = 0; i < count; ++i) {
            struct membership group;
            group.group.s_addr = htonl(GROUP_ADDRESS);
            group.adapter = list[i].address.in.sin_addr;
            if (list[i].flags & FLAG_UP) {
                setsockopt(g_answer, IPPROTO_IP, OPTION_ADD_MEMBERSHIP, (char *)&group, sizeof(group));
            }
        }
    }
    trace("hosting on TCP port %d", g_tcp_port);
}

static void answer_queries(void) {
    uint8_t packet[256];
    struct sockaddr_in from;
    int rounds;
    for (rounds = 0; rounds < 64; ++rounds) {
        int length = sizeof(from), n, name;
        n = recvfrom(g_answer, (char *)packet, sizeof(packet), 0, (struct sockaddr *)&from, &length);
        if (n < 0) {
            if (WSAGetLastError() == WSAEWOULDBLOCK) {
                return;
            }
            continue; /* e.g. an ICMP error of an earlier answer */
        }
        if (n != 8 || get32(packet) != MAGIC || packet[4] != 'Q' || packet[5] != PROTOCOL) {
            continue;
        }
        if (!g_open || g_ended || game_running() || player_count() >= g_max_players) {
            continue;
        }
        packet[4] = 'R';
        put32(packet + 8, (uint32_t)g_tcp_port);
        packet[12] = (uint8_t)player_count();
        packet[13] = (uint8_t)g_max_players;
        copy(packet + 16, g_guid, 16);
        packet[14] = packet[15] = 0;
        name = lstrlenA(g_session_name);
        copy(packet + 32, g_session_name, name);
        sendto(g_answer, (char *)packet, 32 + name, 0, (struct sockaddr *)&from, length);
    }
}

static int g_list_changed;

static void read_answers(void) {
    uint8_t packet[256];
    struct sockaddr_in from;
    int rounds, i;
    for (rounds = 0; rounds < 256; ++rounds) {
        struct session *s = 0;
        char name[NAME_SIZE];
        int length = sizeof(from), n;
        n = recvfrom(g_query, (char *)packet, sizeof(packet), 0, (struct sockaddr *)&from, &length);
        if (n < 0) {
            if (WSAGetLastError() == WSAEWOULDBLOCK) {
                return;
            }
            continue;
        }
        if (n < 32 || get32(packet) != MAGIC || packet[4] != 'R' || packet[5] != PROTOCOL) {
            continue;
        }
        for (i = 0; i < MAX_SESSIONS; ++i) {
            if (g_sessions[i].used && equal(g_sessions[i].guid, packet + 16, 16)) {
                s = &g_sessions[i];
                break;
            }
        }
        for (i = 0; !s && i < MAX_SESSIONS; ++i) {
            if (!g_sessions[i].used) {
                s = &g_sessions[i];
                zero(s, sizeof(*s));
                s->used = 1;
                copy(s->guid, packet + 16, 16);
                g_list_changed = 1;
                trace("found a game at %s", inet_ntoa(from.sin_addr));
            }
        }
        if (!s) {
            continue;
        }
        zero(name, sizeof(name));
        copy_name(name, (char *)packet + 32, n - 32);
        if (s->current != packet[12] || s->max != packet[13] || lstrcmpA(name, s->name) != 0) {
            g_list_changed = 1;
        }
        s->current = packet[12];
        s->max = packet[13];
        copy(s->name, name, NAME_SIZE);
        s->seen = now();
        from.sin_port = htons((u_short)get32(packet + 8));
        for (i = 0; i < s->address_count; ++i) {
            if (s->addresses[i].sin_addr.s_addr == from.sin_addr.s_addr) {
                break;
            }
        }
        if (i < MAX_ADDRESSES) {
            s->addresses[i] = from;
            s->address_count = i < s->address_count ? s->address_count : i + 1;
        }
    }
}

static void maintain_search(void) {
    int i;
    if (!g_browsing) {
        return;
    }
    if (g_open || elapsed(g_browse, BROWSE_MS)) {
        g_browsing = 0;
        return;
    }
    if (elapsed(g_last_query, QUERY_MS)) {
        g_last_query = now();
        send_queries();
    }
    for (i = 0; i < MAX_SESSIONS; ++i) {
        if (g_sessions[i].used && elapsed(g_sessions[i].seen, EXPIRE_MS)) {
            g_sessions[i].used = 0;
            g_list_changed = 1;
        }
    }
}

/* ---------------------------------------------------------- network thread */

static DWORD g_hold_until; /* see "player lost while loading"; 0: no hold */

static DWORD WINAPI network(LPVOID unused) {
    (void)unused;
    for (;;) {
        fd_set reads, writes, errors;
        struct timeval wait;
        int i, any = 0;
        FD_ZERO(&reads);
        FD_ZERO(&writes);
        FD_ZERO(&errors);
        EnterCriticalSection(&g_lock);
        if (g_answer != INVALID_SOCKET) {
            FD_SET(g_answer, &reads);
            any = 1;
        }
        if (g_listen != INVALID_SOCKET) {
            FD_SET(g_listen, &reads);
            any = 1;
        }
        if (g_query != INVALID_SOCKET) {
            FD_SET(g_query, &reads);
            any = 1;
        }
        for (i = 0; i < MAX_LINKS; ++i) {
            struct link *l = &g_links[i];
            if (!l->used || l->socket == INVALID_SOCKET) {
                continue;
            }
            any = 1;
            if (l->up) {
                FD_SET(l->socket, &reads);
                if (l->out_size) {
                    FD_SET(l->socket, &writes);
                }
            } else if (g_connecting) {
                FD_SET(l->socket, &writes);
                FD_SET(l->socket, &errors);
            }
        }
        LeaveCriticalSection(&g_lock);
        wait.tv_sec = 0;
        wait.tv_usec = 10000;
        if (!any) {
            Sleep(10);
            FD_ZERO(&reads);
        } else if (select(0, &reads, &writes, &errors, &wait) < 0) {
            /* a socket was closed by the game's thread meanwhile */
            FD_ZERO(&reads);
            FD_ZERO(&writes);
            FD_ZERO(&errors);
            Sleep(1);
        }
        EnterCriticalSection(&g_lock);
        if (g_hold_until && (int)(now() - g_hold_until) >= 0) {
            struct player *server = find_player(1);
            g_hold_until = 0;
            if (server && server->event) {
                SetEvent(server->event);
            }
        }
        if (g_answer != INVALID_SOCKET && FD_ISSET(g_answer, &reads)) {
            answer_queries();
        }
        if (g_query != INVALID_SOCKET && FD_ISSET(g_query, &reads)) {
            read_answers();
        }
        if (g_listen != INVALID_SOCKET && FD_ISSET(g_listen, &reads)) {
            accept_links();
        }
        for (i = 0; i < MAX_LINKS; ++i) {
            struct link *l = &g_links[i];
            if (!l->used || l->socket == INVALID_SOCKET) {
                continue;
            }
            if (l->up) {
                if (FD_ISSET(l->socket, &reads)) {
                    read_link(l);
                }
            } else if (!g_host && g_connecting) {
                if (FD_ISSET(l->socket, &errors)) {
                    link_down(l, "connection refused");
                    g_refusals++;
                    g_target++;
                } else if (FD_ISSET(l->socket, &writes)) {
                    g_connecting = 0;
                    l->up = 1;
                    l->heard = l->spoke = now();
                    client_greeting(l);
                }
            }
        }
        if (g_open) {
            maintain_links();
        }
        maintain_search();
        LeaveCriticalSection(&g_lock);
    }
    return 0;
}

static int start(void) {
    static int started;
    int i, ok;
    EnterCriticalSection(&g_lock);
    if (!started) {
        WSADATA data;
        started = WSAStartup(0x0202, &data) == 0 ? 1 : -1;
        for (i = 0; i < MAX_LINKS; ++i) {
            g_links[i].socket = INVALID_SOCKET;
        }
        if (started > 0) {
            HANDLE thread, hosts = CreateThread(0, 0, load_hosts, 0, 0, 0);
            if (hosts) {
                CloseHandle(hosts);
            }
            thread = CreateThread(0, 0, network, 0, 0, 0);
            if (thread) {
                CloseHandle(thread);
            }
        }
    }
    ok = started > 0;
    LeaveCriticalSection(&g_lock);
    return ok;
}

/* ----------------------------------------------------- terrain comparison */

/* Only the host simulates; it sends the results as a stream of events. The one
 * thing every machine computes itself is the terrain, from a seed in message
 * 0xfd. Compare a checksum of it once per game (map object at 0x004b3944:
 * tiles at +9, 8 bytes each, height at +4, ground at +7; edge length at +0x15).
 * The Gold builds have 5 more bytes in front: tiles at +0x0e, edge at +0x1a. */
static int g_terrain_pending;    /* client: seed received, generated next */

static void take_terrain(void) {
    const uint8_t *map = (const uint8_t *)(uintptr_t)(uint32_t)I32(0x004b3944);
    const uint8_t *tile;
    uint32_t hash = 2166136261u;
    int i, count, shift = g_build == BUILD_GOG ? 0 : 5;
    if (!g_in_game || !map) {
        return;
    }
    tile = *(const uint8_t *const *)(map + 9 + shift);
    count = *(const int *)(map + 0x15 + shift);
    if (!tile || count <= 0 || count > 2048) {
        return;
    }
    count *= count;
    for (i = 0; i < count; ++i, tile += 8) {
        hash = (hash ^ (uint32_t)(tile[4] | tile[5] << 8 | tile[7] << 16)) * 16777619u;
    }
    g_terrain = hash ? hash : 1;
    trace("terrain %d tiles, checksum %08x, seed %08x", count, g_terrain, (uint32_t)I32(0x004b0030));
    if (g_trace) {
        char name[MAX_PATH + 16];
        HANDLE file;
        DWORD written;
        wsprintfA(name, "%s.%s", g_log, g_host ? "host" : "client");
        file = CreateFileA(name, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
        if (file != INVALID_HANDLE_VALUE) {
            WriteFile(file, tile - count * 8, (DWORD)count * 8, &written, 0);
            CloseHandle(file);
        }
    }
}

/* ------------------------------------------- player lost while loading */

/* The host starts the simulation when every player has reported "loaded"
 * (event 0x51, counted at 0x004b50b0 up to the number of players at
 * 0x004af878). A player who is lost before that would keep all others waiting
 * forever. So the report is made in the player's place, and the news of the
 * loss is held back until the game has executed it. */
enum { READY_HOLD = 1500 };
static uint32_t g_ready[16]; /* players that have reported */
static int g_ready_count;

static int has_reported(uint32_t id) {
    int i;
    for (i = 0; i < g_ready_count; ++i) {
        if (g_ready[i] == id) {
            return 1;
        }
    }
    return 0;
}

/* The first message of the server player's queue is about to be read. */
static void check_loading(struct player *p) {
    static const uint8_t report[4] = { 0x51, 3, 0, 0 };
    struct message *m = p->first, *r;
    if (!m || !g_host || p->id != 1 || !game_running()) {
        return;
    }
    if (m->kind != KIND_DELETE || m->from <= 1 || has_reported(m->from) || I32(0x004b50b0) >= I32(0x004af878)) {
        return;
    }
    r = allocate((int)sizeof(*r) + 5);
    if (!r) {
        return;
    }
    trace("player %u lost while loading", m->from);
    r->kind = KIND_DATA;
    r->from = m->from;
    r->to = 1;
    r->size = 4;
    copy(r->data, report, 4);
    r->next = m;
    p->first = r;
}

static void note_report(const struct message *m) {
    if (m->kind == KIND_DATA && m->size >= 3 && m->data[0] == 0x51 && g_ready_count < 16 && !has_reported(m->from)) {
        g_ready[g_ready_count++] = m->from;
        if (m->next && m->next->kind == KIND_DELETE && m->next->from == m->from) {
            g_hold_until = now() + READY_HOLD;
            g_hold_until += !g_hold_until;
        }
    }
}

/* ------------------------------------------------- live list of the game */

static void *g_list_screen;

/* 0x004b3b0c is the current menu screen and 0x004b3b18 the refresh button of
 * the list of games. When the search found a change, do what a click on that
 * button does (0x0042cef0, with the list that is stored in the button). */
static VOID CALLBACK refresh_list(HWND window, UINT message, UINT_PTR id, DWORD time) {
    uint8_t *screen = (uint8_t *)(uintptr_t)(uint32_t)I32(0x004b3b0c);
    uint8_t *button = (uint8_t *)(uintptr_t)(uint32_t)I32(0x004b3b18);
    uint32_t *head, *node;
    int found = 0, count = 0, changed;
    (void)window;
    (void)message;
    (void)id;
    (void)time;
    EnterCriticalSection(&g_lock);
    changed = g_list_changed && !g_open;
    LeaveCriticalSection(&g_lock);
    if (!changed || !screen || !button || screen != g_list_screen) {
        return;
    }
    /* The button has to be on the current screen (children at +0x34). */
    head = *(uint32_t **)(screen + 0x34);
    for (node = (uint32_t *)(uintptr_t)head[0]; node != head && count < 100; node = (uint32_t *)(uintptr_t)node[0]) {
        found |= node[2] == (uint32_t)(uintptr_t)button;
        ++count;
    }
    if (found) {
        trace("list of games changed, refreshing");
        ((void(__cdecl *)(int, void *))AT(0x0042cef0))(0, *(void **)(button + 0x64));
    }
}

/* ------------------------------------------------------ IDirectPlay4A part */

struct object {
    void **vtable;
    LONG references;
};

struct description { /* DPSESSIONDESC2 */
    uint32_t size, flags;
    uint8_t instance[16], application[16];
    uint32_t max_players, current_players;
    char *name, *password;
    uint32_t reserved[2], user[4];
};

struct player_name { /* DPNAME */
    uint32_t size, flags;
    char *short_name, *long_name;
};

static const uint8_t g_tcpip[16] = { 0xe0, 0x5e, 0xe9, 0x36, 0x77, 0x85, 0xcf, 0x11,
                                     0x96, 0x0c, 0x00, 0x80, 0xc7, 0x53, 0x4e, 0x82 };
static const uint8_t g_application[16] = { 0xe1, 0x68, 0xc1, 0x76, 0x16, 0x40, 0xd1, 0x11,
                                           0x82, 0xe9, 0x00, 0x20, 0xaf, 0x2a, 0x42, 0x67 };

static HRESULT WINAPI object_query(struct object *self, const GUID *iid, void **out) {
    (void)iid;
    InterlockedIncrement(&self->references);
    *out = self;
    return 0;
}
static ULONG WINAPI object_addref(struct object *self) { return (ULONG)InterlockedIncrement(&self->references); }
static ULONG WINAPI object_release(struct object *self) {
    LONG left = InterlockedDecrement(&self->references);
    if (left == 0) {
        release(self);
    }
    return (ULONG)left;
}

static void close_session(void) {
    int i, pending = 1, tries;
    EnterCriticalSection(&g_lock);
    g_list_screen = 0;
    if (g_open) {
        trace("close");
        g_ended = 1;
        to_links(FRAME_BYE, 0, 0, 0, 0, 0);
    }
    LeaveCriticalSection(&g_lock);
    /* Let the goodbye (and what was sent before it) leave. */
    for (tries = 0; tries < 50 && pending; ++tries) {
        EnterCriticalSection(&g_lock);
        pending = 0;
        for (i = 0; g_open && i < MAX_LINKS; ++i) {
            /* Until the peer has closed its end: closing first, with unread
             * data, would reset the connection and lose the goodbye. */
            pending |= g_links[i].used && g_links[i].up && (g_links[i].out_size > 0 || g_links[i].greeted);
        }
        LeaveCriticalSection(&g_lock);
        if (pending) {
            Sleep(10);
        }
    }
    EnterCriticalSection(&g_lock);
    g_open = 0;
    for (i = 0; i < MAX_LINKS; ++i) {
        if (g_links[i].socket != INVALID_SOCKET && g_links[i].up) {
            shutdown(g_links[i].socket, SD_SEND);
        }
        free_link(&g_links[i]);
    }
    for (i = 0; i < MAX_PLAYERS; ++i) {
        clear_player(&g_players[i]);
    }
    close_socket(&g_listen);
    close_socket(&g_answer);
    g_host = g_ended = g_connecting = 0;
    LeaveCriticalSection(&g_lock);
}

static HRESULT WINAPI dp_close(struct object *self) {
    (void)self;
    if (start()) {
        close_session();
    }
    return 0;
}

static HRESULT WINAPI dp_create_player(struct object *self, uint32_t *id, struct player_name *name, HANDLE event,
                                       void *data, uint32_t size, uint32_t flags) {
    const char *text = name && name->short_name ? name->short_name : "";
    struct player *p = 0;
    HANDLE own = 0;
    DWORD begin = now();
    (void)self;
    (void)data;
    (void)size;
    if (event) {
        DuplicateHandle(GetCurrentProcess(), event, GetCurrentProcess(), &own, 0, FALSE, DUPLICATE_SAME_ACCESS);
    }
    EnterCriticalSection(&g_lock);
    if (g_open && !g_ended && g_host) {
        uint32_t number = flags & 0x100 ? 1 : g_next_id++;
        if (player_count() < g_max_players && !(number == 1 && find_player(1))) {
            p = add_player(number, text, lstrlenA(text), 0, 1);
        }
        if (p) {
            p->event = own;
            own = 0;
            *id = number;
            announce_player(p, 0);
        }
    } else if (g_open && !g_ended) {
        p = add_player(0, text, lstrlenA(text), 0, 1);
        if (p) {
            p->dead = 1; /* until the host has assigned the id */
            p->event = own;
            own = 0;
            g_create_done = 0;
            ResetEvent(g_reply_event);
            send_frame(&g_links[0], FRAME_CREATE, text, imin(lstrlenA(text), NAME_SIZE - 1), 0, 0);
            while (!g_create_done && !g_ended && !elapsed(begin, JOIN_MS)) {
                LeaveCriticalSection(&g_lock);
                WaitForSingleObject(g_reply_event, 100);
                EnterCriticalSection(&g_lock);
            }
            if (g_create_done && g_created_id) {
                *id = g_created_id;
            } else {
                clear_player(p);
                p = 0;
            }
        }
    }
    trace("create player %s: %u", text, p ? *id : 0);
    LeaveCriticalSection(&g_lock);
    if (own) {
        CloseHandle(own);
    }
    return p ? 0 : DPERR_CANTCREATEPLAYER_;
}

static HRESULT WINAPI dp_destroy_player(struct object *self, uint32_t id) {
    struct player *p;
    (void)self;
    EnterCriticalSection(&g_lock);
    p = g_open ? find_player(id) : 0;
    if (p && (p->local || g_host)) {
        remove_player(p, 0, 0);
    }
    LeaveCriticalSection(&g_lock);
    return 0;
}

typedef BOOL(WINAPI *connection_fn)(const GUID *, void *, DWORD, struct player_name *, DWORD, void *);

static HRESULT WINAPI dp_enum_connections(struct object *self, const GUID *application, connection_fn callback,
                                          void *context, DWORD flags) {
    static char label[] = "TCP/IP";
    struct player_name name;
    uint8_t connection[16];
    (void)self;
    (void)application;
    (void)flags;
    zero(&name, sizeof(name));
    name.size = sizeof(name);
    name.short_name = name.long_name = label;
    copy(connection, g_tcpip, 16);
    callback((const GUID *)g_tcpip, connection, sizeof(connection), &name, 1, context);
    return 0;
}

static HRESULT WINAPI dp_initialize_connection(struct object *self, void *connection, DWORD flags) {
    (void)self;
    (void)connection;
    (void)flags;
    return start() ? 0 : DP_FAIL(120); /* DPERR_UNAVAILABLE */
}

typedef BOOL(WINAPI *session_fn)(struct description *, DWORD *, DWORD, void *);

static HRESULT WINAPI dp_enum_sessions(struct object *self, struct description *filter, DWORD timeout,
                                       session_fn callback, void *context, DWORD flags) {
    static UINT_PTR timer;
    static struct session found[MAX_SESSIONS]; /* main thread only */
    DWORD begin = now(), limit = 0;
    int i, count = 0;
    (void)self;
    (void)filter;
    (void)timeout;
    if (!start()) {
        return DP_FAIL(120);
    }
    if (flags & 0x20) { /* DPENUMSESSIONS_STOPASYNC */
        g_browsing = 0;
        return 0;
    }
    EnterCriticalSection(&g_lock);
    if (!g_browsing) {
        g_browsing = 1;
        for (i = 0; i < MAX_SESSIONS; ++i) {
            g_sessions[i].used = 0;
        }
        g_last_query = now() - QUERY_MS;
        limit = 800; /* first search: show the games at once */
    }
    g_browse = now();
    LeaveCriticalSection(&g_lock);
    while (limit && !elapsed(begin, limit)) {
        Sleep(20);
    }
    EnterCriticalSection(&g_lock);
    g_list_changed = 0;
    for (i = 0; i < MAX_SESSIONS; ++i) {
        if (g_sessions[i].used) {
            copy(&found[count++], &g_sessions[i], sizeof(found[0]));
        }
    }
    LeaveCriticalSection(&g_lock);
    trace("list of games: %d", count);
    for (i = 0; i < count; ++i) {
        struct description d;
        DWORD wait = 0;
        char label[NAME_SIZE + 32];
        zero(&d, sizeof(d));
        d.size = sizeof(d);
        d.flags = 0x2840;
        copy(d.instance, found[i].guid, 16);
        copy(d.application, g_application, 16);
        d.max_players = (uint32_t)found[i].max;
        d.current_players = (uint32_t)found[i].current;
        /* Without the server player. */
        wsprintfA(label, "%s  (%d/%d)", found[i].name, found[i].current - 1, found[i].max - 1);
        d.name = label;
        if (!callback(&d, &wait, 0, context)) {
            break;
        }
    }
    if (g_in_game) {
        g_list_screen = (void *)(uintptr_t)(uint32_t)I32(0x004b3b0c);
        if (!timer) {
            timer = SetTimer(0, 0, 500, refresh_list);
        }
    }
    return 0;
}

static HRESULT WINAPI dp_open(struct object *self, struct description *d, DWORD flags) {
    int i, ok = 0;
    DWORD begin;
    struct sockaddr_in used;
    (void)self;
    if (!d || !start()) {
        return DPERR_INVALIDPARAMS_;
    }
    close_session();
    EnterCriticalSection(&g_lock);
    g_next_id = 0x100;
    g_ready_count = 0;
    g_hold_until = 0;
    g_refused = g_refusals = 0;
    if (flags & 2) { /* DPOPEN_CREATE */
        LARGE_INTEGER counter;
        QueryPerformanceCounter(&counter);
        put32(g_guid, counter.LowPart);
        put32(g_guid + 4, now());
        put32(g_guid + 8, GetCurrentProcessId() * 2654435761u);
        put32(g_guid + 12, (uint32_t)(uintptr_t)&counter ^ (uint32_t)counter.HighPart);
        copy(d->instance, g_guid, 16);
        copy_name(g_session_name, d->name ? d->name : "", NAME_SIZE);
        g_max_players = d->max_players ? imin((int)d->max_players, MAX_PLAYERS) : MAX_PLAYERS;
        g_host = 1;
        g_next_token = counter.LowPart;
        open_answer_socket();
        ok = g_listen != INVALID_SOCKET;
        g_open = ok;
        trace("open: hosting %s for %d players: %d", g_session_name, g_max_players, ok);
        LeaveCriticalSection(&g_lock);
        return ok ? 0 : DP_FAIL(120);
    }
    for (i = 0; i < MAX_SESSIONS; ++i) {
        if (g_sessions[i].used && equal(g_sessions[i].guid, d->instance, 16)) {
            g_target_count = g_sessions[i].address_count;
            copy(g_targets, g_sessions[i].addresses, sizeof(g_targets));
            copy(g_guid, d->instance, 16);
            ok = g_target_count > 0;
        }
    }
    if (!ok) {
        LeaveCriticalSection(&g_lock);
        trace("open: unknown session");
        return DPERR_NOSESSIONS_;
    }
    g_host = 0;
    g_target = g_connecting = 0;
    g_next_attempt = begin = now();
    free_link(&g_links[0]);
    g_links[0].used = 1;
    g_links[0].down_since = stamp();
    ResetEvent(g_reply_event);
    g_open = 1;
    while (!g_links[0].greeted && !g_ended && !g_refused && !elapsed(begin, JOIN_MS)) {
        LeaveCriticalSection(&g_lock);
        WaitForSingleObject(g_reply_event, 100);
        EnterCriticalSection(&g_lock);
    }
    ok = g_links[0].greeted;
    copy(&used, &g_targets[g_target % g_target_count], sizeof(used));
    LeaveCriticalSection(&g_lock);
    trace("open: joining: %d", ok);
    if (!ok) {
        close_session();
        return DPERR_NOSESSIONS_;
    }
    remember_host(&used);
    return 0;
}

/* Size of a message in the form of the game: pointers lead into the buffer. */
static int message_size(const struct message *m) {
    switch (m->kind) {
    case KIND_CHAT: return 24 + 12 + m->size + 1;  /* DPMSG_CHAT, DPCHAT */
    case KIND_ADD:
    case KIND_DELETE: return 48 + 16 + m->size + 1; /* DPMSG_CREATE/DESTROYPLAYERORGROUP */
    }
    return m->size;
}

static void write_message(const struct message *m, uint8_t *out) {
    uint32_t *w = (uint32_t *)out;
    int i;
    if (m->kind == KIND_DATA) {
        copy(out, m->data, m->size);
        return;
    }
    zero(out, message_size(m));
    if (m->kind == KIND_CHAT) {
        w[0] = 0x109;
        w[2] = m->from;
        w[3] = m->to;
        w[5] = (uint32_t)(uintptr_t)(out + 24);
        w[6] = 12;
        w[8] = (uint32_t)(uintptr_t)(out + 36);
        copy(out + 36, m->data, m->size);
        return;
    }
    w[0] = m->kind == KIND_ADD ? 3 : 5;
    w[1] = 1; /* DPPLAYERTYPE_PLAYER */
    w[2] = m->from;
    w[3] = (uint32_t)player_count();
    /* DPNAME: in the creation message at +0x18. In the destruction message
     * the remote data precedes it (+0x20); the game does not read that one. */
    i = m->kind == KIND_ADD ? 6 : 8;
    w[i] = 16;
    w[i + 2] = w[i + 3] = (uint32_t)(uintptr_t)(out + 64);
    copy(out + 64, m->data, m->size);
}

static HRESULT WINAPI dp_receive(struct object *self, uint32_t *from, uint32_t *to, DWORD flags, void *buffer,
                                 DWORD *size) {
    struct player *p = 0;
    struct message *m;
    int i, need;
    HRESULT result = 0;
    (void)self;
    if (g_terrain_pending) {
        uint8_t value[4];
        g_terrain_pending = 0;
        take_terrain();
        put32(value, g_terrain);
        EnterCriticalSection(&g_lock);
        send_frame(&g_links[0], FRAME_TERRAIN, value, 4, 0, 0);
        LeaveCriticalSection(&g_lock);
    }
    EnterCriticalSection(&g_lock);
    for (i = 0; g_open && i < MAX_PLAYERS; ++i) {
        /* Dead players too: their last messages stay readable. */
        if (g_players[i].used && g_players[i].local && g_players[i].id &&
            ((flags & 2) ? g_players[i].id == *to : g_players[i].first != 0)) {
            p = &g_players[i];
            break;
        }
    }
    if (p && g_host && p->id == 1) {
        if (g_hold_until && (int)(now() - g_hold_until) >= 0) {
            g_hold_until = 0;
        }
        if (!g_hold_until) {
            check_loading(p);
        }
    }
    m = p && !(g_hold_until && p->id == 1) ? p->first : 0;
    if (!m) {
        LeaveCriticalSection(&g_lock);
        return DPERR_NOMESSAGES_; /* also after Close; the game shows other errors forever */
    }
    need = message_size(m);
    *from = m->kind == KIND_DATA ? m->from : 0; /* 0: system message */
    *to = p->id;
    if (!buffer || *size < (DWORD)need) {
        result = DPERR_BUFFERTOOSMALL_;
    } else {
        write_message(m, buffer);
        if (!(flags & 8)) { /* DPRECEIVE_PEEK */
            if (!g_host && g_in_game && m->kind == KIND_DATA && m->size == 5 && m->data[0] == 0xfd) {
                g_terrain_pending = 1;
            }
            if (g_host && p->id == 1 && game_running()) {
                note_report(m);
            }
            p->first = m->next;
            if (!p->first) {
                p->last = 0;
            }
            release(m);
        }
    }
    *size = (DWORD)need;
    LeaveCriticalSection(&g_lock);
    return result;
}

static HRESULT WINAPI dp_send(struct object *self, uint32_t from, uint32_t to, DWORD flags, void *data, DWORD size) {
    (void)self;
    (void)flags;
    if (!data || size == 0 || size > MAX_FRAME - 64) {
        return DPERR_INVALIDPARAMS_;
    }
    if (g_host && size == 5 && *(uint8_t *)data == 0xfd) {
        take_terrain();
    }
    EnterCriticalSection(&g_lock);
    /* A lost session is reported by system messages, not here. */
    if (g_open && !g_ended) {
        route(FRAME_MESSAGE, from, to, data, (int)size, 0);
    }
    LeaveCriticalSection(&g_lock);
    return 0;
}

struct chat { /* DPCHAT */
    uint32_t size, flags;
    char *text;
};

static HRESULT WINAPI dp_send_chat(struct object *self, uint32_t from, uint32_t to, DWORD flags, struct chat *chat) {
    (void)self;
    (void)flags;
    if (!chat || !chat->text) {
        return DPERR_INVALIDPARAMS_;
    }
    EnterCriticalSection(&g_lock);
    if (g_open && !g_ended) {
        route(FRAME_CHAT, from, to, chat->text, imin(lstrlenA(chat->text), 1000), 0);
    }
    LeaveCriticalSection(&g_lock);
    return 0;
}

/* Methods the game does not call; the argument count matters for stdcall. */
#define A int
static HRESULT WINAPI none2(A a, A b) { (void)a; (void)b; return DPERR_UNSUPPORTED_; }
static HRESULT WINAPI none3(A a, A b, A c) { (void)a; (void)b; (void)c; return DPERR_UNSUPPORTED_; }
static HRESULT WINAPI none4(A a, A b, A c, A d) { (void)a; (void)b; (void)c; (void)d; return DPERR_UNSUPPORTED_; }
static HRESULT WINAPI none5(A a, A b, A c, A d, A e) {
    (void)a; (void)b; (void)c; (void)d; (void)e;
    return DPERR_UNSUPPORTED_;
}
static HRESULT WINAPI none6(A a, A b, A c, A d, A e, A f) {
    (void)a; (void)b; (void)c; (void)d; (void)e; (void)f;
    return DPERR_UNSUPPORTED_;
}
static HRESULT WINAPI none7(A a, A b, A c, A d, A e, A f, A g) {
    (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g;
    return DPERR_UNSUPPORTED_;
}
static HRESULT WINAPI none10(A a, A b, A c, A d, A e, A f, A g, A h, A i, A j) {
    (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h; (void)i; (void)j;
    return DPERR_UNSUPPORTED_;
}
#undef A

static void *g_play_table[] = {
    object_query, object_addref, object_release,
    none3 /* AddPlayerToGroup */, dp_close, none6 /* CreateGroup */, dp_create_player,
    none3 /* DeletePlayerFromGroup */, none2 /* DestroyGroup */, dp_destroy_player, none6 /* EnumGroupPlayers */,
    none5 /* EnumGroups */, none5 /* EnumPlayers */, dp_enum_sessions, none3 /* GetCaps */, none5 /* GetGroupData */,
    none4 /* GetGroupName */, none3 /* GetMessageCount */, none4 /* GetPlayerAddress */, none4 /* GetPlayerCaps */,
    none5 /* GetPlayerData */, none4 /* GetPlayerName */, none3 /* GetSessionDesc */, none2 /* Initialize */, dp_open,
    dp_receive, dp_send, none5 /* SetGroupData */, none4 /* SetGroupName */, none5 /* SetPlayerData */,
    none4 /* SetPlayerName */, none3 /* SetSessionDesc */, none3 /* AddGroupToGroup */, none7 /* CreateGroupInGroup */,
    none3 /* DeleteGroupFromGroup */, dp_enum_connections, none6 /* EnumGroupsInGroup */,
    none5 /* GetGroupConnectionSettings */, dp_initialize_connection, none5 /* SecureOpen */, dp_send_chat,
    none4 /* SetGroupConnectionSettings */, none3 /* StartSession */, none3 /* GetGroupFlags */,
    none3 /* GetGroupParent */, none5 /* GetPlayerAccount */, none3 /* GetPlayerFlags */, none3 /* GetGroupOwner */,
    none3 /* SetGroupOwner */, none10 /* SendEx */, none6 /* GetMessageQueue */, none3 /* CancelMessage */,
    none4 /* CancelPriority */
};

/* Lobby: the game was not started by one. */
static HRESULT WINAPI lobby_settings(struct object *self, DWORD id, void *data, DWORD *size) {
    (void)self;
    (void)id;
    (void)data;
    (void)size;
    return DPERR_NOTLOBBIED_;
}

static void *g_lobby_table[] = {
    object_query, object_addref, object_release, none4 /* Connect */, none6 /* CreateAddress */,
    none4 /* EnumAddress */, none4 /* EnumAddressTypes */, none3 /* EnumLocalApplications */, lobby_settings,
    none6 /* ReceiveLobbyMessage */, none4 /* RunApplication */, none5 /* SendLobbyMessage */,
    none4 /* SetConnectionSettings */, none4 /* SetLobbyMessageEvent */, none4, none4, none4, none4, none4
};

static struct object *new_object(void **table) {
    struct object *o = allocate(sizeof(*o));
    if (o) {
        o->vtable = table;
        o->references = 1;
    }
    return o;
}

HRESULT WINAPI DirectPlayLobbyCreateA(GUID *provider, void **out, IUnknown *outer, void *data, DWORD size) {
    (void)provider;
    (void)outer;
    (void)data;
    (void)size;
    *out = new_object(g_lobby_table);
    return *out ? 0 : E_OUTOFMEMORY;
}

HRESULT WINAPI AnnetCreate(void **out) {
    *out = new_object(g_play_table);
    return *out ? 0 : E_OUTOFMEMORY;
}

/* Test: cut all connections as a network failure would. */
void WINAPI AnnetTestDrop(void) {
    int i;
    EnterCriticalSection(&g_lock);
    for (i = 0; i < MAX_LINKS; ++i) {
        if (g_links[i].used && g_links[i].up) {
            link_down(&g_links[i], "test");
        }
    }
    LeaveCriticalSection(&g_lock);
}

/* ------------------------------------------------------------ installation */

typedef HRESULT(WINAPI *create_instance_fn)(const GUID *, IUnknown *, DWORD, const GUID *, void **);
static create_instance_fn g_create_instance;

static HRESULT WINAPI hook_create_instance(const GUID *class_id, IUnknown *outer, DWORD context, const GUID *iid,
                                           void **out) {
    static const uint8_t direct_play[16] = { 0x20, 0x6d, 0xeb, 0xd1, 0x23, 0x89, 0xd0, 0x11,
                                             0x9d, 0x97, 0x00, 0xa0, 0xc9, 0x0a, 0x43, 0xcb };
    if (equal(class_id, direct_play, 16)) {
        g_list_screen = 0;
        return AnnetCreate(out);
    }
    return g_create_instance(class_id, outer, context, iid, out);
}

/* Replaces ole32!CoCreateInstance in the import table of the game. */
static void install(void) {
    uint8_t *base = (uint8_t *)GetModuleHandleA(0);
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)base;
    const IMAGE_NT_HEADERS32 *nt = (const IMAGE_NT_HEADERS32 *)(base + dos->e_lfanew);
    const IMAGE_DATA_DIRECTORY *directory;
    void **slot, **end;
    DWORD old;
    HMODULE ole = GetModuleHandleA("ole32.dll");
    void *wanted = ole ? (void *)(uintptr_t)GetProcAddress(ole, "CoCreateInstance") : 0;
    if (g_build == BUILD_UNKNOWN || !wanted) {
        return;
    }
    directory = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IAT];
    if (directory->VirtualAddress == 0) {
        return;
    }
    slot = (void **)(base + directory->VirtualAddress);
    end = (void **)(base + directory->VirtualAddress + directory->Size);
    for (; slot < end; ++slot) {
        if (*slot == wanted && VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &old)) {
            g_create_instance = (create_instance_fn)(uintptr_t)*slot;
            *slot = (void *)hook_create_instance;
            VirtualProtect(slot, sizeof(*slot), old, &old);
            g_in_game = 1;
        }
    }
}

static void load_settings(void) {
    char text[8];
    DWORD length = GetModuleFileNameA(0, g_ini, sizeof(g_ini));
    int cut = 0;
    char *p;
    if (length == 0 || length >= sizeof(g_ini) - 32) {
        g_ini[0] = 0;
        return;
    }
    lstrcpyA(g_log, g_ini);
    for (p = g_ini + length; p > g_ini && cut < 2; --p) {
        if (p[-1] == '\\' && ++cut == 1) {
            lstrcpyA(g_log + (p - g_ini), "AN-net.log");
        } else if (p[-1] == '\\') {
            lstrcpyA(p, "savegames\\an-net.ini");
            break;
        }
    }
    g_trace = GetPrivateProfileIntA("Network", "Trace", 0, g_ini) != 0 ||
              (GetEnvironmentVariableA("AN_NET_TRACE", text, sizeof(text)) && text[0] != '0');
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(instance);
        InitializeCriticalSection(&g_lock);
        g_reply_event = CreateEventA(0, FALSE, FALSE, 0);
        load_settings();
        an_detect_build();
        install();
        trace("annet loaded, game: %d", g_in_game);
        if (g_in_game) {
            trace("six players: %d patches", install_players());
        }
    }
    return TRUE;
}
