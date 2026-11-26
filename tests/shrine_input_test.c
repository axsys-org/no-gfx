/* Drives the SDL backend of shrine/input.h with synthetic SDL events on SDL's dummy video driver, so it
 * runs headless. Set SHRINE_TEST_VIDEO to a driver name (e.g. "cocoa") to run against a real one. */
#include <shrine/input_sdl.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                      \
        }                                                                    \
    } while (0)

static si_host *host;
static si_surface surf;
static SDL_Window *window;
static uint64_t last_seq;

/* Polls, checks envelope invariants, and returns the batch. */
static si_batch poll(void)
{
    si_batch b = si_poll(host);
    uint64_t seq = last_seq;
    for (size_t i = 0; i < b.count; ++i) {
        CHECK(b.events[i].seq > seq);
        seq = b.events[i].seq;
    }
    return b;
}

static void consume(si_batch b)
{
    if (b.count) {
        last_seq = b.events[b.count - 1].seq;
    }
    si_consume(host, b.count);
}

static void drain(void)
{
    consume(poll());
}

static void feed(SDL_Event *e)
{
    static uint64_t t = 1000;
    e->common.timestamp = t += 1000;
    CHECK(si_sdl_feed(host, e));
}

static void motion(float x, float y)
{
    SDL_Event e = {0};
    e.type = SDL_EVENT_MOUSE_MOTION;
    e.motion.windowID = SDL_GetWindowID(window);
    e.motion.x = x;
    e.motion.y = y;
    feed(&e);
}

static void button(bool down, uint8_t which, float x, float y)
{
    SDL_Event e = {0};
    e.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    e.button.windowID = SDL_GetWindowID(window);
    e.button.button = which;
    e.button.down = down;
    e.button.x = x;
    e.button.y = y;
    feed(&e);
}

static void key(bool down, SDL_Scancode sc, SDL_Keycode kc, SDL_Keymod mod)
{
    SDL_Event e = {0};
    e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    e.key.windowID = SDL_GetWindowID(window);
    e.key.scancode = sc;
    e.key.key = kc;
    e.key.mod = mod;
    e.key.down = down;
    feed(&e);
}

static void text_input(const char *text)
{
    SDL_Event e = {0};
    e.type = SDL_EVENT_TEXT_INPUT;
    e.text.windowID = SDL_GetWindowID(window);
    e.text.text = text;
    feed(&e);
}

static void text_editing(const char *text, int start, int length)
{
    SDL_Event e = {0};
    e.type = SDL_EVENT_TEXT_EDITING;
    e.edit.windowID = SDL_GetWindowID(window);
    e.edit.text = text;
    e.edit.start = start;
    e.edit.length = length;
    feed(&e);
}

static bool text_is(si_text t, const char *expect)
{
    return t.len == strlen(expect) && memcmp(t.ptr, expect, t.len) == 0;
}

static void test_surface(void)
{
    si_batch b = poll();
    CHECK(b.count >= 1);
    if (b.count) {
        const si_event *e = &b.events[0];
        CHECK(e->kind == SI_EV_SURFACE && e->surface == surf);
        CHECK(e->as.surface.kind == SI_SURFACE_RESIZE);
        CHECK(e->as.surface.width * e->as.surface.scale > 0.0f);
        int pw = 0, ph = 0;
        SDL_GetWindowSizeInPixels(window, &pw, &ph);
        /* Points times scale is pixels. */
        CHECK((int)(e->as.surface.width * e->as.surface.scale + 0.5f) == pw);
        CHECK((int)(e->as.surface.height * e->as.surface.scale + 0.5f) == ph);
    }
    /* A second poll without consume returns the same borrowed batch. */
    si_batch again = si_poll(host);
    CHECK(again.events == b.events && again.count == b.count);
    consume(b);
    CHECK(si_poll(host).count == 0);
    CHECK(si_sdl_window(host, surf) == window && si_sdl_surface(host, window) == surf);
    CHECK(si_sdl_attach(host, window) == surf);

    SDL_Event e = {0};
    e.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
    e.window.windowID = SDL_GetWindowID(window);
    feed(&e);
    b = poll();
    CHECK(b.count == 1 && b.events[0].as.surface.kind == SI_SURFACE_CLOSE);
    consume(b);
}

static void test_mouse(void)
{
    motion(10, 10);
    motion(20, 25);
    motion(30, 35);
    si_batch b = poll();
    CHECK(b.count == 2); /* ENTER, then three moves coalesced into one */
    si_pointer id = 0;
    if (b.count == 2) {
        const si_pointer_event *enter = &b.events[0].as.pointer, *move = &b.events[1].as.pointer;
        id = enter->id;
        CHECK(b.events[0].kind == SI_EV_POINTER && enter->phase == SI_ENTER && enter->kind == SI_MOUSE);
        CHECK(move->phase == SI_MOVE && move->id == id && (move->valid & SI_HOVER));
        float pt = b.events[1].as.pointer.position.x / 30.0f; /* points per window coordinate */
        CHECK(pt > 0.0f && move->position.y == 35.0f * pt);
    }
    consume(b);

    /* A discrete event between moves must stop coalescing. */
    motion(40, 40);
    button(true, SDL_BUTTON_LEFT, 40, 40);
    motion(41, 41);
    motion(42, 42);
    button(true, SDL_BUTTON_RIGHT, 42, 42);
    button(false, SDL_BUTTON_LEFT, 42, 42);
    button(false, SDL_BUTTON_RIGHT, 42, 42);
    b = poll();
    CHECK(b.count == 6);
    if (b.count == 6) {
        const si_event *e = b.events;
        CHECK(e[0].as.pointer.phase == SI_MOVE && e[0].as.pointer.buttons == 0);
        CHECK(e[1].as.pointer.phase == SI_DOWN && e[1].as.pointer.changed_button == SI_PRIMARY && e[1].as.pointer.buttons == SI_PRIMARY);
        CHECK(!(e[1].as.pointer.valid & SI_HOVER));
        CHECK(e[2].as.pointer.phase == SI_MOVE && e[2].as.pointer.buttons == SI_PRIMARY);
        CHECK(e[3].as.pointer.phase == SI_DOWN && e[3].as.pointer.changed_button == SI_SECONDARY &&
              e[3].as.pointer.buttons == (SI_PRIMARY | SI_SECONDARY));
        CHECK(e[4].as.pointer.phase == SI_UP && e[4].as.pointer.changed_button == SI_PRIMARY && e[4].as.pointer.buttons == SI_SECONDARY);
        CHECK(e[5].as.pointer.phase == SI_UP && e[5].as.pointer.buttons == 0);
        CHECK(e[0].time_ns < e[1].time_ns);
    }
    /* Partial consume: the rest comes back, still valid, ahead of anything new. */
    si_consume(host, 2);
    last_seq = b.count >= 2 ? b.events[1].seq : last_seq;
    motion(50, 50);
    b = poll();
    CHECK(b.count == 5 && b.events[0].as.pointer.phase == SI_MOVE && b.events[4].as.pointer.phase == SI_MOVE);
    consume(b);

    /* Raw mode keeps every sample. */
    si_raw_pointer(host, surf, 1);
    motion(51, 51);
    motion(52, 52);
    b = poll();
    CHECK(b.count == 2);
    consume(b);
    si_raw_pointer(host, surf, 0);

    /* Mouse events SDL synthesizes from touches are dropped, not duplicated as a mouse. */
    SDL_Event syn = {0};
    syn.type = SDL_EVENT_MOUSE_MOTION;
    syn.motion.windowID = SDL_GetWindowID(window);
    syn.motion.which = SDL_TOUCH_MOUSEID;
    feed(&syn);
    CHECK(poll().count == 0);

    /* Wheel: content displacement, y down. */
    SDL_Event w = {0};
    w.type = SDL_EVENT_MOUSE_WHEEL;
    w.wheel.windowID = SDL_GetWindowID(window);
    w.wheel.x = 2.0f;
    w.wheel.y = 3.0f;
    w.wheel.mouse_x = 5.0f;
    feed(&w);
    b = poll();
    CHECK(b.count == 1 && b.events[0].kind == SI_EV_SCROLL);
    if (b.count == 1) {
        const si_scroll_event *s = &b.events[0].as.scroll;
#if defined(__APPLE__)
        /* SDL's macOS values are points / 10; the backend restores points. */
        CHECK(s->delta.x == -20.0f && s->delta.y == 30.0f && s->unit == SI_POINTS && s->phase == SI_DISCRETE);
#else
        CHECK(s->delta.x == -2.0f && s->delta.y == 3.0f && s->unit == SI_LINES && s->phase == SI_DISCRETE);
#endif
    }
    consume(b);

    /* Leaving the window ends the hover. */
    SDL_Event l = {0};
    l.type = SDL_EVENT_WINDOW_MOUSE_LEAVE;
    l.window.windowID = SDL_GetWindowID(window);
    feed(&l);
    b = poll();
    CHECK(b.count == 1 && b.events[0].as.pointer.phase == SI_LEAVE && b.events[0].as.pointer.id == id);
    consume(b);
    si_cursor(host, surf, SI_CURSOR_TEXT);
    si_cursor(host, surf, SI_CURSOR_HIDDEN);
    si_cursor(host, surf, SI_CURSOR_DEFAULT);
}

static void test_pen(void)
{
    SDL_Event e = {0};
    e.type = SDL_EVENT_PEN_MOTION;
    e.pmotion.windowID = SDL_GetWindowID(window);
    e.pmotion.which = 7;
    e.pmotion.x = 12;
    e.pmotion.y = 13;
    feed(&e);
    SDL_Event a = {0};
    a.type = SDL_EVENT_PEN_AXIS;
    a.paxis.windowID = e.pmotion.windowID;
    a.paxis.which = 7;
    a.paxis.x = 12;
    a.paxis.y = 13;
    a.paxis.axis = SDL_PEN_AXIS_PRESSURE;
    a.paxis.value = 0.5f;
    feed(&a);
    a.paxis.axis = SDL_PEN_AXIS_XTILT;
    a.paxis.value = 90.0f;
    feed(&a);
    SDL_Event d = {0};
    d.type = SDL_EVENT_PEN_DOWN;
    d.ptouch.windowID = e.pmotion.windowID;
    d.ptouch.which = 7;
    d.ptouch.pen_state = SDL_PEN_INPUT_DOWN | SDL_PEN_INPUT_ERASER_TIP;
    d.ptouch.eraser = true;
    d.ptouch.down = true;
    feed(&d);
    SDL_Event out = {0};
    out.type = SDL_EVENT_PEN_PROXIMITY_OUT;
    out.pproximity.windowID = e.pmotion.windowID;
    out.pproximity.which = 7;
    feed(&out);

    si_batch b = poll();
    CHECK(b.count == 5); /* ENTER, MOVE (motion + two axes), DOWN, CANCEL, LEAVE */
    if (b.count == 5) {
        const si_pointer_event *p = &b.events[1].as.pointer;
        CHECK(b.events[0].as.pointer.phase == SI_ENTER && b.events[0].as.pointer.kind == SI_PEN);
        CHECK(p->phase == SI_MOVE && p->pressure == 0.5f && (p->valid & SI_HAS_PRESSURE) && (p->valid & SI_HAS_TILT) && (p->valid & SI_HOVER));
        CHECK(p->tilt.x > 1.57f && p->tilt.x < 1.58f);
        p = &b.events[2].as.pointer;
        CHECK(p->phase == SI_DOWN && p->kind == SI_ERASER && p->changed_button == SI_PRIMARY && !(p->valid & SI_HOVER));
        CHECK(b.events[3].as.pointer.phase == SI_CANCEL && b.events[4].as.pointer.phase == SI_LEAVE);
    }
    consume(b);
}

static void test_keys(void)
{
    key(true, SDL_SCANCODE_A, SDLK_A, SDL_KMOD_LSHIFT);
    key(false, SDL_SCANCODE_A, SDLK_A, SDL_KMOD_NONE);
    key(true, SDL_SCANCODE_F1, SDLK_F1, SDL_KMOD_LGUI);
    key(true, SDL_SCANCODE_RETURN, SDLK_RETURN, SDL_KMOD_NONE);
    key(true, SDL_SCANCODE_MEDIA_PLAY_PAUSE, SDLK_MEDIA_PLAY_PAUSE, SDL_KMOD_NONE);
    si_batch b = poll();
    CHECK(b.count == 5);
    if (b.count == 5) {
        const si_key_event *k = &b.events[0].as.key;
        CHECK(b.events[0].kind == SI_EV_KEY && k->physical == 0x00070004u && k->logical == 'a');
        CHECK(k->phase == SI_KEY_DOWN && k->modifiers == SI_SHIFT && k->flags == 0);
        CHECK(b.events[1].as.key.phase == SI_KEY_UP && b.events[1].as.key.modifiers == 0);
        k = &b.events[2].as.key;
        CHECK(k->physical == 0x0007003Au && k->logical == SI_KEY_SPECIAL_BASE + 0x0007003Au && k->modifiers == SI_META);
        CHECK(b.events[3].as.key.logical == SI_KEY_SPECIAL_BASE + 0x00070028u);
        CHECK(b.events[4].as.key.physical == 0x000C00CDu);
    }
    consume(b);
    /* Modifier state carries over to pointer events that follow. */
    key(true, SDL_SCANCODE_LCTRL, SDLK_LCTRL, SDL_KMOD_LCTRL);
    motion(60, 60);
    b = poll();
    CHECK(b.count == 3 && b.events[2].as.pointer.modifiers == SI_CTRL);
    consume(b);
    key(false, SDL_SCANCODE_LCTRL, SDLK_LCTRL, SDL_KMOD_NONE);
    drain();
}

static void test_text(void)
{
    const char *initial = "h\xC3\xA9llo"; /* "héllo", 6 bytes */
    si_text_state st;
    memset(&st, 0, sizeof st);
    st.id = 1;
    st.epoch = 1;
    st.text.ptr = initial;
    st.text.len = 6;
    st.marked = si_no_range();
    st.flags = SI_TEXT_MULTILINE;
    st.keyboard = SI_KEYBOARD_DEFAULT;

    st.selection.start = st.selection.end = 2; /* inside the two-byte scalar */
    CHECK(si_text_open(host, surf, &st) == SI_INVALID);
    st.selection.start = st.selection.end = 6;
    st.keyboard = 99;
    CHECK(si_text_open(host, surf, &st) == SI_INVALID);
    st.keyboard = SI_KEYBOARD_DEFAULT;
    CHECK(si_text_open(host, surf, &st) == SI_OK);
    CHECK(SDL_TextInputActive(window));
    CHECK(si_text_open(host, surf, &st) == SI_STALE); /* same session needs a newer epoch */

    text_input("x");
    text_editing("\xE3\x81\xAB\xE3\x81\xBB", 2, 0);     /* "にほ", caret after both */
    text_editing("\xE6\x97\xA5\xE6\x9C\xAC", 0, 1);     /* "日本", first scalar selected */
    text_input("\xE6\x97\xA5\xE6\x9C\xAC");             /* commit */
    si_batch b = poll();
    CHECK(b.count == 4);
    if (b.count == 4) {
        const si_text_event *t = &b.events[0].as.text;
        CHECK(b.events[0].kind == SI_EV_TEXT && t->kind == SI_TEXT_REPLACE && t->session == 1 && t->epoch == 1);
        CHECK(t->before == 0 && t->after == 1 && t->range.start == 6 && t->range.end == 6);
        CHECK(text_is(t->text, "x") && t->selection.start == 7 && t->selection.end == 7);
        t = &b.events[1].as.text;
        CHECK(t->kind == SI_TEXT_MARK && t->before == 1 && t->after == 2 && t->range.start == 7 && t->range.end == 7);
        CHECK(t->text.len == 6 && t->selection.start == 13 && t->selection.end == 13);
        t = &b.events[2].as.text;
        CHECK(t->kind == SI_TEXT_MARK && t->range.start == 7 && t->range.end == 13); /* replaces the old composition */
        CHECK(t->selection.start == 7 && t->selection.end == 10);
        t = &b.events[3].as.text;
        CHECK(t->kind == SI_TEXT_REPLACE && t->range.start == 7 && t->range.end == 13 && t->after == 4);
        CHECK(t->selection.start == 13 && t->selection.end == 13);
    }
    consume(b);

    CHECK(si_text_ack(host, surf, 1, 1, 4) == SI_OK);
    CHECK(si_text_ack(host, surf, 1, 1, 5) == SI_INVALID);
    CHECK(si_text_ack(host, surf, 1, 2, 4) == SI_STALE);
    CHECK(si_text_ack(host, surf, 9, 1, 4) == SI_INVALID);

    /* Editing keys become actions; Return in a multiline field inserts a newline. */
    key(true, SDL_SCANCODE_BACKSPACE, SDLK_BACKSPACE, SDL_KMOD_NONE);
    key(true, SDL_SCANCODE_RETURN, SDLK_RETURN, SDL_KMOD_NONE);
    key(true, SDL_SCANCODE_B, SDLK_B, SDL_KMOD_NONE);
    b = poll();
    CHECK(b.count == 5);
    if (b.count == 5) {
        CHECK(b.events[0].kind == SI_EV_KEY && (b.events[0].as.key.flags & SI_KEY_CONSUMED_BY_TEXT));
        const si_text_event *t = &b.events[1].as.text;
        CHECK(b.events[1].kind == SI_EV_TEXT && t->kind == SI_TEXT_ACTION && t->action == SI_ACT_BACKSPACE && t->before == t->after);
        t = &b.events[3].as.text;
        CHECK(t->kind == SI_TEXT_REPLACE && text_is(t->text, "\n") && t->after == 5);
        CHECK(b.events[4].kind == SI_EV_KEY && (b.events[4].as.key.flags & SI_KEY_CONSUMED_BY_TEXT));
    }
    consume(b);

    /* An empty composition update cancels the composition. */
    text_editing("ab", -1, -1);
    text_editing("", 0, 0);
    b = poll();
    CHECK(b.count == 2 && b.events[1].as.text.kind == SI_TEXT_CANCEL);
    if (b.count == 2) {
        CHECK(b.events[1].as.text.range.start == 14 && b.events[1].as.text.range.end == 16);
    }
    consume(b);

    si_text_geometry g;
    memset(&g, 0, sizeof g);
    g.id = 1;
    g.epoch = 1;
    g.revision = 7;
    g.caret.x = 40;
    g.caret.y = 10;
    g.caret.w = 1;
    g.caret.h = 16;
    g.viewport.w = 200;
    g.viewport.h = 100;
    CHECK(si_text_layout(host, surf, &g) == SI_OK);
    g.revision = 99;
    CHECK(si_text_layout(host, surf, &g) == SI_INVALID);
    g.revision = 7;
    g.epoch = 3;
    CHECK(si_text_layout(host, surf, &g) == SI_STALE);

    /* Authoritative reset with a newer epoch, single-line: Return submits. */
    st.epoch = 2;
    st.flags = 0;
    CHECK(si_text_open(host, surf, &st) == SI_OK);
    key(true, SDL_SCANCODE_RETURN, SDLK_RETURN, SDL_KMOD_NONE);
    b = poll();
    CHECK(b.count == 2 && b.events[1].as.text.action == SI_ACT_SUBMIT && b.events[1].as.text.epoch == 2);
    consume(b);

    si_text_keyboard(host, surf, 0);
    si_text_keyboard(host, surf, 1);
    si_text_close(host, surf, 1);
    CHECK(!SDL_TextInputActive(window));
    text_input("ignored");
    CHECK(poll().count == 0);
}

static void test_clipboard(void)
{
    si_text plain = {"text/plain", 10};
    si_text custom = {"application/x-shrine-test", 25};
    si_text hello = {"hello", 5};
    si_text binary = {"a\0b\xFF", 4};

    CHECK(si_clipboard_write(host, surf, 1, plain, hello) == SI_OK);
    CHECK(si_clipboard_read(host, surf, 1, plain) == SI_INVALID); /* request id still outstanding */
    CHECK(si_clipboard_read(host, surf, 2, plain) == SI_OK);
    si_batch b = poll();
    CHECK(b.count == 2);
    if (b.count == 2) {
        CHECK(b.events[0].kind == SI_EV_CLIPBOARD && b.events[0].as.clipboard.request == 1 && b.events[0].as.clipboard.status == SI_OK);
        CHECK(b.events[1].as.clipboard.request == 2 && b.events[1].as.clipboard.status == SI_OK);
        CHECK(text_is(b.events[1].as.clipboard.mime, "text/plain") && text_is(b.events[1].as.clipboard.bytes, "hello"));
    }
    consume(b);

    CHECK(si_clipboard_write(host, surf, 3, custom, binary) == SI_OK);
    CHECK(si_clipboard_read(host, surf, 4, custom) == SI_OK);
    CHECK(si_clipboard_read(host, surf, 5, plain) == SI_OK); /* replaced by the custom type */
    b = poll();
    CHECK(b.count == 3);
    if (b.count == 3) {
        const si_clipboard_event *c = &b.events[1].as.clipboard;
        CHECK(b.events[0].as.clipboard.status == SI_OK);
        CHECK(c->status == SI_OK && c->bytes.len == 4 && memcmp(c->bytes.ptr, "a\0b\xFF", 4) == 0);
        CHECK(b.events[2].as.clipboard.status == SI_UNSUPPORTED && b.events[2].as.clipboard.bytes.len == 0);
    }
    consume(b);
    si_text bad = {"", 0};
    CHECK(si_clipboard_read(host, surf, 6, bad) == SI_INVALID);
}

static void test_pump(void)
{
    /* With SI_SDL_PUMP, si_poll takes what it understands from SDL's queue and leaves the rest. */
    si_host *pumping = si_sdl_create(SI_SDL_PUMP);
    CHECK(pumping != NULL);
    SDL_Window *other = SDL_CreateWindow("pump", 100, 100, SDL_WINDOW_HIDDEN);
    si_surface s = si_sdl_attach(pumping, other);
    CHECK(s != 0);
    si_consume(pumping, si_poll(pumping).count);
    SDL_PumpEvents();
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

    SDL_Event e = {0};
    e.type = SDL_EVENT_MOUSE_MOTION;
    e.motion.windowID = SDL_GetWindowID(other);
    e.motion.x = 3;
    e.motion.y = 4;
    CHECK(SDL_PushEvent(&e));
    SDL_Event q = {0};
    q.type = SDL_EVENT_QUIT;
    CHECK(SDL_PushEvent(&q));
    e.motion.windowID = 0xFFFF; /* not one of ours */
    CHECK(SDL_PushEvent(&e));

    si_batch b = si_poll(pumping);
    CHECK(b.count == 2 && b.events[0].surface == s && b.events[1].as.pointer.phase == SI_MOVE);
    si_consume(pumping, b.count);
    SDL_Event left;
    CHECK(SDL_PollEvent(&left) && left.type == SDL_EVENT_QUIT);
    CHECK(SDL_PollEvent(&left) && left.type == SDL_EVENT_MOUSE_MOTION && left.motion.windowID == 0xFFFF);
    CHECK(!SDL_PollEvent(&left));

    /* Destroying the window detaches its surface. */
    SDL_DestroyWindow(other);
    si_consume(pumping, si_poll(pumping).count);
    CHECK(si_sdl_window(pumping, s) == NULL);
    CHECK(!si_sdl_failed(pumping));
    si_sdl_destroy(pumping);
}

int main(void)
{
    const char *driver = getenv("SHRINE_TEST_VIDEO");
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, driver ? driver : "dummy");
    CHECK(si_sdl_create(0) == NULL); /* SDL not initialized yet */
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    window = SDL_CreateWindow("shrine input test", 320, 240, driver ? SDL_WINDOW_HIGH_PIXEL_DENSITY : 0);
    host = si_sdl_create(0);
    if (!window || !host) {
        fprintf(stderr, "setup failed: %s\n", SDL_GetError());
        return 1;
    }
    surf = si_sdl_attach(host, window);
    CHECK(surf != 0);

    test_surface();
    test_mouse();
    test_pen();
    test_keys();
    test_text();
    test_clipboard();
    test_pump();

    si_sdl_detach(host, surf);
    CHECK(si_sdl_window(host, surf) == NULL);
    CHECK(!si_sdl_failed(host));
    si_sdl_destroy(host);
    SDL_DestroyWindow(window);
    SDL_Quit();
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("shrine input: all checks passed (%s)\n", driver ? driver : "dummy");
    return 0;
}
