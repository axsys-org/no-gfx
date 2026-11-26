/* Three paragraphs - English, Arabic, Hindi - that can be panned and zoomed without limit.
 *
 * This file uses exactly three interfaces besides the C library:
 *   shrine/font.h   shaping, metrics, and encoding each glyph outline into a GPU blob
 *   nogfx/nogfx.h   one pipeline, one heap, one instanced draw per frame
 *   shrine/input.h  scroll, pinch, drag and keys
 *
 * Glyphs are never rasterized on the CPU. Each is encoded once, at font-unit scale, and the fragment
 * shader evaluates its curves per pixel, so zooming only changes a number in the instance data.
 */
#define _POSIX_C_SOURCE 200809L

#include "demo.h"

#include <nogfx/nogfx.h>
#include <shrine/font.h>
#include <shrine/input.h>

#include "shader_format.h" /* generated: DEMO_SHADER_FORMAT_ID, the encoding text.metallib was built for */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* ---- Data shared with text.metal --------------------------------------------------------------- */

typedef struct {
    float origin[2]; /* framebuffer pixels, y down */
    float scale;     /* pixels per font unit */
    uint32_t loc;    /* texel offset into the atlas */
    float bounds[4]; /* font units, y up */
    float color[4];
} gpu_glyph;

typedef struct {
    uint64_t glyphs; /* GPU address of gpu_glyph[] */
    uint64_t atlas;  /* GPU address of the RGBA16I texels */
    float viewport[2];
    float pad[2];
} gpu_root;

_Static_assert(sizeof(gpu_glyph) == 48, "gpu_glyph must match struct Glyph in text.metal");
_Static_assert(sizeof(gpu_root) == 32 && sizeof(gpu_root) % 16 == 0, "gpu_root must match struct Root in text.metal");

/* ---- Content ----------------------------------------------------------------------------------- */

enum { FONT_TEXT, FONT_DEVANAGARI, FONT_COUNT };
enum { STYLE_LABEL, STYLE_BODY, STYLE_HINT };

typedef struct {
    const char *text;
    int font, style;
    sf_tag script;
    const char *language;
    uint32_t direction;
    float gap_before; /* extra space above, in points */
} line_spec;

static const line_spec lines[] = {
    {"ENGLISH", FONT_TEXT, STYLE_LABEL, SF_TAG('L', 'a', 't', 'n'), "en", SF_LTR, 0},
    {"The quick brown fox jumps", FONT_TEXT, STYLE_BODY, SF_TAG('L', 'a', 't', 'n'), "en", SF_LTR, 0},
    {"over the lazy dog; fifty affable", FONT_TEXT, STYLE_BODY, SF_TAG('L', 'a', 't', 'n'), "en", SF_LTR, 0},
    {"wizards shuffle off efficiently.", FONT_TEXT, STYLE_BODY, SF_TAG('L', 'a', 't', 'n'), "en", SF_LTR, 0},

    {"ARABIC", FONT_TEXT, STYLE_LABEL, SF_TAG('L', 'a', 't', 'n'), "en", SF_LTR, 34},
    /* "Arabic script is written from right to left," / "and its letters join one another." */
    {"\xD8\xA7\xD9\x84\xD8\xAE\xD8\xB7 \xD8\xA7\xD9\x84\xD8\xB9\xD8\xB1\xD8\xA8\xD9\x8A \xD9\x8A\xD9\x8F\xD9\x83\xD8\xAA\xD8\xA8 "
     "\xD9\x85\xD9\x86 \xD8\xA7\xD9\x84\xD9\x8A\xD9\x85\xD9\x8A\xD9\x86 \xD8\xA5\xD9\x84\xD9\x89 "
     "\xD8\xA7\xD9\x84\xD9\x8A\xD8\xB3\xD8\xA7\xD8\xB1\xD8\x8C",
     FONT_TEXT, STYLE_BODY, SF_TAG('A', 'r', 'a', 'b'), "ar", SF_RTL, 0},
    {"\xD9\x88\xD8\xAA\xD8\xAA\xD8\xB5\xD9\x84 \xD8\xAD\xD8\xB1\xD9\x88\xD9\x81\xD9\x87 \xD8\xA8\xD8\xB9\xD8\xB6\xD9\x87\xD8\xA7 "
     "\xD8\xA8\xD8\xA8\xD8\xB9\xD8\xB6.",
     FONT_TEXT, STYLE_BODY, SF_TAG('A', 'r', 'a', 'b'), "ar", SF_RTL, 0},

    {"HINDI", FONT_TEXT, STYLE_LABEL, SF_TAG('L', 'a', 't', 'n'), "en", SF_LTR, 34},
    /* "Hindi is written in the Devanagari script," / "in which letters join to form conjuncts." */
    {"\xE0\xA4\xB9\xE0\xA4\xBF\xE0\xA4\xA8\xE0\xA5\x8D\xE0\xA4\xA6\xE0\xA5\x80 "
     "\xE0\xA4\xA6\xE0\xA5\x87\xE0\xA4\xB5\xE0\xA4\xA8\xE0\xA4\xBE\xE0\xA4\x97\xE0\xA4\xB0\xE0\xA5\x80 "
     "\xE0\xA4\xB2\xE0\xA4\xBF\xE0\xA4\xAA\xE0\xA4\xBF \xE0\xA4\xAE\xE0\xA5\x87\xE0\xA4\x82",
     FONT_DEVANAGARI, STYLE_BODY, SF_TAG('D', 'e', 'v', 'a'), "hi", SF_LTR, 0},
    {"\xE0\xA4\xB2\xE0\xA4\xBF\xE0\xA4\x96\xE0\xA5\x80 \xE0\xA4\x9C\xE0\xA4\xBE\xE0\xA4\xA4\xE0\xA5\x80 \xE0\xA4\xB9\xE0\xA5\x88, "
     "\xE0\xA4\x9C\xE0\xA4\xBF\xE0\xA4\xB8\xE0\xA4\xAE\xE0\xA5\x87\xE0\xA4\x82",
     FONT_DEVANAGARI, STYLE_BODY, SF_TAG('D', 'e', 'v', 'a'), "hi", SF_LTR, 0},
    {"\xE0\xA4\xB8\xE0\xA4\x82\xE0\xA4\xAF\xE0\xA5\x81\xE0\xA4\x95\xE0\xA5\x8D\xE0\xA4\xA4\xE0\xA4\xBE\xE0\xA4\x95\xE0\xA5\x8D\xE0\xA4\xB7\xE0\xA4\xB0 "
     "\xE0\xA4\xAC\xE0\xA4\xA8\xE0\xA4\xA4\xE0\xA5\x87 \xE0\xA4\xB9\xE0\xA5\x88\xE0\xA4\x82\xE0\xA5\xA4",
     FONT_DEVANAGARI, STYLE_BODY, SF_TAG('D', 'e', 'v', 'a'), "hi", SF_LTR, 0},

    {"scroll: pan    pinch, or Cmd/Ctrl + scroll: zoom    drag: pan    + / - / 0: zoom    Esc: quit", FONT_TEXT, STYLE_HINT,
     SF_TAG('L', 'a', 't', 'n'), "en", SF_LTR, 40},
};
#define LINE_COUNT (sizeof lines / sizeof lines[0])

static const struct {
    float size, leading; /* points */
    float color[4];
} styles[] = {
    [STYLE_LABEL] = {11.0f, 22.0f, {0.72f, 0.20f, 0.16f, 1.0f}},
    [STYLE_BODY] = {30.0f, 44.0f, {0.09f, 0.09f, 0.11f, 1.0f}},
    [STYLE_HINT] = {10.0f, 16.0f, {0.46f, 0.46f, 0.50f, 1.0f}},
};
static const float background[4] = {0.975f, 0.970f, 0.955f, 1.0f};

/* ---- State ------------------------------------------------------------------------------------- */

typedef struct {
    sf_gid gid;
    uint32_t loc;
    int empty;
    float bounds[4];
} atlas_entry;

typedef struct {
    sf_face *face;
    sf_font *font;
    uint32_t upem;
    atlas_entry *entries;
    size_t entry_count, entry_cap;
} demo_font;

/* A glyph placed in the document: points, y down, origin at the text block's top-left. */
typedef struct {
    double x, y;
    float units; /* points per font unit */
    uint32_t loc;
    float bounds[4];
    const float *color;
} placed_glyph;

typedef struct {
    sf_context *fonts;
    demo_font font[FONT_COUNT];
    uint8_t *atlas;
    size_t atlas_len, atlas_cap;
    placed_glyph *glyphs;
    size_t glyph_count, glyph_cap;
    double block_w, block_h;

    /* View: the document point at the centre of the window, and points-on-screen per document point. */
    double center_x, center_y, zoom;
    double width, height, dpi; /* surface size in points, pixels per point */
    int fitted, running, occluded, dragging;
    /* Input does not move the view directly. It adds to these, and each frame applies a time-based
     * share of what is pending. How large a share depends on `smoothing`:
     *  - Continuous input (a trackpad scroll and the system's momentum after it, a pinch, a drag) is
     *    followed as closely as its event rate allows. When events arrive once per frame the share is
     *    everything, so the motion on screen is exactly the system's, inertia curve included. When
     *    they arrive more slowly than frames, just enough easing is added to fill the gaps.
     *  - Stepped input (keys, a notched wheel) is eased over SMOOTHING_SECONDS so a step glides. */
    double pending_x, pending_y; /* content displacement still to apply, surface points */
    double pending_zoom;         /* natural log of the zoom factor still to apply */
    double flow_x, flow_y, flow_zoom; /* second easing stage: released from pending, not yet applied */
    si_point pending_anchor;     /* surface point that zoom keeps fixed */
    double smoothing;            /* current time constant of each easing stage; 0 applies at once */
    double event_interval, frame_interval; /* running averages, seconds */
    uint64_t last_motion_ns;     /* time of the last continuous input event */
    si_pointer drag_pointer;
    si_point drag_last, cursor;
    int cursor_known;
} demo;

#define ZOOM_MIN 0.002
#define ZOOM_MAX 200000.0
#define SMOOTHING_SECONDS 0.022 /* time constant of each of the two easing stages, at its longest */

static void on_gpu_error(const char *message, bool fatal)
{
    fprintf(stderr, "nogfx %s: %s\n", fatal ? "fatal" : "error", message);
}

static int fail(const char *what, int code)
{
    fprintf(stderr, "demo: %s (status %d)\n", what, code);
    return 0;
}

static void *read_file(const char *path, size_t *len)
{
    FILE *f = path ? fopen(path, "rb") : NULL;
    if (!f) {
        fprintf(stderr, "demo: cannot open %s\n", path ? path : "(no path given)");
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    void *data = n > 0 ? malloc((size_t)n) : NULL;
    if (data && fread(data, 1, (size_t)n, f) != (size_t)n) {
        free(data);
        data = NULL;
    }
    fclose(f);
    *len = data ? (size_t)n : 0;
    return data;
}

static int reserve(void **data, size_t *cap, size_t need, size_t elem)
{
    if (need <= *cap) {
        return 1;
    }
    size_t next = *cap ? *cap * 2 : 64;
    while (next < need) {
        next *= 2;
    }
    void *p = realloc(*data, next * elem);
    if (!p) {
        return 0;
    }
    *data = p;
    *cap = next;
    return 1;
}

/* ---- Fonts, atlas and layout ------------------------------------------------------------------- */

static int open_font(demo *d, int index, const char *path)
{
    size_t len = 0;
    uint8_t *bytes = read_file(path, &len);
    if (!bytes) {
        return 0;
    }
    demo_font *f = &d->font[index];
    sf_bytes span = {bytes, len};
    sf_status st = sf_open_face(d->fonts, span, 0, &f->face);
    free(bytes); /* the face keeps its own copy */
    if (st != SF_OK) {
        return fail("sf_open_face", st);
    }
    sf_result *owner = NULL;
    const sf_face_info *info = NULL;
    if ((st = sf_get_face_info(f->face, &owner, &info)) != SF_OK) {
        return fail("sf_get_face_info", st);
    }
    f->upem = info->upem;
    sf_release(owner);
    /* Default configuration: scale = units per em. Glyphs are encoded in font units and sized on the
     * GPU, which is what keeps them inside the encoder's coordinate range at any zoom. */
    if ((st = sf_open_font(f->face, NULL, &f->font)) != SF_OK) {
        return fail("sf_open_font", st);
    }
    return 1;
}

/* Returns the atlas entry for a glyph, encoding it on first use. */
static const atlas_entry *atlas_glyph(demo *d, demo_font *f, sf_gid gid)
{
    for (size_t i = 0; i < f->entry_count; ++i) {
        if (f->entries[i].gid == gid) {
            return &f->entries[i];
        }
    }
    sf_encode_options options = {SF_COVERAGE, 0};
    sf_result *owner = NULL;
    const sf_encoded_run *run = NULL;
    sf_status st = sf_encode_glyphs(f->font, &options, &gid, 1, &owner, &run);
    if (st != SF_OK) {
        fail("sf_encode_glyphs", st);
        return NULL;
    }
    /* The blob only means something to the shader built for this exact format. */
    const sf_encoding_info *enc = &run->encoding;
    int ok = enc->format_id.len == strlen(DEMO_SHADER_FORMAT_ID) && memcmp(enc->format_id.data, DEMO_SHADER_FORMAT_ID, enc->format_id.len) == 0 &&
             enc->texel_format == SF_RGBA16I && enc->bytes_per_texel == 8;
    if (!ok) {
        fprintf(stderr, "demo: encoder format '%.*s' does not match the shader's '%s'; rebuild the demo\n", (int)enc->format_id.len,
                (const char *)enc->format_id.data, DEMO_SHADER_FORMAT_ID);
    }
    void *entries = f->entries, *atlas = d->atlas;
    const sf_encoded *e = &run->items[0];
    ok = ok && reserve(&entries, &f->entry_cap, f->entry_count + 1, sizeof *f->entries) &&
         reserve(&atlas, &d->atlas_cap, d->atlas_len + e->data.len, 1);
    f->entries = entries;
    d->atlas = atlas;
    atlas_entry *entry = NULL;
    if (ok) {
        entry = &f->entries[f->entry_count++];
        entry->gid = gid;
        entry->empty = e->empty != 0;
        entry->loc = (uint32_t)(d->atlas_len / 8);
        entry->bounds[0] = e->bounds.xmin;
        entry->bounds[1] = e->bounds.ymin;
        entry->bounds[2] = e->bounds.xmax;
        entry->bounds[3] = e->bounds.ymax;
        if (e->data.len) {
            memcpy(d->atlas + d->atlas_len, e->data.data, e->data.len);
            d->atlas_len += e->data.len;
        }
    }
    sf_release(owner);
    return entry;
}

/* Shapes one line and places its glyphs with the pen starting at (0, baseline). Returns its width in
 * points, or a negative number on failure. */
static double place_line(demo *d, const line_spec *spec, double baseline)
{
    demo_font *f = &d->font[spec->font];
    sf_shape_request rq;
    memset(&rq, 0, sizeof rq);
    rq.text.data = (const uint8_t *)spec->text;
    rq.text.len = strlen(spec->text);
    rq.range.end = (uint32_t)rq.text.len;
    rq.direction = spec->direction;
    rq.script = spec->script;
    rq.language.data = (const uint8_t *)spec->language;
    rq.language.len = strlen(spec->language);
    rq.flags = SF_SHAPE_BOT | SF_SHAPE_EOT; /* every line here is a whole paragraph */

    sf_result *owner = NULL;
    const sf_run *run = NULL;
    sf_status st = sf_shape(f->font, &rq, &owner, &run);
    if (st != SF_OK) {
        fail("sf_shape", st);
        return -1.0;
    }
    const double units = (double)styles[spec->style].size / (double)f->upem;
    /* The run is in visual order for both directions, so the pen always moves left to right. */
    double pen_x = 0.0, pen_y = 0.0;
    int ok = 1;
    for (size_t i = 0; ok && i < run->count; ++i) {
        const sf_glyph *g = &run->glyphs[i];
        const atlas_entry *entry = atlas_glyph(d, f, g->id);
        void *glyphs = d->glyphs;
        ok = entry && reserve(&glyphs, &d->glyph_cap, d->glyph_count + 1, sizeof *d->glyphs);
        d->glyphs = glyphs;
        if (ok && !entry->empty) {
            placed_glyph *p = &d->glyphs[d->glyph_count++];
            p->x = (pen_x + g->offset.x) * units;
            p->y = baseline - (pen_y + g->offset.y) * units; /* font y is up, the document's is down */
            p->units = (float)units;
            p->loc = entry->loc;
            memcpy(p->bounds, entry->bounds, sizeof p->bounds);
            p->color = styles[spec->style].color;
        }
        pen_x += g->advance.x;
        pen_y += g->advance.y;
    }
    sf_release(owner);
    return ok ? pen_x * units : -1.0;
}

static int build_document(demo *d)
{
    size_t first[LINE_COUNT + 1];
    double widths[LINE_COUNT];
    double y = 0.0;
    for (size_t i = 0; i < LINE_COUNT; ++i) {
        y += lines[i].gap_before + styles[lines[i].style].leading;
        first[i] = d->glyph_count;
        widths[i] = place_line(d, &lines[i], y);
        if (widths[i] < 0.0) {
            return 0;
        }
        if (lines[i].style != STYLE_HINT && widths[i] > d->block_w) {
            d->block_w = widths[i];
        }
    }
    first[LINE_COUNT] = d->glyph_count;
    d->block_h = y + 12.0;
    /* Right-to-left lines hang from the right edge of the block. */
    for (size_t i = 0; i < LINE_COUNT; ++i) {
        if (lines[i].direction == SF_RTL) {
            for (size_t g = first[i]; g < first[i + 1]; ++g) {
                d->glyphs[g].x += d->block_w - widths[i];
            }
        }
    }
    return 1;
}

/* ---- View and input ---------------------------------------------------------------------------- */

static void fit_view(demo *d)
{
    const double margin = 48.0;
    double zx = (d->width - 2.0 * margin) / d->block_w, zy = (d->height - 2.0 * margin) / d->block_h;
    double z = zx < zy ? zx : zy;
    d->zoom = z < 0.05 ? 0.05 : z > 2.0 ? 2.0 : z;
    d->center_x = d->block_w * 0.5;
    d->center_y = d->block_h * 0.5;
    d->pending_x = d->pending_y = d->pending_zoom = 0.0;
    d->flow_x = d->flow_y = d->flow_zoom = 0.0;
}

/* Zooms by `factor` now, keeping the document point under `at` (surface points) where it is. */
static void apply_zoom(demo *d, double factor, si_point at)
{
    double zoom = d->zoom * factor;
    zoom = zoom < ZOOM_MIN ? ZOOM_MIN : zoom > ZOOM_MAX ? ZOOM_MAX : zoom;
    double dx = at.x - d->width * 0.5, dy = at.y - d->height * 0.5;
    d->center_x += dx / d->zoom - dx / zoom;
    d->center_y += dy / d->zoom - dy / zoom;
    d->zoom = zoom;
}

static void apply_pan(demo *d, double dx, double dy) /* content displacement in surface points */
{
    d->center_x -= dx / d->zoom;
    d->center_y -= dy / d->zoom;
}

/* What input handlers call: queue the change, to be eased in by advance_view(). */
static void zoom_about(demo *d, double factor, si_point at)
{
    if (factor > 0.0 && isfinite(factor)) {
        d->pending_zoom += log(factor);
        d->pending_anchor = at;
    }
}

static void pan(demo *d, double dx, double dy)
{
    d->pending_x += dx;
    d->pending_y += dy;
}

/* Moves the view by the share of the queued motion that `seconds` of time accounts for. Two
 * exponential stages in series: one alone still lets input that arrives every other frame show through
 * as a ripple in speed. Time-based, so the path is the same at any frame rate. A negative time finishes
 * everything at once. */
static void advance_view(demo *d, double seconds)
{
    double share = seconds < 0.0 || d->smoothing <= 0.0 ? 1.0 : 1.0 - exp(-seconds / d->smoothing);
    if (fabs(d->pending_x) + fabs(d->flow_x) < 0.01 && fabs(d->pending_y) + fabs(d->flow_y) < 0.01 &&
        fabs(d->pending_zoom) + fabs(d->flow_zoom) < 1e-5) {
        share = 1.0; /* close enough: land exactly */
    }
    double *pending[3] = {&d->pending_x, &d->pending_y, &d->pending_zoom};
    double *flow[3] = {&d->flow_x, &d->flow_y, &d->flow_zoom};
    double out[3];
    for (int i = 0; i < 3; ++i) {
        const double released = *pending[i] * share;
        *pending[i] -= released;
        *flow[i] += released;
        out[i] = *flow[i] * share;
        *flow[i] -= out[i];
    }
    if (out[2] != 0.0) {
        apply_zoom(d, exp(out[2]), d->pending_anchor);
    }
    apply_pan(d, out[0], out[1]);
}

/* Stepped input: ease it. */
static void ease_input(demo *d)
{
    d->smoothing = SMOOTHING_SECONDS;
}

/* Continuous input: follow it. The easing shrinks to nothing as the event rate reaches the frame rate,
 * and grows (up to the stepped-input value) as events become sparser than frames. */
static void follow_input(demo *d, uint64_t time_ns)
{
    if (d->last_motion_ns && time_ns > d->last_motion_ns && time_ns - d->last_motion_ns < 100000000u) {
        const double dt = (double)(time_ns - d->last_motion_ns) * 1e-9;
        d->event_interval = d->event_interval > 0.0 ? d->event_interval + (dt - d->event_interval) * 0.2 : dt;
    }
    d->last_motion_ns = time_ns;
    const double gap = d->event_interval - d->frame_interval; /* how much sparser than frames */
    const double tau = gap * 2.6; /* 2.6: events every other frame get the full stepped-input easing at 120 Hz */
    d->smoothing = tau < 0.002 ? 0.0 : tau > SMOOTHING_SECONDS ? SMOOTHING_SECONDS : tau;
}

static si_point zoom_anchor(const demo *d)
{
    si_point middle = {(float)(d->width * 0.5), (float)(d->height * 0.5)};
    return d->cursor_known ? d->cursor : middle;
}

static void handle_key(demo *d, const si_key_event *k)
{
    if (k->phase == SI_KEY_UP) {
        return;
    }
    const uint32_t usage = k->logical >= SI_KEY_SPECIAL_BASE ? k->logical - SI_KEY_SPECIAL_BASE : 0;
    ease_input(d);
    const double step = 80.0;
    switch (k->logical) {
    case '=':
    case '+': zoom_about(d, 1.25, zoom_anchor(d)); return;
    case '-': zoom_about(d, 1.0 / 1.25, zoom_anchor(d)); return;
    case '0': fit_view(d); return;
    default: break;
    }
    switch (usage) { /* USB HID keyboard page */
    case 0x00070029: d->running = 0; break;                       /* Escape */
    case 0x0007004F: pan(d, -step, 0); break;                     /* Right: look further right */
    case 0x00070050: pan(d, step, 0); break;                      /* Left */
    case 0x00070051: pan(d, 0, -step); break;                     /* Down */
    case 0x00070052: pan(d, 0, step); break;                      /* Up */
    case 0x00070057: zoom_about(d, 1.25, zoom_anchor(d)); break;  /* Keypad + */
    case 0x00070056: zoom_about(d, 1.0 / 1.25, zoom_anchor(d)); break;
    default: break;
    }
}

static void handle_event(demo *d, const demo_platform *p, const si_event *e)
{
    switch (e->kind) {
    case SI_EV_SURFACE: {
        const si_surface_event *s = &e->as.surface;
        if (s->width > 0.0f && s->height > 0.0f) {
            d->width = s->width;
            d->height = s->height;
            d->dpi = s->scale > 0.0f ? s->scale : 1.0;
            if (!d->fitted) {
                fit_view(d);
                d->fitted = 1;
            }
        }
        if (s->kind == SI_SURFACE_CLOSE) {
            d->running = 0;
        } else if (s->kind == SI_SURFACE_OCCLUSION) {
            d->occluded = s->value != 0;
        }
        break;
    }
    case SI_EV_POINTER: {
        const si_pointer_event *pe = &e->as.pointer;
        if (pe->kind == SI_MOUSE) {
            d->cursor = pe->position;
            d->cursor_known = pe->phase != SI_LEAVE;
        }
        if (pe->phase == SI_DOWN && pe->changed_button == SI_PRIMARY && !d->dragging) {
            d->dragging = 1;
            d->drag_pointer = pe->id;
            d->drag_last = pe->position;
            si_capture(p->host, p->surface, pe->id, 1); /* keep the drag when it leaves the window */
            si_cursor(p->host, p->surface, SI_CURSOR_MOVE);
        } else if (d->dragging && pe->id == d->drag_pointer) {
            if (pe->phase == SI_MOVE) {
                follow_input(d, e->time_ns);
                pan(d, pe->position.x - d->drag_last.x, pe->position.y - d->drag_last.y);
                d->drag_last = pe->position;
            } else if ((pe->phase == SI_UP && pe->changed_button == SI_PRIMARY) || pe->phase == SI_CANCEL || pe->phase == SI_LEAVE) {
                d->dragging = 0;
                si_capture(p->host, p->surface, pe->id, 0);
                si_cursor(p->host, p->surface, SI_CURSOR_DEFAULT);
            }
        }
        break;
    }
    case SI_EV_SCROLL: {
        const si_scroll_event *s = &e->as.scroll;
        if (s->phase == SI_END || s->phase == SI_ABORT) {
            break; /* nothing to undo: every delta so far was real movement */
        }
        /* A phased scroll is a finger on a trackpad, or (momentum != 0) the system coasting after
         * the fingers lifted. Both are continuous: follow them and the inertia is the platform's own.
         * An unphased one is a wheel notch. */
        if (s->phase == SI_DISCRETE) {
            ease_input(d);
        } else {
            follow_input(d, e->time_ns);
        }
        /* Deltas are content displacement. Convert the unit to points. */
        double unit = s->unit == SI_POINTS ? 1.0 : s->unit == SI_PAGES ? d->height * 0.9 : 40.0;
        if (s->modifiers & (SI_META | SI_CTRL)) {
            zoom_about(d, exp(s->delta.y * unit * 0.008), s->position);
        } else {
            pan(d, s->delta.x * unit, s->delta.y * unit);
        }
        break;
    }
    case SI_EV_GESTURE: {
        const si_gesture_event *g = &e->as.gesture;
        if (g->kind == SI_TRANSFORM && (g->phase == SI_UPDATE || g->phase == SI_DISCRETE)) {
            follow_input(d, e->time_ns);
            zoom_about(d, g->scale, g->center);
            pan(d, g->translate.x, g->translate.y);
        }
        break;
    }
    case SI_EV_KEY: handle_key(d, &e->as.key); break;
    default: break;
    }
}

/* ---- Rendering --------------------------------------------------------------------------------- */

/* Writes this frame's instances. The view transform is applied here, in double precision, so the GPU
 * only ever sees pixel-space numbers near the screen; that is what keeps deep zooms from jittering. */
static uint32_t write_instances(const demo *d, gpu_glyph *out, double fb_w, double fb_h)
{
    const double px_per_point = fb_w / d->width; /* the framebuffer's actual density */
    const double scale = d->zoom * px_per_point;
    uint32_t n = 0;
    for (size_t i = 0; i < d->glyph_count; ++i) {
        const placed_glyph *g = &d->glyphs[i];
        const double x = (g->x - d->center_x) * scale + fb_w * 0.5;
        const double y = (g->y - d->center_y) * scale + fb_h * 0.5;
        const double s = (double)g->units * scale; /* pixels per font unit */
        /* Skip what cannot be seen (with a pixel of slack for the antialiasing fringe). */
        if (x + g->bounds[2] * s < -1.0 || x + g->bounds[0] * s > fb_w + 1.0 || y - g->bounds[1] * s < -1.0 ||
            y - g->bounds[3] * s > fb_h + 1.0) {
            continue;
        }
        gpu_glyph *o = &out[n++];
        o->origin[0] = (float)x;
        o->origin[1] = (float)y;
        o->scale = (float)s;
        o->loc = g->loc;
        memcpy(o->bounds, g->bounds, sizeof o->bounds);
        memcpy(o->color, g->color, sizeof o->color);
    }
    return n;
}

static void nap(long milliseconds)
{
    struct timespec t = {0, milliseconds * 1000000L};
    nanosleep(&t, NULL);
}

/* Records one frame of text into `commands`, targeting `view`. The frame's root and instances are
 * written into the heap at `frame_offset`. */
static void record_text_pass(const demo *d, nogfx_command_buffer *commands, nogfx_render_view *view, uint32_t fb_w, uint32_t fb_h,
                             const nogfx_gpu_heap *heap, size_t frame_offset, const nogfx_pso *pso)
{
    gpu_root *root = (gpu_root *)(void *)(heap->range.cpu + frame_offset);
    gpu_glyph *instances = (gpu_glyph *)(void *)(heap->range.cpu + frame_offset + sizeof(gpu_root));
    const uint32_t count = write_instances(d, instances, fb_w, fb_h);
    root->glyphs = (uint64_t)(uintptr_t)(heap->range.gpu + frame_offset + sizeof(gpu_root));
    root->atlas = (uint64_t)(uintptr_t)heap->range.gpu;
    root->viewport[0] = (float)fb_w;
    root->viewport[1] = (float)fb_h;
    root->pad[0] = root->pad[1] = 0.0f;

    nogfx_color_attachment color = nogfx_default_color_attachment();
    color.render_view = view;
    color.load = NOGFX_LOAD_OP_CLEAR;
    color.clear.x = background[0];
    color.clear.y = background[1];
    color.clear.z = background[2];
    color.clear.w = background[3];
    nogfx_rendering_desc pass = nogfx_default_rendering_desc();
    pass.colors = &color;
    pass.color_count = 1;
    nogfx_begin_render_pass(commands, &pass, NOGFX_RENDERING_FLAGS_NONE);
    if (count) {
        nogfx_bind_pso(commands, pso);
        nogfx_draw(commands, heap->range.gpu + frame_offset, 6, count, 0, 0); /* one quad per glyph */
    }
    nogfx_end_render_pass(commands);
}

/* Renders the current view into an offscreen texture, reads it back and writes a binary PPM. This is
 * the same pipeline and data as the window, minus the swapchain, so it can be checked unattended. */
static int write_snapshot(const demo *d, const char *path, nogfx_device *device, const nogfx_pso *pso, nogfx_command_pool *pool,
                          nogfx_timeline_semaphore *timeline, uint64_t *submitted, const nogfx_gpu_heap *heap, size_t frame_offset,
                          uint32_t fb_w, uint32_t fb_h)
{
    nogfx_texture_desc desc = nogfx_default_texture_desc();
    desc.type = NOGFX_TEXTURE_TYPE_2D;
    desc.extent.x = fb_w;
    desc.extent.y = fb_h;
    desc.format = NOGFX_FORMAT_BGRA8_UNORM; /* same format as the window, so the same pipeline applies */
    desc.usage = NOGFX_TEXTURE_USAGE_COLOR_ATTACHMENT | NOGFX_TEXTURE_USAGE_TRANSFER_SOURCE;
    const uint64_t bytes = (uint64_t)fb_w * fb_h * 4;

    int ok = 0;
    nogfx_size_align need = nogfx_get_texture_size_align(device, &desc);
    nogfx_texture_heap texture_heap = nogfx_create_texture_heap(device, need.size);
    nogfx_texture *texture = texture_heap.owner ? nogfx_create_texture(device, &desc, &texture_heap, 0) : NULL;
    nogfx_render_view *view = texture ? nogfx_create_render_view(texture, NULL) : NULL;
    nogfx_gpu_heap readback = nogfx_create_gpu_heap(device, (bytes + 15u) & ~(uint64_t)15u, NOGFX_MEMORY_TYPE_READBACK);
    FILE *f = NULL;
    if (!view || !readback.range.cpu) {
        fail("snapshot resources", 0);
        goto out;
    }

    nogfx_wait_idle(device);
    nogfx_reset_command_pool(pool);
    nogfx_command_buffer *commands = nogfx_begin_commands(pool);
    nogfx_initialize_texture(commands, texture);
    record_text_pass(d, commands, view, fb_w, fb_h, heap, frame_offset, pso);
    nogfx_barrier(commands, NOGFX_STAGE_COLOR_OUTPUT, NOGFX_ACCESS_COLOR_WRITE, NOGFX_STAGE_TRANSFER, NOGFX_ACCESS_TRANSFER_READ);
    nogfx_gpu_range destination = {readback.range.gpu, bytes};
    nogfx_copy_texture_to_memory(commands, texture, destination, NULL);
    nogfx_barrier(commands, NOGFX_STAGE_TRANSFER, NOGFX_ACCESS_TRANSFER_WRITE, NOGFX_STAGE_HOST, NOGFX_ACCESS_HOST_READ);
    nogfx_end_commands(commands);
    nogfx_submit_desc submit = nogfx_default_submit_desc();
    submit.commands = &commands;
    submit.command_count = 1;
    submit.completion.semaphore = timeline;
    submit.completion.value = ++*submitted;
    nogfx_submit(device, &submit, 0);
    nogfx_wait_timeline(submit.completion);

    if (!(f = fopen(path, "wb"))) {
        fprintf(stderr, "demo: cannot write %s\n", path);
        goto out;
    }
    fprintf(f, "P6\n%u %u\n255\n", fb_w, fb_h);
    for (uint64_t i = 0; i < bytes; i += 4) { /* BGRA -> RGB */
        const uint8_t *px = readback.range.cpu + i;
        const uint8_t rgb[3] = {px[2], px[1], px[0]};
        fwrite(rgb, 1, 3, f);
    }
    ok = fclose(f) == 0;
    f = NULL;
    printf("snapshot: %s (%ux%u)\n", path, fb_w, fb_h);

out:
    if (f) {
        fclose(f);
    }
    if (readback.owner) {
        nogfx_destroy_gpu_heap(&readback);
    }
    if (view) {
        nogfx_destroy_render_view(view);
    }
    if (texture) {
        nogfx_destroy_texture(texture);
    }
    if (texture_heap.owner) {
        nogfx_destroy_texture_heap(&texture_heap);
    }
    return ok;
}

int demo_run(const demo_platform *p)
{
    demo d;
    memset(&d, 0, sizeof d);
    d.running = 1;
    d.zoom = 1.0;
    d.width = 800.0;
    d.height = 600.0;
    d.dpi = 1.0;
    d.smoothing = SMOOTHING_SECONDS;
    d.frame_interval = 1.0 / 120.0;

    int exit_code = 1;
    void *shader = NULL;
    size_t shader_len = 0;
    nogfx_device *device = NULL;
    nogfx_pso *pso = NULL;
    nogfx_timeline_semaphore *timeline = NULL;
    nogfx_command_pool *pools[2] = {NULL, NULL};
    nogfx_gpu_heap heap;
    memset(&heap, 0, sizeof heap);

    /* Text: shape, encode, lay out. No GPU involved yet. */
    sf_status st = sf_create(&d.fonts);
    if (st != SF_OK) {
        fail("sf_create", st);
        goto done;
    }
    if (!open_font(&d, FONT_TEXT, p->font_text) || !open_font(&d, FONT_DEVANAGARI, p->font_devanagari) || !build_document(&d)) {
        goto done;
    }
    if (!(shader = read_file(p->shader, &shader_len))) {
        goto done;
    }

    /* GPU: a device on the window, one alpha-blended pipeline, one heap. */
    nogfx_set_error_callback(on_gpu_error);
    nogfx_device_desc device_desc = nogfx_default_device_desc();
    device_desc.window = p->native_window;
    device_desc.swapchain_format = NOGFX_FORMAT_BGRA8_UNORM;
    device_desc.timestamp_query_count = 0;
    nogfx_device_init init = nogfx_create_device(&device_desc);
    if (init.error != NOGFX_ERROR_NONE || !init.device) {
        fail("nogfx_create_device", init.error);
        goto done;
    }
    device = init.device;

    nogfx_color_target_desc target = nogfx_default_color_target_desc();
    target.format = NOGFX_FORMAT_BGRA8_UNORM;
    target.blend.enabled = true;
    target.blend.color.source = NOGFX_BLEND_FACTOR_SOURCE_ALPHA;
    target.blend.color.destination = NOGFX_BLEND_FACTOR_ONE_MINUS_SOURCE_ALPHA;
    target.blend.alpha.source = NOGFX_BLEND_FACTOR_ONE;
    target.blend.alpha.destination = NOGFX_BLEND_FACTOR_ONE_MINUS_SOURCE_ALPHA;
    nogfx_graphics_pso_desc pso_desc = nogfx_default_graphics_pso_desc();
    pso_desc.vertex.code = shader;
    pso_desc.vertex.code_size = shader_len;
    pso_desc.vertex.entry_point = "text_vertex";
    pso_desc.fragment.code = shader;
    pso_desc.fragment.code_size = shader_len;
    pso_desc.fragment.entry_point = "text_fragment";
    pso_desc.color_targets = &target;
    pso_desc.color_target_count = 1;
    if (!(pso = nogfx_create_graphics_pso(device, &pso_desc))) {
        fail("nogfx_create_graphics_pso", 0);
        goto done;
    }

    /* Heap layout: [atlas][frame 0: root, instances][frame 1: root, instances]. Two frame regions
     * because the GPU may still be reading the previous frame's while this one is written. */
    const size_t atlas_bytes = (d.atlas_len + 15u) & ~(size_t)15u;
    const size_t frame_bytes = sizeof(gpu_root) + ((d.glyph_count * sizeof(gpu_glyph) + 15u) & ~(size_t)15u);
    heap = nogfx_create_gpu_heap(device, atlas_bytes + 2 * frame_bytes + 16, NOGFX_MEMORY_TYPE_CPU_VISIBLE);
    timeline = nogfx_create_timeline_semaphore(device, 0);
    pools[0] = nogfx_create_command_pool(device, 0);
    pools[1] = nogfx_create_command_pool(device, 0);
    if (!heap.range.cpu || !timeline || !pools[0] || !pools[1]) {
        fail("GPU resource creation", 0);
        goto done;
    }
    memcpy(heap.range.cpu, d.atlas, d.atlas_len);
    printf("%s: %zu glyphs placed, %zu KiB of glyph data, shader format %s\n", nogfx_get_device_caps(device)->device_name, d.glyph_count,
           d.atlas_len / 1024, DEMO_SHADER_FORMAT_ID);

    uint64_t submitted = 0;
    unsigned passes = 0;
    uint32_t fb_w = 0, fb_h = 0; /* size of the last frame presented */
    struct timespec last_frame;
    clock_gettime(CLOCK_MONOTONIC, &last_frame);
    while (d.running) {
        /* Get this frame's drawable first. That call waits for the display, so input is read after
         * the wait, as late as possible, and at the same point in every frame. */
        nogfx_command_buffer *commands = NULL;
        nogfx_swapchain_frame frame;
        memset(&frame, 0, sizeof frame);
        const unsigned slot = (unsigned)(submitted % 2);
        if (d.occluded) {
            nap(50);
        } else {
            /* Reuse a frame region only once the submission that last read it has completed. */
            if (submitted >= 2) {
                nogfx_timeline_point previous = {timeline, submitted - 1};
                nogfx_wait_timeline(previous);
            }
            nogfx_reset_command_pool(pools[slot]);
            commands = nogfx_begin_commands(pools[slot]);
            frame = nogfx_acquire(commands);
            if (!frame.render_view) { /* zero-sized drawable; the next pool reset discards the buffer */
                nap(16);
            }
        }

        si_batch batch = si_poll(p->host);
        for (size_t i = 0; i < batch.count; ++i) {
            if (batch.events[i].surface == p->surface) {
                handle_event(&d, p, &batch.events[i]);
            }
        }
        si_consume(p->host, batch.count);
        if (p->quit_requested && p->quit_requested(p->user)) {
            d.running = 0;
        }

        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        double seconds = (double)(now.tv_sec - last_frame.tv_sec) + (double)(now.tv_nsec - last_frame.tv_nsec) * 1e-9;
        last_frame = now;
        if (seconds > 0.002 && seconds < 0.05) {
            d.frame_interval = d.frame_interval > 0.0 ? d.frame_interval + (seconds - d.frame_interval) * 0.1 : seconds;
        }
        advance_view(&d, seconds > 0.1 ? 0.1 : seconds);
        if (seconds < 0.003) {
            nap(4); /* the display is not pacing us (window hidden or screen off): do not spin */
        }

        /* The frame limit counts every pass, drawn or not, so a hidden window still terminates. */
        const int last = p->max_frames && ++passes >= p->max_frames;
        if (!frame.render_view) {
            if (last) {
                break;
            }
            continue;
        }
        /* An acquired drawable must be presented, even if this turns out to be the last frame. */
        record_text_pass(&d, commands, frame.render_view, frame.extent.x, frame.extent.y, &heap, atlas_bytes + slot * frame_bytes, pso);
        fb_w = frame.extent.x;
        fb_h = frame.extent.y;
        nogfx_end_commands(commands);

        nogfx_submit_desc submit = nogfx_default_submit_desc();
        submit.commands = &commands;
        submit.command_count = 1;
        submit.completion.semaphore = timeline;
        submit.completion.value = ++submitted;
        nogfx_submit_and_present(device, &submit);

        if (last) {
            break;
        }
    }
    advance_view(&d, -1.0); /* finish any motion still in flight, so the reported view is the final one */
    exit_code = 0;
    printf("view: center=(%.3f, %.3f) zoom=%.5f\n", d.center_x, d.center_y, d.zoom);
    if (p->snapshot) {
        if (!fb_w || !fb_h) {
            fb_w = (uint32_t)(d.width * d.dpi);
            fb_h = (uint32_t)(d.height * d.dpi);
        }
        if (!write_snapshot(&d, p->snapshot, device, pso, pools[0], timeline, &submitted, &heap, atlas_bytes, fb_w, fb_h)) {
            exit_code = 1;
        }
    }

done:
    if (device) {
        nogfx_wait_idle(device);
    }
    for (int i = 0; i < 2; ++i) {
        if (pools[i]) {
            nogfx_destroy_command_pool(pools[i]);
        }
    }
    if (timeline) {
        nogfx_destroy_timeline_semaphore(timeline);
    }
    if (heap.owner) {
        nogfx_destroy_gpu_heap(&heap);
    }
    if (pso) {
        nogfx_destroy_pso(pso);
    }
    if (device) {
        nogfx_destroy_device(device);
    }
    free(shader);
    for (int i = 0; i < FONT_COUNT; ++i) {
        sf_close_font(d.font[i].font);
        sf_close_face(d.font[i].face);
        free(d.font[i].entries);
    }
    sf_destroy(d.fonts);
    free(d.atlas);
    free(d.glyphs);
    return exit_code;
}
