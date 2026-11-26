#ifndef NOGFX_DEMO_H
#define NOGFX_DEMO_H

/* The seam between the demo and whatever owns the platform.
 *
 * demo.c is written against exactly three interfaces - nogfx/nogfx.h, shrine/input.h and
 * shrine/font.h - plus the C library. None of the three can open a window or create an input host, so
 * the platform file (main_sdl.c) does that and hands the results over through this struct.
 */
#include <shrine/input.h>

typedef struct {
    si_host *host;         /* input host with `surface` attached */
    si_surface surface;
    void *native_window;   /* what nogfx_device_desc.window expects: CAMetalLayer* on Apple platforms */
    const char *shader;    /* compiled text shader (text.metallib) */
    const char *font_text; /* font covering Latin and Arabic */
    const char *font_devanagari;
    /* Asked once per frame, after si_poll: has the platform been told to quit by something that is not
     * a surface event (Cmd+Q, a signal)? May be NULL. */
    int (*quit_requested)(void *user);
    void *user;
    unsigned max_frames;  /* stop after this many passes of the frame loop; 0 runs until closed */
    const char *snapshot; /* if set, write the final view to this PPM file on exit */
} demo_platform;

/* Runs the demo until the window is closed. Returns a process exit code. */
int demo_run(const demo_platform *platform);

#endif
