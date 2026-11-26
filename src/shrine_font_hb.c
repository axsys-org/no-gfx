/* shrine/font.h implemented on HarfBuzz and HarfBuzz-GPU (hb-gpu.h). */
#include <shrine/font.h>

#include <hb.h>
#include <hb-gpu.h>
#include <hb-ot.h>

#include <limits.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !HB_VERSION_ATLEAST(14, 2, 0)
#error "shrine font needs HarfBuzz 14.2 or newer, built with the GPU library"
#endif

/* Bumped whenever this adapter changes what it derives from the same inputs. */
#define SF_IMPL_REVISION 1

/* hb-gpu blobs store coordinates as int16 at 4 steps per unit. */
#define GPU_STEPS_PER_UNIT 4
#define GPU_COORD_MAX ((float)(INT16_MAX / GPU_STEPS_PER_UNIT))

/* ---- Objects ----------------------------------------------------------------------------------- */

struct sf_context {
    char build_id[96];
    char format_draw[64], format_paint[64];
    hb_draw_funcs_t *collect; /* outline -> sf_segment */
    hb_gpu_draw_t *draw;
    hb_gpu_paint_t *paint;    /* created on first paint encode */
};

struct sf_face {
    sf_context *ctx;
    hb_face_t *face;
};

struct sf_font {
    sf_context *ctx;
    hb_font_t *font;
    unsigned glyph_count;
};

/* One allocation: this header, then the typed view and everything it points at. */
struct sf_result {
    hb_blob_t *blob; /* table data is referenced, not copied */
};
#define RESULT_HEADER ((sizeof(struct sf_result) + 15u) & ~(size_t)15u)

static size_t align8(size_t n)
{
    return (n + 7u) & ~(size_t)7u;
}

static sf_result *result_new(size_t payload)
{
    return calloc(1, RESULT_HEADER + payload);
}

static void *result_at(sf_result *r, size_t offset)
{
    return (char *)r + RESULT_HEADER + offset;
}

void sf_release(sf_result *result)
{
    if (result) {
        hb_blob_destroy(result->blob);
        free(result);
    }
}

/* Every result-bearing call: both outputs are required, and are NULL unless the call succeeds. */
#define OUTPUTS(owner, out)            \
    do {                               \
        if (owner) *(owner) = NULL;    \
        if (out) *(out) = NULL;        \
        if (!(owner) || !(out)) return SF_INVALID; \
    } while (0)

/* ---- Outline collection ------------------------------------------------------------------------ */

typedef struct {
    sf_segment *v;
    size_t n, cap;
    bool nomem, nonfinite;
} segments;

static void seg_push(segments *s, uint32_t op, float x0, float y0, float x1, float y1, float x2, float y2)
{
    if (s->nomem) {
        return;
    }
    if (!(isfinite(x0) && isfinite(y0) && isfinite(x1) && isfinite(y1) && isfinite(x2) && isfinite(y2))) {
        s->nonfinite = true;
    }
    if (s->n == s->cap) {
        size_t cap = s->cap ? s->cap * 2 : 32;
        sf_segment *v = realloc(s->v, cap * sizeof *v);
        if (!v) {
            s->nomem = true;
            return;
        }
        s->v = v;
        s->cap = cap;
    }
    sf_segment *g = &s->v[s->n++];
    g->op = op;
    g->p[0].x = x0;
    g->p[0].y = y0;
    g->p[1].x = x1;
    g->p[1].y = y1;
    g->p[2].x = x2;
    g->p[2].y = y2;
}

static void collect_move(hb_draw_funcs_t *f, void *data, hb_draw_state_t *st, float x, float y, void *user)
{
    (void)f, (void)st, (void)user;
    seg_push(data, SF_MOVE, x, y, 0, 0, 0, 0);
}

static void collect_line(hb_draw_funcs_t *f, void *data, hb_draw_state_t *st, float x, float y, void *user)
{
    (void)f, (void)st, (void)user;
    seg_push(data, SF_LINE, x, y, 0, 0, 0, 0);
}

static void collect_quad(hb_draw_funcs_t *f, void *data, hb_draw_state_t *st, float cx, float cy, float x, float y, void *user)
{
    (void)f, (void)st, (void)user;
    seg_push(data, SF_QUAD, cx, cy, x, y, 0, 0);
}

static void collect_cubic(hb_draw_funcs_t *f, void *data, hb_draw_state_t *st, float c1x, float c1y, float c2x, float c2y, float x,
                          float y, void *user)
{
    (void)f, (void)st, (void)user;
    seg_push(data, SF_CUBIC, c1x, c1y, c2x, c2y, x, y);
}

static void collect_close(hb_draw_funcs_t *f, void *data, hb_draw_state_t *st, void *user)
{
    (void)f, (void)st, (void)user;
    seg_push(data, SF_CLOSE, 0, 0, 0, 0, 0, 0);
}

/* ---- Context ----------------------------------------------------------------------------------- */

sf_status sf_create(sf_context **out)
{
    if (!out) {
        return SF_INVALID;
    }
    *out = NULL;
    sf_context *ctx = calloc(1, sizeof *ctx);
    if (!ctx) {
        return SF_NOMEM;
    }
    ctx->collect = hb_draw_funcs_create();
    ctx->draw = hb_gpu_draw_create_or_fail();
    if (!ctx->draw || ctx->collect == hb_draw_funcs_get_empty()) {
        sf_destroy(ctx);
        return SF_NOMEM;
    }
    hb_draw_funcs_set_move_to_func(ctx->collect, collect_move, NULL, NULL);
    hb_draw_funcs_set_line_to_func(ctx->collect, collect_line, NULL, NULL);
    hb_draw_funcs_set_quadratic_to_func(ctx->collect, collect_quad, NULL, NULL);
    hb_draw_funcs_set_cubic_to_func(ctx->collect, collect_cubic, NULL, NULL);
    hb_draw_funcs_set_close_path_func(ctx->collect, collect_close, NULL, NULL);
    hb_draw_funcs_make_immutable(ctx->collect);

    /* The runtime HarfBuzz version, not the compile-time one: that is what produces the values.
     * hb-gpu's blob layout and shaders are only promised to match within one HarfBuzz release, so the
     * encoding format ids carry the version too. */
    const char *hb = hb_version_string();
    snprintf(ctx->build_id, sizeof ctx->build_id, "shrine-font/%u.%d harfbuzz/%s hb-gpu", SF_ABI_VERSION, SF_IMPL_REVISION, hb);
    snprintf(ctx->format_draw, sizeof ctx->format_draw, "hb-gpu-draw/%s/rgba16i", hb);
    snprintf(ctx->format_paint, sizeof ctx->format_paint, "hb-gpu-paint/%s/rgba16i", hb);
    *out = ctx;
    return SF_OK;
}

void sf_destroy(sf_context *ctx)
{
    if (!ctx) {
        return;
    }
    hb_draw_funcs_destroy(ctx->collect);
    hb_gpu_draw_destroy(ctx->draw);
    hb_gpu_paint_destroy(ctx->paint);
    free(ctx);
}

sf_bytes sf_build_id(const sf_context *ctx)
{
    sf_bytes id = {NULL, 0};
    if (ctx) {
        id.data = (const uint8_t *)ctx->build_id;
        id.len = strlen(ctx->build_id);
    }
    return id;
}

/* ---- Faces and fonts --------------------------------------------------------------------------- */

sf_status sf_open_face(sf_context *ctx, sf_bytes bytes, uint32_t index, sf_face **out)
{
    if (out) {
        *out = NULL;
    }
    if (!ctx || !out || !bytes.data || bytes.len == 0 || bytes.len > UINT_MAX) {
        return SF_INVALID;
    }
    sf_face *face = calloc(1, sizeof *face);
    uint8_t *copy = malloc(bytes.len);
    if (!face || !copy) {
        free(face);
        free(copy);
        return SF_NOMEM;
    }
    memcpy(copy, bytes.data, bytes.len);
    hb_blob_t *blob = hb_blob_create_or_fail((const char *)copy, (unsigned)bytes.len, HB_MEMORY_MODE_READONLY, copy, free);
    if (!blob) { /* HarfBuzz has already freed the copy. */
        free(face);
        return SF_NOMEM;
    }
    unsigned faces = hb_face_count(blob);
    sf_status status = faces == 0 ? SF_INVALID : index >= faces ? SF_RANGE : SF_OK;
    if (status == SF_OK) {
        face->face = hb_face_create_or_fail(blob, index);
        /* A blob that sanitizes as a font but exposes no glyphs is not something we can use. */
        if (!face->face) {
            status = SF_FAILED;
        } else if (hb_face_get_glyph_count(face->face) == 0) {
            status = SF_INVALID;
        }
    }
    hb_blob_destroy(blob);
    if (status != SF_OK) {
        hb_face_destroy(face->face);
        free(face);
        return status;
    }
    hb_face_make_immutable(face->face);
    face->ctx = ctx;
    *out = face;
    return SF_OK;
}

void sf_close_face(sf_face *face)
{
    if (face) {
        hb_face_destroy(face->face); /* Fonts hold their own reference. */
        free(face);
    }
}

sf_status sf_open_font(sf_face *face, const sf_font_config *config, sf_font **out)
{
    if (out) {
        *out = NULL;
    }
    static const sf_font_config defaults = {NULL, 0, 0, 0, 0, 0, 0.0f};
    if (!config) {
        config = &defaults;
    }
    if (!face || !out || config->xscale < 0 || config->yscale < 0 || (config->variation_count && !config->variations) ||
        !isfinite(config->ptem) || config->ptem < 0.0f) {
        return SF_INVALID;
    }
    for (size_t i = 0; i < config->variation_count; ++i) {
        if (!isfinite(config->variations[i].value)) {
            return SF_INVALID;
        }
    }
    sf_font *font = calloc(1, sizeof *font);
    if (!font) {
        return SF_NOMEM;
    }
    font->font = hb_font_create(face->face);
    if (font->font == hb_font_get_empty()) {
        free(font);
        return SF_NOMEM;
    }
    int upem = (int)hb_face_get_upem(face->face);
    hb_font_set_scale(font->font, config->xscale ? config->xscale : upem, config->yscale ? config->yscale : upem);
    hb_font_set_ppem(font->font, config->xppem, config->yppem);
    hb_font_set_ptem(font->font, config->ptem);
    /* Axes the face does not have are ignored by HarfBuzz; values are clamped to the axis range. */
    for (size_t i = 0; i < config->variation_count; ++i) {
        hb_font_set_variation(font->font, config->variations[i].tag, config->variations[i].value);
    }
    hb_font_make_immutable(font->font);
    font->ctx = face->ctx;
    font->glyph_count = hb_face_get_glyph_count(face->face);
    *out = font;
    return SF_OK;
}

void sf_close_font(sf_font *font)
{
    if (font) {
        hb_font_destroy(font->font);
        free(font);
    }
}

/* ---- Face queries ------------------------------------------------------------------------------ */

static bool has_table(hb_face_t *face, hb_tag_t tag)
{
    hb_blob_t *b = hb_face_reference_table(face, tag);
    bool present = hb_blob_get_length(b) > 0;
    hb_blob_destroy(b);
    return present;
}

static int compare_tags(const void *a, const void *b)
{
    hb_tag_t x = *(const hb_tag_t *)a, y = *(const hb_tag_t *)b;
    return x < y ? -1 : x > y;
}

/* Sorted, de-duplicated union of a GSUB and GPOS tag list. Returns false on allocation failure. */
static bool layout_tags(hb_face_t *face, bool scripts, hb_tag_t **out, size_t *count)
{
    static const hb_tag_t tables[2] = {HB_OT_TAG_GSUB, HB_OT_TAG_GPOS};
    unsigned n[2];
    for (int t = 0; t < 2; ++t) {
        n[t] = scripts ? hb_ot_layout_table_get_script_tags(face, tables[t], 0, NULL, NULL)
                       : hb_ot_layout_table_get_feature_tags(face, tables[t], 0, NULL, NULL);
    }
    *out = NULL;
    *count = 0;
    size_t total = (size_t)n[0] + n[1];
    if (!total) {
        return true;
    }
    hb_tag_t *tags = malloc(total * sizeof *tags);
    if (!tags) {
        return false;
    }
    size_t got = 0;
    for (int t = 0; t < 2; ++t) {
        unsigned c = n[t];
        if (scripts) {
            hb_ot_layout_table_get_script_tags(face, tables[t], 0, &c, tags + got);
        } else {
            hb_ot_layout_table_get_feature_tags(face, tables[t], 0, &c, tags + got);
        }
        got += c;
    }
    qsort(tags, got, sizeof *tags, compare_tags);
    size_t unique = 0;
    for (size_t i = 0; i < got; ++i) {
        if (unique == 0 || tags[unique - 1] != tags[i]) {
            tags[unique++] = tags[i];
        }
    }
    *out = tags;
    *count = unique;
    return true;
}

/* English name, preferring the typographic id over the legacy one. Returns the length. */
static unsigned face_name(hb_face_t *face, hb_ot_name_id_t preferred, hb_ot_name_id_t legacy, char *buffer, unsigned capacity)
{
    hb_language_t en = hb_language_from_string("en", -1);
    hb_ot_name_id_t id = hb_ot_name_get_utf8(face, preferred, en, NULL, NULL) ? preferred : legacy;
    unsigned full = hb_ot_name_get_utf8(face, id, en, NULL, NULL);
    if (buffer && capacity) {
        unsigned size = capacity;
        hb_ot_name_get_utf8(face, id, en, &size, buffer);
    }
    return full;
}

sf_status sf_get_face_info(sf_face *face, sf_result **owner, const sf_face_info **out)
{
    OUTPUTS(owner, out);
    if (!face) {
        return SF_INVALID;
    }
    hb_face_t *f = face->face;
    hb_tag_t *features = NULL, *scripts = NULL;
    size_t feature_count = 0, script_count = 0;
    if (!layout_tags(f, false, &features, &feature_count) || !layout_tags(f, true, &scripts, &script_count)) {
        free(features);
        free(scripts);
        return SF_NOMEM;
    }
    unsigned axis_count = hb_ot_var_get_axis_infos(f, 0, NULL, NULL);
    unsigned family_len = face_name(f, HB_OT_NAME_ID_TYPOGRAPHIC_FAMILY, HB_OT_NAME_ID_FONT_FAMILY, NULL, 0);
    unsigned style_len = face_name(f, HB_OT_NAME_ID_TYPOGRAPHIC_SUBFAMILY, HB_OT_NAME_ID_FONT_SUBFAMILY, NULL, 0);

    size_t at_axes = align8(sizeof(sf_face_info));
    size_t at_features = at_axes + align8(axis_count * sizeof(sf_axis));
    size_t at_scripts = at_features + align8(feature_count * sizeof(sf_tag));
    size_t at_family = at_scripts + align8(script_count * sizeof(sf_tag));
    size_t at_style = at_family + family_len + 1;
    sf_result *r = result_new(at_style + style_len + 1);
    hb_ot_var_axis_info_t *axes = axis_count ? malloc(axis_count * sizeof *axes) : NULL;
    if (!r || (axis_count && !axes)) {
        free(r);
        free(axes);
        free(features);
        free(scripts);
        return SF_NOMEM;
    }
    sf_face_info *info = result_at(r, 0);
    info->upem = hb_face_get_upem(f);
    info->glyph_count = hb_face_get_glyph_count(f);
    if (has_table(f, HB_TAG('g', 'l', 'y', 'f')) || has_table(f, HB_TAG('C', 'F', 'F', ' ')) || has_table(f, HB_TAG('C', 'F', 'F', '2'))) {
        info->render_flags |= SF_FACE_OUTLINES;
    }
    if (hb_ot_color_has_layers(f) || hb_ot_color_has_paint(f)) {
        info->render_flags |= SF_FACE_COLR;
    }
    if (hb_ot_color_has_png(f) || has_table(f, HB_TAG('E', 'B', 'D', 'T'))) {
        info->render_flags |= SF_FACE_BITMAP;
    }
    if (hb_ot_color_has_svg(f)) {
        info->render_flags |= SF_FACE_SVG;
    }

    char *family = result_at(r, at_family), *style = result_at(r, at_style);
    face_name(f, HB_OT_NAME_ID_TYPOGRAPHIC_FAMILY, HB_OT_NAME_ID_FONT_FAMILY, family, family_len + 1);
    face_name(f, HB_OT_NAME_ID_TYPOGRAPHIC_SUBFAMILY, HB_OT_NAME_ID_FONT_SUBFAMILY, style, style_len + 1);
    info->family.data = family_len ? (const uint8_t *)family : NULL;
    info->family.len = family_len;
    info->style.data = style_len ? (const uint8_t *)style : NULL;
    info->style.len = style_len;

    if (axis_count) {
        unsigned c = axis_count;
        hb_ot_var_get_axis_infos(f, 0, &c, axes);
        sf_axis *dst = result_at(r, at_axes);
        for (unsigned i = 0; i < c; ++i) {
            dst[i].tag = axes[i].tag;
            dst[i].minimum = axes[i].min_value;
            dst[i].default_value = axes[i].default_value;
            dst[i].maximum = axes[i].max_value;
        }
        info->axes = dst;
        info->axis_count = c;
    }
    if (feature_count) {
        info->features = memcpy(result_at(r, at_features), features, feature_count * sizeof(sf_tag));
        info->feature_count = feature_count;
    }
    if (script_count) {
        info->scripts = memcpy(result_at(r, at_scripts), scripts, script_count * sizeof(sf_tag));
        info->script_count = script_count;
    }
    free(axes);
    free(features);
    free(scripts);
    *owner = r;
    *out = info;
    return SF_OK;
}

/* Emits [first,last] clipped to Unicode scalars (no surrogates, nothing past U+10FFFF). */
static size_t emit_scalar_ranges(sf_unicode_range *dst, size_t n, hb_codepoint_t first, hb_codepoint_t last)
{
    if (first > 0x10FFFF) {
        return n;
    }
    if (last > 0x10FFFF) {
        last = 0x10FFFF;
    }
    if (first < 0xD800) {
        if (dst) {
            dst[n].first = first;
            dst[n].last = last < 0xD800 ? last : 0xD7FF;
        }
        n++;
    }
    if (last > 0xDFFF) {
        if (dst) {
            dst[n].first = first > 0xDFFF ? first : 0xE000;
            dst[n].last = last;
        }
        n++;
    }
    return n;
}

sf_status sf_face_coverage(sf_face *face, sf_result **owner, const sf_coverage **out)
{
    OUTPUTS(owner, out);
    if (!face) {
        return SF_INVALID;
    }
    hb_set_t *set = hb_set_create();
    hb_face_collect_unicodes(face->face, set);
    if (!hb_set_allocation_successful(set)) {
        hb_set_destroy(set);
        return SF_NOMEM;
    }
    size_t count = 0;
    hb_codepoint_t first, last = HB_SET_VALUE_INVALID;
    while (hb_set_next_range(set, &first, &last)) {
        count = emit_scalar_ranges(NULL, count, first, last);
    }
    sf_result *r = result_new(align8(sizeof(sf_coverage)) + count * sizeof(sf_unicode_range));
    if (!r) {
        hb_set_destroy(set);
        return SF_NOMEM;
    }
    sf_coverage *cov = result_at(r, 0);
    sf_unicode_range *ranges = result_at(r, align8(sizeof(sf_coverage)));
    size_t n = 0;
    last = HB_SET_VALUE_INVALID;
    while (hb_set_next_range(set, &first, &last)) {
        n = emit_scalar_ranges(ranges, n, first, last);
    }
    hb_set_destroy(set);
    cov->ranges = count ? ranges : NULL;
    cov->count = count;
    *owner = r;
    *out = cov;
    return SF_OK;
}

sf_status sf_face_table(sf_face *face, sf_tag tag, sf_result **owner, const sf_bytes **out)
{
    OUTPUTS(owner, out);
    if (!face) {
        return SF_INVALID;
    }
    hb_blob_t *blob = hb_face_reference_table(face->face, tag);
    unsigned len = 0;
    const char *data = hb_blob_get_data(blob, &len);
    if (!len) { /* HarfBuzz reports an absent table as an empty blob. */
        hb_blob_destroy(blob);
        return SF_UNSUPPORTED;
    }
    sf_result *r = result_new(sizeof(sf_bytes));
    if (!r) {
        hb_blob_destroy(blob);
        return SF_NOMEM;
    }
    r->blob = blob;
    sf_bytes *bytes = result_at(r, 0);
    bytes->data = (const uint8_t *)data;
    bytes->len = len;
    *owner = r;
    *out = bytes;
    return SF_OK;
}

/* ---- Metrics ----------------------------------------------------------------------------------- */

static sf_optional_int ot_metric(hb_font_t *font, hb_ot_metrics_tag_t tag)
{
    sf_optional_int v = {0, 0};
    hb_position_t pos = 0;
    if (hb_ot_metrics_get_position(font, tag, &pos)) {
        v.present = 1;
        v.value = pos;
    }
    return v;
}

sf_status sf_font_metrics(sf_font *font, sf_metrics *out)
{
    if (!font || !out) {
        return SF_INVALID;
    }
    memset(out, 0, sizeof *out);
    hb_font_extents_t e;
    if (hb_font_get_h_extents(font->font, &e)) {
        out->horizontal_valid = 1;
        out->h_ascent = e.ascender;
        out->h_descent = e.descender;
        out->h_gap = e.line_gap;
    }
    if (hb_font_get_v_extents(font->font, &e)) {
        out->vertical_valid = 1;
        out->v_ascent = e.ascender;
        out->v_descent = e.descender;
        out->v_gap = e.line_gap;
    }
    out->cap_height = ot_metric(font->font, HB_OT_METRICS_TAG_CAP_HEIGHT);
    out->x_height = ot_metric(font->font, HB_OT_METRICS_TAG_X_HEIGHT);
    out->underline_position = ot_metric(font->font, HB_OT_METRICS_TAG_UNDERLINE_OFFSET);
    out->underline_thickness = ot_metric(font->font, HB_OT_METRICS_TAG_UNDERLINE_SIZE);
    out->strikeout_position = ot_metric(font->font, HB_OT_METRICS_TAG_STRIKEOUT_OFFSET);
    out->strikeout_thickness = ot_metric(font->font, HB_OT_METRICS_TAG_STRIKEOUT_SIZE);
    return SF_OK;
}

/* HarfBuzz extents are a top-left bearing plus a width and a (usually negative) height. */
static sf_bounds bounds_from_extents(const hb_glyph_extents_t *e)
{
    float x0 = (float)e->x_bearing, x1 = (float)e->x_bearing + (float)e->width;
    float y0 = (float)e->y_bearing, y1 = (float)e->y_bearing + (float)e->height;
    sf_bounds b = {x0 < x1 ? x0 : x1, y0 < y1 ? y0 : y1, x0 < x1 ? x1 : x0, y0 < y1 ? y1 : y0};
    return b;
}

static bool glyphs_in_range(const sf_font *font, const sf_gid *gids, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        if (gids[i] >= font->glyph_count) {
            return false;
        }
    }
    return true;
}

sf_status sf_get_glyph_metrics(sf_font *font, const sf_gid *gids, size_t count, sf_result **owner, const sf_metric_run **out)
{
    OUTPUTS(owner, out);
    if (!font || (count && !gids) || count > (SIZE_MAX / 2) / sizeof(sf_glyph_metrics)) {
        return SF_INVALID;
    }
    if (!glyphs_in_range(font, gids, count)) {
        return SF_RANGE;
    }
    sf_result *r = result_new(align8(sizeof(sf_metric_run)) + count * sizeof(sf_glyph_metrics));
    if (!r) {
        return SF_NOMEM;
    }
    sf_metric_run *run = result_at(r, 0);
    sf_glyph_metrics *items = result_at(r, align8(sizeof(sf_metric_run)));
    for (size_t i = 0; i < count; ++i) {
        sf_glyph_metrics *m = &items[i];
        hb_position_t x = 0, y = 0;
        hb_glyph_extents_t e;
        m->id = gids[i];
        m->h_advance = hb_font_get_glyph_h_advance(font->font, gids[i]);
        m->v_advance = hb_font_get_glyph_v_advance(font->font, gids[i]);
        if (hb_font_get_glyph_h_origin(font->font, gids[i], &x, &y)) {
            m->h_origin_valid = 1;
            m->h_origin.x = x;
            m->h_origin.y = y;
        }
        if (hb_font_get_glyph_v_origin(font->font, gids[i], &x, &y)) {
            m->v_origin_valid = 1;
            m->v_origin.x = x;
            m->v_origin.y = y;
        }
        if (hb_font_get_glyph_extents(font->font, gids[i], &e)) {
            m->bounds_valid = 1;
            m->bounds = bounds_from_extents(&e);
        }
    }
    run->items = count ? items : NULL;
    run->count = count;
    *owner = r;
    *out = run;
    return SF_OK;
}

static hb_direction_t to_hb_direction(uint32_t d)
{
    switch (d) {
    case SF_LTR: return HB_DIRECTION_LTR;
    case SF_RTL: return HB_DIRECTION_RTL;
    case SF_TTB: return HB_DIRECTION_TTB;
    case SF_BTT: return HB_DIRECTION_BTT;
    default: return HB_DIRECTION_INVALID;
    }
}

static uint32_t from_hb_direction(hb_direction_t d)
{
    switch (d) {
    case HB_DIRECTION_LTR: return SF_LTR;
    case HB_DIRECTION_RTL: return SF_RTL;
    case HB_DIRECTION_TTB: return SF_TTB;
    case HB_DIRECTION_BTT: return SF_BTT;
    default: return 0;
    }
}

sf_status sf_glyph_carets(sf_font *font, uint32_t direction, sf_gid gid, sf_result **owner, const sf_carets **out)
{
    OUTPUTS(owner, out);
    hb_direction_t dir = to_hb_direction(direction);
    if (!font || dir == HB_DIRECTION_INVALID) {
        return SF_INVALID;
    }
    if (gid >= font->glyph_count) {
        return SF_RANGE;
    }
    unsigned total = hb_ot_layout_get_ligature_carets(font->font, dir, gid, 0, NULL, NULL);
    sf_result *r = result_new(align8(sizeof(sf_carets)) + (size_t)total * sizeof(int32_t));
    if (!r) {
        return SF_NOMEM;
    }
    sf_carets *carets = result_at(r, 0);
    hb_position_t *positions = result_at(r, align8(sizeof(sf_carets)));
    unsigned got = total;
    if (total) {
        hb_ot_layout_get_ligature_carets(font->font, dir, gid, 0, &got, positions);
    }
    carets->positions = got ? positions : NULL;
    carets->count = got;
    *owner = r;
    *out = carets;
    return SF_OK;
}

static bool is_scalar(uint32_t c)
{
    return c <= 0x10FFFF && !(c >= 0xD800 && c <= 0xDFFF);
}

sf_status sf_map_glyphs(sf_font *font, const sf_character *chars, size_t count, sf_gid *out)
{
    if (!font || (count && (!chars || !out))) {
        return SF_INVALID;
    }
    for (size_t i = 0; i < count; ++i) { /* Validate first so a failed call writes nothing. */
        if (!is_scalar(chars[i].scalar) || !is_scalar(chars[i].selector)) {
            return SF_INVALID;
        }
    }
    for (size_t i = 0; i < count; ++i) {
        hb_codepoint_t g = 0;
        hb_bool_t ok = chars[i].selector ? hb_font_get_variation_glyph(font->font, chars[i].scalar, chars[i].selector, &g)
                                         : hb_font_get_nominal_glyph(font->font, chars[i].scalar, &g);
        out[i] = ok ? g : 0;
    }
    return SF_OK;
}

/* ---- Shaping ----------------------------------------------------------------------------------- */

static bool utf8_boundary(sf_bytes text, uint32_t offset)
{
    return offset <= text.len && (offset == text.len || (text.data[offset] & 0xC0) != 0x80);
}

sf_status sf_shape(sf_font *font, const sf_shape_request *rq, sf_result **owner, const sf_run **out)
{
    OUTPUTS(owner, out);
    const uint32_t known_flags =
        SF_SHAPE_BOT | SF_SHAPE_EOT | SF_SHAPE_PRESERVE_IGNORABLES | SF_SHAPE_REMOVE_IGNORABLES | SF_SHAPE_UNSAFE_CONCAT;
    if (!font || !rq || (rq->text.len && !rq->text.data) || rq->text.len > INT_MAX || (rq->feature_count && !rq->features) ||
        (rq->language.len && !rq->language.data) || rq->language.len > INT_MAX || (rq->flags & ~known_flags) ||
        rq->cluster_level > SF_CLUSTER_NONMONOTONE) {
        return SF_INVALID;
    }
    if ((rq->flags & SF_SHAPE_PRESERVE_IGNORABLES) && (rq->flags & SF_SHAPE_REMOVE_IGNORABLES)) {
        return SF_INVALID;
    }
    hb_direction_t dir = to_hb_direction(rq->direction);
    /* Shaping without a known script silently falls back to generic behaviour, so it is refused. */
    hb_script_t script = rq->script ? hb_script_from_iso15924_tag(rq->script) : HB_SCRIPT_INVALID;
    if (dir == HB_DIRECTION_INVALID || script == HB_SCRIPT_INVALID) {
        return SF_INVALID;
    }
    if (rq->range.start > rq->range.end || rq->range.end > rq->text.len) {
        return SF_RANGE;
    }
    if (!utf8_boundary(rq->text, rq->range.start) || !utf8_boundary(rq->text, rq->range.end)) {
        return SF_INVALID;
    }
    for (size_t i = 0; i < rq->feature_count; ++i) {
        if (rq->features[i].range.start > rq->features[i].range.end) {
            return SF_INVALID;
        }
    }

    hb_feature_t *features = rq->feature_count ? malloc(rq->feature_count * sizeof *features) : NULL;
    hb_buffer_t *buffer = hb_buffer_create();
    if ((rq->feature_count && !features) || !hb_buffer_allocation_successful(buffer)) {
        free(features);
        hb_buffer_destroy(buffer);
        return SF_NOMEM;
    }
    for (size_t i = 0; i < rq->feature_count; ++i) {
        features[i].tag = rq->features[i].tag;
        features[i].value = rq->features[i].value;
        features[i].start = rq->features[i].range.start; /* cluster values are byte offsets, as here */
        features[i].end = rq->features[i].range.end;     /* UINT32_MAX is HarfBuzz's "to the end" too */
    }

    hb_buffer_flags_t flags = HB_BUFFER_FLAG_DEFAULT;
    if (rq->flags & SF_SHAPE_BOT) flags |= HB_BUFFER_FLAG_BOT;
    if (rq->flags & SF_SHAPE_EOT) flags |= HB_BUFFER_FLAG_EOT;
    if (rq->flags & SF_SHAPE_PRESERVE_IGNORABLES) flags |= HB_BUFFER_FLAG_PRESERVE_DEFAULT_IGNORABLES;
    if (rq->flags & SF_SHAPE_REMOVE_IGNORABLES) flags |= HB_BUFFER_FLAG_REMOVE_DEFAULT_IGNORABLES;
    if (rq->flags & SF_SHAPE_UNSAFE_CONCAT) flags |= HB_BUFFER_FLAG_PRODUCE_UNSAFE_TO_CONCAT;
    static const hb_buffer_cluster_level_t levels[] = {
        [SF_CLUSTER_GRAPHEMES] = HB_BUFFER_CLUSTER_LEVEL_MONOTONE_GRAPHEMES,
        [SF_CLUSTER_CHARACTERS] = HB_BUFFER_CLUSTER_LEVEL_MONOTONE_CHARACTERS,
        [SF_CLUSTER_NONMONOTONE] = HB_BUFFER_CLUSTER_LEVEL_CHARACTERS,
    };
    hb_buffer_set_flags(buffer, flags);
    hb_buffer_set_cluster_level(buffer, levels[rq->cluster_level]);
    hb_buffer_set_direction(buffer, dir);
    hb_buffer_set_script(buffer, script);
    if (rq->language.len) {
        hb_buffer_set_language(buffer, hb_language_from_string((const char *)rq->language.data, (int)rq->language.len));
    }
    /* Passing the whole text gives HarfBuzz the surrounding context and makes clusters absolute. */
    hb_buffer_add_utf8(buffer, rq->text.len ? (const char *)rq->text.data : "", (int)rq->text.len, rq->range.start,
                       (int)(rq->range.end - rq->range.start));

    sf_status status = SF_OK;
    if (!hb_shape_full(font->font, buffer, features, (unsigned)rq->feature_count, NULL)) {
        status = SF_FAILED;
    } else if (!hb_buffer_allocation_successful(buffer)) {
        status = SF_NOMEM;
    }
    free(features);
    if (status != SF_OK) {
        hb_buffer_destroy(buffer);
        return status;
    }

    unsigned count = 0;
    const hb_glyph_info_t *infos = hb_buffer_get_glyph_infos(buffer, &count);
    const hb_glyph_position_t *positions = hb_buffer_get_glyph_positions(buffer, &count);
    sf_result *r = result_new(align8(sizeof(sf_run)) + (size_t)count * sizeof(sf_glyph));
    if (!r) {
        hb_buffer_destroy(buffer);
        return SF_NOMEM;
    }
    sf_run *run = result_at(r, 0);
    sf_glyph *glyphs = result_at(r, align8(sizeof(sf_run)));
    for (unsigned i = 0; i < count; ++i) {
        hb_glyph_flags_t gf = hb_glyph_info_get_glyph_flags(&infos[i]);
        glyphs[i].id = infos[i].codepoint;
        glyphs[i].cluster = infos[i].cluster;
        glyphs[i].advance.x = positions[i].x_advance;
        glyphs[i].advance.y = positions[i].y_advance;
        glyphs[i].offset.x = positions[i].x_offset;
        glyphs[i].offset.y = positions[i].y_offset;
        glyphs[i].flags = ((gf & HB_GLYPH_FLAG_UNSAFE_TO_BREAK) ? SF_GLYPH_UNSAFE_BREAK : 0u) |
                          ((gf & HB_GLYPH_FLAG_UNSAFE_TO_CONCAT) ? SF_GLYPH_UNSAFE_CONCAT : 0u);
    }
    run->glyphs = count ? glyphs : NULL;
    run->count = count;
    run->direction = from_hb_direction(hb_buffer_get_direction(buffer));
    hb_buffer_destroy(buffer);
    *owner = r;
    *out = run;
    return SF_OK;
}

/* ---- Outlines ---------------------------------------------------------------------------------- */

sf_status sf_outline(sf_font *font, sf_gid gid, sf_result **owner, const sf_path **out)
{
    OUTPUTS(owner, out);
    if (!font) {
        return SF_INVALID;
    }
    if (gid >= font->glyph_count) {
        return SF_RANGE;
    }
    segments segs = {NULL, 0, 0, false, false};
    /* False means the font has no outline for this glyph (bitmap or SVG only); an empty outline, such
     * as a space, succeeds with zero segments. */
    hb_bool_t drawn = hb_font_draw_glyph_or_fail(font->font, gid, font->ctx->collect, &segs);
    sf_status status = segs.nomem ? SF_NOMEM : !drawn ? SF_UNSUPPORTED : segs.nonfinite ? SF_FAILED : SF_OK;
    sf_result *r = status == SF_OK ? result_new(align8(sizeof(sf_path)) + segs.n * sizeof(sf_segment)) : NULL;
    if (status == SF_OK && !r) {
        status = SF_NOMEM;
    }
    if (status != SF_OK) {
        free(segs.v);
        return status;
    }
    sf_path *path = result_at(r, 0);
    if (segs.n) {
        path->segments = memcpy(result_at(r, align8(sizeof(sf_path))), segs.v, segs.n * sizeof(sf_segment));
    }
    path->count = segs.n;
    path->fill_rule = SF_NONZERO; /* TrueType and CFF outlines both fill by non-zero winding. */
    free(segs.v);
    *owner = r;
    *out = path;
    return SF_OK;
}

/* ---- GPU encoding ------------------------------------------------------------------------------ */

/* What a consumer must do to render the blobs. Signatures are GLSL; the MSL/HLSL/WGSL sources declare
 * the same entry points in their own syntax, and MSL/WGSL take the atlas as an explicit argument. */
#define SHADER_ABI_COMMON                                                                             \
    "abi: shrine-font-shader 1\n"                                                                     \
    "source: sf_shader_source(format_id, language, SF_VERTEX|SF_FRAGMENT) is a helper library with no " \
    "main() and no #version; prepend the version directive and append your own main()\n"              \
    "atlas: concatenate blobs into one buffer of RGBA16I texels (8 bytes each, little-endian); a "    \
    "glyph's location is the texel offset of its blob\n"                                              \
    "atlas-binding: GLSL isamplerBuffer hb_gpu_atlas, or isampler2D plus uniform int "                \
    "hb_gpu_atlas_width when HB_GPU_ATLAS_2D is defined; MSL and WGSL pass the atlas as an argument\n" \
    "quad: one quad per glyph covering sf_encoded.bounds; texcoord is the corner in the same "        \
    "font-scale, y-up space as the bounds\n"                                                          \
    "vertex: void hb_gpu_dilate(inout vec2 position, inout vec2 texcoord, vec2 normal, vec4 jac, "    \
    "mat4 mvp, vec2 viewport) expands the quad by half a pixel; jac is the row-major inverse of the " \
    "texcoord-to-position linear map\n"                                                               \
    "fragment: float hb_gpu_stem_darken(float coverage, float brightness, float ppem) is optional\n"

static const char shader_abi_draw[] = SHADER_ABI_COMMON
    "fragment: float hb_gpu_draw(vec2 texcoord, uint glyph_location) returns coverage in [0,1]; "
    "multiply by any colour, blend SRC_ALPHA / ONE_MINUS_SRC_ALPHA\n"
    "fill: non-zero winding\n";

static const char shader_abi_paint[] = SHADER_ABI_COMMON
    "fragment: vec4 hb_gpu_paint(vec2 texcoord, uint glyph_location, vec4 foreground, out float "
    "coverage) returns premultiplied RGBA; blend ONE / ONE_MINUS_SRC_ALPHA\n"
    "palette: the palette chosen at encode time is baked into the blob; re-encode to change it\n"
    "foreground: a shader argument, substituted at render time for foreground-colour paint entries\n";

typedef struct {
    hb_blob_t *blob;
    sf_gid glyph;
    sf_bounds bounds;
} encoded_item;

static bool bounds_encodable(const sf_bounds *b)
{
    return b->xmin >= -GPU_COORD_MAX && b->ymin >= -GPU_COORD_MAX && b->xmax <= GPU_COORD_MAX && b->ymax <= GPU_COORD_MAX;
}

/* Builds the result from encoded blobs, destroying them. `status` short-circuits to cleanup. */
static sf_status finish_encoded(sf_context *ctx, uint32_t kind, encoded_item *items, size_t count, sf_status status, sf_result **owner,
                                const sf_encoded_run **out)
{
    const char *format = kind == SF_PAINT ? ctx->format_paint : ctx->format_draw;
    const char *abi = kind == SF_PAINT ? shader_abi_paint : shader_abi_draw;
    size_t format_len = strlen(format);
    size_t at_format = align8(sizeof(sf_encoded_run));
    size_t at_items = at_format + align8(format_len + 1);
    size_t at_data = at_items + align8(count * sizeof(sf_encoded));
    size_t total = at_data;
    for (size_t i = 0; status == SF_OK && i < count; ++i) {
        total += align8(hb_blob_get_length(items[i].blob));
    }
    sf_result *r = status == SF_OK ? result_new(total) : NULL;
    if (status == SF_OK && !r) {
        status = SF_NOMEM;
    }
    if (status == SF_OK) {
        sf_encoded_run *run = result_at(r, 0);
        sf_encoded *dst = result_at(r, at_items);
        memcpy(result_at(r, at_format), format, format_len + 1);
        run->encoding.format_id.data = result_at(r, at_format);
        run->encoding.format_id.len = format_len;
        run->encoding.kind = kind;
        run->encoding.texel_format = SF_RGBA16I;
        run->encoding.bytes_per_texel = 8;
        run->encoding.shader_abi.data = (const uint8_t *)abi;
        run->encoding.shader_abi.len = strlen(abi);
        size_t at = at_data;
        for (size_t i = 0; i < count; ++i) {
            unsigned len = 0;
            const char *data = hb_blob_get_data(items[i].blob, &len);
            dst[i].glyph = items[i].glyph;
            dst[i].bounds = items[i].bounds;
            dst[i].empty = len == 0;
            if (len) {
                dst[i].data.data = memcpy(result_at(r, at), data, len);
                dst[i].data.len = len;
                at += align8(len);
            }
        }
        run->items = count ? dst : NULL;
        run->count = count;
        *owner = r;
        *out = run;
    }
    for (size_t i = 0; i < count; ++i) {
        hb_blob_destroy(items[i].blob);
    }
    free(items);
    return status;
}

sf_status sf_encode_glyphs(sf_font *font, const sf_encode_options *options, const sf_gid *gids, size_t count, sf_result **owner,
                           const sf_encoded_run **out)
{
    OUTPUTS(owner, out);
    if (!font || !options || (count && !gids) || count > (SIZE_MAX / 2) / sizeof(sf_encoded) ||
        (options->kind != SF_COVERAGE && options->kind != SF_PAINT)) {
        return SF_INVALID;
    }
    if (!glyphs_in_range(font, gids, count)) {
        return SF_RANGE;
    }
    sf_context *ctx = font->ctx;
    bool paint = options->kind == SF_PAINT;
    if (paint) {
        unsigned palettes = hb_ot_color_palette_get_count(hb_font_get_face(font->font));
        if (options->palette >= (palettes ? palettes : 1u)) {
            return SF_RANGE;
        }
        if (!ctx->paint && !(ctx->paint = hb_gpu_paint_create_or_fail())) {
            return SF_NOMEM;
        }
        hb_gpu_paint_set_palette(ctx->paint, options->palette);
    }
    encoded_item *items = count ? calloc(count, sizeof *items) : NULL;
    if (count && !items) {
        return SF_NOMEM;
    }

    sf_status status = SF_OK;
    for (size_t i = 0; status == SF_OK && i < count; ++i) {
        hb_glyph_extents_t e = {0, 0, 0, 0};
        hb_bool_t has;
        items[i].glyph = gids[i];
        if (paint) {
            hb_gpu_paint_clear(ctx->paint);
            has = hb_gpu_paint_glyph_or_fail(ctx->paint, font->font, gids[i]);
            if (!has) {
                /* No colour paint for this glyph. A plain outline is still paintable, as one
                 * foreground-coloured layer; a glyph with neither is not. */
                hb_gpu_draw_clear(ctx->draw);
                has = hb_gpu_draw_glyph_or_fail(ctx->draw, font->font, gids[i]);
                hb_gpu_draw_clear(ctx->draw);
                if (has) {
                    hb_gpu_paint_clear(ctx->paint);
                    hb_gpu_paint_glyph(ctx->paint, font->font, gids[i]);
                }
            }
            items[i].blob = has ? hb_gpu_paint_encode(ctx->paint, &e) : NULL;
        } else {
            hb_gpu_draw_clear(ctx->draw);
            has = hb_gpu_draw_glyph_or_fail(ctx->draw, font->font, gids[i]);
            items[i].blob = has ? hb_gpu_draw_encode(ctx->draw, &e) : NULL;
        }
        if (items[i].blob) {
            items[i].bounds = bounds_from_extents(&e);
            continue;
        }
        /* hb-gpu reports every encode failure as NULL; work out which kind this was. */
        hb_glyph_extents_t ink;
        sf_bounds b = {0, 0, 0, 0};
        if (hb_font_get_glyph_extents(font->font, gids[i], &ink)) {
            b = bounds_from_extents(&ink);
        }
        if (!has) {
            status = SF_UNSUPPORTED; /* no outline (coverage) or no paintable form (paint) */
        } else if (!bounds_encodable(&b)) {
            status = SF_RANGE; /* font scale too large for 16-bit blob coordinates */
        } else {
            status = paint ? SF_UNSUPPORTED : SF_FAILED; /* paint op hb-gpu cannot express, or allocation */
        }
    }
    return finish_encoded(ctx, options->kind, items, count, status, owner, out);
}

sf_status sf_encode_path(sf_context *ctx, const sf_path *path, uint32_t units_per_em, sf_result **owner, const sf_encoded_run **out)
{
    OUTPUTS(owner, out);
    if (!ctx || !path || (path->count && !path->segments) || units_per_em == 0 || units_per_em > INT_MAX ||
        (path->fill_rule != SF_NONZERO && path->fill_rule != SF_EVENODD)) {
        return SF_INVALID;
    }
    if (path->fill_rule == SF_EVENODD) {
        return SF_UNSUPPORTED; /* The hb-gpu shader resolves coverage by non-zero winding only. */
    }
    static const unsigned points_used[] = {[SF_MOVE] = 1, [SF_LINE] = 1, [SF_QUAD] = 2, [SF_CUBIC] = 3, [SF_CLOSE] = 0};
    bool open = false, in_range = true;
    for (size_t i = 0; i < path->count; ++i) {
        const sf_segment *s = &path->segments[i];
        if (s->op < SF_MOVE || s->op > SF_CLOSE || (s->op != SF_MOVE && !open)) {
            return SF_INVALID; /* every contour starts with a move */
        }
        open = s->op != SF_CLOSE;
        for (unsigned k = 0; k < points_used[s->op]; ++k) {
            if (!isfinite(s->p[k].x) || !isfinite(s->p[k].y)) {
                return SF_INVALID;
            }
            if (fabsf(s->p[k].x) > GPU_COORD_MAX || fabsf(s->p[k].y) > GPU_COORD_MAX) {
                in_range = false;
            }
        }
    }
    if (!in_range) {
        return SF_RANGE;
    }
    encoded_item *item = calloc(1, sizeof *item);
    if (!item) {
        return SF_NOMEM;
    }
    hb_gpu_draw_clear(ctx->draw);
    hb_gpu_draw_set_scale(ctx->draw, (int)units_per_em, (int)units_per_em);
    hb_draw_funcs_t *funcs = hb_gpu_draw_get_funcs(ctx->draw);
    hb_draw_state_t state = HB_DRAW_STATE_DEFAULT;
    for (size_t i = 0; i < path->count; ++i) {
        const sf_segment *s = &path->segments[i];
        switch (s->op) {
        case SF_MOVE: hb_draw_move_to(funcs, ctx->draw, &state, s->p[0].x, s->p[0].y); break; /* closes an open contour */
        case SF_LINE: hb_draw_line_to(funcs, ctx->draw, &state, s->p[0].x, s->p[0].y); break;
        case SF_QUAD: hb_draw_quadratic_to(funcs, ctx->draw, &state, s->p[0].x, s->p[0].y, s->p[1].x, s->p[1].y); break;
        case SF_CUBIC:
            hb_draw_cubic_to(funcs, ctx->draw, &state, s->p[0].x, s->p[0].y, s->p[1].x, s->p[1].y, s->p[2].x, s->p[2].y);
            break;
        default: hb_draw_close_path(funcs, ctx->draw, &state); break;
        }
    }
    hb_draw_close_path(funcs, ctx->draw, &state);
    hb_glyph_extents_t e = {0, 0, 0, 0};
    item->blob = hb_gpu_draw_encode(ctx->draw, &e);
    if (item->blob) {
        item->bounds = bounds_from_extents(&e);
    }
    return finish_encoded(ctx, SF_COVERAGE, item, 1, item->blob ? SF_OK : SF_FAILED, owner, out);
}

sf_status sf_shader_source(sf_context *ctx, sf_bytes format_id, uint32_t language, uint32_t stage, sf_result **owner,
                           const sf_bytes **out)
{
    OUTPUTS(owner, out);
    if (!ctx || !format_id.data || language < SF_GLSL || language > SF_WGSL || stage < SF_VERTEX || stage > SF_SHADER_LIBRARY) {
        return SF_INVALID;
    }
    bool draw = format_id.len == strlen(ctx->format_draw) && memcmp(format_id.data, ctx->format_draw, format_id.len) == 0;
    bool paint = format_id.len == strlen(ctx->format_paint) && memcmp(format_id.data, ctx->format_paint, format_id.len) == 0;
    if (!draw && !paint) {
        return SF_UNSUPPORTED; /* a format from another build or release: its shaders are not ours to give */
    }
    if (stage != SF_VERTEX && stage != SF_FRAGMENT) {
        return SF_UNSUPPORTED;
    }
    static const hb_gpu_shader_lang_t langs[] = {
        [SF_GLSL] = HB_GPU_SHADER_LANG_GLSL,
        [SF_MSL] = HB_GPU_SHADER_LANG_MSL,
        [SF_HLSL] = HB_GPU_SHADER_LANG_HLSL,
        [SF_WGSL] = HB_GPU_SHADER_LANG_WGSL,
    };
    hb_gpu_shader_stage_t hb_stage = stage == SF_VERTEX ? HB_GPU_SHADER_STAGE_VERTEX : HB_GPU_SHADER_STAGE_FRAGMENT;
    /* Shared helpers first, then the renderer's own code, as hb-gpu requires. */
    const char *shared = hb_gpu_shader_source(hb_stage, langs[language]);
    const char *specific = draw ? hb_gpu_draw_shader_source(hb_stage, langs[language]) : hb_gpu_paint_shader_source(hb_stage, langs[language]);
    if (!shared || !specific) {
        return SF_UNSUPPORTED;
    }
    size_t a = strlen(shared), b = strlen(specific);
    sf_result *r = result_new(align8(sizeof(sf_bytes)) + a + b + 1);
    if (!r) {
        return SF_NOMEM;
    }
    sf_bytes *bytes = result_at(r, 0);
    char *text = result_at(r, align8(sizeof(sf_bytes)));
    memcpy(text, shared, a);
    memcpy(text + a, specific, b);
    bytes->data = (const uint8_t *)text;
    bytes->len = a + b;
    *owner = r;
    *out = bytes;
    return SF_OK;
}
