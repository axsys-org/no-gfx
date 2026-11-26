#ifndef SHRINE_FONT_H
#define SHRINE_FONT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* v0: functional HarfBuzz / HarfBuzz-GPU adapter. No GPU resources.
 * All calls are synchronous; dispatch expensive work on actor workers.
 * A context and its handles are thread-confined unless externally serialized.
 * Inputs are borrowed for the call, except face bytes which are copied.
 * Output spans are immutable and owned by sf_result until released.
 * Failed calls leave output pointers NULL and produce no result.
 * Empty spans may have NULL data. Destroy all handles/results before context.
 */
#define SF_ABI_VERSION 1u
#define SF_TAG(a,b,c,d) (((uint32_t)(uint8_t)(a)<<24) | \
                        ((uint32_t)(uint8_t)(b)<<16) | \
                        ((uint32_t)(uint8_t)(c)<<8) | (uint32_t)(uint8_t)(d))

typedef struct sf_context sf_context;
typedef struct sf_face sf_face;
typedef struct sf_font sf_font;
typedef struct sf_result sf_result;
typedef uint32_t sf_tag;
typedef uint32_t sf_gid;
typedef int32_t sf_status;
enum {
    SF_OK = 0, SF_INVALID = 1, SF_UNSUPPORTED = 2,
    SF_NOMEM = 3, SF_RANGE = 4, SF_FAILED = 5
};

typedef struct { const uint8_t *data; size_t len; } sf_bytes;
typedef struct { uint32_t start, end; } sf_range; /* half-open */
typedef struct { int32_t x, y; } sf_point;
typedef struct { float x, y; } sf_vec;
/* Ordered min/max, y-up; never signed width/height. */
typedef struct { float xmin, ymin, xmax, ymax; } sf_bounds;
typedef struct { uint32_t present; int32_t value; } sf_optional_int;

/* All strings are UTF-8. Tags are OpenType four-byte tags.
 * build_id identifies the exact implementation/configuration for memoization;
 * borrowed from context. Persist it with derived values, not native handles. */
sf_status sf_create(sf_context **out);
void sf_destroy(sf_context *ctx);
sf_bytes sf_build_id(const sf_context *ctx);
void sf_release(sf_result *result);

/* Faces own font bytes; fonts retain their face independently. */
sf_status sf_open_face(sf_context *ctx, sf_bytes bytes, uint32_t index,
                       sf_face **out);
void sf_close_face(sf_face *face);

typedef struct { sf_tag tag; float value; } sf_variation;
typedef struct {
    const sf_variation *variations;
    size_t variation_count;
    int32_t xscale, yscale; /* positive; 0 selects units-per-em */
    uint32_t xppem, yppem; /* 0 = unspecified */
    float ptem; /* 0 = unspecified */
} sf_font_config;
sf_status sf_open_font(sf_face *face, const sf_font_config *config,
                       sf_font **out);
void sf_close_font(sf_font *font);

/* All result-bearing calls return an owner and a typed view into that owner.
 * Both output pointers are required; release only the owner, never its spans. */
typedef struct {
    sf_tag tag;
    float minimum, default_value, maximum;
} sf_axis;
enum {
    SF_FACE_OUTLINES = 1u << 0, SF_FACE_COLR = 1u << 1,
    SF_FACE_BITMAP = 1u << 2, SF_FACE_SVG = 1u << 3
};
typedef struct {
    uint32_t upem, glyph_count, render_flags;
    sf_bytes family, style;
    const sf_axis *axes;
    size_t axis_count;
    const sf_tag *features;
    size_t feature_count;
    const sf_tag *scripts;
    size_t script_count;
} sf_face_info;
/* Unicode scalar ranges, inclusive endpoints, sorted and disjoint. */
typedef struct { uint32_t first, last; } sf_unicode_range;
typedef struct { const sf_unicode_range *ranges; size_t count; } sf_coverage;
sf_status sf_get_face_info(sf_face *, sf_result **owner,
                           const sf_face_info **out);
sf_status sf_face_coverage(sf_face *, sf_result **owner,
                           const sf_coverage **out);
/* Absent table returns SF_UNSUPPORTED. */
sf_status sf_face_table(sf_face *, sf_tag, sf_result **owner,
                        const sf_bytes **out);

/* Metrics and shaped positions use configured font scale, y-up.
 * Ascender/descent are signed coordinates, not unsigned distances. */
typedef struct {
    uint32_t horizontal_valid, vertical_valid;
    int32_t h_ascent, h_descent, h_gap;
    int32_t v_ascent, v_descent, v_gap;
    sf_optional_int cap_height, x_height;
    sf_optional_int underline_position, underline_thickness;
    sf_optional_int strikeout_position, strikeout_thickness;
} sf_metrics;
typedef struct {
    sf_gid id;
    int32_t h_advance, v_advance;
    uint32_t h_origin_valid, v_origin_valid, bounds_valid;
    sf_point h_origin, v_origin;
    sf_bounds bounds;
} sf_glyph_metrics;
typedef struct { const sf_glyph_metrics *items; size_t count; } sf_metric_run;
sf_status sf_font_metrics(sf_font *, sf_metrics *out);
/* Output order matches input, including duplicates. */
sf_status sf_get_glyph_metrics(sf_font *, const sf_gid *, size_t count,
                               sf_result **owner, const sf_metric_run **out);

enum { SF_LTR = 1, SF_RTL, SF_TTB, SF_BTT };
typedef struct { const int32_t *positions; size_t count; } sf_carets;
sf_status sf_glyph_carets(sf_font *, uint32_t direction, sf_gid,
                          sf_result **owner, const sf_carets **out);
/* Nominal mapping, including optional variation selector (0 = none).
 * Output 0 denotes missing glyph. Useful for fallback without shaping. */
typedef struct { uint32_t scalar, selector; } sf_character;
sf_status sf_map_glyphs(sf_font *, const sf_character *, size_t count,
                        sf_gid *out);

/* Shape a UTF-8 subrange with the rest of the supplied text as context.
 * All ranges and clusters are absolute byte offsets into text; endpoints
 * must be UTF-8 boundaries. Feature end UINT32_MAX means end of text.
 * BOT/EOT describe actual paragraph boundaries, not just range boundaries.
 * Output is in HarfBuzz buffer order, not logical character order.
 */
typedef struct { sf_tag tag; uint32_t value; sf_range range; } sf_feature;
enum {
    SF_SHAPE_BOT = 1u << 0, SF_SHAPE_EOT = 1u << 1,
    SF_SHAPE_PRESERVE_IGNORABLES = 1u << 2,
    SF_SHAPE_REMOVE_IGNORABLES = 1u << 3,
    SF_SHAPE_UNSAFE_CONCAT = 1u << 4
};
enum { SF_CLUSTER_GRAPHEMES = 0, SF_CLUSTER_CHARACTERS = 1,
       SF_CLUSTER_NONMONOTONE = 2 };
typedef struct {
    sf_bytes text;
    sf_range range;
    uint32_t direction;
    sf_tag script; /* ISO 15924, e.g. SF_TAG('L','a','t','n') */
    sf_bytes language; /* BCP 47 */
    const sf_feature *features;
    size_t feature_count;
    uint32_t flags, cluster_level;
} sf_shape_request;
enum { SF_GLYPH_UNSAFE_BREAK = 1u << 0, SF_GLYPH_UNSAFE_CONCAT = 1u << 1 };
typedef struct {
    sf_gid id;
    uint32_t cluster;
    sf_point advance, offset;
    uint32_t flags;
} sf_glyph;
typedef struct { const sf_glyph *glyphs; size_t count; uint32_t direction; } sf_run;
sf_status sf_shape(sf_font *, const sf_shape_request *,
                   sf_result **owner, const sf_run **out);

/* Paths are filled contours, y-up. Coordinates are finite floats.
 * Move/Line use p[0]; Quad uses control,end; Cubic uses c1,c2,end.
 * Close uses no points. Outline coordinates use configured font scale.
 * Open contours are implicitly closed for filling. */
enum { SF_MOVE = 1, SF_LINE, SF_QUAD, SF_CUBIC, SF_CLOSE };
enum { SF_NONZERO = 1, SF_EVENODD };
typedef struct { uint32_t op; sf_vec p[3]; } sf_segment;
typedef struct { const sf_segment *segments; size_t count; uint32_t fill_rule; } sf_path;
sf_status sf_outline(sf_font *, sf_gid, sf_result **owner, const sf_path **out);

/* GPU encoding is versioned data, not a resource handle.
 * The format identifier binds encoder configuration and compatible shader ABI.
 * Consumers must not assume stability across releases or interpret the blob
 * without its matching format descriptor. An unsupported path/fill rule or
 * color glyph format is an explicit error, not a silent approximation. */
enum { SF_COVERAGE = 1, SF_PAINT };
enum { SF_RGBA16I = 1 }; /* signed 16-bit channels, little-endian on wire */
typedef struct {
    uint32_t kind;
    uint32_t palette; /* paint only */
} sf_encode_options;
typedef struct {
    sf_bytes format_id;
    uint32_t kind, texel_format, bytes_per_texel;
    /* Versioned description of shader entrypoints and data/resource layout. */
    sf_bytes shader_abi;
} sf_encoding_info;
typedef struct {
    sf_gid glyph; /* ignored for arbitrary paths */
    sf_bounds bounds;
    uint32_t empty;
    sf_bytes data;
} sf_encoded;
typedef struct {
    sf_encoding_info encoding;
    const sf_encoded *items;
    size_t count;
} sf_encoded_run;
/* Bounds and blob coordinates are in the same font-scale space as outline.
 * One independently addressable blob per input glyph; order preserved.
 * Palette/foreground behavior is specified by shader_abi. */
sf_status sf_encode_glyphs(sf_font *, const sf_encode_options *,
                           const sf_gid *, size_t count,
                           sf_result **owner, const sf_encoded_run **out);
/* Coverage only in v0. units_per_em defines encoder quantization scale.
 * Implementations may reject unsupported precision or coordinate ranges. */
sf_status sf_encode_path(sf_context *, const sf_path *, uint32_t units_per_em,
                         sf_result **owner, const sf_encoded_run **out);

enum { SF_GLSL = 1, SF_MSL, SF_HLSL, SF_WGSL };
enum { SF_VERTEX = 1, SF_FRAGMENT, SF_COMPUTE, SF_SHADER_LIBRARY };
/* Returns source for an exact encoding format, not necessarily a complete
 * standalone shader; shader_abi describes integration obligations. */
sf_status sf_shader_source(sf_context *, sf_bytes format_id,
                           uint32_t language, uint32_t stage,
                           sf_result **owner, const sf_bytes **out);

#ifdef __cplusplus
}
#endif
#endif /* SHRINE_FONT_H */
