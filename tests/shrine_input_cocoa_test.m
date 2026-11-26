/* macOS only: checks that real AppKit scroll events (gesture phases, momentum, precise deltas) reach
 * shrine/input.h intact. The events are real NSEvents built in-process and dispatched through
 * -[NSApplication sendEvent:], which is where AppKit runs event monitors, so the backend sees them
 * exactly as it sees a trackpad's. The window is hidden and cannot take focus. Exits 77 (skipped) when
 * there is no window server to talk to.
 */
#import <Cocoa/Cocoa.h>

#include <shrine/input_sdl.h>

#include <stdio.h>

static int failures;
#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                      \
        }                                                                    \
    } while (0)

/* CoreGraphics' values for the two phase fields. */
enum { GESTURE_NONE = 0, GESTURE_BEGAN = 1, GESTURE_CHANGED = 2, GESTURE_ENDED = 4, GESTURE_MAY_BEGIN = 128 };
enum { MOMENTUM_NONE = 0, MOMENTUM_BEGIN = 1, MOMENTUM_CONTINUE = 2, MOMENTUM_END = 3 };

static void post_scroll(NSWindow *window, bool precise, int dx, int dy, int gesture, int momentum)
{
    CGEventRef cg = CGEventCreateScrollWheelEvent2(NULL, precise ? kCGScrollEventUnitPixel : kCGScrollEventUnitLine, 2, dy, dx, 0);
    CGEventSetIntegerValueField(cg, kCGScrollWheelEventIsContinuous, precise);
    CGEventSetIntegerValueField(cg, kCGScrollWheelEventScrollPhase, gesture);
    CGEventSetIntegerValueField(cg, kCGScrollWheelEventMomentumPhase, momentum);
    NSEvent *event = [NSEvent eventWithCGEvent:cg];
    CFRelease(cg);
    /* An event made this way belongs to no window (AppKit normally works that out from what is under
     * the cursor on screen), so say which one it is for. */
    [event setValue:window forKey:@"window"];
    [NSApp sendEvent:event];
}

static NSWindow *native(SDL_Window *window)
{
    return (__bridge NSWindow *)SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, NULL);
}

int main(void)
{
    @autoreleasepool {
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "cocoa");
        if (!SDL_Init(SDL_INIT_VIDEO)) {
            fprintf(stderr, "no Cocoa video driver (%s); skipping\n", SDL_GetError());
            return 77;
        }
        const SDL_WindowFlags flags = SDL_WINDOW_HIDDEN | SDL_WINDOW_NOT_FOCUSABLE;
        SDL_Window *window = SDL_CreateWindow("shrine scroll test", 400, 300, flags);
        SDL_Window *other = SDL_CreateWindow("unattached", 200, 200, flags);
        si_host *host = si_sdl_create(SI_SDL_PUMP);
        si_surface surface = host && window ? si_sdl_attach(host, window) : 0;
        if (!surface || !other) {
            fprintf(stderr, "setup failed: %s\n", SDL_GetError());
            return 1;
        }
        si_consume(host, si_poll(host).count);
        /* The switch that makes macOS generate momentum events at all. SDL leaves it off; creating the
         * host must have turned it on, and it must still be on after SDL's own startup (the poll above). */
        CHECK([NSUserDefaults.standardUserDefaults boolForKey:@"AppleMomentumScrollSupported"]);

        NSWindow *w = native(window);
        /* A two-finger scroll, the system's momentum after it, then one wheel notch. */
        post_scroll(w, true, 0, 0, GESTURE_MAY_BEGIN, MOMENTUM_NONE); /* fingers resting: no event */
        post_scroll(w, true, 0, -3, GESTURE_BEGAN, MOMENTUM_NONE);
        post_scroll(w, true, 0, -10, GESTURE_CHANGED, MOMENTUM_NONE);
        post_scroll(w, true, 4, -12, GESTURE_CHANGED, MOMENTUM_NONE);
        post_scroll(w, true, 0, 0, GESTURE_ENDED, MOMENTUM_NONE);
        post_scroll(w, true, 0, -8, GESTURE_NONE, MOMENTUM_BEGIN);
        post_scroll(w, true, 0, -5, GESTURE_NONE, MOMENTUM_CONTINUE);
        post_scroll(w, true, 0, 0, GESTURE_NONE, MOMENTUM_END);
        post_scroll(w, true, 0, 0, GESTURE_NONE, MOMENTUM_END); /* a stray second end: no event */
        post_scroll(w, false, 0, 2, GESTURE_NONE, MOMENTUM_NONE);

        static const struct { uint32_t phase, momentum, unit; float dx, dy; } expect[] = {
            {SI_BEGIN, 0, SI_POINTS, 0, -3},  {SI_UPDATE, 0, SI_POINTS, 0, -10}, {SI_UPDATE, 0, SI_POINTS, 4, -12},
            {SI_END, 0, SI_POINTS, 0, 0},     {SI_BEGIN, 1, SI_POINTS, 0, -8},   {SI_UPDATE, 1, SI_POINTS, 0, -5},
            {SI_END, 1, SI_POINTS, 0, 0},     {SI_DISCRETE, 0, SI_LINES, 0, 0 /* line count checked below */},
        };
        const size_t expected = sizeof expect / sizeof expect[0];
        size_t seen = 0;
        uint64_t last_time = 0;
        for (int pass = 0; pass < 20 && seen < expected; ++pass) { /* AppKit may hand them over in pieces */
            si_batch batch = si_poll(host);
            for (size_t i = 0; i < batch.count; ++i) {
                const si_event *e = &batch.events[i];
                if (e->kind != SI_EV_SCROLL) {
                    continue;
                }
                const si_scroll_event *s = &e->as.scroll;
                if (seen < expected) {
                    CHECK(e->surface == surface && e->time_ns >= last_time);
                    CHECK(s->phase == expect[seen].phase && s->momentum == expect[seen].momentum && s->unit == expect[seen].unit);
                    if (expect[seen].unit == SI_POINTS) {
                        CHECK(s->delta.x == expect[seen].dx && s->delta.y == expect[seen].dy);
                    } else {
                        CHECK(s->delta.x == 0.0f && s->delta.y > 0.0f); /* lines, possibly accelerated */
                    }
                    if (failures) {
                        fprintf(stderr, "  event %zu: phase %u momentum %u unit %u delta (%g, %g)\n", seen, s->phase, s->momentum, s->unit,
                                s->delta.x, s->delta.y);
                    }
                }
                last_time = e->time_ns;
                seen++;
            }
            si_consume(host, batch.count);
        }
        CHECK(seen == expected);
        /* The backend took those events before SDL saw them: no plain wheel events are left behind. */
        CHECK(!SDL_HasEvent(SDL_EVENT_MOUSE_WHEEL));

        /* A window that is not attached to a host is left alone, and so is one that was detached. */
        post_scroll(native(other), true, 0, -20, GESTURE_CHANGED, MOMENTUM_NONE);
        si_sdl_detach(host, surface);
        post_scroll(w, true, 0, -20, GESTURE_CHANGED, MOMENTUM_NONE);
        si_batch rest = si_poll(host);
        for (size_t i = 0; i < rest.count; ++i) {
            CHECK(rest.events[i].kind != SI_EV_SCROLL);
        }
        si_consume(host, rest.count);

        CHECK(!si_sdl_failed(host));
        si_sdl_destroy(host);
        SDL_DestroyWindow(other);
        SDL_DestroyWindow(window);
        SDL_Quit();
    }
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("shrine input (macOS native scroll): all checks passed\n");
    return 0;
}
