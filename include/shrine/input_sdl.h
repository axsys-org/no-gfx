#ifndef SHRINE_INPUT_SDL_H
#define SHRINE_INPUT_SDL_H

/* SDL3 backend for shrine/input.h.
 *
 * shrine/input.h describes what a host delivers but not how a host comes to
 * exist. This header is that missing piece for SDL: it creates an si_host and
 * binds SDL windows to si_surface ids. Everything else is the plain
 * shrine/input.h interface, so only the code that owns the SDL windows needs
 * to include this file.
 *
 * Requires SDL 3.4+, with the video subsystem initialized before
 * si_sdl_create(). All calls on the thread that runs the SDL event loop.
 *
 * On macOS, scroll events for attached windows are read from AppKit instead
 * of SDL, to keep their gesture phases, momentum and exact deltas. They still
 * travel through SDL's queue, as a private event type, so an application that
 * owns the event loop must pass every event to si_sdl_feed(), not only the
 * types it recognizes. SDL_EVENT_MOUSE_WHEEL is not generated for those windows.
 *
 * Inertial scrolling: SDL turns the system's scroll momentum off by default.
 * si_sdl_create() turns it on (it sets SDL_HINT_MAC_SCROLL_MOMENTUM), so that
 * momentum events (si_scroll_event.momentum != 0) arrive. Create the host
 * before the first SDL event pump for that to be certain to take effect.
 *
 * How this backend fills in what SDL does not provide is documented in
 * README.md ("shrine input").
 */
#include <shrine/input.h>
#include <SDL3/SDL.h>

#ifdef __cplusplus
extern "C" {
#endif

/* si_sdl_create flags. */
enum {
    /* si_poll() pumps SDL itself and removes the events it understands
     * (window, keyboard, text, mouse, touch, pinch, pen, and app lifecycle
     * events) from SDL's queue, in order. Everything else, SDL_EVENT_QUIT
     * included, stays queued for the application's own SDL_PollEvent loop,
     * which should run after si_poll().
     *
     * Without this flag the application owns the event loop and must pass
     * each event to si_sdl_feed(). */
    SI_SDL_PUMP = 1u
};

/* NULL on failure; SDL_GetError() says why. */
si_host *si_sdl_create(uint32_t flags);
/* Stops text input on every surface and frees the host. Windows are untouched. */
void si_sdl_destroy(si_host *h);

/* Binds a window and returns its surface id (never 0, never reused), or 0 on
 * failure. Queues an initial SI_SURFACE_RESIZE, plus INSETS / FOCUS /
 * OCCLUSION events when those are not in their zero state. A window that is
 * already attached returns its existing id. */
si_surface si_sdl_attach(si_host *h, SDL_Window *window);
/* Cancels pointers and closes the text session on the surface, then forgets
 * it. Happens automatically on SDL_EVENT_WINDOW_DESTROYED. */
void si_sdl_detach(si_host *h, si_surface s);

SDL_Window *si_sdl_window(const si_host *h, si_surface s); /* NULL if unknown */
si_surface si_sdl_surface(const si_host *h, SDL_Window *window); /* 0 if unknown */

/* Translates one SDL event. Returns nonzero if the event was one this backend
 * handles for an attached surface (including events it deliberately drops,
 * such as mouse events SDL synthesizes from touches). The event is not
 * modified and nothing is borrowed from it. */
int si_sdl_feed(si_host *h, const SDL_Event *event);

/* shrine/input.h requires that discrete events are never lost silently. If an
 * allocation fails while queueing, the event is dropped and this becomes
 * nonzero and stays nonzero; the consumer should then resynchronize (reopen
 * text sessions, assume buttons released). */
int si_sdl_failed(const si_host *h);

#ifdef __cplusplus
}
#endif
#endif
