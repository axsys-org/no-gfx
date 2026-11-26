/* Exercises the HarfBuzz implementation of shrine/font.h against real fonts.
 *
 *   SHRINE_TEST_FONT           a static Latin+Arabic TrueType font (DejaVu Sans)
 *   SHRINE_TEST_VARIABLE_FONT  a variable font with a 'wght' axis (optional)
 *
 * Exits 77 (skipped) when SHRINE_TEST_FONT is not set.
 */
#include <shrine/font.h>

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

static sf_bytes read_file(const char *path)
{
    sf_bytes b = {NULL, 0};
    FILE *f = fopen(path, "rb");
    if (!f) {
        return b;
    }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *data = n > 0 ? malloc((size_t)n) : NULL;
    if (data && fread(data, 1, (size_t)n, f) == (size_t)n) {
        b.data = data;
        b.len = (size_t)n;
    } else {
        free(data);
    }
    fclose(f);
    return b;
}

static sf_bytes str(const char *s)
{
    sf_bytes b = {(const uint8_t *)s, strlen(s)};
    return b;
}

static int contains(sf_bytes hay, const char *needle)
{
    size_t n = strlen(needle);
    for (size_t i = 0; i + n <= hay.len; ++i) {
        if (memcmp(hay.data + i, needle, n) == 0) {
            return 1;
        }
    }
    return 0;
}

static int has_tag(const sf_tag *tags, size_t count, sf_tag tag)
{
    for (size_t i = 0; i < count; ++i) {
        if (tags[i] == tag) {
            return 1;
        }
    }
    return 0;
}

static sf_gid glyph_for(sf_font *font, uint32_t scalar)
{
    sf_character c = {scalar, 0};
    sf_gid g = 0;
    CHECK(sf_map_glyphs(font, &c, 1, &g) == SF_OK);
    return g;
}

static void test_face(sf_context *ctx, sf_bytes bytes, sf_face **face_out)
{
    sf_face *face = (sf_face *)1;
    sf_bytes junk = str("this is not a font file at all");
    CHECK(sf_open_face(ctx, junk, 0, &face) == SF_INVALID && face == NULL);
    CHECK(sf_open_face(ctx, bytes, 7, &face) == SF_RANGE && face == NULL);
    CHECK(sf_open_face(ctx, bytes, 0, NULL) == SF_INVALID);
    CHECK(sf_open_face(ctx, bytes, 0, &face) == SF_OK && face != NULL);
    *face_out = face;
    if (!face) {
        return;
    }

    sf_result *owner = (sf_result *)1;
    const sf_face_info *info = NULL;
    CHECK(sf_get_face_info(face, NULL, &info) == SF_INVALID && info == NULL);
    CHECK(sf_get_face_info(face, &owner, &info) == SF_OK);
    if (info) {
        CHECK(info->upem == 2048 && info->glyph_count > 1000);
        CHECK(info->render_flags == SF_FACE_OUTLINES);
        CHECK(info->family.len == 11 && memcmp(info->family.data, "DejaVu Sans", 11) == 0);
        CHECK(info->style.len == 4 && memcmp(info->style.data, "Book", 4) == 0);
        CHECK(info->axis_count == 0 && info->axes == NULL);
        CHECK(has_tag(info->features, info->feature_count, SF_TAG('l', 'i', 'g', 'a')));
        CHECK(has_tag(info->features, info->feature_count, SF_TAG('k', 'e', 'r', 'n')));
        CHECK(has_tag(info->scripts, info->script_count, SF_TAG('l', 'a', 't', 'n')));
        for (size_t i = 1; i < info->feature_count; ++i) {
            CHECK(info->features[i - 1] < info->features[i]);
        }
    }
    sf_release(owner);

    const sf_coverage *cov = NULL;
    CHECK(sf_face_coverage(face, &owner, &cov) == SF_OK);
    if (cov) {
        int has_a = 0;
        CHECK(cov->count > 10);
        for (size_t i = 0; i < cov->count; ++i) {
            const sf_unicode_range *r = &cov->ranges[i];
            CHECK(r->first <= r->last && r->last <= 0x10FFFF);
            CHECK(!(r->last >= 0xD800 && r->first <= 0xDFFF));
            if (i) {
                CHECK(cov->ranges[i - 1].last + 1 < r->first); /* sorted, disjoint, not merely adjacent */
            }
            has_a |= r->first <= 'A' && 'A' <= r->last;
        }
        CHECK(has_a);
    }
    sf_release(owner);

    const sf_bytes *table = NULL;
    CHECK(sf_face_table(face, SF_TAG('h', 'e', 'a', 'd'), &owner, &table) == SF_OK);
    if (table) {
        CHECK(table->len == 54);
        /* head.magicNumber */
        CHECK(table->data[12] == 0x5F && table->data[13] == 0x0F && table->data[14] == 0x3C && table->data[15] == 0xF5);
    }
    sf_release(owner);
    owner = (sf_result *)1;
    CHECK(sf_face_table(face, SF_TAG('z', 'z', 'z', 'z'), &owner, &table) == SF_UNSUPPORTED && owner == NULL && table == NULL);
}

static void test_metrics(sf_font *font)
{
    sf_metrics m;
    CHECK(sf_font_metrics(font, &m) == SF_OK);
    CHECK(m.horizontal_valid && m.h_ascent > 0 && m.h_descent < 0);
    /* DejaVu Sans has a version 1 OS/2 table, which predates these fields: absent, not guessed. */
    CHECK(!m.x_height.present && !m.cap_height.present && m.x_height.value == 0);
    CHECK(m.underline_position.present && m.underline_position.value < 0 && m.underline_thickness.value > 0);

    sf_character chars[3] = {{'A', 0}, {0x10FFFD, 0}, {' ', 0}};
    sf_gid gids[3] = {9, 9, 9};
    CHECK(sf_map_glyphs(font, chars, 3, gids) == SF_OK);
    CHECK(gids[0] != 0 && gids[1] == 0 && gids[2] != 0);
    sf_character bad = {0xD800, 0};
    sf_gid untouched = 42;
    CHECK(sf_map_glyphs(font, &bad, 1, &untouched) == SF_INVALID && untouched == 42);

    sf_result *owner = NULL;
    const sf_metric_run *run = NULL;
    sf_gid query[3] = {gids[0], gids[2], gids[0]};
    CHECK(sf_get_glyph_metrics(font, query, 3, &owner, &run) == SF_OK);
    if (run) {
        CHECK(run->count == 3 && run->items[0].id == gids[0] && run->items[2].id == gids[0]);
        const sf_glyph_metrics *a = &run->items[0], *space = &run->items[1];
        CHECK(a->h_advance > 0 && a->bounds_valid && a->bounds.xmin < a->bounds.xmax && a->bounds.ymin < a->bounds.ymax);
        CHECK(a->bounds.ymin == 0.0f && a->bounds.ymax == (float)1493); /* DejaVu Sans cap height */
        CHECK(space->h_advance > 0 && space->bounds.xmin == space->bounds.xmax);
        CHECK(memcmp(&run->items[0], &run->items[2], sizeof run->items[0]) == 0);
    }
    sf_release(owner);
    sf_gid beyond = 0x7FFFFFFF;
    owner = (sf_result *)1;
    CHECK(sf_get_glyph_metrics(font, &beyond, 1, &owner, &run) == SF_RANGE && owner == NULL && run == NULL);
    CHECK(sf_get_glyph_metrics(font, NULL, 0, &owner, &run) == SF_OK && run && run->count == 0);
    sf_release(owner);

    const sf_carets *carets = NULL;
    CHECK(sf_glyph_carets(font, SF_LTR, gids[0], &owner, &carets) == SF_OK && carets && carets->count == 0);
    sf_release(owner);
    CHECK(sf_glyph_carets(font, 0, gids[0], &owner, &carets) == SF_INVALID);
}

static size_t shape_count(sf_font *font, sf_shape_request *rq, sf_status expect)
{
    sf_result *owner = NULL;
    const sf_run *run = NULL;
    sf_status st = sf_shape(font, rq, &owner, &run);
    CHECK(st == expect);
    CHECK((st == SF_OK) == (owner != NULL && run != NULL));
    size_t n = run ? run->count : 0;
    sf_release(owner);
    return n;
}

static void test_shape(sf_font *font)
{
    const char *text = "a ffi b";
    sf_shape_request rq;
    memset(&rq, 0, sizeof rq);
    rq.text = str(text);
    rq.range.end = (uint32_t)rq.text.len;
    rq.direction = SF_LTR;
    rq.script = SF_TAG('L', 'a', 't', 'n');
    rq.language = str("en");
    rq.flags = SF_SHAPE_BOT | SF_SHAPE_EOT;

    sf_result *owner = NULL;
    const sf_run *run = NULL;
    CHECK(sf_shape(font, &rq, &owner, &run) == SF_OK);
    if (run) {
        CHECK(run->direction == SF_LTR && run->count == 5); /* "ffi" becomes one ligature */
        int32_t width = 0;
        for (size_t i = 0; i < run->count; ++i) {
            CHECK(run->glyphs[i].id != 0 && run->glyphs[i].cluster < rq.text.len);
            CHECK(i == 0 || run->glyphs[i - 1].cluster < run->glyphs[i].cluster);
            width += run->glyphs[i].advance.x;
        }
        CHECK(width > 0 && run->count > 2 && run->glyphs[2].cluster == 2 && run->glyphs[3].cluster == 5);
    }
    sf_release(owner);

    /* Turning the ligature off for the whole text, then only for a range that misses it. */
    sf_feature liga = {SF_TAG('l', 'i', 'g', 'a'), 0, {0, UINT32_MAX}};
    rq.features = &liga;
    rq.feature_count = 1;
    CHECK(shape_count(font, &rq, SF_OK) == 7);
    liga.range.end = 1;
    CHECK(shape_count(font, &rq, SF_OK) == 5);
    rq.feature_count = 0;

    /* A subrange keeps absolute clusters. */
    rq.range.start = 2;
    rq.range.end = 5;
    CHECK(sf_shape(font, &rq, &owner, &run) == SF_OK);
    if (run) {
        CHECK(run->count == 1 && run->glyphs[0].cluster == 2);
    }
    sf_release(owner);

    /* Arabic, right to left: visual order, so clusters descend. */
    const char *salam = "\xD8\xB3\xD9\x84\xD8\xA7\xD9\x85";
    sf_shape_request ar = rq;
    ar.text = str(salam);
    ar.range.start = 0;
    ar.range.end = 8;
    ar.direction = SF_RTL;
    ar.script = SF_TAG('A', 'r', 'a', 'b');
    ar.language = str("ar");
    CHECK(sf_shape(font, &ar, &owner, &run) == SF_OK);
    if (run) {
        CHECK(run->direction == SF_RTL && run->count >= 3 && run->count <= 4);
        CHECK(run->count && run->glyphs[0].cluster > run->glyphs[run->count - 1].cluster);
        for (size_t i = 0; i < run->count; ++i) {
            CHECK(run->glyphs[i].id != 0);
        }
    }
    sf_release(owner);

    ar.range.start = 1; /* inside the first two-byte scalar */
    shape_count(font, &ar, SF_INVALID);
    ar.range.start = 0;
    ar.range.end = 9;
    shape_count(font, &ar, SF_RANGE);
    ar.range.end = 8;
    ar.script = 0;
    shape_count(font, &ar, SF_INVALID);
    ar.script = SF_TAG('A', 'r', 'a', 'b');
    ar.flags = SF_SHAPE_PRESERVE_IGNORABLES | SF_SHAPE_REMOVE_IGNORABLES;
    shape_count(font, &ar, SF_INVALID);
    ar.flags = 0;
    ar.cluster_level = 3;
    shape_count(font, &ar, SF_INVALID);

    /* Empty text and empty range are fine. */
    sf_shape_request empty = rq;
    empty.text.len = 0;
    empty.range.start = empty.range.end = 0;
    CHECK(shape_count(font, &empty, SF_OK) == 0);
}

static void test_outline_and_encode(sf_context *ctx, sf_face *face, sf_font *font)
{
    sf_gid a = glyph_for(font, 'A'), space = glyph_for(font, ' ');
    sf_result *owner = NULL;
    const sf_path *path = NULL;
    CHECK(sf_outline(font, a, &owner, &path) == SF_OK);
    if (path) {
        size_t moves = 0, closes = 0;
        CHECK(path->count > 6 && path->fill_rule == SF_NONZERO && path->segments[0].op == SF_MOVE);
        for (size_t i = 0; i < path->count; ++i) {
            moves += path->segments[i].op == SF_MOVE;
            closes += path->segments[i].op == SF_CLOSE;
        }
        CHECK(moves == 2 && closes == 2); /* outer shape and the counter */
    }

    /* The outline we just got can be re-encoded as an arbitrary path. */
    const sf_encoded_run *enc = NULL;
    sf_result *enc_owner = NULL;
    sf_bounds glyph_bounds = {0, 0, 0, 0};
    if (path) {
        CHECK(sf_encode_path(ctx, path, 2048, &enc_owner, &enc) == SF_OK);
        if (enc) {
            CHECK(enc->count == 1 && !enc->items[0].empty && enc->items[0].data.len % 8 == 0);
            glyph_bounds = enc->items[0].bounds;
            CHECK(glyph_bounds.ymin == 0.0f && glyph_bounds.ymax == 1493.0f);
        }
        sf_release(enc_owner);
    }
    sf_release(owner);

    CHECK(sf_outline(font, space, &owner, &path) == SF_OK && path && path->count == 0 && path->segments == NULL);
    sf_release(owner);
    CHECK(sf_outline(font, 0x7FFFFFFF, &owner, &path) == SF_RANGE);

    sf_encode_options cov = {SF_COVERAGE, 0};
    sf_gid gids[3] = {a, space, a};
    sf_bytes format = {NULL, 0};
    char format_copy[128] = {0};
    CHECK(sf_encode_glyphs(font, &cov, gids, 3, &owner, &enc) == SF_OK);
    if (enc) {
        CHECK(enc->count == 3 && enc->encoding.kind == SF_COVERAGE);
        CHECK(enc->encoding.texel_format == SF_RGBA16I && enc->encoding.bytes_per_texel == 8);
        CHECK(contains(enc->encoding.format_id, "hb-gpu-draw/") && contains(enc->encoding.shader_abi, "hb_gpu_draw"));
        const sf_encoded *e = enc->items;
        CHECK(e[0].glyph == a && !e[0].empty && e[0].data.len >= 16 && e[0].data.len % 8 == 0);
        CHECK(e[1].glyph == space && e[1].empty && e[1].data.len == 0);
        CHECK(e[2].data.len == e[0].data.len && e[2].data.data != e[0].data.data &&
              memcmp(e[2].data.data, e[0].data.data, e[0].data.len) == 0);
        CHECK(memcmp(&e[0].bounds, &glyph_bounds, sizeof glyph_bounds) == 0); /* same space as the outline */
        if (enc->encoding.format_id.len < sizeof format_copy) {
            memcpy(format_copy, enc->encoding.format_id.data, enc->encoding.format_id.len);
            format = str(format_copy);
        }
    }
    sf_release(owner);

    /* Paint handles monochrome glyphs as a single foreground layer. */
    sf_encode_options paint = {SF_PAINT, 0};
    char paint_format[128] = {0};
    CHECK(sf_encode_glyphs(font, &paint, gids, 1, &owner, &enc) == SF_OK);
    if (enc) {
        CHECK(enc->encoding.kind == SF_PAINT && contains(enc->encoding.format_id, "hb-gpu-paint/"));
        CHECK(enc->count == 1 && !enc->items[0].empty && enc->items[0].data.len % 8 == 0);
        memcpy(paint_format, enc->encoding.format_id.data, enc->encoding.format_id.len);
    }
    sf_release(owner);
    paint.palette = 3;
    CHECK(sf_encode_glyphs(font, &paint, gids, 1, &owner, &enc) == SF_RANGE && owner == NULL);
    sf_encode_options bad = {9, 0};
    CHECK(sf_encode_glyphs(font, &bad, gids, 1, &owner, &enc) == SF_INVALID);

    /* A font scale too large for the blob's 16-bit coordinates is refused, not wrapped. */
    sf_font_config big = {NULL, 0, 40000, 40000, 0, 0, 0.0f};
    sf_font *big_font = NULL;
    CHECK(sf_open_font(face, &big, &big_font) == SF_OK);
    if (big_font) {
        CHECK(sf_encode_glyphs(big_font, &cov, gids, 1, &owner, &enc) == SF_RANGE && owner == NULL && enc == NULL);
        sf_close_font(big_font);
    }

    /* Arbitrary paths. */
    sf_segment tri[4] = {
        {SF_MOVE, {{0, 0}, {0, 0}, {0, 0}}},
        {SF_LINE, {{100, 0}, {0, 0}, {0, 0}}},
        {SF_QUAD, {{100, 100}, {0, 100}, {0, 0}}},
        {SF_CLOSE, {{0, 0}, {0, 0}, {0, 0}}},
    };
    sf_path p = {tri, 4, SF_NONZERO};
    CHECK(sf_encode_path(ctx, &p, 1000, &owner, &enc) == SF_OK);
    if (enc) {
        const sf_bounds *b = &enc->items[0].bounds;
        CHECK(enc->count == 1 && !enc->items[0].empty && b->xmin == 0 && b->ymin == 0 && b->xmax == 100 && b->ymax == 100);
    }
    sf_release(owner);
    p.count = 3; /* open contour: closed implicitly */
    CHECK(sf_encode_path(ctx, &p, 1000, &owner, &enc) == SF_OK);
    sf_release(owner);
    p.fill_rule = SF_EVENODD;
    CHECK(sf_encode_path(ctx, &p, 1000, &owner, &enc) == SF_UNSUPPORTED && owner == NULL);
    p.fill_rule = SF_NONZERO;
    tri[1].p[0].x = 9000;
    CHECK(sf_encode_path(ctx, &p, 1000, &owner, &enc) == SF_RANGE);
    tri[1].p[0].x = 100;
    sf_path headless = {tri + 1, 2, SF_NONZERO};
    CHECK(sf_encode_path(ctx, &headless, 1000, &owner, &enc) == SF_INVALID);
    sf_path nothing = {NULL, 0, SF_NONZERO};
    CHECK(sf_encode_path(ctx, &nothing, 1000, &owner, &enc) == SF_OK && enc && enc->items[0].empty);
    sf_release(owner);

    /* Shaders for exactly the formats the encoder reported. */
    static const char *const fragment_entry[2] = {"hb_gpu_draw", "hb_gpu_paint"};
    const char *formats[2] = {format_copy, paint_format};
    const sf_bytes *src = NULL;
    for (int f = 0; f < 2; ++f) {
        for (uint32_t lang = SF_GLSL; lang <= SF_WGSL; ++lang) {
            CHECK(sf_shader_source(ctx, str(formats[f]), lang, SF_VERTEX, &owner, &src) == SF_OK);
            CHECK(src && contains(*src, "hb_gpu_dilate"));
            sf_release(owner);
            CHECK(sf_shader_source(ctx, str(formats[f]), lang, SF_FRAGMENT, &owner, &src) == SF_OK);
            CHECK(src && contains(*src, fragment_entry[f]) && contains(*src, "hb_gpu_fetch"));
            sf_release(owner);
        }
    }
    CHECK(sf_shader_source(ctx, format, SF_GLSL, SF_COMPUTE, &owner, &src) == SF_UNSUPPORTED && owner == NULL);
    CHECK(sf_shader_source(ctx, str("hb-gpu-draw/0.0.0/rgba16i"), SF_GLSL, SF_FRAGMENT, &owner, &src) == SF_UNSUPPORTED);
    CHECK(sf_shader_source(ctx, format, 9, SF_FRAGMENT, &owner, &src) == SF_INVALID);
}

static void test_scale(sf_face *face, sf_font *font)
{
    sf_font_config half = {NULL, 0, 1024, 1024, 16, 16, 12.0f};
    sf_font *small = NULL;
    CHECK(sf_open_font(face, &half, &small) == SF_OK);
    sf_font_config negative = {NULL, 0, -1, 0, 0, 0, 0.0f};
    sf_font *none = (sf_font *)1;
    CHECK(sf_open_font(face, &negative, &none) == SF_INVALID && none == NULL);
    if (!small) {
        return;
    }
    sf_gid a = glyph_for(font, 'A');
    sf_result *o1 = NULL, *o2 = NULL;
    const sf_metric_run *full = NULL, *scaled = NULL;
    CHECK(sf_get_glyph_metrics(font, &a, 1, &o1, &full) == SF_OK);
    CHECK(sf_get_glyph_metrics(small, &a, 1, &o2, &scaled) == SF_OK);
    if (full && scaled) {
        int32_t twice = scaled->items[0].h_advance * 2, whole = full->items[0].h_advance;
        CHECK(twice >= whole - 1 && twice <= whole + 1); /* halves round */
    }
    sf_release(o1);
    sf_release(o2);
    sf_close_font(small);
}

static void test_variable(sf_context *ctx, const char *path)
{
    sf_bytes bytes = read_file(path);
    sf_face *face = NULL;
    CHECK(bytes.data && sf_open_face(ctx, bytes, 0, &face) == SF_OK);
    free((void *)bytes.data); /* the face owns its own copy */
    if (!face) {
        return;
    }
    sf_result *owner = NULL;
    const sf_face_info *info = NULL;
    float lo = 0, hi = 0;
    CHECK(sf_get_face_info(face, &owner, &info) == SF_OK);
    if (info) {
        CHECK(info->axis_count >= 1);
        for (size_t i = 0; i < info->axis_count; ++i) {
            CHECK(info->axes[i].minimum <= info->axes[i].default_value && info->axes[i].default_value <= info->axes[i].maximum);
            if (info->axes[i].tag == SF_TAG('w', 'g', 'h', 't')) {
                lo = info->axes[i].minimum;
                hi = info->axes[i].maximum;
            }
        }
        CHECK(lo < hi);
    }
    sf_release(owner);

    sf_variation thin = {SF_TAG('w', 'g', 'h', 't'), lo}, black = {SF_TAG('w', 'g', 'h', 't'), hi};
    sf_font_config c1 = {&thin, 1, 0, 0, 0, 0, 0.0f}, c2 = {&black, 1, 0, 0, 0, 0, 0.0f};
    sf_font *f1 = NULL, *f2 = NULL;
    CHECK(sf_open_font(face, &c1, &f1) == SF_OK && sf_open_font(face, &c2, &f2) == SF_OK);
    sf_close_face(face); /* fonts keep the face alive */
    if (f1 && f2) {
        sf_metrics m;
        CHECK(sf_font_metrics(f1, &m) == SF_OK);
        CHECK(m.x_height.present && m.cap_height.present && m.x_height.value > 0 && m.x_height.value < m.cap_height.value);
        sf_gid g = glyph_for(f1, 'H');
        sf_result *o1 = NULL, *o2 = NULL;
        const sf_metric_run *m1 = NULL, *m2 = NULL;
        CHECK(sf_get_glyph_metrics(f1, &g, 1, &o1, &m1) == SF_OK && sf_get_glyph_metrics(f2, &g, 1, &o2, &m2) == SF_OK);
        if (m1 && m2) {
            CHECK(m1->items[0].h_advance < m2->items[0].h_advance); /* heavier is wider */
        }
        sf_release(o1);
        sf_release(o2);
        /* Variations reach the GPU encoder too. */
        sf_encode_options cov = {SF_COVERAGE, 0};
        const sf_encoded_run *e1 = NULL, *e2 = NULL;
        CHECK(sf_encode_glyphs(f1, &cov, &g, 1, &o1, &e1) == SF_OK && sf_encode_glyphs(f2, &cov, &g, 1, &o2, &e2) == SF_OK);
        if (e1 && e2) {
            CHECK(e1->items[0].bounds.xmax < e2->items[0].bounds.xmax);
        }
        sf_release(o1);
        sf_release(o2);
    }
    sf_close_font(f1);
    sf_close_font(f2);
}

int main(void)
{
    const char *font_path = getenv("SHRINE_TEST_FONT");
    const char *variable_path = getenv("SHRINE_TEST_VARIABLE_FONT");
    if (!font_path || !*font_path) {
        fprintf(stderr, "SHRINE_TEST_FONT not set; skipping\n");
        return 77;
    }
    sf_bytes bytes = read_file(font_path);
    if (!bytes.data) {
        fprintf(stderr, "cannot read %s\n", font_path);
        return 1;
    }

    sf_context *ctx = NULL;
    CHECK(sf_create(NULL) == SF_INVALID);
    CHECK(sf_create(&ctx) == SF_OK && ctx != NULL);
    if (!ctx) {
        return 1;
    }
    sf_bytes id = sf_build_id(ctx);
    CHECK(id.len > 0 && contains(id, "harfbuzz/") && contains(id, "hb-gpu"));

    sf_face *face = NULL;
    test_face(ctx, bytes, &face);
    memset((void *)bytes.data, 0xAA, bytes.len); /* faces copy their bytes */
    free((void *)bytes.data);

    sf_font *font = NULL;
    if (face) {
        CHECK(sf_open_font(face, NULL, &font) == SF_OK && font != NULL);
    }
    if (font) {
        test_metrics(font);
        test_shape(font);
        test_outline_and_encode(ctx, face, font);
        test_scale(face, font);
    }
    sf_close_font(font);
    sf_close_face(face);
    if (variable_path && *variable_path) {
        test_variable(ctx, variable_path);
    }
    sf_destroy(ctx);
    sf_release(NULL);

    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("shrine font: all checks passed%s\n", variable_path && *variable_path ? "" : " [no variable font]");
    return 0;
}
