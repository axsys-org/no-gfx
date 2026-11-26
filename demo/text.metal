// Text shader for the nogfx demo: one instanced quad per glyph, coverage computed in the fragment
// shader by HarfBuzz-GPU from the glyph's encoded blob.
//
// hb_gpu_vertex.msl.inc / hb_gpu_fragment.msl.inc are written at build time by shrine_shader_dump from
// sf_shader_source(), so they always match the encoder the demo links against.
#include <metal_stdlib>
using namespace metal;

#include "hb_gpu_vertex.msl.inc"
#include "hb_gpu_fragment.msl.inc"

// Mirrors gpu_glyph in demo.c (plain C layout; reached through a pointer).
struct Glyph
{
    float2 origin; // glyph origin in framebuffer pixels, y down
    float scale;   // pixels per font unit
    uint loc;      // texel offset of the glyph's blob in the atlas
    float4 bounds; // xmin, ymin, xmax, ymax in font units, y up
    float4 color;
};

// Mirrors gpu_root in demo.c (NoGraphicsAPI root layout: 16-byte multiple).
struct Root
{
    const device Glyph* glyphs;
    const device short4* atlas;
    float2 viewport; // framebuffer size in pixels
    float2 pad;
};

struct Varyings
{
    float4 position [[position]];
    float2 texcoord;
    float4 color [[flat]];
    uint loc [[flat]];
};

[[vertex]] Varyings text_vertex(uint vertex_id [[vertex_id]], uint instance_id [[instance_id]], constant Root& root [[buffer(0)]])
{
    const Glyph glyph = root.glyphs[instance_id];

    // Two triangles: corners (0,0) (1,0) (0,1) / (0,1) (1,0) (1,1).
    const uint corner_index[6] = {0, 1, 2, 2, 1, 3};
    const uint corner = corner_index[vertex_id % 6];
    const float2 c = float2(float(corner & 1u), float(corner >> 1u));

    float2 texcoord = mix(glyph.bounds.xy, glyph.bounds.zw, c);
    float2 position = glyph.origin + float2(texcoord.x, -texcoord.y) * glyph.scale;
    // Outward normal in pixel space; y is flipped relative to the font's y-up corner.
    const float2 normal = float2(c.x * 2.0 - 1.0, 1.0 - c.y * 2.0);
    const float inv = 1.0 / glyph.scale;

    // Pixels to clip space. NoGraphicsAPI keeps Vulkan's convention: clip-space y points down.
    const float4x4 projection = float4x4(float4(2.0 / root.viewport.x, 0.0, 0.0, 0.0),
                                         float4(0.0, 2.0 / root.viewport.y, 0.0, 0.0),
                                         float4(0.0, 0.0, 1.0, 0.0),
                                         float4(-1.0, -1.0, 0.0, 1.0));
    // Grow the quad by half a pixel so antialiased edges are not clipped by it.
    hb_gpu_dilate(position, texcoord, normal, float4(inv, 0.0, 0.0, -inv), projection, root.viewport);

    Varyings out;
    out.position = projection * float4(position, 0.0, 1.0);
    out.texcoord = texcoord;
    out.color = glyph.color;
    out.loc = glyph.loc;
    return out;
}

[[fragment]] float4 text_fragment(Varyings in [[stage_in]], constant Root& root [[buffer(0)]])
{
    const float coverage = hb_gpu_draw(in.texcoord, in.loc, root.atlas);
    return float4(in.color.rgb, in.color.a * coverage);
}
