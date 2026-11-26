/* SDL3 implementation of shrine/input.h. See include/shrine/input_sdl.h. */
#include <shrine/input_sdl.h>

#include "shrine_input_native.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#if !SDL_VERSION_ATLEAST(3, 4, 0)
#error "shrine input needs SDL 3.4 or newer (pens, pinch gestures)"
#endif

#define HID_KEYBOARD 0x07u
#define HID_CONSUMER 0x0Cu
#define HID(page, usage) (((uint32_t)(page) << 16) | (uint32_t)(usage))
#define DEG_TO_RAD 0.017453292519943295f
#define NO_OFFSET UINT64_MAX

/* ---- State ------------------------------------------------------------------------------------- */

typedef struct {
    bool active;
    bool keyboard_hidden;
    si_session id;
    uint64_t epoch, revision, acked;
    char *text;
    size_t len, cap;
    si_range selection, marked;
    uint32_t flags, keyboard;
} text_session;

typedef struct {
    si_surface id;
    SDL_WindowID window_id;
    SDL_Window *window;
    float pt; /* points per SDL window coordinate */
    float width, height, scale;
    float inset[4]; /* top, right, bottom, left */
    bool focused, occluded, hidden, raw;
    uint32_t cursor;
    text_session text;
} surface;

typedef struct {
    si_pointer id;
    uint32_t kind;
    uint64_t device, finger; /* SDL identity */
    si_surface surface;      /* 0 until the first positioned event */
    uint32_t buttons, valid;
    si_point position;
    float pressure, twist;
    si_point tilt;
    bool leave_pending; /* left the window while captured */
} pointer;

typedef struct {
    si_event *events;
    void *(*owned)[2]; /* heap payloads the event borrows from */
    size_t len, cap;
} queue;

struct si_host {
    uint32_t flags;
    bool failed;
    bool native_scroll; /* scroll comes from the platform, not from SDL's wheel events */
    bool batch_out;
    queue ready;   /* what si_poll hands out; [head, len) is live */
    size_t head;
    queue incoming; /* filled by feed; merged into ready by si_poll */

    surface *surfaces;
    size_t surface_count, surface_cap;
    pointer *pointers;
    size_t pointer_count, pointer_cap;

    uint64_t seq, next_surface, next_pointer, next_gesture;
    si_gesture pinch;
    uint32_t modifiers;

    bool capture_active;
    si_surface capture_surface;
    si_pointer capture_pointer;

    SDL_Cursor *cursors[SI_CURSOR_RESIZE_NE_SW + 1];
};

/* ---- Small helpers ----------------------------------------------------------------------------- */

static bool grow(void **data, size_t *cap, size_t need, size_t elem)
{
    if (need <= *cap) {
        return true;
    }
    size_t next = *cap ? *cap * 2 : 16;
    while (next < need) {
        next *= 2;
    }
    void *p = realloc(*data, next * elem);
    if (!p) {
        return false;
    }
    *data = p;
    *cap = next;
    return true;
}

static bool queue_reserve(queue *q, size_t need)
{
    if (need <= q->cap) {
        return true;
    }
    size_t cap_events = q->cap, cap_owned = q->cap;
    void *events = q->events, *owned = q->owned;
    bool ok = grow(&events, &cap_events, need, sizeof *q->events);
    q->events = events;
    ok = ok && grow(&owned, &cap_owned, cap_events, sizeof *q->owned);
    q->owned = owned;
    if (ok) {
        q->cap = cap_events;
    }
    return ok;
}

static void queue_free_range(queue *q, size_t from, size_t to)
{
    for (size_t i = from; i < to; ++i) {
        free(q->owned[i][0]);
        free(q->owned[i][1]);
    }
}

/* Appends a zeroed event with the envelope filled in. Takes ownership of the payloads either way. */
static si_event *push(si_host *h, si_surface s, uint64_t time_ns, uint32_t kind, void *own0, void *own1)
{
    queue *q = &h->incoming;
    if (!queue_reserve(q, q->len + 1)) {
        free(own0);
        free(own1);
        h->failed = true;
        return NULL;
    }
    si_event *e = &q->events[q->len];
    memset(e, 0, sizeof *e);
    e->surface = s;
    e->time_ns = time_ns;
    e->seq = ++h->seq;
    e->kind = kind;
    q->owned[q->len][0] = own0;
    q->owned[q->len][1] = own1;
    q->len++;
    return e;
}

/* Heap copy with a trailing NUL (never NULL on success, so empty text still has a valid pointer). */
static char *copy_bytes(si_host *h, const char *p, size_t n)
{
    char *c = malloc(n + 1);
    if (!c) {
        h->failed = true;
        return NULL;
    }
    if (n) {
        memcpy(c, p, n);
    }
    c[n] = 0;
    return c;
}

static surface *surface_by_id(const si_host *h, si_surface id)
{
    for (size_t i = 0; id && i < h->surface_count; ++i) {
        if (h->surfaces[i].id == id) {
            return &h->surfaces[i];
        }
    }
    return NULL;
}

static surface *surface_by_window(const si_host *h, SDL_WindowID id)
{
    for (size_t i = 0; id && i < h->surface_count; ++i) {
        if (h->surfaces[i].window_id == id) {
            return &h->surfaces[i];
        }
    }
    return NULL;
}

static uint32_t map_modifiers(SDL_Keymod m)
{
    uint32_t r = 0;
    if (m & SDL_KMOD_SHIFT) r |= SI_SHIFT;
    if (m & SDL_KMOD_CTRL) r |= SI_CTRL;
    if (m & SDL_KMOD_ALT) r |= SI_ALT;
    if (m & SDL_KMOD_GUI) r |= SI_META;
    if (m & SDL_KMOD_CAPS) r |= SI_CAPS;
    if (m & SDL_KMOD_NUM) r |= SI_NUM;
    return r; /* SDL does not report Fn. */
}

/* ---- UTF-8 ------------------------------------------------------------------------------------- */

/* Length of the longest valid UTF-8 prefix. */
static size_t utf8_valid_prefix(const char *s, size_t n)
{
    const unsigned char *p = (const unsigned char *)s;
    size_t i = 0;
    while (i < n) {
        unsigned char c = p[i];
        size_t need;
        uint32_t cp, min;
        if (c < 0x80) { i++; continue; }
        else if ((c & 0xE0) == 0xC0) { need = 1; cp = c & 0x1Fu; min = 0x80; }
        else if ((c & 0xF0) == 0xE0) { need = 2; cp = c & 0x0Fu; min = 0x800; }
        else if ((c & 0xF8) == 0xF0) { need = 3; cp = c & 0x07u; min = 0x10000; }
        else break;
        if (n - i <= need) break;
        size_t k;
        for (k = 1; k <= need; ++k) {
            if ((p[i + k] & 0xC0) != 0x80) break;
            cp = (cp << 6) | (p[i + k] & 0x3Fu);
        }
        if (k <= need || cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) break;
        i += need + 1;
    }
    return i;
}

static bool utf8_boundary(const char *s, size_t n, uint64_t off)
{
    return off <= n && (off == n || ((unsigned char)s[off] & 0xC0) != 0x80);
}

/* Byte offset of the scalar `count` scalars in, clamped to the end. */
static size_t utf8_advance(const char *s, size_t n, int64_t count)
{
    size_t i = 0;
    while (i < n && count > 0) {
        i++;
        while (i < n && ((unsigned char)s[i] & 0xC0) == 0x80) {
            i++;
        }
        count--;
    }
    return i;
}

static bool range_ok(const char *s, size_t n, si_range r)
{
    return r.start <= r.end && utf8_boundary(s, n, r.start) && utf8_boundary(s, n, r.end);
}

static bool range_absent(si_range r)
{
    return r.start == NO_OFFSET && r.end == NO_OFFSET;
}

/* ---- Surface metrics and surface events -------------------------------------------------------- */

static void emit_surface(si_host *h, const surface *s, uint64_t t, uint32_t kind, uint32_t value)
{
    si_event *e = push(h, s->id, t, SI_EV_SURFACE, NULL, NULL);
    if (!e) {
        return;
    }
    e->as.surface.kind = kind;
    e->as.surface.value = value;
    e->as.surface.width = s->width;
    e->as.surface.height = s->height;
    e->as.surface.scale = s->scale;
    e->as.surface.inset_top = s->inset[0];
    e->as.surface.inset_right = s->inset[1];
    e->as.surface.inset_bottom = s->inset[2];
    e->as.surface.inset_left = s->inset[3];
}

/* Logical points are pixels divided by the display's content scale. SDL window coordinates already are
 * points where the platform scales windows (macOS, Wayland) and are pixels where it does not (Windows,
 * X11), so the conversion factor is pixel density over display scale. */
static void refresh_metrics(si_host *h, surface *s, uint64_t t, bool force)
{
    int w = 0, hgt = 0;
    SDL_GetWindowSize(s->window, &w, &hgt);
    float density = SDL_GetWindowPixelDensity(s->window);
    float display = SDL_GetWindowDisplayScale(s->window);
    if (!(density > 0.0f)) density = 1.0f;
    if (!(display > 0.0f)) display = density;
    float pt = density / display;
    float width = (float)w * pt, height = (float)hgt * pt;

    float inset[4] = {0, 0, 0, 0};
    SDL_Rect safe;
    if (SDL_GetWindowSafeArea(s->window, &safe)) {
        inset[0] = (float)safe.y * pt;
        inset[1] = (float)(w - safe.x - safe.w) * pt;
        inset[2] = (float)(hgt - safe.y - safe.h) * pt;
        inset[3] = (float)safe.x * pt;
        for (int i = 0; i < 4; ++i) {
            if (inset[i] < 0.0f) inset[i] = 0.0f;
        }
    }

    bool resized = force || width != s->width || height != s->height || display != s->scale;
    bool inset_changed = memcmp(inset, s->inset, sizeof inset) != 0;
    s->pt = pt;
    s->width = width;
    s->height = height;
    s->scale = display;
    memcpy(s->inset, inset, sizeof inset);
    if (resized) {
        emit_surface(h, s, t, SI_SURFACE_RESIZE, 0);
    }
    if (inset_changed) {
        emit_surface(h, s, t, SI_SURFACE_INSETS, 0);
    }
}

static void set_occluded(si_host *h, surface *s, uint64_t t, bool occluded)
{
    if (s->occluded != occluded) {
        s->occluded = occluded;
        emit_surface(h, s, t, SI_SURFACE_OCCLUSION, occluded);
    }
}

/* ---- Pointers ---------------------------------------------------------------------------------- */

static pointer *pointer_find(si_host *h, uint32_t family, uint64_t device, uint64_t finger)
{
    for (size_t i = 0; i < h->pointer_count; ++i) {
        pointer *p = &h->pointers[i];
        /* Pen and eraser are the same SDL device. */
        uint32_t f = p->kind == SI_ERASER ? (uint32_t)SI_PEN : p->kind;
        if (f == family && p->device == device && p->finger == finger) {
            return p;
        }
    }
    return NULL;
}

static pointer *pointer_get(si_host *h, uint32_t kind, uint64_t device, uint64_t finger)
{
    pointer *p = pointer_find(h, kind, device, finger);
    if (p) {
        return p;
    }
    void *data = h->pointers;
    if (!grow(&data, &h->pointer_cap, h->pointer_count + 1, sizeof *h->pointers)) {
        h->failed = true;
        return NULL;
    }
    h->pointers = data;
    p = &h->pointers[h->pointer_count++];
    memset(p, 0, sizeof *p);
    p->id = ++h->next_pointer;
    p->kind = kind;
    p->device = device;
    p->finger = finger;
    p->pressure = kind == SI_MOUSE ? 0.0f : 1.0f;
    return p;
}

static void pointer_remove(si_host *h, pointer *p)
{
    if (h->capture_active && h->capture_pointer == p->id) {
        h->capture_active = false;
    }
    *p = h->pointers[--h->pointer_count];
}

static void apply_cursor(si_host *h, const surface *s)
{
    uint32_t c = s->cursor ? s->cursor : (uint32_t)SI_CURSOR_DEFAULT;
    if (c == SI_CURSOR_HIDDEN) {
        SDL_HideCursor();
        return;
    }
    static const SDL_SystemCursor map[SI_CURSOR_RESIZE_NE_SW + 1] = {
        [SI_CURSOR_DEFAULT] = SDL_SYSTEM_CURSOR_DEFAULT,
        [SI_CURSOR_TEXT] = SDL_SYSTEM_CURSOR_TEXT,
        [SI_CURSOR_HAND] = SDL_SYSTEM_CURSOR_POINTER,
        [SI_CURSOR_CROSSHAIR] = SDL_SYSTEM_CURSOR_CROSSHAIR,
        [SI_CURSOR_MOVE] = SDL_SYSTEM_CURSOR_MOVE,
        [SI_CURSOR_RESIZE_X] = SDL_SYSTEM_CURSOR_EW_RESIZE,
        [SI_CURSOR_RESIZE_Y] = SDL_SYSTEM_CURSOR_NS_RESIZE,
        [SI_CURSOR_RESIZE_NW_SE] = SDL_SYSTEM_CURSOR_NWSE_RESIZE,
        [SI_CURSOR_RESIZE_NE_SW] = SDL_SYSTEM_CURSOR_NESW_RESIZE,
    };
    if (!h->cursors[c]) {
        h->cursors[c] = SDL_CreateSystemCursor(map[c]);
    }
    if (h->cursors[c]) {
        SDL_SetCursor(h->cursors[c]);
    }
    SDL_ShowCursor();
}

static void emit_pointer(si_host *h, const surface *s, const pointer *p, uint64_t t, uint32_t phase, uint32_t changed)
{
    uint32_t valid = p->valid;
    /* Hover: in range but not in contact. Never set for touch, which only exists while in contact. */
    if ((p->kind == SI_MOUSE && p->buttons == 0) || ((p->kind == SI_PEN || p->kind == SI_ERASER) && !(p->buttons & SI_PRIMARY))) {
        valid |= SI_HOVER;
    }

    /* Coalesce adjacent moves of one pointer. Only the not-yet-polled tail is ever rewritten, and any
     * other event in between (which may be a button, key or phase change) breaks the run. */
    queue *q = &h->incoming;
    if (phase == SI_MOVE && !s->raw && q->len > 0) {
        si_event *last = &q->events[q->len - 1];
        si_pointer_event *lp = &last->as.pointer;
        if (last->kind == SI_EV_POINTER && last->surface == s->id && lp->phase == SI_MOVE && lp->id == p->id && lp->kind == p->kind &&
            lp->buttons == p->buttons && lp->modifiers == h->modifiers) {
            last->time_ns = t;
            lp->valid = valid;
            lp->position = p->position;
            lp->pressure = p->pressure;
            lp->tilt = p->tilt;
            lp->twist = p->twist;
            return;
        }
    }

    si_event *e = push(h, s->id, t, SI_EV_POINTER, NULL, NULL);
    if (!e) {
        return;
    }
    si_pointer_event *pe = &e->as.pointer;
    pe->id = p->id;
    pe->kind = p->kind;
    pe->phase = phase;
    pe->buttons = p->buttons;
    pe->changed_button = changed;
    pe->modifiers = h->modifiers;
    pe->valid = valid;
    pe->position = p->position;
    pe->pressure = p->pressure;
    pe->tilt = p->tilt;
    pe->twist = p->twist;
}

/* Moves a pointer onto a surface, bracketing with LEAVE/ENTER. SDL's enter/leave window events carry no
 * position, so ENTER is issued lazily at the first positioned event instead. */
static void pointer_place(si_host *h, surface *s, pointer *p, uint64_t t, si_point position)
{
    if (p->surface != s->id) {
        surface *old = surface_by_id(h, p->surface);
        if (old) {
            emit_pointer(h, old, p, t, SI_LEAVE, 0);
        }
        p->surface = s->id;
        p->position = position;
        p->leave_pending = false;
        emit_pointer(h, s, p, t, SI_ENTER, 0);
        if (p->kind == SI_MOUSE) {
            apply_cursor(h, s);
        }
    }
    p->position = position;
}

static void pointer_leave(si_host *h, pointer *p, uint64_t t)
{
    surface *s = surface_by_id(h, p->surface);
    if (s) {
        emit_pointer(h, s, p, t, SI_LEAVE, 0);
    }
    p->surface = 0;
    p->leave_pending = false;
}

static si_point to_points(const surface *s, float x, float y)
{
    si_point p = {x * s->pt, y * s->pt};
    return p;
}

static uint32_t mouse_button_bit(uint8_t button)
{
    switch (button) {
    case SDL_BUTTON_LEFT: return SI_PRIMARY;
    case SDL_BUTTON_RIGHT: return SI_SECONDARY;
    case SDL_BUTTON_MIDDLE: return SI_MIDDLE;
    case SDL_BUTTON_X1: return SI_BACK;
    case SDL_BUTTON_X2: return SI_FORWARD;
    default: return 0;
    }
}

static bool synthetic_mouse(SDL_MouseID which)
{
    return which == SDL_TOUCH_MOUSEID || which == SDL_PEN_MOUSEID;
}

static void pen_sync(pointer *p, SDL_PenInputFlags state)
{
    uint32_t b = 0;
    if (state & SDL_PEN_INPUT_DOWN) b |= SI_PRIMARY;
    if (state & SDL_PEN_INPUT_BUTTON_1) b |= SI_SECONDARY;
    if (state & SDL_PEN_INPUT_BUTTON_2) b |= SI_MIDDLE;
    if (state & SDL_PEN_INPUT_BUTTON_3) b |= SI_BACK;
    if (state & SDL_PEN_INPUT_BUTTON_4) b |= SI_FORWARD;
    p->buttons = b;
    p->kind = (state & SDL_PEN_INPUT_ERASER_TIP) ? (uint32_t)SI_ERASER : (uint32_t)SI_PEN;
}

/* ---- Keys -------------------------------------------------------------------------------------- */

static uint32_t physical_usage(SDL_Scancode sc)
{
    /* SDL scancodes are USB keyboard-page usages up to the right GUI key. */
    if (sc >= SDL_SCANCODE_A && sc <= SDL_SCANCODE_RGUI) {
        return HID(HID_KEYBOARD, sc);
    }
    switch (sc) {
    case SDL_SCANCODE_SLEEP: return HID(HID_CONSUMER, 0x32);
    case SDL_SCANCODE_CHANNEL_INCREMENT: return HID(HID_CONSUMER, 0x9C);
    case SDL_SCANCODE_CHANNEL_DECREMENT: return HID(HID_CONSUMER, 0x9D);
    case SDL_SCANCODE_MEDIA_PLAY: return HID(HID_CONSUMER, 0xB0);
    case SDL_SCANCODE_MEDIA_PAUSE: return HID(HID_CONSUMER, 0xB1);
    case SDL_SCANCODE_MEDIA_RECORD: return HID(HID_CONSUMER, 0xB2);
    case SDL_SCANCODE_MEDIA_FAST_FORWARD: return HID(HID_CONSUMER, 0xB3);
    case SDL_SCANCODE_MEDIA_REWIND: return HID(HID_CONSUMER, 0xB4);
    case SDL_SCANCODE_MEDIA_NEXT_TRACK: return HID(HID_CONSUMER, 0xB5);
    case SDL_SCANCODE_MEDIA_PREVIOUS_TRACK: return HID(HID_CONSUMER, 0xB6);
    case SDL_SCANCODE_MEDIA_STOP: return HID(HID_CONSUMER, 0xB7);
    case SDL_SCANCODE_MEDIA_EJECT: return HID(HID_CONSUMER, 0xB8);
    case SDL_SCANCODE_MEDIA_PLAY_PAUSE: return HID(HID_CONSUMER, 0xCD);
    case SDL_SCANCODE_MEDIA_SELECT: return HID(HID_CONSUMER, 0x183);
    case SDL_SCANCODE_AC_NEW: return HID(HID_CONSUMER, 0x201);
    case SDL_SCANCODE_AC_OPEN: return HID(HID_CONSUMER, 0x202);
    case SDL_SCANCODE_AC_CLOSE: return HID(HID_CONSUMER, 0x203);
    case SDL_SCANCODE_AC_EXIT: return HID(HID_CONSUMER, 0x204);
    case SDL_SCANCODE_AC_SAVE: return HID(HID_CONSUMER, 0x207);
    case SDL_SCANCODE_AC_PRINT: return HID(HID_CONSUMER, 0x208);
    case SDL_SCANCODE_AC_PROPERTIES: return HID(HID_CONSUMER, 0x209);
    case SDL_SCANCODE_AC_SEARCH: return HID(HID_CONSUMER, 0x221);
    case SDL_SCANCODE_AC_HOME: return HID(HID_CONSUMER, 0x223);
    case SDL_SCANCODE_AC_BACK: return HID(HID_CONSUMER, 0x224);
    case SDL_SCANCODE_AC_FORWARD: return HID(HID_CONSUMER, 0x225);
    case SDL_SCANCODE_AC_STOP: return HID(HID_CONSUMER, 0x226);
    case SDL_SCANCODE_AC_REFRESH: return HID(HID_CONSUMER, 0x227);
    case SDL_SCANCODE_AC_BOOKMARKS: return HID(HID_CONSUMER, 0x22A);
    default: return 0; /* No HID equivalent known. */
    }
}

static bool printable(SDL_Keycode key)
{
    return !(key & (SDLK_SCANCODE_MASK | SDLK_EXTENDED_MASK)) && key >= 0x20 && key != 0x7F && key < 0x110000;
}

static uint32_t logical_key(SDL_Keycode key, uint32_t physical)
{
    if (printable(key)) {
        return (uint32_t)key;
    }
    uint32_t usage = physical;
    if (key & SDLK_SCANCODE_MASK) {
        usage = physical_usage((SDL_Scancode)(key & ~SDLK_SCANCODE_MASK));
    } else {
        switch (key) { /* Control characters SDL reports as keycodes. */
        case SDLK_RETURN: usage = HID(HID_KEYBOARD, 0x28); break;
        case SDLK_ESCAPE: usage = HID(HID_KEYBOARD, 0x29); break;
        case SDLK_BACKSPACE: usage = HID(HID_KEYBOARD, 0x2A); break;
        case SDLK_TAB: usage = HID(HID_KEYBOARD, 0x2B); break;
        case SDLK_DELETE: usage = HID(HID_KEYBOARD, 0x4C); break;
        default: break;
        }
    }
    return usage ? SI_KEY_SPECIAL_BASE + usage : 0;
}

/* The platform's shortcut modifier. */
#if defined(__APPLE__)
#define PRIMARY_MOD SI_META
#else
#define PRIMARY_MOD SI_CTRL
#endif

/* Editing action a key press means while a text session is open, or 0. */
static uint32_t text_action_for_key(SDL_Keycode key, uint32_t mods)
{
    if ((mods & PRIMARY_MOD) && !(mods & SI_ALT)) {
        switch (key) {
        case SDLK_Z: return (mods & SI_SHIFT) ? SI_ACT_REDO : SI_ACT_UNDO;
        case SDLK_Y: return SI_ACT_REDO;
        case SDLK_X: return SI_ACT_CUT;
        case SDLK_C: return SI_ACT_COPY;
        case SDLK_V: return SI_ACT_PASTE;
        case SDLK_A: return SI_ACT_SELECT_ALL;
        default: break;
        }
    }
    switch (key) {
    case SDLK_RETURN:
    case SDLK_KP_ENTER: return SI_ACT_SUBMIT;
    case SDLK_BACKSPACE: return SI_ACT_BACKSPACE;
    case SDLK_DELETE: return SI_ACT_DELETE;
    case SDLK_LEFT: return SI_ACT_LEFT;
    case SDLK_RIGHT: return SI_ACT_RIGHT;
    case SDLK_UP: return SI_ACT_UP;
    case SDLK_DOWN: return SI_ACT_DOWN;
    case SDLK_HOME: return SI_ACT_HOME;
    case SDLK_END: return SI_ACT_END;
    case SDLK_TAB: return SI_ACT_TAB;
    case SDLK_ESCAPE: return SI_ACT_ESCAPE;
    default: return 0;
    }
}

/* ---- Text mirror ------------------------------------------------------------------------------- */

static bool mirror_splice(si_host *h, text_session *m, si_range r, const char *t, size_t n)
{
    size_t removed = (size_t)(r.end - r.start);
    size_t len = m->len - removed + n;
    void *text = m->text;
    if (!grow(&text, &m->cap, len + 1, 1)) {
        h->failed = true;
        return false;
    }
    m->text = text;
    memmove(m->text + r.start + n, m->text + r.end, m->len - (size_t)r.end);
    if (n) {
        memcpy(m->text + r.start, t, n);
    }
    m->len = len;
    m->text[len] = 0;
    return true;
}

static void emit_text(si_host *h, const surface *s, uint64_t t, uint32_t kind, uint32_t action, uint64_t before, si_range range,
                      const char *text, size_t n)
{
    const text_session *m = &s->text;
    char *copy = copy_bytes(h, text, n);
    if (!copy) {
        return;
    }
    si_event *e = push(h, s->id, t, SI_EV_TEXT, copy, NULL);
    if (!e) {
        return;
    }
    si_text_event *te = &e->as.text;
    te->session = m->id;
    te->epoch = m->epoch;
    te->before = before;
    te->after = m->revision;
    te->kind = kind;
    te->action = action;
    te->modifiers = h->modifiers;
    te->range = range;
    te->text.ptr = copy;
    te->text.len = n;
    te->selection = m->selection;
}

/* Committed text: replaces the composition if there is one, otherwise the selection. */
static void text_commit(si_host *h, surface *s, uint64_t t, const char *text, size_t n)
{
    text_session *m = &s->text;
    si_range target = range_absent(m->marked) ? m->selection : m->marked;
    if (!mirror_splice(h, m, target, text, n)) {
        return;
    }
    uint64_t before = m->revision++;
    m->selection.start = m->selection.end = target.start + n;
    m->marked = si_no_range();
    emit_text(h, s, t, SI_TEXT_REPLACE, 0, before, target, text, n);
}

/* IME composition update. `start`/`length` are SDL's cursor within the composition, in scalars. */
static void text_compose(si_host *h, surface *s, uint64_t t, const char *text, size_t n, int32_t start, int32_t length)
{
    text_session *m = &s->text;
    bool marked = !range_absent(m->marked);
    if (n == 0) {
        if (!marked) {
            return;
        }
        si_range target = m->marked;
        if (!mirror_splice(h, m, target, NULL, 0)) {
            return;
        }
        uint64_t before = m->revision++;
        m->selection.start = m->selection.end = target.start;
        m->marked = si_no_range();
        emit_text(h, s, t, SI_TEXT_CANCEL, 0, before, target, "", 0);
        return;
    }
    si_range target = marked ? m->marked : m->selection;
    if (!mirror_splice(h, m, target, text, n)) {
        return;
    }
    uint64_t before = m->revision++;
    m->marked.start = target.start;
    m->marked.end = target.start + n;
    size_t a = start < 0 ? n : utf8_advance(text, n, start);
    size_t b = (start < 0 || length <= 0) ? a : utf8_advance(text, n, (int64_t)start + length);
    m->selection.start = target.start + a;
    m->selection.end = target.start + b;
    emit_text(h, s, t, SI_TEXT_MARK, 0, before, target, text, n);
}

static void text_start_native(surface *s)
{
    const text_session *m = &s->text;
    bool secure = (m->flags & SI_TEXT_SECURE) != 0;
    SDL_TextInputType type = secure ? SDL_TEXTINPUT_TYPE_TEXT_PASSWORD_HIDDEN : SDL_TEXTINPUT_TYPE_TEXT;
    switch (m->keyboard) {
    case SI_KEYBOARD_EMAIL:
        if (!secure) type = SDL_TEXTINPUT_TYPE_TEXT_EMAIL;
        break;
    case SI_KEYBOARD_NUMBER:
    case SI_KEYBOARD_DECIMAL:
    case SI_KEYBOARD_PHONE:
        type = secure ? SDL_TEXTINPUT_TYPE_NUMBER_PASSWORD_HIDDEN : SDL_TEXTINPUT_TYPE_NUMBER;
        break;
    default: break; /* SDL has no URL keyboard. */
    }
    bool plain = secure || m->keyboard != SI_KEYBOARD_DEFAULT;
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetNumberProperty(props, SDL_PROP_TEXTINPUT_TYPE_NUMBER, type);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTINPUT_CAPITALIZATION_NUMBER,
                          (plain || (m->flags & SI_TEXT_NO_AUTOCAP)) ? SDL_CAPITALIZE_NONE : SDL_CAPITALIZE_SENTENCES);
    /* SDL has one switch for prediction and spelling, so either opt-out turns both off. */
    SDL_SetBooleanProperty(props, SDL_PROP_TEXTINPUT_AUTOCORRECT_BOOLEAN,
                           !(plain || (m->flags & (SI_TEXT_NO_PREDICT | SI_TEXT_NO_SPELL))));
    SDL_SetBooleanProperty(props, SDL_PROP_TEXTINPUT_MULTILINE_BOOLEAN, (m->flags & SI_TEXT_MULTILINE) != 0);
    SDL_StartTextInputWithProperties(s->window, props);
    SDL_DestroyProperties(props);
}

static void text_end(surface *s, bool touch_sdl)
{
    text_session *m = &s->text;
    if (m->active && touch_sdl) {
        if (!range_absent(m->marked)) {
            SDL_ClearComposition(s->window);
        }
        SDL_StopTextInput(s->window);
    }
    free(m->text);
    memset(m, 0, sizeof *m);
}

/* ---- SDL event translation --------------------------------------------------------------------- */

static void surface_drop(si_host *h, surface *s, uint64_t t, bool touch_sdl)
{
    for (size_t i = h->pointer_count; i-- > 0;) {
        pointer *p = &h->pointers[i];
        if (p->surface != s->id) {
            continue;
        }
        if (p->buttons) {
            p->buttons = 0;
            emit_pointer(h, s, p, t, SI_CANCEL, 0);
        }
        emit_pointer(h, s, p, t, SI_LEAVE, 0);
        if (p->kind == SI_TOUCH) {
            pointer_remove(h, p);
        } else {
            p->surface = 0;
        }
    }
    if (h->capture_active && h->capture_surface == s->id) {
        h->capture_active = false;
    }
    text_end(s, touch_sdl);
#if defined(SI_NATIVE_SCROLL)
    if (h->native_scroll) {
        si_native_scroll_track(NULL, s->window_id);
    }
#endif
    *s = h->surfaces[--h->surface_count];
}

static int feed_window(si_host *h, const SDL_Event *ev)
{
    surface *s = surface_by_window(h, ev->window.windowID);
    if (!s) {
        return 0;
    }
    uint64_t t = ev->common.timestamp;
    switch (ev->type) {
    case SDL_EVENT_WINDOW_RESIZED:
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
    case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
    case SDL_EVENT_WINDOW_SAFE_AREA_CHANGED:
        refresh_metrics(h, s, t, false);
        return 1;
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
    case SDL_EVENT_WINDOW_FOCUS_LOST: {
        bool focused = ev->type == SDL_EVENT_WINDOW_FOCUS_GAINED;
        if (focused) {
            h->modifiers = map_modifiers(SDL_GetModState()); /* Keys may have changed while unfocused. */
        }
        if (s->focused != focused) {
            s->focused = focused;
            emit_surface(h, s, t, SI_SURFACE_FOCUS, focused);
        }
        return 1;
    }
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        emit_surface(h, s, t, SI_SURFACE_CLOSE, 0);
        return 1;
    case SDL_EVENT_WINDOW_OCCLUDED:
        set_occluded(h, s, t, true);
        return 1;
    case SDL_EVENT_WINDOW_EXPOSED:
        if (!s->hidden) {
            set_occluded(h, s, t, false);
        }
        return 1;
    case SDL_EVENT_WINDOW_HIDDEN:
    case SDL_EVENT_WINDOW_MINIMIZED:
        s->hidden = true;
        set_occluded(h, s, t, true);
        return 1;
    case SDL_EVENT_WINDOW_SHOWN:
    case SDL_EVENT_WINDOW_RESTORED:
        s->hidden = false;
        set_occluded(h, s, t, false);
        return 1;
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
        for (size_t i = 0; i < h->pointer_count; ++i) {
            pointer *p = &h->pointers[i];
            if (p->kind != SI_MOUSE || p->surface != s->id) {
                continue;
            }
            if (h->capture_active && h->capture_pointer == p->id) {
                p->leave_pending = true;
            } else {
                pointer_leave(h, p, t);
            }
        }
        return 1;
    case SDL_EVENT_WINDOW_MOUSE_ENTER:
        for (size_t i = 0; i < h->pointer_count; ++i) {
            if (h->pointers[i].surface == s->id) {
                h->pointers[i].leave_pending = false;
            }
        }
        return 1;
    case SDL_EVENT_WINDOW_DESTROYED:
        surface_drop(h, s, t, false);
        return 1;
    default:
        return 0;
    }
}

static int feed_key(si_host *h, const SDL_Event *ev)
{
    h->modifiers = map_modifiers(ev->key.mod);
    surface *s = surface_by_window(h, ev->key.windowID);
    if (!s) {
        return 0;
    }
    uint64_t t = ev->common.timestamp;
    text_session *m = &s->text;
    bool editing = m->active && !m->keyboard_hidden;
    bool composing = editing && !range_absent(m->marked);
    uint32_t action = editing && !composing ? text_action_for_key(ev->key.key, h->modifiers) : 0;
    bool newline = action == SI_ACT_SUBMIT && (m->flags & SI_TEXT_MULTILINE) && !(h->modifiers & (SI_CTRL | SI_META));
    bool types = editing && printable(ev->key.key) && !(h->modifiers & (SI_CTRL | SI_META));

    si_event *e = push(h, s->id, t, SI_EV_KEY, NULL, NULL);
    if (e) {
        si_key_event *ke = &e->as.key;
        ke->physical = physical_usage(ev->key.scancode);
        ke->logical = logical_key(ev->key.key, ke->physical);
        ke->phase = !ev->key.down ? SI_KEY_UP : ev->key.repeat ? SI_KEY_REPEAT : SI_KEY_DOWN;
        ke->modifiers = h->modifiers;
        /* SDL does not say which keys the text system took, so this is inferred: the key is feeding an
         * active composition, is translated to an edit below, or types a character. */
        ke->flags = (composing || action || types) ? SI_KEY_CONSUMED_BY_TEXT : 0;
    }
    if (ev->key.down && action) {
        if (newline) {
            text_commit(h, s, t, "\n", 1); /* SDL sends no text for Return. */
        } else {
            emit_text(h, s, t, SI_TEXT_ACTION, action, m->revision, m->selection, "", 0);
        }
    }
    return 1;
}

static int feed_text(si_host *h, const SDL_Event *ev)
{
    bool editing = ev->type == SDL_EVENT_TEXT_EDITING;
    surface *s = surface_by_window(h, editing ? ev->edit.windowID : ev->text.windowID);
    if (!s) {
        return 0;
    }
    if (!s->text.active) {
        return 1; /* Text input someone else started on our window. */
    }
    const char *text = editing ? ev->edit.text : ev->text.text;
    if (!text) {
        text = "";
    }
    size_t n = utf8_valid_prefix(text, strlen(text));
    if (editing) {
        text_compose(h, s, ev->common.timestamp, text, n, ev->edit.start, ev->edit.length);
    } else if (n > 0 && !(n == 1 && ((unsigned char)text[0] < 0x20 || text[0] == 0x7F))) {
        /* Lone control characters are key presses, already reported as actions. */
        text_commit(h, s, ev->common.timestamp, text, n);
    }
    return 1;
}

static int feed_mouse(si_host *h, const SDL_Event *ev)
{
    uint64_t t = ev->common.timestamp;
    switch (ev->type) {
    case SDL_EVENT_MOUSE_MOTION: {
        surface *s = surface_by_window(h, ev->motion.windowID);
        if (!s) return 0;
        if (synthetic_mouse(ev->motion.which)) return 1;
        pointer *p = pointer_get(h, SI_MOUSE, ev->motion.which, 0);
        if (!p) return 1;
        pointer_place(h, s, p, t, to_points(s, ev->motion.x, ev->motion.y));
        emit_pointer(h, s, p, t, SI_MOVE, 0);
        return 1;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        surface *s = surface_by_window(h, ev->button.windowID);
        if (!s) return 0;
        if (synthetic_mouse(ev->button.which)) return 1;
        uint32_t bit = mouse_button_bit(ev->button.button);
        pointer *p = pointer_get(h, SI_MOUSE, ev->button.which, 0);
        if (!p || !bit) return 1;
        pointer_place(h, s, p, t, to_points(s, ev->button.x, ev->button.y));
        if (ev->button.down) {
            p->buttons |= bit;
        } else {
            p->buttons &= ~bit;
        }
        emit_pointer(h, s, p, t, ev->button.down ? SI_DOWN : SI_UP, bit);
        return 1;
    }
    case SDL_EVENT_MOUSE_WHEEL: {
        surface *s = surface_by_window(h, ev->wheel.windowID);
        if (!s) return 0;
        if (synthetic_mouse(ev->wheel.which)) return 1;
        si_event *e = push(h, s->id, t, SI_EV_SCROLL, NULL, NULL);
        if (!e) return 1;
        si_scroll_event *se = &e->as.scroll;
        se->position = to_points(s, ev->wheel.mouse_x, ev->wheel.mouse_y);
        /* SDL: +x scrolls right (content moves left), +y scrolls up (content moves down). The OS
         * "natural scrolling" setting is already applied, which is what content displacement wants,
         * so SDL's `direction` (which would recover raw wheel rotation) is deliberately ignored. */
#if defined(__APPLE__)
        /* Only reached on macOS for wheel events that did not come from the platform source: ones an
         * application pushed itself, or everything when that source is unavailable. SDL's Cocoa backend
         * reports trackpad scrolling as the system's point deltas multiplied by 0.1; undo that. SDL
         * does not say whether an event came from such a device or from a notched wheel, whose value
         * is a line count; those are scaled the same way and come out as 10 points per line. */
        se->delta.x = -ev->wheel.x * 10.0f;
        se->delta.y = ev->wheel.y * 10.0f;
        se->unit = SI_POINTS;
#else
        se->delta.x = -ev->wheel.x;
        se->delta.y = ev->wheel.y;
        se->unit = SI_LINES;
#endif
        se->phase = SI_DISCRETE; /* SDL exposes neither scroll phases nor momentum. */
        se->modifiers = h->modifiers;
        return 1;
    }
    default:
        return 0;
    }
}

#if defined(SI_NATIVE_SCROLL)
/* A scroll event taken from the platform (see shrine_input_native.h): phases, momentum and true units. */
static int feed_native_scroll(si_host *h, const SDL_Event *ev)
{
    surface *s = surface_by_window(h, ev->user.windowID);
    if (!s) {
        return 1; /* ours, but its surface is gone */
    }
    const uint32_t code = (uint32_t)ev->user.code;
    float dx, dy, x, y;
    si_native_unpack(ev->user.data1, &dx, &dy);
    si_native_unpack(ev->user.data2, &x, &y);
    si_event *e = push(h, s->id, ev->common.timestamp, SI_EV_SCROLL, NULL, NULL);
    if (!e) {
        return 1;
    }
    si_scroll_event *se = &e->as.scroll;
    se->position = to_points(s, x, y);
    if (code & SI_NATIVE_PRECISE) {
        se->delta = to_points(s, dx, dy);
        se->unit = SI_POINTS;
    } else {
        se->delta.x = dx;
        se->delta.y = dy;
        se->unit = SI_LINES;
    }
    se->phase = code >> SI_NATIVE_PHASE_SHIFT;
    se->momentum = (code & SI_NATIVE_MOMENTUM) != 0;
    se->modifiers = h->modifiers;
    return 1;
}
#endif

static int feed_touch(si_host *h, const SDL_Event *ev)
{
    const SDL_TouchFingerEvent *f = &ev->tfinger;
    surface *s = surface_by_window(h, f->windowID);
    if (!s) {
        return 0;
    }
    /* Trackpads report finger positions in device space, not on the surface; they are not pointers. */
    if (f->touchID == SDL_MOUSE_TOUCHID || f->touchID == SDL_PEN_TOUCHID || SDL_GetTouchDeviceType(f->touchID) != SDL_TOUCH_DEVICE_DIRECT) {
        return 1;
    }
    uint64_t t = ev->common.timestamp;
    int w = 0, hgt = 0;
    SDL_GetWindowSize(s->window, &w, &hgt);
    si_point pos = to_points(s, f->x * (float)w, f->y * (float)hgt);
    bool down = ev->type == SDL_EVENT_FINGER_DOWN;
    pointer *p = down ? pointer_get(h, SI_TOUCH, f->touchID, f->fingerID) : pointer_find(h, SI_TOUCH, f->touchID, f->fingerID);
    if (!p) {
        return 1;
    }
    p->pressure = f->pressure;
    if (f->pressure > 0.0f && f->pressure < 1.0f) {
        p->valid |= SI_HAS_PRESSURE; /* Backends without pressure report exactly 0 or 1. */
    }
    pointer_place(h, s, p, t, pos);
    switch (ev->type) {
    case SDL_EVENT_FINGER_DOWN:
        p->buttons = SI_PRIMARY;
        emit_pointer(h, s, p, t, SI_DOWN, SI_PRIMARY);
        break;
    case SDL_EVENT_FINGER_MOTION:
        emit_pointer(h, s, p, t, SI_MOVE, 0);
        break;
    default:
        p->buttons = 0;
        emit_pointer(h, s, p, t, ev->type == SDL_EVENT_FINGER_UP ? SI_UP : SI_CANCEL, ev->type == SDL_EVENT_FINGER_UP ? SI_PRIMARY : 0);
        pointer_leave(h, p, t);
        pointer_remove(h, p);
        break;
    }
    return 1;
}

static int feed_pen(si_host *h, const SDL_Event *ev)
{
    uint64_t t = ev->common.timestamp;
    if (ev->type == SDL_EVENT_PEN_PROXIMITY_IN || ev->type == SDL_EVENT_PEN_PROXIMITY_OUT) {
        /* No position here, so ENTER waits for the first positioned event; OUT ends the pointer. */
        pointer *p = pointer_find(h, SI_PEN, ev->pproximity.which, 0);
        if (ev->type == SDL_EVENT_PEN_PROXIMITY_OUT && p) {
            if (p->buttons) {
                p->buttons = 0;
                surface *s = surface_by_id(h, p->surface);
                if (s) emit_pointer(h, s, p, t, SI_CANCEL, 0);
            }
            pointer_leave(h, p, t);
            pointer_remove(h, p);
        }
        return surface_by_window(h, ev->pproximity.windowID) != NULL;
    }

    /* Motion, touch, button and axis events share a prefix: windowID, which, pen_state, x, y. */
    const SDL_PenMotionEvent *m = &ev->pmotion;
    surface *s = surface_by_window(h, m->windowID);
    if (!s) {
        return 0;
    }
    pointer *p = pointer_get(h, SI_PEN, m->which, 0);
    if (!p) {
        return 1;
    }
    pen_sync(p, m->pen_state);
    pointer_place(h, s, p, t, to_points(s, m->x, m->y));
    switch (ev->type) {
    case SDL_EVENT_PEN_DOWN:
    case SDL_EVENT_PEN_UP:
        p->kind = ev->ptouch.eraser ? (uint32_t)SI_ERASER : (uint32_t)SI_PEN;
        p->buttons = ev->ptouch.down ? (p->buttons | SI_PRIMARY) : (p->buttons & ~(uint32_t)SI_PRIMARY);
        emit_pointer(h, s, p, t, ev->ptouch.down ? SI_DOWN : SI_UP, SI_PRIMARY);
        break;
    case SDL_EVENT_PEN_BUTTON_DOWN:
    case SDL_EVENT_PEN_BUTTON_UP: {
        static const uint32_t bits[] = {0, SI_SECONDARY, SI_MIDDLE, SI_BACK, SI_FORWARD};
        uint32_t bit = ev->pbutton.button < 5 ? bits[ev->pbutton.button] : 0;
        if (!bit) {
            break;
        }
        p->buttons = ev->pbutton.down ? (p->buttons | bit) : (p->buttons & ~bit);
        emit_pointer(h, s, p, t, ev->pbutton.down ? SI_DOWN : SI_UP, bit);
        break;
    }
    case SDL_EVENT_PEN_AXIS:
        switch (ev->paxis.axis) {
        case SDL_PEN_AXIS_PRESSURE:
            p->pressure = ev->paxis.value;
            p->valid |= SI_HAS_PRESSURE;
            break;
        case SDL_PEN_AXIS_XTILT:
            p->tilt.x = ev->paxis.value * DEG_TO_RAD;
            p->valid |= SI_HAS_TILT;
            break;
        case SDL_PEN_AXIS_YTILT:
            p->tilt.y = ev->paxis.value * DEG_TO_RAD;
            p->valid |= SI_HAS_TILT;
            break;
        case SDL_PEN_AXIS_ROTATION:
            p->twist = ev->paxis.value * DEG_TO_RAD;
            p->valid |= SI_HAS_TWIST;
            break;
        default: break; /* Distance, slider and barrel pressure have no slot in si_pointer_event. */
        }
        emit_pointer(h, s, p, t, SI_MOVE, 0);
        break;
    default:
        emit_pointer(h, s, p, t, SI_MOVE, 0);
        break;
    }
    return 1;
}

static int feed_pinch(si_host *h, const SDL_Event *ev)
{
    surface *s = surface_by_window(h, ev->pinch.windowID);
    if (!s) {
        return 0;
    }
    if (ev->type == SDL_EVENT_PINCH_BEGIN || !h->pinch) {
        h->pinch = ++h->next_gesture;
    }
    si_event *e = push(h, s->id, ev->common.timestamp, SI_EV_GESTURE, NULL, NULL);
    if (e) {
        si_gesture_event *g = &e->as.gesture;
        g->id = h->pinch;
        g->kind = SI_TRANSFORM;
        g->phase = ev->type == SDL_EVENT_PINCH_BEGIN ? SI_BEGIN : ev->type == SDL_EVENT_PINCH_UPDATE ? SI_UPDATE : SI_END;
        g->modifiers = h->modifiers;
        g->scale = ev->type == SDL_EVENT_PINCH_UPDATE ? ev->pinch.scale : 1.0f;
        g->rotation = 0.0f; /* SDL reports pinch scale only. */
        /* SDL gives no gesture location; a trackpad pinch acts at the cursor. */
        for (size_t i = 0; i < h->pointer_count; ++i) {
            if (h->pointers[i].kind == SI_MOUSE && h->pointers[i].surface == s->id) {
                g->center = h->pointers[i].position;
                break;
            }
        }
    }
    if (ev->type == SDL_EVENT_PINCH_END) {
        h->pinch = 0;
    }
    return 1;
}

int si_sdl_feed(si_host *h, const SDL_Event *ev)
{
    if (!h || !ev) {
        return 0;
    }
    uint32_t type = ev->type;
    if (type >= SDL_EVENT_WINDOW_FIRST && type <= SDL_EVENT_WINDOW_LAST) {
        return feed_window(h, ev);
    }
#if defined(SI_NATIVE_SCROLL)
    if (h->native_scroll && type == si_native_scroll_event_type()) {
        return feed_native_scroll(h, ev);
    }
#endif
    switch (type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        return feed_key(h, ev);
    case SDL_EVENT_TEXT_INPUT:
    case SDL_EVENT_TEXT_EDITING:
        return feed_text(h, ev);
    case SDL_EVENT_MOUSE_MOTION:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
    case SDL_EVENT_MOUSE_WHEEL:
        return feed_mouse(h, ev);
    case SDL_EVENT_FINGER_DOWN:
    case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_FINGER_MOTION:
    case SDL_EVENT_FINGER_CANCELED:
        return feed_touch(h, ev);
    case SDL_EVENT_PINCH_BEGIN:
    case SDL_EVENT_PINCH_UPDATE:
    case SDL_EVENT_PINCH_END:
        return feed_pinch(h, ev);
    case SDL_EVENT_PEN_PROXIMITY_IN:
    case SDL_EVENT_PEN_PROXIMITY_OUT:
    case SDL_EVENT_PEN_DOWN:
    case SDL_EVENT_PEN_UP:
    case SDL_EVENT_PEN_BUTTON_DOWN:
    case SDL_EVENT_PEN_BUTTON_UP:
    case SDL_EVENT_PEN_MOTION:
    case SDL_EVENT_PEN_AXIS:
        return feed_pen(h, ev);
    case SDL_EVENT_WILL_ENTER_BACKGROUND:
    case SDL_EVENT_DID_ENTER_FOREGROUND:
        /* Application-wide in SDL; every surface is told. */
        for (size_t i = 0; i < h->surface_count; ++i) {
            emit_surface(h, &h->surfaces[i], ev->common.timestamp,
                         type == SDL_EVENT_WILL_ENTER_BACKGROUND ? SI_SURFACE_SUSPEND : SI_SURFACE_RESUME, 0);
        }
        return h->surface_count > 0;
    default:
        return 0;
    }
}

/* ---- Host lifetime and surfaces ---------------------------------------------------------------- */

si_host *si_sdl_create(uint32_t flags)
{
    if (flags & ~(uint32_t)SI_SDL_PUMP) {
        SDL_SetError("si_sdl_create: unknown flags");
        return NULL;
    }
    if (!SDL_WasInit(SDL_INIT_VIDEO)) {
        SDL_SetError("si_sdl_create: SDL video subsystem is not initialized");
        return NULL;
    }
    si_host *h = calloc(1, sizeof *h);
    if (!h) {
        SDL_OutOfMemory();
        return NULL;
    }
    h->flags = flags;
    h->modifiers = map_modifiers(SDL_GetModState());
#if defined(SI_NATIVE_SCROLL)
    h->native_scroll = si_native_scroll_start();
#endif
    return h;
}

void si_sdl_destroy(si_host *h)
{
    if (!h) {
        return;
    }
    for (size_t i = 0; i < h->surface_count; ++i) {
        text_end(&h->surfaces[i], true);
#if defined(SI_NATIVE_SCROLL)
        if (h->native_scroll) {
            si_native_scroll_track(NULL, h->surfaces[i].window_id);
        }
#endif
    }
#if defined(SI_NATIVE_SCROLL)
    if (h->native_scroll) {
        si_native_scroll_stop();
    }
#endif
    for (size_t i = 0; i < sizeof h->cursors / sizeof h->cursors[0]; ++i) {
        if (h->cursors[i]) {
            SDL_DestroyCursor(h->cursors[i]);
        }
    }
    queue_free_range(&h->ready, h->head, h->ready.len);
    queue_free_range(&h->incoming, 0, h->incoming.len);
    free(h->ready.events);
    free(h->ready.owned);
    free(h->incoming.events);
    free(h->incoming.owned);
    free(h->surfaces);
    free(h->pointers);
    free(h);
}

si_surface si_sdl_attach(si_host *h, SDL_Window *window)
{
    SDL_WindowID wid = (h && window) ? SDL_GetWindowID(window) : 0;
    if (!wid) {
        SDL_SetError("si_sdl_attach: invalid host or window");
        return 0;
    }
    surface *s = surface_by_window(h, wid);
    if (s) {
        return s->id;
    }
    void *data = h->surfaces;
    if (!grow(&data, &h->surface_cap, h->surface_count + 1, sizeof *h->surfaces)) {
        SDL_OutOfMemory();
        return 0;
    }
    h->surfaces = data;
    s = &h->surfaces[h->surface_count++];
    memset(s, 0, sizeof *s);
    s->id = ++h->next_surface;
    s->window_id = wid;
    s->window = window;
    s->cursor = SI_CURSOR_DEFAULT;
    s->text.marked = si_no_range();
#if defined(SI_NATIVE_SCROLL)
    if (h->native_scroll) {
        si_native_scroll_track(window, wid);
    }
#endif

    uint64_t t = SDL_GetTicksNS();
    SDL_WindowFlags wf = SDL_GetWindowFlags(window);
    refresh_metrics(h, s, t, true);
    if (wf & SDL_WINDOW_INPUT_FOCUS) {
        s->focused = true;
        emit_surface(h, s, t, SI_SURFACE_FOCUS, 1);
    }
    s->hidden = (wf & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED)) != 0;
    set_occluded(h, s, t, s->hidden || (wf & SDL_WINDOW_OCCLUDED));
    return s->id;
}

void si_sdl_detach(si_host *h, si_surface id)
{
    surface *s = h ? surface_by_id(h, id) : NULL;
    if (s) {
        surface_drop(h, s, SDL_GetTicksNS(), true);
    }
}

SDL_Window *si_sdl_window(const si_host *h, si_surface id)
{
    surface *s = h ? surface_by_id(h, id) : NULL;
    return s ? s->window : NULL;
}

si_surface si_sdl_surface(const si_host *h, SDL_Window *window)
{
    surface *s = (h && window) ? surface_by_window(h, SDL_GetWindowID(window)) : NULL;
    return s ? s->id : 0;
}

int si_sdl_failed(const si_host *h)
{
    return h ? h->failed : 1;
}

/* ---- shrine/input.h: queue --------------------------------------------------------------------- */

static bool SDLCALL pump_filter(void *userdata, SDL_Event *event)
{
    /* Translate in place while SDL still owns the event's strings; false removes it from SDL's queue. */
    return !si_sdl_feed(userdata, event);
}

si_batch si_poll(si_host *h)
{
    si_batch batch = {NULL, 0};
    if (!h) {
        return batch;
    }
    if (!h->batch_out) {
        if (h->flags & SI_SDL_PUMP) {
            SDL_PumpEvents();
            SDL_FilterEvents(pump_filter, h);
        }
        queue *r = &h->ready, *in = &h->incoming;
        size_t live = r->len - h->head;
        if (h->head > 0) { /* Drop the consumed prefix. */
            memmove(r->events, r->events + h->head, live * sizeof *r->events);
            memmove(r->owned, r->owned + h->head, live * sizeof *r->owned);
            r->len = live;
            h->head = 0;
        }
        if (in->len > 0) {
            if (queue_reserve(r, live + in->len)) {
                memcpy(r->events + live, in->events, in->len * sizeof *in->events);
                memcpy(r->owned + live, in->owned, in->len * sizeof *in->owned);
                r->len = live + in->len;
                in->len = 0;
            } else {
                h->failed = true; /* Nothing is lost: the events stay queued for the next poll. */
            }
        }
        h->batch_out = r->len > 0;
    }
    batch.events = h->ready.events + h->head;
    batch.count = h->ready.len - h->head;
    return batch;
}

void si_consume(si_host *h, size_t count)
{
    if (!h || !h->batch_out) {
        return;
    }
    size_t live = h->ready.len - h->head;
    if (count > live) {
        count = live;
    }
    queue_free_range(&h->ready, h->head, h->head + count);
    h->head += count;
    h->batch_out = false;
}

void si_capture(si_host *h, si_surface s, si_pointer id, int enabled)
{
    if (!h || !surface_by_id(h, s)) {
        return;
    }
    pointer *p = NULL;
    for (size_t i = 0; i < h->pointer_count; ++i) {
        if (h->pointers[i].id == id) {
            p = &h->pointers[i];
        }
    }
    if (!p) {
        return;
    }
    if (enabled) {
        h->capture_active = true;
        h->capture_surface = s;
        h->capture_pointer = id;
    } else if (h->capture_active && h->capture_pointer == id) {
        h->capture_active = false;
        if (p->leave_pending) {
            pointer_leave(h, p, SDL_GetTicksNS());
        }
    }
    /* Touches and pens stay with the window they went down on; only the mouse needs the OS's help. */
    if (p->kind == SI_MOUSE) {
        SDL_CaptureMouse(enabled != 0);
    }
}

void si_raw_pointer(si_host *h, si_surface id, int enabled)
{
    surface *s = h ? surface_by_id(h, id) : NULL;
    if (s) {
        s->raw = enabled != 0;
    }
}

void si_cursor(si_host *h, si_surface id, uint32_t cursor)
{
    surface *s = h ? surface_by_id(h, id) : NULL;
    if (!s || cursor < SI_CURSOR_DEFAULT || cursor > SI_CURSOR_RESIZE_NE_SW) {
        return;
    }
    s->cursor = cursor;
    /* SDL's cursor is global: apply now only if the mouse is over this surface, else on its next ENTER. */
    bool known = false;
    for (size_t i = 0; i < h->pointer_count; ++i) {
        if (h->pointers[i].kind == SI_MOUSE && h->pointers[i].surface) {
            known = true;
            if (h->pointers[i].surface == id) {
                apply_cursor(h, s);
                return;
            }
        }
    }
    if (!known && SDL_GetMouseFocus() == s->window) {
        apply_cursor(h, s);
    }
}

/* ---- shrine/input.h: text ---------------------------------------------------------------------- */

int si_text_open(si_host *h, si_surface id, const si_text_state *st)
{
    surface *s = h ? surface_by_id(h, id) : NULL;
    if (!s || !st || (st->text.len && !st->text.ptr)) {
        return SI_INVALID;
    }
    const uint32_t known = SI_TEXT_MULTILINE | SI_TEXT_SECURE | SI_TEXT_NO_PREDICT | SI_TEXT_NO_SPELL | SI_TEXT_NO_AUTOCAP;
    if ((st->flags & ~known) || st->keyboard < SI_KEYBOARD_DEFAULT || st->keyboard > SI_KEYBOARD_PHONE) {
        return SI_INVALID;
    }
    const char *text = st->text.ptr ? st->text.ptr : "";
    size_t n = st->text.len;
    if (utf8_valid_prefix(text, n) != n || !range_ok(text, n, st->selection) ||
        !(range_absent(st->marked) || (range_ok(text, n, st->marked) && st->marked.start < st->marked.end))) {
        return SI_INVALID;
    }
    text_session *m = &s->text;
    bool same = m->active && m->id == st->id;
    if (same && st->epoch <= m->epoch) {
        return SI_STALE;
    }
    char *copy = malloc(n + 1);
    if (!copy) {
        return SI_FAILED;
    }
    memcpy(copy, text, n);
    copy[n] = 0;

    bool restart = !m->active || !same || m->flags != st->flags || m->keyboard != st->keyboard;
    bool hidden = same && m->keyboard_hidden;
    if (m->active && !range_absent(m->marked)) {
        SDL_ClearComposition(s->window); /* A reset cancels the composition in progress. */
    }
    free(m->text);
    m->active = true;
    m->keyboard_hidden = hidden;
    m->id = st->id;
    m->epoch = st->epoch;
    m->revision = m->acked = st->revision;
    m->text = copy;
    m->len = n;
    m->cap = n + 1;
    m->selection = st->selection;
    m->marked = st->marked;
    m->flags = st->flags;
    m->keyboard = st->keyboard;
    if (restart && !hidden) {
        text_start_native(s);
        if (!SDL_TextInputActive(s->window)) {
            text_end(s, false);
            return SI_FAILED;
        }
    }
    return SI_OK;
}

void si_text_close(si_host *h, si_surface id, si_session session)
{
    surface *s = h ? surface_by_id(h, id) : NULL;
    if (s && s->text.active && s->text.id == session) {
        text_end(s, true);
    }
}

int si_text_ack(si_host *h, si_surface id, si_session session, uint64_t epoch, uint64_t revision)
{
    surface *s = h ? surface_by_id(h, id) : NULL;
    if (!s || !s->text.active || s->text.id != session) {
        return SI_INVALID;
    }
    text_session *m = &s->text;
    if (epoch != m->epoch || revision < m->acked) {
        return SI_STALE;
    }
    if (revision > m->revision) {
        return SI_INVALID; /* Acknowledges an edit this host never made. */
    }
    m->acked = revision;
    return SI_OK;
}

int si_text_layout(si_host *h, si_surface id, const si_text_geometry *g)
{
    surface *s = h ? surface_by_id(h, id) : NULL;
    if (!s || !g || !s->text.active || s->text.id != g->id || (g->count && !g->boxes)) {
        return SI_INVALID;
    }
    const text_session *m = &s->text;
    if (g->epoch != m->epoch) {
        return SI_STALE;
    }
    if (g->revision > m->revision) {
        return SI_INVALID;
    }
    /* SDL takes one input rectangle plus the caret's x within it, and places IME windows from that.
     * Geometry laid out for a slightly older revision is still the best position available, so it is
     * applied rather than rejected. Per-cluster boxes have no SDL equivalent. */
    si_rect area = g->caret;
    if (g->viewport.w > 0.0f && g->viewport.h > 0.0f) {
        area.x = g->viewport.x;
        area.w = g->viewport.w;
    }
    float inv = s->pt > 0.0f ? 1.0f / s->pt : 1.0f;
    SDL_Rect rect = {(int)(area.x * inv), (int)(area.y * inv), (int)(area.w * inv + 0.5f), (int)(area.h * inv + 0.5f)};
    if (rect.w < 1) rect.w = 1;
    if (rect.h < 1) rect.h = 1;
    return SDL_SetTextInputArea(s->window, &rect, (int)((g->caret.x - area.x) * inv)) ? SI_OK : SI_FAILED;
}

void si_text_keyboard(si_host *h, si_surface id, int visible)
{
    surface *s = h ? surface_by_id(h, id) : NULL;
    /* SDL ties the on-screen keyboard to text input being active. Where there is no on-screen
     * keyboard, hiding it must not also stop hardware-keyboard text, so this does nothing. */
    if (!s || !s->text.active || !SDL_HasScreenKeyboardSupport()) {
        return;
    }
    text_session *m = &s->text;
    if (visible && m->keyboard_hidden) {
        m->keyboard_hidden = false;
        text_start_native(s);
    } else if (!visible && !m->keyboard_hidden) {
        m->keyboard_hidden = true;
        SDL_StopTextInput(s->window);
    }
}

/* ---- shrine/input.h: clipboard ----------------------------------------------------------------- */

typedef struct {
    size_t len;
    char *mime;
    unsigned char data[];
} clipboard_blob;

static const void *SDLCALL clipboard_provide(void *userdata, const char *mime_type, size_t *size)
{
    clipboard_blob *b = userdata;
    if (!mime_type || strcmp(mime_type, b->mime) != 0) {
        *size = 0;
        return NULL;
    }
    *size = b->len;
    return b->data;
}

static void SDLCALL clipboard_release(void *userdata)
{
    clipboard_blob *b = userdata;
    free(b->mime);
    free(b);
}

static bool mime_ok(si_text mime)
{
    return mime.ptr && mime.len > 0 && mime.len < 256 && !memchr(mime.ptr, 0, mime.len);
}

static bool mime_is_text(const char *mime)
{
    return strncmp(mime, "text/plain", 10) == 0 && (mime[10] == 0 || mime[10] == ';');
}

static bool request_outstanding(const si_host *h, uint64_t request)
{
    for (size_t i = h->head; i < h->ready.len; ++i) {
        if (h->ready.events[i].kind == SI_EV_CLIPBOARD && h->ready.events[i].as.clipboard.request == request) return true;
    }
    for (size_t i = 0; i < h->incoming.len; ++i) {
        if (h->incoming.events[i].kind == SI_EV_CLIPBOARD && h->incoming.events[i].as.clipboard.request == request) return true;
    }
    return false;
}

/* Queues the single completion event. Takes ownership of both buffers. */
static int clipboard_complete(si_host *h, si_surface s, uint64_t request, int status, char *mime, size_t mime_len, char *bytes,
                              size_t bytes_len)
{
    si_event *e = push(h, s, SDL_GetTicksNS(), SI_EV_CLIPBOARD, mime, bytes);
    if (!e) {
        return SI_FAILED; /* Not accepted: no completion will arrive. */
    }
    e->as.clipboard.request = request;
    e->as.clipboard.status = status;
    e->as.clipboard.mime.ptr = mime;
    e->as.clipboard.mime.len = mime_len;
    e->as.clipboard.bytes.ptr = bytes;
    e->as.clipboard.bytes.len = bytes_len;
    return SI_OK;
}

int si_clipboard_read(si_host *h, si_surface s, uint64_t request, si_text mime)
{
    if (!h || !surface_by_id(h, s) || !mime_ok(mime) || request_outstanding(h, request)) {
        return SI_INVALID;
    }
    char *type = copy_bytes(h, mime.ptr, mime.len);
    if (!type) {
        return SI_FAILED;
    }
    /* SDL's clipboard is synchronous, so the completion is queued before this returns.
     * Status: SI_OK with the data, or SI_UNSUPPORTED when the clipboard holds nothing of that type. */
    void *data = NULL;
    size_t size = 0;
    if (mime_is_text(type)) {
        if (SDL_HasClipboardText()) {
            data = SDL_GetClipboardText();
            size = data ? strlen(data) : 0;
        }
    } else if (SDL_HasClipboardData(type)) {
        data = SDL_GetClipboardData(type, &size);
    }
    char *bytes = copy_bytes(h, data ? data : "", data ? size : 0);
    int status = data ? SI_OK : SI_UNSUPPORTED;
    size_t bytes_len = data ? size : 0;
    SDL_free(data);
    if (!bytes) {
        free(type);
        return SI_FAILED;
    }
    return clipboard_complete(h, s, request, status, type, mime.len, bytes, bytes_len);
}

int si_clipboard_write(si_host *h, si_surface s, uint64_t request, si_text mime, si_text bytes)
{
    if (!h || !surface_by_id(h, s) || !mime_ok(mime) || (bytes.len && !bytes.ptr) || request_outstanding(h, request)) {
        return SI_INVALID;
    }
    char *type = copy_bytes(h, mime.ptr, mime.len);
    char *empty = copy_bytes(h, "", 0);
    if (!type || !empty) {
        free(type);
        free(empty);
        return SI_FAILED;
    }
    bool ok;
    if (mime_is_text(type) && !(bytes.len && memchr(bytes.ptr, 0, bytes.len))) {
        /* Goes out as the platform's native text type, so other applications can paste it. */
        char *text = copy_bytes(h, bytes.ptr, bytes.len);
        ok = text && SDL_SetClipboardText(text);
        free(text);
    } else {
        /* SDL fetches clipboard data lazily, possibly after this host is gone, so it gets its own copy. */
        clipboard_blob *b = malloc(sizeof *b + bytes.len);
        char *blob_mime = copy_bytes(h, mime.ptr, mime.len);
        if (b && blob_mime) {
            b->len = bytes.len;
            b->mime = blob_mime;
            if (bytes.len) {
                memcpy(b->data, bytes.ptr, bytes.len);
            }
            const char *types[1] = {b->mime};
            ok = SDL_SetClipboardData(clipboard_provide, clipboard_release, b, types, 1); /* SDL owns b from here. */
        } else {
            free(b);
            free(blob_mime);
            ok = false;
        }
    }
    return clipboard_complete(h, s, request, ok ? SI_OK : SI_FAILED, type, mime.len, empty, 0);
}
