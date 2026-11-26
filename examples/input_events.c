/* Opens a window and prints every shrine input event it receives. Click in the window to start a text
 * session (type, use an IME, press Backspace/Return); Escape closes the session, closing the window quits.
 *
 * This is the "host" side: it owns SDL. A consumer library would only ever see shrine/input.h.
 */
#include <shrine/input_sdl.h>

#include <stdio.h>
#include <string.h>

static const char *const pointer_phase[] = {"?", "enter", "leave", "down", "move", "up", "cancel"};
static const char *const pointer_kind[] = {"?", "mouse", "touch", "pen", "eraser"};
static const char *const text_kind[] = {"?", "replace", "select", "mark", "unmark", "cancel", "action"};
static const char *const surface_kind[] = {"?", "resize", "focus", "close", "occlusion", "insets", "suspend", "resume"};

int main(void)
{
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Window *window = SDL_CreateWindow("shrine input", 640, 400, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    si_host *host = si_sdl_create(SI_SDL_PUMP);
    si_surface surface = host && window ? si_sdl_attach(host, window) : 0;
    if (!surface) {
        fprintf(stderr, "setup: %s\n", SDL_GetError());
        return 1;
    }

    si_session session = 0, next_session = 1;
    int running = 1;
    while (running) {
        si_batch batch = si_poll(host);
        for (size_t i = 0; i < batch.count; ++i) {
            const si_event *e = &batch.events[i];
            printf("#%llu ", (unsigned long long)e->seq);
            switch (e->kind) {
            case SI_EV_POINTER: {
                const si_pointer_event *p = &e->as.pointer;
                printf("pointer %s %s id=%llu (%.1f, %.1f) buttons=%x mods=%x\n", pointer_kind[p->kind], pointer_phase[p->phase],
                       (unsigned long long)p->id, p->position.x, p->position.y, p->buttons, p->modifiers);
                if (p->phase == SI_DOWN && !session) {
                    si_text_state st;
                    memset(&st, 0, sizeof st);
                    st.id = session = next_session++;
                    st.epoch = 1;
                    st.text.ptr = "";
                    st.marked = si_no_range();
                    st.flags = SI_TEXT_MULTILINE;
                    st.keyboard = SI_KEYBOARD_DEFAULT;
                    printf("   text session %llu open -> %d\n", (unsigned long long)session, si_text_open(host, surface, &st));
                    si_cursor(host, surface, SI_CURSOR_TEXT);
                }
                break;
            }
            case SI_EV_KEY:
                printf("key phase=%u physical=%06x logical=%06x mods=%x%s\n", e->as.key.phase, e->as.key.physical, e->as.key.logical,
                       e->as.key.modifiers, (e->as.key.flags & SI_KEY_CONSUMED_BY_TEXT) ? " (text)" : "");
                break;
            case SI_EV_SCROLL:
                printf("scroll (%.2f, %.2f) lines\n", e->as.scroll.delta.x, e->as.scroll.delta.y);
                break;
            case SI_EV_GESTURE:
                printf("gesture phase=%u scale=%.3f\n", e->as.gesture.phase, e->as.gesture.scale);
                break;
            case SI_EV_TEXT: {
                const si_text_event *t = &e->as.text;
                printf("text %s rev %llu->%llu range [%llu,%llu) \"%.*s\" action=%u\n", text_kind[t->kind], (unsigned long long)t->before,
                       (unsigned long long)t->after, (unsigned long long)t->range.start, (unsigned long long)t->range.end,
                       (int)t->text.len, t->text.ptr, t->action);
                si_text_ack(host, surface, t->session, t->epoch, t->after);
                if (t->kind == SI_TEXT_ACTION && t->action == SI_ACT_ESCAPE) {
                    si_text_close(host, surface, session);
                    si_cursor(host, surface, SI_CURSOR_DEFAULT);
                    session = 0;
                }
                break;
            }
            case SI_EV_SURFACE:
                printf("surface %s value=%u %.0fx%.0f @%.2fx\n", surface_kind[e->as.surface.kind], e->as.surface.value, e->as.surface.width,
                       e->as.surface.height, e->as.surface.scale);
                if (e->as.surface.kind == SI_SURFACE_CLOSE) {
                    running = 0;
                }
                break;
            default:
                printf("event kind %u\n", e->kind);
                break;
            }
        }
        si_consume(host, batch.count);

        /* Whatever the host did not take (SDL_EVENT_QUIT, gamepads, ...) is still in SDL's queue. */
        SDL_Event rest;
        while (SDL_PollEvent(&rest)) {
            if (rest.type == SDL_EVENT_QUIT) {
                running = 0;
            }
        }
        fflush(stdout);
        SDL_Delay(8);
    }

    si_sdl_destroy(host);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
