/* The little of SDL3 that the game (src/platform/sdl3) uses, on libctru: the same game source runs on both.
 * The "window" is the game's 640 x 480 picture. The touch screen shows the game's panel, whose touches are keys, or all of the
 * picture at half size (a touch at (x, y) is the mouse at (2x, 2y)), or a window's part of it at its own size. Drawing does not come through here (gpu.c); presenting does. */
#include <3ds.h>
#include <citro3d.h>
#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include <SDL3/SDL.h>

#include "blit.h"
#include "gpu.h"
#include "pad.h"
#include "upd.h"

#define ROOT "sdmc:/3ds/openflare"
#define GAMEDIR ROOT "/ShadowFlare"

u32 __stacksize__ = 3 * 1024 * 1024; /* out of the heap: main holds 1.1 MB of tables, world_load 0.8 MB, render_frame 0.2 MB */

#define MB (1024 * 1024)
u32 __ctru_linear_heap_size = 20 * MB; /* eight texture pages and 3 MB more. Left alone libctru takes 32, and the first model's heap would be too small */
static void *volatile g_spare; /* what --first-model keeps from the game on a New one */
static u32 g_spare_size;

struct SDL_Window { int unused; };
struct SDL_Renderer { int unused; };
static struct SDL_Window g_window;
static struct SDL_Renderer g_renderer;
static SDL_Texture g_texture;
static bool g_new;

/* ---- Time ---- */

Uint64 SDL_GetTicksNS(void) {
    static u64 t0;
    u64 t = svcGetSystemTick();
    if (!t0) t0 = t;
    t -= t0;
    return t / SYSCLOCK_ARM11 * 1000000000ull + t % SYSCLOCK_ARM11 * 1000000000ull / SYSCLOCK_ARM11;
}
Uint64 SDL_GetTicks(void) { return SDL_GetTicksNS() / 1000000; }

static int g_scanned; /* the buttons have been read since the last picture or wait */

void SDL_DelayNS(Uint64 ns) { g_scanned = 0; svcSleepThread((s64)ns); }
void SDL_Delay(Uint32 ms) { SDL_DelayNS((Uint64)ms * 1000000); }

/* ---- Events ---- */

enum { QUEUE = 64 };
static SDL_Event g_queue[QUEUE];
static int g_qhead, g_qlen;
static float g_mx = 320, g_my = 240;
static Uint32 g_buttons;
static bool g_keys[SDL_SCANCODE_COUNT];
static SDL_Keymod g_mod;

bool SDL_PushEvent(SDL_Event *ev) {
    if (g_qlen == QUEUE) return false;
    g_queue[(g_qhead + g_qlen++) % QUEUE] = *ev;
    return true;
}

static void send_key(SDL_Keycode key, SDL_Scancode sc, bool down) {
    SDL_Event ev;
    SDL_zero(ev);
    if (g_keys[sc] == down) return;
    g_keys[sc] = down;
    if (sc == SDL_SCANCODE_LSHIFT) g_mod = down ? SDL_KMOD_LSHIFT : SDL_KMOD_NONE;
    ev.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    ev.key.key = key;
    ev.key.scancode = sc;
    ev.key.down = down;
    ev.key.mod = g_mod;
    SDL_PushEvent(&ev);
}

static void send_motion(float x, float y) {
    SDL_Event ev;
    if (x == g_mx && y == g_my) return;
    SDL_zero(ev);
    ev.type = SDL_EVENT_MOUSE_MOTION;
    ev.motion.x = g_mx = x;
    ev.motion.y = g_my = y;
    ev.motion.state = g_buttons;
    SDL_PushEvent(&ev);
}

static void send_button(int b, bool down) {
    SDL_Event ev;
    if (((g_buttons & SDL_BUTTON_MASK(b)) != 0) == down) return;
    g_buttons ^= SDL_BUTTON_MASK(b);
    SDL_zero(ev);
    ev.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    ev.button.button = (Uint8)b;
    ev.button.down = down;
    ev.button.clicks = 1;
    ev.button.x = g_mx;
    ev.button.y = g_my;
    SDL_PushEvent(&ev);
}

/* The keys of the pad's buttons, alone and with R held. A, B, X, Y alone and L are in scan(). */
static const struct { u32 pad; SDL_Keycode key, with_r; } TAPS[] = {
    { KEY_START, SDLK_ESCAPE, SDLK_H },   /* menu; help */
    { KEY_SELECT, SDLK_N, SDLK_Q },       /* map; missions */
    { KEY_ZL, SDLK_I, SDLK_X },           /* items; special items */
    { KEY_ZR, SDLK_S, SDLK_M },           /* status; magic */
    { KEY_DUP, SDLK_1, SDLK_5 },          /* the belt */
    { KEY_DRIGHT, SDLK_2, SDLK_6 },
    { KEY_DDOWN, SDLK_3, SDLK_7 },
    { KEY_DLEFT, SDLK_4, SDLK_8 },
    { KEY_X, 0, SDLK_I },                 /* the first model has no ZL and ZR */
    { KEY_Y, 0, SDLK_CAPSLOCK },          /* the other weapons */
    { KEY_B, 0, SDLK_P },                 /* the power mode */
    { KEY_A, 0, SDLK_SPACE },             /* the companion fights or waits */
    { KEY_L, 0, SDLK_F9 },                /* the plain attack in place of a spell */
};
static const struct { u32 pad, menu; SDL_Keycode key; SDL_Scancode sc; } WALK[] = { /* `menu`: on the title's screens too */
    { KEY_CPAD_UP, KEY_DUP, SDLK_UP, SDL_SCANCODE_UP },
    { KEY_CPAD_DOWN, KEY_DDOWN, SDLK_DOWN, SDL_SCANCODE_DOWN },
    { KEY_CPAD_LEFT, KEY_DLEFT, SDLK_LEFT, SDL_SCANCODE_LEFT },
    { KEY_CPAD_RIGHT, KEY_DRIGHT, SDLK_RIGHT, SDL_SCANCODE_RIGHT },
};

static void tap(SDL_Keycode k) {
    SDL_Scancode sc = SDL_GetScancodeFromKey(k, NULL);
    send_key(k, sc, true);
    send_key(k, sc, false);
}

/* The world takes the pad (pad.h): A acts on the nearest thing, X picks up, Y casts. Otherwise A is a click at the arrow. */
static int g_world, g_act;
/* The title's screens: the D-pad chooses and A is Enter, or a click once the C stick has moved the arrow. */
static int g_title = 1, g_aimed;

/* The bottom screen: the whole picture at half size, or a 320 x 240 piece of it as it is, for a window's small letters. */
static struct { int close, x, y, from_x, from_y; } g_view;
static int g_top_y = -1;
void pad_top(int y) { g_top_y = y; }
#define NO_ARROW (g_page >= PAGE_TALK)
static int g_page_wait; /* ticks until the last click has been read and the mouse may go on */
static int g_page_up;   /* its button, to be let go after the first of them */

int pad_world(int world, int x, int y) {
    if (g_page_wait > 0) g_page_wait--;
    if (world || x < 0) {
        g_view.close = 0;
    } else if (g_world || abs(x - g_view.from_x) > 32 || abs(y - g_view.from_y) > 32) { /* another window: go there */
        g_view.close = 1;
        g_view.x = x < 0 ? 0 : x > 320 ? 320 : x;
        g_view.y = y < 0 ? 0 : y > 240 ? 240 : y;
    }
    g_view.from_x = x;
    g_view.from_y = y;
    g_title = 0;
    if (world != g_world) g_aimed = 0; /* the arrow was for the windows, or for the world */
    g_world = world;
    return world && (!g_aimed || g_act == PAD_TAKE) ? g_act : 0;
}

void pad_away(void) { g_world = g_view.close = g_panel = g_page = 0; g_title = 1; }

int pad_aimed(void) { return g_aimed; }

void pad_click(int x, int y, int button) {
    g_aimed = 0;
    send_motion((float)x, (float)y);
    send_button(button, true);
    send_button(button, false);
}

/* The HOME Menu crashed once on opening over a game that held 24 files (why is not known); it finds none held now. */
static void on_apt(APT_HookType hook, void *arg) {
    if (hook == APTHOOK_ONSUSPEND || hook == APTHOOK_ONEXIT) sf_upd_close();
}

static void page_click(int mx, int my, int button) {
    send_motion((float)mx, (float)my);
    send_button(button, true);
    g_page_up = button;
    g_page_wait = 2; /* the game reads the buttons once a tick, and has to see them up between two clicks */
}

/* A window's page (pad.h). A tap is a click; a touch that rests only shows what the item is; one that moves takes the item
 * along and puts it down where it ends. The circle pad and the C stick move the arrow, A and Y click at it. */
static void page_scan(u32 held, u32 down, bool r) {
    static struct { bool on, drag, full, left, pressed; int x, y, button; Uint64 since, over; } tap_;
    touchPosition t;
    int mx, my;
    hidTouchRead(&t);
    if (down & KEY_TOUCH) {
        g_page_x = t.px;
        g_page_y = t.py;
        g_page_arrow = 0;
        const int at = page_at(t.px, t.py, &mx, &my);
        if (at == PAGE_AT_FLIP) page_flip();
        if (at == PAGE_AT_CLOSE) tap(SDLK_ESCAPE);
        tap_.on = at != PAGE_AT_FLIP && at != PAGE_AT_CLOSE;
        tap_.left = tap_.drag = false;
        tap_.full = g_page_hand;
        tap_.x = t.px;
        tap_.y = t.py;
        tap_.button = r ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT;
        tap_.since = SDL_GetTicks();
    }
    if (tap_.on && held & KEY_TOUCH) {
        g_page_x = t.px;
        g_page_y = t.py;
        if (!tap_.full && !tap_.drag && abs(t.px - tap_.x) + abs(t.py - tap_.y) > 8) {
            tap_.drag = true;
            if (!NO_ARROW && page_at(tap_.x, tap_.y, &mx, &my) == PAGE_AT_MOUSE && !g_page_wait) { /* pressed until the finger is lifted: a spell is dropped by that */
                page_click(mx, my, SDL_BUTTON_LEFT);
                g_page_up = 0;
                tap_.pressed = true;
            }
        }
        /* an item resting half a second on the other page's plate goes there; one on its way over it does not */
        if (!g_page_hand || page_at(t.px, t.py, &mx, &my) != PAGE_AT_FLIP) tap_.over = SDL_GetTicks();
        else if (SDL_GetTicks() > tap_.over + 500) { page_flip(); tap_.over = ~0ull >> 1; }
    } else if (tap_.on) {
        tap_.on = false;
        tap_.left = tap_.full || tap_.drag || NO_ARROW || page_plate(tap_.x, tap_.y) || SDL_GetTicks() - tap_.since < 450;
        if (!tap_.full && !tap_.drag) { g_page_x = tap_.x; g_page_y = tap_.y; }
    }
    if (g_page_up && g_page_wait < 2) { send_button(g_page_up, false); g_page_up = 0; }
    if (g_page_wait) return;
    const int at = page_at(g_page_x, g_page_y, &mx, &my);
    static bool again; /* A uses an item or puts it on: the second click of the two */
    static int again_x, again_y;
    if (again) {
        again = false;
        page_click(again_x, again_y, SDL_BUTTON_LEFT);
        return;
    }
    if (page_steps() && !r) {
        const u32 to = hidKeysDownRepeat();
        const int sx = ((to & KEY_DRIGHT) != 0) - ((to & KEY_DLEFT) != 0), sy = ((to & KEY_DDOWN) != 0) - ((to & KEY_DUP) != 0);
        if (sx || sy) page_step(sx, sx ? 0 : sy);
    }
    if (tap_.left && tap_.pressed) {
        if (at == PAGE_AT_MOUSE) send_motion((float)mx, (float)my);
        send_button(SDL_BUTTON_LEFT, false);
        tap_.pressed = false;
        tap_.left = g_page_hand; /* the item goes down with a click of its own, a tick later */
        g_page_wait = 1;
        return;
    }
    if (tap_.left) {
        tap_.left = false;
        if (at == PAGE_AT_MOUSE && (!tap_.drag || g_page_hand || NO_ARROW)) page_click(mx, my, tap_.drag ? SDL_BUTTON_LEFT : tap_.button);
        if (NO_ARROW) g_page_x = g_page_y = -1; /* the finger is gone: the D-pad's choice shows again */
        return;
    }
    if (!(held & KEY_TOUCH) && !NO_ARROW) {
        circlePosition c, c2 = { 0, 0 };
        hidCircleRead(&c);
        if (g_new) hidCstickRead(&c2);
        const int dx = abs(c.dx) > 20 ? c.dx : abs(c2.dx) > 20 ? c2.dx : 0, dy = abs(c.dy) > 20 ? c.dy : abs(c2.dy) > 20 ? c2.dy : 0;
        if (dx || dy) {
            g_page_arrow = 1;
            if (g_page_x < 0) { g_page_x = 160; g_page_y = 120; }
            g_page_x += dx / 24;
            g_page_y -= dy / 24;
            g_page_x = g_page_x < 0 ? 0 : g_page_x > 319 ? 319 : g_page_x;
            g_page_y = g_page_y < 0 ? 0 : g_page_y > 239 ? 239 : g_page_y;
        } else if (!r && down & KEY_A && g_page_x < 0) page_step(0, 1); /* shows the frame */
        else if (!r && down & (KEY_A | KEY_X | KEY_Y)) {
            if (at == PAGE_AT_FLIP) page_flip();
            if (at == PAGE_AT_CLOSE) tap(SDLK_ESCAPE);
            if (at == PAGE_AT_MOUSE) {
                again = down & KEY_A && page_uses();
                again_x = mx;
                again_y = my;
                page_click(mx, my, down & KEY_Y ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT);
            }
            return;
        }
    }
    if (at == PAGE_AT_MOUSE) send_motion((float)mx, (float)my);
    else send_motion(4.0f, 476.0f); /* the bar's name plate: nothing answers there */
}

/* A touch is the left button, with R held the right one; the C stick moves the arrow. */
static void scan(void) {
    static int touch_btn;
    if (g_scanned) return;
    g_scanned = 1;
    if (!aptMainLoop()) {
        gpu_stop();
        SDL_Event ev;
        SDL_zero(ev);
        ev.type = SDL_EVENT_QUIT;
        SDL_PushEvent(&ev);
        return;
    }
    hidScanInput();
    u32 held = hidKeysHeld(), down = hidKeysDown();
    const bool r = held & KEY_R;
    g_pad_r = r;
    const bool pan = g_view.close && !g_page, choose = g_title || g_page == PAGE_TALK;
    if (g_title && g_page_wait > 0) g_page_wait--; /* else pad_world does */
    for (size_t i = 0; i < sizeof WALK / sizeof *WALK; i++) {
        const u32 pad = WALK[i].pad | (choose ? WALK[i].menu : 0);
        send_key(WALK[i].key, WALK[i].sc, !pan && (!g_page || NO_ARROW) && (held & pad) != 0);
        if (down & pad) g_aimed = 0;
    }
    if (pan) {
        circlePosition c;
        hidCircleRead(&c);
        if (abs(c.dx) > 20) g_view.x += c.dx / 14;
        if (abs(c.dy) > 20) g_view.y -= c.dy / 14;
        g_view.x = g_view.x < 0 ? 0 : g_view.x > 320 ? 320 : g_view.x;
        g_view.y = g_view.y < 0 ? 0 : g_view.y > 240 ? 240 : g_view.y;
    }
    if (choose && down & ((g_title ? KEY_START : 0) | (g_aimed ? 0 : KEY_A))) tap(SDLK_RETURN);
    for (size_t i = 0; i < sizeof TAPS / sizeof *TAPS && !g_title; i++) {
        SDL_Keycode k = r ? TAPS[i].with_r : TAPS[i].key;
        if (page_steps() && !r && TAPS[i].pad & (KEY_DUP | KEY_DDOWN | KEY_DLEFT | KEY_DRIGHT)) continue; /* page_scan's */
        if (down & TAPS[i].pad && k) tap(k);
    }
    if (!r && down & KEY_B && g_page != PAGE_TITLE) tap(g_world && !panel_map() ? SDLK_R : SDLK_ESCAPE); /* run or walk; back */
    if (!r && down & KEY_L && g_page) { if (page_next()) tap((SDL_Keycode)page_next()); else page_flip(); }
    else if (!r && down & KEY_L && !g_world) g_view.close ^= 1;
    if (!r && down & KEY_L && g_world) { /* the next spell */
        SDL_Event ev;
        SDL_zero(ev);
        ev.type = SDL_EVENT_MOUSE_WHEEL;
        ev.wheel.y = -1;
        ev.wheel.integer_y = -1;
        ev.wheel.mouse_x = g_mx;
        ev.wheel.mouse_y = g_my;
        SDL_PushEvent(&ev);
    }
    g_act = r ? 0 : held & KEY_A ? PAD_ACT : held & KEY_X ? PAD_TAKE : held & KEY_Y ? PAD_CAST : 0;
    static bool on_panel; /* the finger came down on the panel: it is no mouse until it is lifted */
    static SDL_Keycode panel_key;
    touchPosition t;
    hidTouchRead(&t);
    if (down & KEY_TOUCH && g_panel) {
        on_panel = true;
        panel_key = (SDL_Keycode)panel_touch(t.px, t.py);
        if (panel_key) send_key(panel_key, SDL_GetScancodeFromKey(panel_key, NULL), true);
    }
    static touchPosition was;
    if (on_panel && held & KEY_TOUCH && !(down & KEY_TOUCH)) panel_drag(t.px - was.px, t.py - was.py);
    was = t;
    if (on_panel && !(held & KEY_TOUCH)) {
        on_panel = false;
        panel_touch(-1, -1);
        if (panel_key) send_key(panel_key, SDL_GetScancodeFromKey(panel_key, NULL), false);
    }
    static bool on_page; /* the finger that closed a page is no mouse either: what the hand holds would fall */
    on_page = held & KEY_TOUCH && (g_page || on_page);
    static int paged; /* a page was up: four pictures later the view is where it stays, and what the hand holds goes to its middle, to be seen */
    if (g_page) paged = 4;
    else if (paged && !--paged && g_page_hand) send_motion(g_view.close ? (float)g_view.x + 160 : 320, g_view.close ? (float)g_view.y + 60 : 120);
    if (g_page) { page_scan(held, down, r); return; } /* after the key of the panel that opened it is up */
    if (held & KEY_TOUCH && !on_panel && !on_page) {
        if (g_view.close) send_motion((float)(g_view.x + t.px), (float)(g_view.y + t.py));
        else send_motion((float)t.px * 2.0f, (float)t.py * 2.0f);
        if (!touch_btn) touch_btn = r ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT;
        send_button(touch_btn, true);
        return;
    }
    if (touch_btn) {
        send_button(touch_btn, false);
        touch_btn = 0;
        return;
    }
    if (g_new) {
        circlePosition c;
        hidCstickRead(&c);
        if (abs(c.dx) > 20 || abs(c.dy) > 20) {
            float x = g_mx + (float)c.dx / 12.0f, y = g_my - (float)c.dy / 12.0f;
            g_aimed = 1;
            const float y0 = g_panel ? 48 : 0, y1 = g_panel ? 431 : 479; /* what a screen shows of the picture */
            send_motion(x < 0 ? 0 : x > 639 ? 639 : x, y < y0 ? y0 : y > y1 ? y1 : y);
        }
    }
    static u32 spent; /* a button held since the world had it does not click in the window it opened */
    const bool arrow = !r && (g_world || g_title ? g_aimed : 1);
    spent = g_world && !g_aimed ? held : spent & held;
    send_button(SDL_BUTTON_LEFT, arrow && (held & ~spent & KEY_A) != 0);
    send_button(SDL_BUTTON_RIGHT, arrow && (held & ~spent & KEY_Y) != 0);
}

void SDL_PumpEvents(void) { scan(); }

bool SDL_PollEvent(SDL_Event *ev) {
    if (!g_qlen) scan();
    if (!g_qlen) return false;
    if (ev) *ev = g_queue[g_qhead];
    g_qhead = (g_qhead + 1) % QUEUE;
    g_qlen--;
    return true;
}

void SDL_FlushEvents(Uint32 lo, Uint32 hi) {
    int n = g_qlen;
    for (int i = 0; i < n; i++) {
        SDL_Event ev = g_queue[g_qhead];
        g_qhead = (g_qhead + 1) % QUEUE;
        g_qlen--;
        if (ev.type < lo || ev.type > hi) SDL_PushEvent(&ev);
    }
}

bool SDL_AddEventWatch(SDL_EventFilter f, void *u) { return true; }
const bool *SDL_GetKeyboardState(int *n) { if (n) *n = SDL_SCANCODE_COUNT; return g_keys; }
SDL_Keymod SDL_GetModState(void) { return g_mod; }
void SDL_SetModState(SDL_Keymod m) { g_mod = m; }
SDL_MouseButtonFlags SDL_GetMouseState(float *x, float *y) { if (x) *x = g_mx; if (y) *y = g_my; return g_buttons; }
void SDL_WarpMouseInWindow(SDL_Window *w, float x, float y) { g_mx = x; g_my = y; }

static const struct { SDL_Keycode k; SDL_Scancode sc; const char *n; } NAMES[] = {
    { SDLK_RETURN, SDL_SCANCODE_RETURN, "Return" }, { SDLK_ESCAPE, SDL_SCANCODE_ESCAPE, "Escape" },
    { SDLK_BACKSPACE, SDL_SCANCODE_BACKSPACE, "Backspace" }, { SDLK_TAB, SDL_SCANCODE_TAB, "Tab" },
    { SDLK_CAPSLOCK, SDL_SCANCODE_CAPSLOCK, "CapsLock" }, { SDLK_SPACE, SDL_SCANCODE_SPACE, "Space" }, { SDLK_LSHIFT, SDL_SCANCODE_LSHIFT, "Left Shift" },
    { SDLK_LCTRL, SDL_SCANCODE_LCTRL, "Left Ctrl" }, { SDLK_LALT, SDL_SCANCODE_LALT, "Left Alt" },
    { SDLK_UP, SDL_SCANCODE_UP, "Up" }, { SDLK_DOWN, SDL_SCANCODE_DOWN, "Down" },
    { SDLK_LEFT, SDL_SCANCODE_LEFT, "Left" }, { SDLK_RIGHT, SDL_SCANCODE_RIGHT, "Right" },
};

SDL_Scancode SDL_GetScancodeFromKey(SDL_Keycode k, SDL_Keymod *m) {
    if (k >= SDLK_A && k <= SDLK_Z) return (SDL_Scancode)(SDL_SCANCODE_A + (k - SDLK_A));
    if (k >= SDLK_1 && k <= SDLK_9) return (SDL_Scancode)(SDL_SCANCODE_1 + (k - SDLK_1));
    if (k == SDLK_0) return SDL_SCANCODE_0;
    if (k >= SDLK_F1 && k <= SDLK_F12) return (SDL_Scancode)(SDL_SCANCODE_F1 + (k - SDLK_F1));
    for (size_t i = 0; i < sizeof NAMES / sizeof *NAMES; i++) if (NAMES[i].k == k) return NAMES[i].sc;
    return SDL_SCANCODE_UNKNOWN;
}

const char *SDL_GetKeyName(SDL_Keycode k) {
    static char b[8];
    if (k >= SDLK_F1 && k <= SDLK_F12) { snprintf(b, sizeof b, "F%d", (int)(k - SDLK_F1) + 1); return b; }
    for (size_t i = 0; i < sizeof NAMES / sizeof *NAMES; i++) if (NAMES[i].k == k) return NAMES[i].n;
    if (k > 32 && k < 127) { b[0] = (char)(k >= 'a' && k <= 'z' ? k - 32 : k); b[1] = 0; return b; }
    return "";
}

SDL_Keycode SDL_GetKeyFromName(const char *n) {
    for (size_t i = 0; i < sizeof NAMES / sizeof *NAMES; i++) if (!strcasecmp(NAMES[i].n, n)) return NAMES[i].k;
    if (n[0] && !n[1]) return (SDL_Keycode)(n[0] >= 'A' && n[0] <= 'Z' ? n[0] + 32 : n[0]);
    if ((n[0] == 'F' || n[0] == 'f') && atoi(n + 1) >= 1 && atoi(n + 1) <= 12) return SDLK_F1 + (SDL_Keycode)(atoi(n + 1) - 1);
    return SDLK_UNKNOWN;
}

/* Text: the system's keyboard, once, when the game starts to take it. */
static bool g_text;
bool SDL_TextInputActive(SDL_Window *w) { return g_text; }
bool SDL_StopTextInput(SDL_Window *w) { g_text = false; return true; }
bool SDL_StartTextInput(SDL_Window *w) {
    static char buf[32];
    SwkbdState kb;
    if (g_text) return true;
    g_text = true;
    buf[0] = 0;
    /* a new character's name, or how much gold to take off a pile: typed over what the box has, and answered at once */
    swkbdInit(&kb, g_title ? SWKBD_TYPE_WESTERN : SWKBD_TYPE_NUMPAD, 2, g_title ? 12 : 5);
    swkbdSetValidation(&kb, SWKBD_NOTEMPTY_NOTBLANK, 0, 0);
    if (swkbdInputText(&kb, buf, sizeof buf) == SWKBD_BUTTON_CONFIRM) {
        for (int i = 0; i < 12; i++) tap(SDLK_BACKSPACE);
        SDL_Event ev;
        SDL_zero(ev);
        ev.type = SDL_EVENT_TEXT_INPUT;
        ev.text.text = buf;
        SDL_PushEvent(&ev);
        tap(SDLK_RETURN);
    } else tap(SDLK_ESCAPE);
    return true;
}
bool SDL_HasClipboardText(void) { return false; }
char *SDL_GetClipboardText(void) { return calloc(1, 1); }

/* ---- The picture ---- */

bool SDL_CreateWindowAndRenderer(const char *t, int w, int h, SDL_WindowFlags f, SDL_Window **win, SDL_Renderer **ren) {
    *win = &g_window;
    *ren = &g_renderer;
    return true;
}
SDL_Texture *SDL_CreateTexture(SDL_Renderer *r, SDL_PixelFormat f, SDL_TextureAccess a, int w, int h) {
    g_texture.w = w;
    g_texture.h = h;
    return &g_texture;
}
void SDL_DestroyTexture(SDL_Texture *t) {}
void SDL_DestroyRenderer(SDL_Renderer *r) {}
void SDL_DestroyWindow(SDL_Window *w) {}
bool SDL_UpdateTexture(SDL_Texture *t, const SDL_Rect *r, const void *px, int pitch) { return true; }
bool SDL_RenderClear(SDL_Renderer *r) { return true; }
bool SDL_RenderTexture(SDL_Renderer *r, SDL_Texture *t, const SDL_FRect *a, const SDL_FRect *b) { return true; }
bool SDL_SetTextureScaleMode(SDL_Texture *t, SDL_ScaleMode m) { return true; }
bool SDL_SetRenderLogicalPresentation(SDL_Renderer *r, int w, int h, SDL_RendererLogicalPresentation m) { return true; }
bool SDL_SetRenderVSync(SDL_Renderer *r, int v) { return true; }
bool SDL_SetWindowFullscreen(SDL_Window *w, bool f) { return true; }
bool SDL_SetWindowSize(SDL_Window *w, int a, int b) { return true; }
bool SDL_SetWindowTitle(SDL_Window *w, const char *t) { return true; }
bool SDL_HideCursor(void) { return true; }
bool SDL_ShowCursor(void) { return true; }
bool SDL_RenderCoordinatesFromWindow(SDL_Renderer *r, float wx, float wy, float *x, float *y) { *x = wx; *y = wy; return true; }
bool SDL_RenderCoordinatesToWindow(SDL_Renderer *r, float x, float y, float *wx, float *wy) { *wx = x; *wy = y; return true; }

/* What a picture costs, every two seconds into log.txt: "draw" records it, "wait" is for the GPU, the rest is the game's. */
static void note_cost(void) {
    static u64 last, busy, busy_max, wait;
    static int n;
    static float gpu;
    gpu_stats g;
    sf_upd_stats u;
    u64 now = svcGetSystemTick();
    if (!last) { last = now; return; } /* the first picture came with the map's load */
    gpu_get_stats(&g);
    busy += g.busy;
    wait += g.wait;
    if (g.busy > busy_max) busy_max = g.busy;
    gpu += C3D_GetDrawingTime();
    n++;
    if (now - last < SYSCLOCK_ARM11 * 2ull) return;
    const double ms = CPU_TICKS_PER_MSEC * n;
    sf_upd_stream_stats(&u);
    fprintf(stderr, "%.1f s: %.1f fps; ms a picture: draw %.1f (worst %.1f) wait %.1f rest %.1f, gpu %.1f; %d quads %d batches %d new %d dropped, "
            "%d pages %d emptied; heap %.1f MB pixels %.1f files %.1f linear free %.1f, %ld reads %ld errors\n",
            (double)SDL_GetTicks() / 1000.0, n * (double)SYSCLOCK_ARM11 / (double)(now - last), (double)busy / ms, (double)busy_max / CPU_TICKS_PER_MSEC,
            (double)wait / ms, (double)(now - last - busy - wait) / ms, (double)gpu / n, g.quads, g.batches, g.uploads, g.dropped, g.pages, g.evictions,
            (double)(mallinfo().uordblks - g_spare_size) / MB, (double)u.bytes / MB, (double)u.kept / MB, (double)linearSpaceFree() / MB, u.reads, u.errors);
    last = now;
    busy = busy_max = wait = 0;
    n = 0;
    gpu = 0.0f;
}

bool SDL_RenderPresent(SDL_Renderer *r) {
    /* the player stands at (320, 240): the top screen shows the 640 x 384 around it */
    int n;
    const page_tile *t = page_tiles(&n);
    gpu_pieces((const short (*)[8])t, n, g_page >= PAGE_TITLE);
    if (g_view.close) gpu_bottom(g_view.x, g_view.y, 320, 240);
    else gpu_bottom(0, 0, 640, 480);
    gpu_present(0, g_top_y < 0 ? 48 : g_top_y, 640, 384, g_top_y < 0);
    g_top_y = -1;
    note_cost();
    sf_upd_trim();
    g_scanned = 0;
    return true;
}

/* ---- Threads: the game's are for wide zoomed-out views only ---- */

int SDL_GetNumLogicalCPUCores(void) { return 1; }
SDL_Semaphore *SDL_CreateSemaphore(Uint32 v) { return NULL; }
void SDL_WaitSemaphore(SDL_Semaphore *s) {}
void SDL_SignalSemaphore(SDL_Semaphore *s) {}
SDL_Thread *SDL_CreateThreadRuntime(SDL_ThreadFunction f, const char *n, void *d, SDL_FunctionPointer a, SDL_FunctionPointer b) { return NULL; }
void SDL_DetachThread(SDL_Thread *t) {}
int SDL_AddAtomicInt(SDL_AtomicInt *a, int v) { return __atomic_fetch_add(&a->value, v, __ATOMIC_SEQ_CST); }
int SDL_SetAtomicInt(SDL_AtomicInt *a, int v) { return __atomic_exchange_n(&a->value, v, __ATOMIC_SEQ_CST); }
int SDL_GetAtomicInt(SDL_AtomicInt *a) { return __atomic_load_n(&a->value, __ATOMIC_SEQ_CST); }

/* ---- Files and the rest ---- */

bool SDL_GetPathInfo(const char *p, SDL_PathInfo *i) {
    struct stat st;
    if (stat(p, &st)) return false;
    if (i) *i = (SDL_PathInfo){ .type = S_ISDIR(st.st_mode) ? SDL_PATHTYPE_DIRECTORY : SDL_PATHTYPE_FILE, .size = (Uint64)st.st_size };
    return true;
}
bool SDL_CreateDirectory(const char *p) { return mkdir(p, 0777) == 0; }
bool SDL_RemovePath(const char *p) { return remove(p) == 0 || rmdir(p) == 0; }
bool SDL_RenamePath(const char *a, const char *b) { return rename(a, b) == 0; }
bool SDL_EnumerateDirectory(const char *p, SDL_EnumerateDirectoryCallback cb, void *u) { return false; }
char *SDL_GetPrefPath(const char *org, const char *app) { return strdup(ROOT "/"); }
const char *SDL_GetBasePath(void) { return ROOT "/"; }
void SDL_ShowOpenFolderDialog(SDL_DialogFileCallback cb, void *u, SDL_Window *w, const char *d, bool m) { cb(u, NULL, -1); }
bool SDL_ShowSimpleMessageBox(SDL_MessageBoxFlags f, const char *t, const char *m, SDL_Window *w) {
    errorConf e;
    fprintf(stderr, "%s: %s\n", t, m);
    errorInit(&e, ERROR_TEXT_WORD_WRAP, CFG_LANGUAGE_EN);
    errorText(&e, m);
    errorDisp(&e);
    return true;
}
bool SDL_ShowMessageBox(const SDL_MessageBoxData *d, int *hit) { *hit = 0; return SDL_ShowSimpleMessageBox(0, d->title, d->message, NULL); }
bool SDL_SetHint(const char *n, const char *v) { return true; }
const char *SDL_GetError(void) { return ""; }
void SDL_free(void *p) { free(p); }
int SDL_strcasecmp(const char *a, const char *b) { return strcasecmp(a, b); }
SDL_Surface *SDL_CreateSurfaceFrom(int w, int h, SDL_PixelFormat f, void *px, int pitch) { return NULL; }
void SDL_DestroySurface(SDL_Surface *s) {}
bool SDL_SavePNG(SDL_Surface *s, const char *f) { return false; }

/* ---- Sound: every stream mixed into one ndsp channel ---- */

enum { RATE = 32000, FRAMES = 1024, CHUNKS = 8 };
struct SDL_AudioStream {
    SDL_AudioStream *next;
    SDL_AudioSpec spec;
    struct { const uint8_t *p; int len; } q[CHUNKS]; /* the clips themselves: they outlive their stream's use of them */
    int nq, at;          /* bytes taken of q[0] */
    uint32_t frac;       /* 16.16 between two frames */
    int gain;            /* of 256 */
    int bound;
    SDL_AudioStreamCallback get;
    void *ud;
};
static SDL_AudioStream *g_streams;
static RecursiveLock g_alock;
static ndspWaveBuf g_wave[2];
static int16_t *g_pcm;
static Thread g_mixer;
static volatile int g_mix_on;
static LightEvent g_mix_go;
static int g_dev_gain = 256, g_dev_paused, g_have_dsp;

static void mix_one(SDL_AudioStream *st, int32_t *out) {
    const int wide = st->spec.format == SDL_AUDIO_S16, ch = st->spec.channels, size = (wide ? 2 : 1) * ch;
    const uint32_t step = (uint32_t)(((uint64_t)st->spec.freq << 16) / RATE);
    const int gain = st->gain * g_dev_gain >> 8;
    for (int i = 0; i < FRAMES; i++) {
        while (st->nq && st->at + size > st->q[0].len) {
            st->at -= st->q[0].len;
            if (st->at < 0) st->at = 0;
            memmove(st->q, st->q + 1, (size_t)--st->nq * sizeof *st->q);
        }
        if (!st->nq) return;
        const uint8_t *p = st->q[0].p + st->at;
        int l = wide ? (int16_t)(p[0] | p[1] << 8) : (p[0] - 128) << 8;
        int r = ch == 1 ? l : wide ? (int16_t)(p[2] | p[3] << 8) : (p[1] - 128) << 8;
        out[2 * i] += l * gain >> 8;
        out[2 * i + 1] += r * gain >> 8;
        st->frac += step;
        st->at += (int)(st->frac >> 16) * size;
        st->frac &= 0xFFFF;
    }
}

static void mixer(void *arg) {
    static int32_t sum[FRAMES * 2];
    while (g_mix_on) {
        for (int k = 0; k < 2; k++) {
            if (g_wave[k].status != NDSP_WBUF_DONE && g_wave[k].status != NDSP_WBUF_FREE) continue;
            memset(sum, 0, sizeof sum);
            RecursiveLock_Lock(&g_alock);
            for (SDL_AudioStream *st = g_dev_paused ? NULL : g_streams; st; st = st->next) {
                if (!st->bound) continue;
                if (st->get) st->get(st->ud, st, 0, 0);
                if (st->nq) mix_one(st, sum);
            }
            RecursiveLock_Unlock(&g_alock);
            int16_t *o = g_pcm + k * FRAMES * 2;
            for (int i = 0; i < FRAMES * 2; i++) o[i] = (int16_t)(sum[i] > 32767 ? 32767 : sum[i] < -32768 ? -32768 : sum[i]);
            DSP_FlushDataCache(o, FRAMES * 4);
            g_wave[k].data_vaddr = o;
            g_wave[k].nsamples = FRAMES;
            ndspChnWaveBufAdd(0, &g_wave[k]);
        }
        LightEvent_Wait(&g_mix_go);
    }
}
static void mix_wake(void *arg) { LightEvent_Signal(&g_mix_go); }

SDL_AudioDeviceID SDL_OpenAudioDevice(SDL_AudioDeviceID id, const SDL_AudioSpec *spec) {
    float vol[12] = { 1.0f, 1.0f };
    if (g_have_dsp) return 1;
    if (R_FAILED(ndspInit())) { fprintf(stderr, "no sound: is sdmc:/3ds/dspfirm.cdc there?\n"); return 0; }
    g_pcm = linearAlloc(FRAMES * 4 * 2);
    if (!g_pcm) { ndspExit(); return 0; }
    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    ndspChnReset(0);
    ndspChnSetInterp(0, NDSP_INTERP_LINEAR);
    ndspChnSetRate(0, RATE);
    ndspChnSetFormat(0, NDSP_FORMAT_STEREO_PCM16);
    ndspChnSetMix(0, vol);
    memset(g_wave, 0, sizeof g_wave);
    LightEvent_Init(&g_mix_go, RESET_ONESHOT);
    ndspSetCallback(mix_wake, NULL);
    g_mix_on = 1;
    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    g_mixer = threadCreate(mixer, NULL, 16 * 1024, prio - 1, g_new ? 2 : -2, false); /* a New one's third core */
    if (!g_mixer) g_mixer = threadCreate(mixer, NULL, 16 * 1024, prio - 1, -2, false);
    g_have_dsp = 1;
    return 1;
}
void SDL_CloseAudioDevice(SDL_AudioDeviceID d) {
    if (!g_have_dsp) return;
    g_mix_on = 0;
    LightEvent_Signal(&g_mix_go);
    if (g_mixer) { threadJoin(g_mixer, U64_MAX); threadFree(g_mixer); g_mixer = NULL; }
    ndspExit();
    linearFree(g_pcm);
    g_have_dsp = 0;
}
bool SDL_PauseAudioDevice(SDL_AudioDeviceID d) { g_dev_paused = 1; return true; }
bool SDL_ResumeAudioDevice(SDL_AudioDeviceID d) { g_dev_paused = 0; return true; }
bool SDL_SetAudioDeviceGain(SDL_AudioDeviceID d, float g) { g_dev_gain = (int)(g * 256.0f); return true; }
const char *SDL_GetCurrentAudioDriver(void) { return "ndsp"; }

SDL_AudioStream *SDL_CreateAudioStream(const SDL_AudioSpec *a, const SDL_AudioSpec *b) {
    SDL_AudioStream *st = calloc(1, sizeof *st);
    if (!st) return NULL;
    st->spec = *a;
    st->gain = 256;
    RecursiveLock_Lock(&g_alock);
    st->next = g_streams;
    g_streams = st;
    RecursiveLock_Unlock(&g_alock);
    return st;
}
void SDL_DestroyAudioStream(SDL_AudioStream *st) {
    if (!st) return;
    RecursiveLock_Lock(&g_alock);
    for (SDL_AudioStream **p = &g_streams; *p; p = &(*p)->next)
        if (*p == st) { *p = st->next; break; }
    RecursiveLock_Unlock(&g_alock);
    free(st);
}
bool SDL_BindAudioStream(SDL_AudioDeviceID d, SDL_AudioStream *st) { st->bound = 1; return true; }
bool SDL_LockAudioStream(SDL_AudioStream *st) { RecursiveLock_Lock(&g_alock); return true; }
bool SDL_UnlockAudioStream(SDL_AudioStream *st) { RecursiveLock_Unlock(&g_alock); return true; }
bool SDL_SetAudioStreamGain(SDL_AudioStream *st, float g) { st->gain = (int)(g * 256.0f); return true; }
bool SDL_SetAudioStreamGetCallback(SDL_AudioStream *st, SDL_AudioStreamCallback cb, void *ud) {
    RecursiveLock_Lock(&g_alock);
    st->get = cb;
    st->ud = ud;
    RecursiveLock_Unlock(&g_alock);
    return true;
}
bool SDL_ClearAudioStream(SDL_AudioStream *st) {
    RecursiveLock_Lock(&g_alock);
    st->nq = st->at = 0;
    st->frac = 0;
    RecursiveLock_Unlock(&g_alock);
    return true;
}
bool SDL_FlushAudioStream(SDL_AudioStream *st) { return true; }
bool SDL_PutAudioStreamData(SDL_AudioStream *st, const void *p, int len) {
    bool ok = false;
    RecursiveLock_Lock(&g_alock);
    if (st->nq < CHUNKS) {
        st->q[st->nq].p = p;
        st->q[st->nq++].len = len;
        ok = true;
    }
    RecursiveLock_Unlock(&g_alock);
    return ok;
}
int SDL_GetAudioStreamQueued(SDL_AudioStream *st) {
    int n = 0;
    RecursiveLock_Lock(&g_alock);
    for (int i = 0; i < st->nq; i++) n += st->q[i].len;
    n -= st->nq ? st->at : 0;
    RecursiveLock_Unlock(&g_alock);
    return n > 0 ? n : 0;
}
int SDL_GetAudioStreamAvailable(SDL_AudioStream *st) { return SDL_GetAudioStreamQueued(st); }

/* ---- Start and end ---- */

bool SDL_Init(SDL_InitFlags f) { hidSetRepeatParameters(18, 6); return true; }
void SDL_Quit(void) {}

static char g_args[512];
int SDL_RunApp(int argc, char **argv, int (*fn)(int, char **), void *reserved) {
    static char *av[32] = { "sfplay" };
    int n = 1;
    SDL_GetTicks(); /* the clock starts here */
    APT_CheckNew3DS(&g_new);
    gfxInitDefault();
    mkdir("sdmc:/3ds", 0777);
    mkdir(ROOT, 0777);
    chdir(ROOT);
    freopen(ROOT "/log.txt", "w", stderr);
    setvbuf(stderr, NULL, _IOLBF, 1024);
    RecursiveLock_Init(&g_alock);
    static aptHookCookie cookie;
    aptHook(&cookie, on_apt, NULL);
    FILE *f = fopen(ROOT "/args.txt", "r"); /* for tests: the command line's words, after the program's name */
    if (f) {
        g_args[fread(g_args, 1, sizeof g_args - 1, f)] = 0;
        fclose(f);
        for (char *t = strtok(g_args, " \r\n"); t && n < 30; t = strtok(NULL, " \r\n")) {
            if (strcmp(t, "--first-model")) av[n++] = t;
            else g_new = false; /* the clock, the caches and the memory of the first one on a New one */
        }
    } else {
        av[n++] = "--title";
        av[n++] = "--fps";
        av[n++] = "0";
        av[n++] = GAMEDIR;
    }
    osSetSpeedupEnable(g_new);
    /* 57 MB: its 80 (app.rsf) less the linear memory and the program */
    if (!g_new && envGetHeapSize() > 57 * MB && (g_spare = malloc(envGetHeapSize() - 57 * MB))) g_spare_size = envGetHeapSize() - 57 * MB;
    /* The game itself took up to 39 MB; a map's files are 21 to 33, the player's alone 11. */
    const long heap = (long)(envGetHeapSize() - g_spare_size), keep = heap - 45 * MB;
    sf_upd_stream(heap > 64 * MB ? 16 * MB : 3 * MB, keep < 2 * MB ? 2 * MB : keep > 48 * MB ? 48 * MB : keep);
    if (gpu_init(8, 1)) {
        SDL_ShowSimpleMessageBox(0, "OpenFlare", "The GPU could not be set up.", NULL);
        gfxExit();
        return 1;
    }
    struct stat st;
    if (stat(GAMEDIR "/System", &st) != 0) {
        SDL_ShowSimpleMessageBox(0, "OpenFlare", "Copy the game's folder to the SD card first:\n\n/3ds/openflare/ShadowFlare", NULL);
        gpu_exit();
        gfxExit();
        return 1;
    }
    fprintf(stderr, "OpenFlare on a %s model: heap %.1f MB, linear %.1f, the application's memory %.1f\n", g_new ? "New" : "first",
            (double)(envGetHeapSize() - g_spare_size) / MB, (double)envGetLinearHeapSize() / MB, (double)osGetMemRegionSize(MEMREGION_APPLICATION) / MB);
    int rc = fn(n, av);
    fprintf(stderr, "ended: %d\n", rc);
    gpu_exit();
    gfxExit();
    return rc;
}
