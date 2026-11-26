/* macOS scroll source for the SDL backend of shrine/input.h. See shrine_input_native.h. */
#import <Cocoa/Cocoa.h>

#include "shrine_input_native.h"

#include <shrine/input.h>

#define MAX_TRACKED 64

static struct {
    SDL_WindowID id;
    void *window; /* NSWindow*, unretained: compared, never dereferenced */
} tracked[MAX_TRACKED];

static id monitor;
static int users;
static Uint32 event_type;
/* One trackpad per process as far as phases go: a gesture and the momentum after it. */
static bool gesture_active, momentum_active;

static SDL_WindowID tracked_id(NSWindow *window)
{
    for (int i = 0; window && i < MAX_TRACKED; ++i) {
        if (tracked[i].window == (__bridge void *)window) {
            return tracked[i].id;
        }
    }
    return 0;
}

static uint32_t map_phase(NSEventPhase phase)
{
    if (phase & NSEventPhaseBegan) return SI_BEGIN;
    if (phase & NSEventPhaseEnded) return SI_END;
    if (phase & NSEventPhaseCancelled) return SI_ABORT;
    return SI_UPDATE; /* changed, stationary */
}

/* Returns nil when the event was taken, or the event to let it continue to SDL. */
static NSEvent *handle_scroll(NSEvent *event)
{
    const SDL_WindowID wid = tracked_id(event.window);
    if (!wid) {
        return event; /* not a window attached to a host: SDL handles it as usual */
    }
    uint32_t phase, flags = event.hasPreciseScrollingDeltas ? SI_NATIVE_PRECISE : 0;
    bool *active = NULL;
    if (event.momentumPhase != NSEventPhaseNone) {
        flags |= SI_NATIVE_MOMENTUM;
        phase = map_phase(event.momentumPhase);
        active = &momentum_active;
    } else if (event.phase != NSEventPhaseNone) {
        if (event.phase & NSEventPhaseMayBegin) {
            return nil; /* fingers resting; nothing has happened yet */
        }
        phase = map_phase(event.phase);
        active = &gesture_active;
    } else {
        phase = SI_DISCRETE; /* a notched wheel */
    }
    /* Positive deltas already mean "content moves right / down", which is what shrine wants. */
    const float dx = (float)event.scrollingDeltaX, dy = (float)event.scrollingDeltaY;
    const bool moved = dx != 0.0f || dy != 0.0f;
    if (active) {
        /* Keep begin/end strictly paired, whatever the system sends. */
        if (phase == SI_END || phase == SI_ABORT) {
            if (!*active) {
                return nil;
            }
            *active = false;
        } else {
            if (phase == SI_UPDATE && !moved) {
                return nil;
            }
            phase = *active ? SI_UPDATE : SI_BEGIN;
            *active = true;
        }
    } else if (!moved) {
        return nil;
    }

    NSView *view = event.window.contentView;
    NSPoint at = [view convertPoint:event.locationInWindow fromView:nil];
    if (!view.isFlipped) {
        at.y = view.bounds.size.height - at.y;
    }

    SDL_Event e;
    SDL_zero(e);
    e.type = event_type;
    /* The event's own time, moved onto SDL's clock, so spacing between events survives the queue. */
    const double age = NSProcessInfo.processInfo.systemUptime - event.timestamp;
    const Uint64 now = SDL_GetTicksNS(), back = age > 0.0 ? (Uint64)(age * 1e9) : 0;
    e.user.timestamp = back < now ? now - back : now;
    e.user.windowID = wid;
    e.user.code = (Sint32)(flags | (phase << SI_NATIVE_PHASE_SHIFT));
    e.user.data1 = si_native_pack(dx, dy);
    e.user.data2 = si_native_pack((float)at.x, (float)at.y);
    SDL_PushEvent(&e);
    return nil;
}

bool si_native_scroll_start(void)
{
    const char *driver = SDL_GetCurrentVideoDriver();
    if (!driver || strcmp(driver, "cocoa") != 0) {
        return false;
    }
    if (users == 0) {
        if (!event_type) {
            event_type = SDL_RegisterEvents(1);
            if (!event_type) {
                return false;
            }
        }
        /* macOS only sends momentum (inertia) events to applications whose AppleMomentumScrollSupported
         * default is YES, and SDL registers NO unless SDL_HINT_MAC_SCROLL_MOMENTUM is set. SDL does that
         * registration when the application finishes launching, which is during the first event pump:
         *  - Normally a host is created before that pump, so setting the hint here is in time and SDL
         *    itself registers YES.
         *  - If the application has already launched, the hint is too late, so the default is also
         *    registered directly. (Doing only this would not work in the first case: SDL's later
         *    registration would overwrite it.) */
        SDL_SetHint(SDL_HINT_MAC_SCROLL_MOMENTUM, "1");
        [NSUserDefaults.standardUserDefaults registerDefaults:@{@"AppleMomentumScrollSupported" : @YES}];
        monitor = [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskScrollWheel
                                                        handler:^NSEvent *(NSEvent *event) {
                                                            return handle_scroll(event);
                                                        }];
        if (!monitor) {
            return false;
        }
    }
    users++;
    return true;
}

void si_native_scroll_stop(void)
{
    if (users > 0 && --users == 0) {
        [NSEvent removeMonitor:monitor];
        monitor = nil;
        gesture_active = momentum_active = false;
    }
}

Uint32 si_native_scroll_event_type(void)
{
    return users > 0 ? event_type : 0;
}

void si_native_scroll_track(SDL_Window *window, SDL_WindowID id)
{
    void *native = window ? SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, NULL) : NULL;
    int slot = -1;
    for (int i = 0; i < MAX_TRACKED; ++i) {
        if (tracked[i].id == id) {
            slot = i;
            break;
        }
        if (slot < 0 && tracked[i].id == 0) {
            slot = i;
        }
    }
    if (slot < 0) {
        return; /* table full: this window keeps SDL's plain wheel events */
    }
    tracked[slot].id = native ? id : 0;
    tracked[slot].window = native;
}
