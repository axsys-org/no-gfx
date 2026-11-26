/* Platform half of the demo: the only file that knows about SDL.
 *
 * nogfx needs a native surface to present to and shrine/input.h needs a host, and neither interface
 * can create one. This file opens the window, gets its CAMetalLayer, creates the input host, and then
 * hands everything to demo_run(), which uses nothing but nogfx, shrine/input and shrine/font.
 *
 *   nogfx-text-demo [--shader text.metallib] [--font Latin+Arabic.ttf] [--font-devanagari file.ttf]
 *                   [--frames N] [--snapshot out.ppm] [--selftest]
 *
 * --snapshot writes the final view, rendered offscreen, when the demo exits. --selftest feeds a short
 * script of synthetic SDL events (keyboard zoom, Cmd + wheel zoom, a drag) through the normal input
 * path over the first 150 frames, so the result can be checked without a person at the mouse. The steps
 * are spaced out so that each one's eased motion has finished before the next begins.
 *
 * Each path falls back to an environment variable (NOGFX_DEMO_SHADER, NOGFX_DEMO_FONT,
 * NOGFX_DEMO_FONT_DEVANAGARI) and then to the location baked in at build time.
 */
#include "demo.h"

#include <shrine/input_sdl.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef DEMO_DEFAULT_SHADER
#define DEMO_DEFAULT_SHADER ""
#endif
#ifndef DEMO_DEFAULT_FONT
#define DEMO_DEFAULT_FONT ""
#endif
#ifndef DEMO_DEFAULT_FONT_DEVANAGARI
#define DEMO_DEFAULT_FONT_DEVANAGARI ""
#endif

static const char *pick(const char *argument, const char *variable, const char *fallback)
{
    const char *env = getenv(variable);
    return argument ? argument : (env && *env) ? env : fallback;
}

typedef struct {
    SDL_WindowID window;
    int selftest;
    unsigned frame;
} platform_state;

/* Scripted events carry this device id; in self-test mode everything else is dropped, so a person
 * using the machine (their cursor crossing the window, their typing) cannot change the result. */
#define SCRIPT_DEVICE 0x5E1Fu

static bool SDLCALL selftest_filter(void *user, SDL_Event *e)
{
    (void)user;
    switch (e->type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: return e->key.which == SCRIPT_DEVICE;
    case SDL_EVENT_MOUSE_MOTION: return e->motion.which == SCRIPT_DEVICE;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: return e->button.which == SCRIPT_DEVICE;
    case SDL_EVENT_MOUSE_WHEEL: return e->wheel.which == SCRIPT_DEVICE;
    case SDL_EVENT_WINDOW_MOUSE_ENTER:
    case SDL_EVENT_WINDOW_MOUSE_LEAVE: return false;
    default: return e->type < SDL_EVENT_USER; /* also drops the backend's native scroll events */
    }
}

static void push_key(SDL_WindowID window, bool down, SDL_Scancode scancode, SDL_Keycode key, SDL_Keymod mod)
{
    SDL_Event e;
    SDL_zero(e);
    e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    e.key.windowID = window;
    e.key.which = SCRIPT_DEVICE;
    e.key.scancode = scancode;
    e.key.key = key;
    e.key.mod = mod;
    e.key.down = down;
    SDL_PushEvent(&e);
}

static void push_mouse(SDL_WindowID window, Uint32 type, float x, float y)
{
    SDL_Event e;
    SDL_zero(e);
    e.type = type;
    e.motion.windowID = window; /* motion and button events share this prefix */
    e.motion.which = SCRIPT_DEVICE;
    if (type == SDL_EVENT_MOUSE_MOTION) {
        e.motion.x = x;
        e.motion.y = y;
    } else {
        e.button.button = SDL_BUTTON_LEFT;
        e.button.down = type == SDL_EVENT_MOUSE_BUTTON_DOWN;
        e.button.x = x;
        e.button.y = y;
    }
    SDL_PushEvent(&e);
}

/* The events land in SDL's queue and reach the demo through si_poll like any others. */
static void selftest_step(const platform_state *st)
{
    const SDL_WindowID w = st->window;
    switch (st->frame) {
    case 3: /* "=" twice: zoom in 1.25x each, about the middle of the window (no cursor yet) */
        for (int i = 0; i < 2; ++i) {
            push_key(w, true, SDL_SCANCODE_EQUALS, SDLK_EQUALS, SDL_KMOD_NONE);
            push_key(w, false, SDL_SCANCODE_EQUALS, SDLK_EQUALS, SDL_KMOD_NONE);
        }
        break;
    case 50: { /* Cmd + wheel at the middle of the window: zoom about the cursor */
        push_mouse(w, SDL_EVENT_MOUSE_MOTION, 480, 360);
        push_key(w, true, SDL_SCANCODE_LGUI, SDLK_LGUI, SDL_KMOD_LGUI);
        SDL_Event e;
        SDL_zero(e);
        e.type = SDL_EVENT_MOUSE_WHEEL;
        e.wheel.windowID = w;
        e.wheel.which = SCRIPT_DEVICE;
        e.wheel.y = 5.0f;
        e.wheel.mouse_x = 480;
        e.wheel.mouse_y = 360;
        SDL_PushEvent(&e);
        push_key(w, false, SDL_SCANCODE_LGUI, SDLK_LGUI, SDL_KMOD_NONE);
        break;
    }
    case 100: /* drag the content 100 points left and 60 up */
        push_mouse(w, SDL_EVENT_MOUSE_BUTTON_DOWN, 480, 360);
        push_mouse(w, SDL_EVENT_MOUSE_MOTION, 430, 330);
        push_mouse(w, SDL_EVENT_MOUSE_MOTION, 380, 300);
        push_mouse(w, SDL_EVENT_MOUSE_BUTTON_UP, 380, 300);
        break;
    default: break;
    }
}

/* si_poll has already taken the input events; what is left in SDL's queue is not input. */
static int quit_requested(void *user)
{
    platform_state *st = user;
    st->frame++;
    if (st->selftest) {
        selftest_step(st);
        return SDL_HasEvent(SDL_EVENT_QUIT); /* peek only: the scripted events stay queued for si_poll */
    }
    int quit = 0;
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_QUIT) {
            quit = 1;
        }
    }
    return quit;
}

int main(int argc, char **argv)
{
    const char *shader = NULL, *font = NULL, *devanagari = NULL, *snapshot = NULL;
    unsigned frames = 0;
    int selftest = 0;
    for (int i = 1; i < argc; ++i) {
        const char *value = i + 1 < argc ? argv[i + 1] : NULL;
        if (value && strcmp(argv[i], "--shader") == 0) {
            shader = argv[++i];
        } else if (value && strcmp(argv[i], "--font") == 0) {
            font = argv[++i];
        } else if (value && strcmp(argv[i], "--font-devanagari") == 0) {
            devanagari = argv[++i];
        } else if (value && strcmp(argv[i], "--frames") == 0) {
            frames = (unsigned)strtoul(argv[++i], NULL, 10);
        } else if (value && strcmp(argv[i], "--snapshot") == 0) {
            snapshot = argv[++i];
        } else if (strcmp(argv[i], "--selftest") == 0) {
            selftest = 1;
        } else {
            fprintf(stderr, "usage: %s [--shader FILE] [--font FILE] [--font-devanagari FILE] [--frames N] [--snapshot FILE] [--selftest]\n",
                    argv[0]);
            return 2;
        }
    }

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    int code = 1;
    SDL_MetalView view = NULL;
    si_host *host = NULL;
    SDL_Window *window =
        SDL_CreateWindow("nogfx text: English, Arabic, Hindi", 960, 720,
                         SDL_WINDOW_METAL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY |
                             (selftest ? SDL_WINDOW_NOT_FOCUSABLE : 0)); /* a self-test must not take the keyboard */
    if (selftest) {
        SDL_SetEventFilter(selftest_filter, NULL);
    }
    if (window) {
        view = SDL_Metal_CreateView(window);
        host = si_sdl_create(SI_SDL_PUMP);
    }
    demo_platform platform;
    memset(&platform, 0, sizeof platform);
    platform.host = host;
    platform.surface = host ? si_sdl_attach(host, window) : 0;
    platform.native_window = view ? SDL_Metal_GetLayer(view) : NULL;
    platform.shader = pick(shader, "NOGFX_DEMO_SHADER", DEMO_DEFAULT_SHADER);
    platform.font_text = pick(font, "NOGFX_DEMO_FONT", DEMO_DEFAULT_FONT);
    platform.font_devanagari = pick(devanagari, "NOGFX_DEMO_FONT_DEVANAGARI", DEMO_DEFAULT_FONT_DEVANAGARI);
    platform_state state = {window ? SDL_GetWindowID(window) : 0, selftest, 0};
    platform.quit_requested = quit_requested;
    platform.user = &state;
    platform.max_frames = selftest && !frames ? 150 : frames;
    platform.snapshot = snapshot;

    if (platform.surface && platform.native_window) {
        code = demo_run(&platform); /* destroys its GPU device before returning; the layer outlives it */
    } else {
        fprintf(stderr, "window setup failed: %s\n", SDL_GetError());
    }

    si_sdl_destroy(host);
    if (view) {
        SDL_Metal_DestroyView(view);
    }
    SDL_DestroyWindow(window);
    SDL_Quit();
    return code;
}
