/*
 * nogfx - C99 bindings for sebbbi/NoGraphicsAPI.
 *
 * Every function here forwards 1:1 to the `gpu::` function of the same name, and every struct is
 * layout-identical to its C++ counterpart (checked at compile time in src/nogfx.cpp), so nothing is
 * copied or translated on the way through. The upstream header NoGraphicsAPI/NoGraphicsAPI.hpp is the
 * authoritative statement of threading, lifetime and synchronization rules; the comments here only
 * repeat the points that are easy to trip over.
 *
 * IMPORTANT - defaults. The C++ API relies on default member initializers, which C does not have, and
 * NOGFX_FORMAT_UNDEFINED is *not* zero. Never zero-initialize a desc struct. Start from the matching
 * nogfx_default_*() function and override fields:
 *
 *     nogfx_device_desc desc = nogfx_default_device_desc();
 *     desc.timestamp_query_count = 0;
 *
 * Functions taking a `const nogfx_*_desc*` that has a default in C++ accept NULL to mean "defaults".
 *
 * Backend: Metal 4 on Apple platforms (macOS/iOS 26+), Vulkan 1.4 elsewhere.
 */
#ifndef NOGFX_H
#define NOGFX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if defined(NOGFX_STATIC)
#define NOGFX_API
#elif defined(_WIN32)
#if defined(NOGFX_BUILD)
#define NOGFX_API __declspec(dllexport)
#else
#define NOGFX_API __declspec(dllimport)
#endif
#else
#define NOGFX_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Opaque handles ---------------------------------------------------------------------------- */

typedef struct nogfx_device nogfx_device;
typedef struct nogfx_command_pool nogfx_command_pool;
typedef struct nogfx_command_buffer nogfx_command_buffer;
typedef struct nogfx_texture nogfx_texture;
typedef struct nogfx_render_view nogfx_render_view;
typedef struct nogfx_pso nogfx_pso;
typedef struct nogfx_timeline_semaphore nogfx_timeline_semaphore;
typedef struct nogfx_gpu_heap_owner nogfx_gpu_heap_owner;
typedef struct nogfx_texture_heap_owner nogfx_texture_heap_owner;
typedef struct nogfx_texture_descriptor_heap nogfx_texture_descriptor_heap;
typedef struct nogfx_sampler_descriptor_heap nogfx_sampler_descriptor_heap;

/* ---- Enums ------------------------------------------------------------------------------------- */
/* Enum types are fixed-width integer typedefs so struct layout matches the C++ `enum class : T`. */

typedef uint8_t nogfx_error;
enum
{
    NOGFX_ERROR_NONE,
    NOGFX_ERROR_UNSUPPORTED,
    NOGFX_ERROR_DEVICE_LOST,
    NOGFX_ERROR_DRIVER_ERROR,
    NOGFX_ERROR_OUT_OF_MEMORY
};

typedef uint8_t nogfx_memory_type;
enum
{
    NOGFX_MEMORY_TYPE_CPU_VISIBLE,
    NOGFX_MEMORY_TYPE_GPU_ONLY,
    NOGFX_MEMORY_TYPE_READBACK
};

typedef uint8_t nogfx_format;
enum
{
    NOGFX_FORMAT_R8_SRGB,
    NOGFX_FORMAT_RG8_SRGB,
    NOGFX_FORMAT_RGBA8_SRGB,
    NOGFX_FORMAT_BGRA8_SRGB,

    NOGFX_FORMAT_RGBA4_UNORM,
    NOGFX_FORMAT_R5G5B5A1_UNORM,
    NOGFX_FORMAT_R5G6B5_UNORM,

    NOGFX_FORMAT_R8_UNORM,
    NOGFX_FORMAT_RG8_UNORM,
    NOGFX_FORMAT_RGBA8_UNORM,
    NOGFX_FORMAT_BGRA8_UNORM,
    NOGFX_FORMAT_R16_UNORM,
    NOGFX_FORMAT_RG16_UNORM,
    NOGFX_FORMAT_RGBA16_UNORM,

    NOGFX_FORMAT_R8_UINT,
    NOGFX_FORMAT_RG8_UINT,
    NOGFX_FORMAT_RGBA8_UINT,
    NOGFX_FORMAT_BGRA8_UINT,
    NOGFX_FORMAT_R16_UINT,
    NOGFX_FORMAT_RG16_UINT,
    NOGFX_FORMAT_RGBA16_UINT,
    NOGFX_FORMAT_R32_UINT,
    NOGFX_FORMAT_RG32_UINT,
    NOGFX_FORMAT_RGBA32_UINT,

    NOGFX_FORMAT_R16_FLOAT,
    NOGFX_FORMAT_RG16_FLOAT,
    NOGFX_FORMAT_RGBA16_FLOAT,
    NOGFX_FORMAT_R32_FLOAT,
    NOGFX_FORMAT_RG32_FLOAT,
    NOGFX_FORMAT_RGBA32_FLOAT,

    NOGFX_FORMAT_RGB10A2_UNORM,
    NOGFX_FORMAT_RG11B10_FLOAT,

    NOGFX_FORMAT_D16_UNORM,
    NOGFX_FORMAT_D24_UNORM_S8_UINT,
    NOGFX_FORMAT_D32_FLOAT,
    NOGFX_FORMAT_S8_UINT,
    NOGFX_FORMAT_D32_FLOAT_S8_UINT,

    NOGFX_FORMAT_EAC_RG,
    NOGFX_FORMAT_ASTC_4X4_SRGB,
    NOGFX_FORMAT_ASTC_4X4_UNORM,
    NOGFX_FORMAT_BC3_SRGB,
    NOGFX_FORMAT_BC3_UNORM,
    NOGFX_FORMAT_BC5_RG,
    NOGFX_FORMAT_BC6H_UFLOAT,
    NOGFX_FORMAT_BC6H_SFLOAT,
    NOGFX_FORMAT_BC7_SRGB,
    NOGFX_FORMAT_BC7_UNORM,

    NOGFX_FORMAT_UNDEFINED /* Always last, and therefore nonzero. */
};

typedef uint8_t nogfx_texture_type;
enum
{
    NOGFX_TEXTURE_TYPE_1D,
    NOGFX_TEXTURE_TYPE_2D,
    NOGFX_TEXTURE_TYPE_3D,
    NOGFX_TEXTURE_TYPE_CUBE,
    NOGFX_TEXTURE_TYPE_2D_ARRAY,
    NOGFX_TEXTURE_TYPE_CUBE_ARRAY
};

/* Bit flags; combine with |. */
typedef uint32_t nogfx_texture_usage;
enum
{
    NOGFX_TEXTURE_USAGE_NONE = 0,
    NOGFX_TEXTURE_USAGE_SAMPLED = 1 << 0,
    NOGFX_TEXTURE_USAGE_STORAGE = 1 << 1,
    NOGFX_TEXTURE_USAGE_COLOR_ATTACHMENT = 1 << 2,
    NOGFX_TEXTURE_USAGE_DEPTH_STENCIL_ATTACHMENT = 1 << 3,
    NOGFX_TEXTURE_USAGE_TRANSFER_SOURCE = 1 << 4,
    NOGFX_TEXTURE_USAGE_TRANSFER_DESTINATION = 1 << 5
};

typedef uint8_t nogfx_texture_descriptor_type;
enum
{
    NOGFX_TEXTURE_DESCRIPTOR_TYPE_SAMPLED,
    NOGFX_TEXTURE_DESCRIPTOR_TYPE_STORAGE
};

typedef uint8_t nogfx_texture_aspect;
enum
{
    NOGFX_TEXTURE_ASPECT_AUTOMATIC,
    NOGFX_TEXTURE_ASPECT_COLOR,
    NOGFX_TEXTURE_ASPECT_DEPTH,
    NOGFX_TEXTURE_ASPECT_STENCIL
};

typedef uint8_t nogfx_filter;
enum
{
    NOGFX_FILTER_NEAREST,
    NOGFX_FILTER_LINEAR
};

typedef uint8_t nogfx_address_mode;
enum
{
    NOGFX_ADDRESS_MODE_REPEAT,
    NOGFX_ADDRESS_MODE_MIRRORED_REPEAT,
    NOGFX_ADDRESS_MODE_CLAMP_TO_EDGE
};

typedef uint8_t nogfx_compare_op;
enum
{
    NOGFX_COMPARE_OP_NEVER,
    NOGFX_COMPARE_OP_LESS,
    NOGFX_COMPARE_OP_EQUAL,
    NOGFX_COMPARE_OP_LESS_EQUAL,
    NOGFX_COMPARE_OP_GREATER,
    NOGFX_COMPARE_OP_NOT_EQUAL,
    NOGFX_COMPARE_OP_GREATER_EQUAL,
    NOGFX_COMPARE_OP_ALWAYS
};

typedef uint8_t nogfx_cull_mode;
enum
{
    NOGFX_CULL_MODE_NONE,
    NOGFX_CULL_MODE_CLOCKWISE,
    NOGFX_CULL_MODE_COUNTER_CLOCKWISE
};

typedef uint8_t nogfx_blend_factor;
enum
{
    NOGFX_BLEND_FACTOR_ZERO,
    NOGFX_BLEND_FACTOR_ONE,
    NOGFX_BLEND_FACTOR_SOURCE_COLOR,
    NOGFX_BLEND_FACTOR_ONE_MINUS_SOURCE_COLOR,
    NOGFX_BLEND_FACTOR_DESTINATION_COLOR,
    NOGFX_BLEND_FACTOR_ONE_MINUS_DESTINATION_COLOR,
    NOGFX_BLEND_FACTOR_SOURCE_ALPHA,
    NOGFX_BLEND_FACTOR_ONE_MINUS_SOURCE_ALPHA,
    NOGFX_BLEND_FACTOR_DESTINATION_ALPHA,
    NOGFX_BLEND_FACTOR_ONE_MINUS_DESTINATION_ALPHA,
    NOGFX_BLEND_FACTOR_SOURCE_ALPHA_SATURATE
};

typedef uint8_t nogfx_blend_op;
enum
{
    NOGFX_BLEND_OP_ADD,
    NOGFX_BLEND_OP_SUBTRACT,
    NOGFX_BLEND_OP_REVERSE_SUBTRACT,
    NOGFX_BLEND_OP_MINIMUM,
    NOGFX_BLEND_OP_MAXIMUM
};

typedef uint8_t nogfx_index_type;
enum
{
    NOGFX_INDEX_TYPE_UINT16,
    NOGFX_INDEX_TYPE_UINT32
};

typedef uint8_t nogfx_load_op;
enum
{
    NOGFX_LOAD_OP_LOAD,
    NOGFX_LOAD_OP_CLEAR,
    NOGFX_LOAD_OP_DISCARD
};

typedef uint8_t nogfx_store_op;
enum
{
    NOGFX_STORE_OP_STORE,
    NOGFX_STORE_OP_DISCARD
};

typedef uint8_t nogfx_stencil_op;
enum
{
    NOGFX_STENCIL_OP_KEEP,
    NOGFX_STENCIL_OP_ZERO,
    NOGFX_STENCIL_OP_REPLACE,
    NOGFX_STENCIL_OP_INCREMENT_CLAMP,
    NOGFX_STENCIL_OP_DECREMENT_CLAMP,
    NOGFX_STENCIL_OP_INVERT,
    NOGFX_STENCIL_OP_INCREMENT_WRAP,
    NOGFX_STENCIL_OP_DECREMENT_WRAP
};

/* Pipeline stages, 64-bit bit flags; combine with |. See the upstream header for barrier scope rules. */
typedef uint64_t nogfx_stage;
#define NOGFX_STAGE_NONE ((nogfx_stage)0)
#define NOGFX_STAGE_INDIRECT ((nogfx_stage)1 << 0)
#define NOGFX_STAGE_INDEX_INPUT ((nogfx_stage)1 << 1)
#define NOGFX_STAGE_VERTEX ((nogfx_stage)1 << 2)
#define NOGFX_STAGE_TASK ((nogfx_stage)1 << 3)
#define NOGFX_STAGE_MESH ((nogfx_stage)1 << 4)
#define NOGFX_STAGE_DEPTH_STENCIL_TESTS ((nogfx_stage)1 << 5)
#define NOGFX_STAGE_FRAGMENT ((nogfx_stage)1 << 6)
#define NOGFX_STAGE_COLOR_OUTPUT ((nogfx_stage)1 << 7)
#define NOGFX_STAGE_COMPUTE ((nogfx_stage)1 << 8)
#define NOGFX_STAGE_TRANSFER ((nogfx_stage)1 << 9)
#define NOGFX_STAGE_HOST ((nogfx_stage)1 << 10)         /* Barrier destination only, paired with HOST_READ. */
#define NOGFX_STAGE_ALL_COMMANDS ((nogfx_stage)1 << 11) /* All GPU command stages; excludes host. */

typedef uint64_t nogfx_access;
#define NOGFX_ACCESS_NONE ((nogfx_access)0)
#define NOGFX_ACCESS_TRANSFER_READ ((nogfx_access)1 << 0)
#define NOGFX_ACCESS_TRANSFER_WRITE ((nogfx_access)1 << 1)
#define NOGFX_ACCESS_SHADER_READ ((nogfx_access)1 << 2)
#define NOGFX_ACCESS_SHADER_WRITE ((nogfx_access)1 << 3)
#define NOGFX_ACCESS_COLOR_READ ((nogfx_access)1 << 4)
#define NOGFX_ACCESS_COLOR_WRITE ((nogfx_access)1 << 5)
#define NOGFX_ACCESS_DEPTH_STENCIL_READ ((nogfx_access)1 << 6)
#define NOGFX_ACCESS_DEPTH_STENCIL_WRITE ((nogfx_access)1 << 7)
#define NOGFX_ACCESS_INDIRECT_READ ((nogfx_access)1 << 8)
#define NOGFX_ACCESS_INDEX_READ ((nogfx_access)1 << 9)
#define NOGFX_ACCESS_HOST_READ ((nogfx_access)1 << 10)
#define NOGFX_ACCESS_DESCRIPTOR_READ ((nogfx_access)1 << 11)

typedef uint32_t nogfx_color_space;
enum
{
    NOGFX_COLOR_SPACE_SRGB,
    NOGFX_COLOR_SPACE_EXTENDED_SRGB_LINEAR
};

typedef uint32_t nogfx_rendering_flags;
enum
{
    NOGFX_RENDERING_FLAGS_NONE = 0,
    NOGFX_RENDERING_FLAGS_SUSPENDING = 2,
    NOGFX_RENDERING_FLAGS_RESUMING = 4
};

/* Not part of upstream: which backend this build of the library uses. */
typedef enum nogfx_backend
{
    NOGFX_BACKEND_VULKAN,
    NOGFX_BACKEND_METAL
} nogfx_backend;

/* ---- Structs ----------------------------------------------------------------------------------- */

typedef struct nogfx_uint32x2
{
    uint32_t x, y;
} nogfx_uint32x2;

typedef struct nogfx_uint32x3
{
    uint32_t x, y, z;
} nogfx_uint32x3;

typedef struct nogfx_size_align
{
    uint64_t size;
    uint64_t align;
} nogfx_size_align;

typedef struct nogfx_gpu_range
{
    void* gpu;
    uint64_t size;
} nogfx_gpu_range;

typedef struct nogfx_gpu_cpu_range
{
    uint8_t* cpu;
    uint8_t* gpu;
    uint64_t size; /* Bytes. */
} nogfx_gpu_cpu_range;

/* Copies alias the same allocation. Pass one unchanged copy to nogfx_destroy_gpu_heap exactly once. */
typedef struct nogfx_gpu_heap
{
    nogfx_gpu_cpu_range range;
    const nogfx_gpu_heap_owner* owner;
} nogfx_gpu_heap;

/* Copies alias the same allocation. Pass one unchanged copy to nogfx_destroy_texture_heap exactly once. */
typedef struct nogfx_texture_heap
{
    uint64_t size;
    const nogfx_texture_heap_owner* owner;
} nogfx_texture_heap;

typedef struct nogfx_timeline_point
{
    nogfx_timeline_semaphore* semaphore;
    uint64_t value;
} nogfx_timeline_point;

typedef struct nogfx_submit_desc
{
    nogfx_command_buffer* const* commands;
    size_t command_count;
    const nogfx_timeline_point* waits; /* GPU waits cover all command stages. */
    size_t wait_count;
    nogfx_timeline_point completion; /* Required for every submission. */
} nogfx_submit_desc;

typedef struct nogfx_texture_format_info
{
    nogfx_uint32x2 block_extent;
    uint32_t bytes_per_block;
    bool depth;
    bool stencil;
} nogfx_texture_format_info;

typedef struct nogfx_device_caps
{
    const char* device_name;
    /* Flat queue indices: general first, then compute-only, then copy-only. Queue zero supports presentation. */
    uint32_t queue_count;
    uint32_t general_queue_count;
    uint32_t compute_queue_count;
    uint32_t copy_queue_count;
    nogfx_uint32x3 copy_texture_granularity;
    uint64_t max_push_data_size;
    uint64_t texture_heap_alignment;
    float timestamp_period_ns;         /* Zero when profiling is unavailable. */
    uint32_t sub_texel_precision_bits;
    bool texture_compression_bc;
    bool texture_compression_astc;
    bool storage_input_output16;
    bool indirect_mesh_draw;
} nogfx_device_caps;

typedef struct nogfx_device_desc
{
    void* window; /* HWND on Windows; CAMetalLayer* on macOS/iOS. NULL creates a headless device. */
    nogfx_format swapchain_format;
    nogfx_color_space swapchain_color_space;
    uint32_t desired_swapchain_image_count;
    bool steam_overlay_compatibility; /* macOS only. */
    uint32_t desired_queue_count;     /* General graphics + compute queues; must be nonzero. */
    uint32_t desired_compute_queue_count;
    uint32_t desired_copy_queue_count;
    uint32_t timestamp_query_count; /* Per command buffer; zero disables timestamps. */
} nogfx_device_desc;

typedef struct nogfx_device_init
{
    nogfx_device* device;
    nogfx_error error;
} nogfx_device_init;

typedef struct nogfx_swapchain_frame
{
    nogfx_render_view* render_view; /* NULL while the drawable extent is zero. */
    nogfx_uint32x2 extent;
} nogfx_swapchain_frame;

typedef struct nogfx_texture_desc
{
    nogfx_texture_type type;
    nogfx_uint32x3 extent;
    uint32_t mip_levels;
    uint32_t layer_count; /* Array layers; cube faces are individual layers. */
    nogfx_format format;
    bool mutable_format;
    nogfx_texture_usage usage;
} nogfx_texture_desc;

typedef struct nogfx_render_view_desc
{
    uint32_t mip_level;
    uint32_t slice;
} nogfx_render_view_desc;

typedef struct nogfx_texture_descriptor_desc
{
    nogfx_format format;         /* UNDEFINED inherits the texture format. */
    nogfx_texture_aspect aspect; /* AUTOMATIC selects color, or depth before stencil. */
    uint32_t base_mip;
    uint32_t mip_count;   /* Zero selects every remaining mip level. */
    uint32_t base_layer;
    uint32_t layer_count; /* Zero selects every remaining layer. */
} nogfx_texture_descriptor_desc;

typedef struct nogfx_texture_copy_desc
{
    uint32_t mip_level;
    uint32_t base_slice;
    uint32_t slice_count;       /* Zero selects every remaining physical slice. */
    nogfx_uint32x3 offset;
    nogfx_uint32x3 extent;      /* Zero components select the remaining mip extent. */
    uint64_t row_pitch_bytes;   /* Zero is tightly packed. */
    uint64_t slice_pitch_bytes; /* Zero is tightly packed. */
} nogfx_texture_copy_desc;

typedef struct nogfx_sampler_desc
{
    nogfx_filter min_filter;
    nogfx_filter mag_filter;
    nogfx_filter mip_filter;
    nogfx_address_mode address_u;
    nogfx_address_mode address_v;
    nogfx_address_mode address_w;
    bool anisotropic; /* Fixed 4x profile. */
    bool compare_enabled;
    nogfx_compare_op compare;
} nogfx_sampler_desc;

typedef struct nogfx_blend_component_state
{
    nogfx_blend_factor source;
    nogfx_blend_factor destination;
    nogfx_blend_op operation;
} nogfx_blend_component_state;

typedef struct nogfx_blend_state
{
    bool enabled;
    nogfx_blend_component_state color;
    nogfx_blend_component_state alpha;
} nogfx_blend_state;

typedef struct nogfx_color_target_desc
{
    nogfx_format format;
    nogfx_blend_state blend;
    uint8_t write_mask;
} nogfx_color_target_desc;

typedef struct nogfx_rasterization_state
{
    nogfx_cull_mode cull;
    float depth_bias_constant;
    float depth_bias_clamp;
    float depth_bias_slope;
} nogfx_rasterization_state;

typedef struct nogfx_viewport
{
    float x, y, width, height, min_depth, max_depth;
} nogfx_viewport;

typedef struct nogfx_scissor
{
    int32_t x, y;
    uint32_t width, height;
} nogfx_scissor;

typedef struct nogfx_stencil_face_state
{
    nogfx_compare_op compare;
    nogfx_stencil_op fail;
    nogfx_stencil_op pass;
    nogfx_stencil_op depth_fail;
    uint8_t reference;
} nogfx_stencil_face_state;

typedef struct nogfx_depth_stencil_state
{
    bool depth_test;
    bool depth_write;
    nogfx_compare_op depth_compare;
    bool stencil_test;
    uint8_t stencil_read_mask;
    uint8_t stencil_write_mask;
    nogfx_stencil_face_state front;
    nogfx_stencil_face_state back;
} nogfx_depth_stencil_state;

typedef struct nogfx_shader_stage
{
    /* Precompiled SPIR-V on Vulkan (4-byte-aligned words), metallib on Metal. NULL/0 omits an optional stage. */
    const void* code;
    size_t code_size;
    const char* entry_point;
    /* Metal compute/task/mesh dimensions must match the compiled numthreads. Vulkan uses the SPIR-V metadata. */
    nogfx_uint32x3 threadgroup_size;
} nogfx_shader_stage;

typedef struct nogfx_graphics_pso_desc
{
    nogfx_shader_stage vertex;
    nogfx_shader_stage fragment; /* Empty omits the fragment stage, for depth-only rasterization. */
    const nogfx_color_target_desc* color_targets;
    size_t color_target_count; /* At most 8. */
    nogfx_format depth_format;
    nogfx_format stencil_format;
    nogfx_rasterization_state rasterization;
} nogfx_graphics_pso_desc;

typedef struct nogfx_mesh_pso_desc
{
    nogfx_shader_stage task; /* Empty launches mesh workgroups directly. */
    nogfx_shader_stage mesh;
    nogfx_shader_stage fragment;
    const nogfx_color_target_desc* color_targets;
    size_t color_target_count; /* At most 8. */
    nogfx_format depth_format;
    nogfx_format stencil_format;
    nogfx_rasterization_state rasterization;
} nogfx_mesh_pso_desc;

typedef struct nogfx_clear_color
{
    float x, y, z, w;
} nogfx_clear_color;

typedef struct nogfx_color_attachment
{
    nogfx_render_view* render_view;
    nogfx_load_op load;
    nogfx_store_op store;
    nogfx_clear_color clear;
} nogfx_color_attachment;

typedef struct nogfx_depth_attachment
{
    nogfx_render_view* render_view;
    nogfx_load_op load;
    nogfx_store_op store;
    float clear;
} nogfx_depth_attachment;

typedef struct nogfx_stencil_attachment
{
    nogfx_render_view* render_view;
    nogfx_load_op load;
    nogfx_store_op store;
    uint8_t clear;
} nogfx_stencil_attachment;

typedef struct nogfx_rendering_desc
{
    const nogfx_color_attachment* colors;
    size_t color_count; /* At most 8. */
    nogfx_depth_attachment depth;
    nogfx_stencil_attachment stencil;
} nogfx_rendering_desc;

/* ---- Defaults ---------------------------------------------------------------------------------- */
/* Each returns the value a default-constructed C++ struct would have. */

NOGFX_API nogfx_submit_desc nogfx_default_submit_desc(void);
NOGFX_API nogfx_device_desc nogfx_default_device_desc(void);
NOGFX_API nogfx_texture_desc nogfx_default_texture_desc(void);
NOGFX_API nogfx_render_view_desc nogfx_default_render_view_desc(void);
NOGFX_API nogfx_texture_descriptor_desc nogfx_default_texture_descriptor_desc(void);
NOGFX_API nogfx_texture_copy_desc nogfx_default_texture_copy_desc(void);
NOGFX_API nogfx_sampler_desc nogfx_default_sampler_desc(void);
NOGFX_API nogfx_blend_state nogfx_default_blend_state(void);
NOGFX_API nogfx_color_target_desc nogfx_default_color_target_desc(void);
NOGFX_API nogfx_rasterization_state nogfx_default_rasterization_state(void);
NOGFX_API nogfx_viewport nogfx_default_viewport(void);
NOGFX_API nogfx_scissor nogfx_default_scissor(void);
NOGFX_API nogfx_stencil_face_state nogfx_default_stencil_face_state(void);
NOGFX_API nogfx_depth_stencil_state nogfx_default_depth_stencil_state(void);
NOGFX_API nogfx_shader_stage nogfx_default_shader_stage(void);
NOGFX_API nogfx_graphics_pso_desc nogfx_default_graphics_pso_desc(void);
NOGFX_API nogfx_mesh_pso_desc nogfx_default_mesh_pso_desc(void);
NOGFX_API nogfx_color_attachment nogfx_default_color_attachment(void);
NOGFX_API nogfx_depth_attachment nogfx_default_depth_attachment(void);
NOGFX_API nogfx_stencil_attachment nogfx_default_stencil_attachment(void);
NOGFX_API nogfx_rendering_desc nogfx_default_rendering_desc(void);

/* ---- Diagnostics ------------------------------------------------------------------------------- */

NOGFX_API nogfx_backend nogfx_get_backend(void);

/* Synchronous diagnostics on the calling thread; `message` is valid only during the callback. The
 * callback is per-thread and defaults to NULL. Do not call nogfx functions from inside it. Fatal
 * execution errors still abort after the callback returns. */
typedef void (*nogfx_error_callback)(const char* message, bool fatal);
NOGFX_API void nogfx_set_error_callback(nogfx_error_callback callback);

NOGFX_API nogfx_texture_format_info nogfx_get_texture_format_info(nogfx_format format);

/* ---- Device ------------------------------------------------------------------------------------ */
/* Creation failures return an error, NULL, or a zeroed aggregate; details go to the error callback.
 * All destruction is immediate: destroy a resource only when no recorded or executing GPU work uses it,
 * and wait for all submitted work before destroying the device. */

NOGFX_API nogfx_device_init nogfx_create_device(const nogfx_device_desc* desc /* NULL = defaults */);
NOGFX_API void nogfx_destroy_device(nogfx_device* device);
/* The returned pointer is owned by the device and valid until it is destroyed. */
NOGFX_API const nogfx_device_caps* nogfx_get_device_caps(const nogfx_device* device);
NOGFX_API bool nogfx_supports_texture_format(const nogfx_device* device, nogfx_format format, nogfx_texture_usage usage);
NOGFX_API nogfx_uint32x2 nogfx_get_drawable_extent(nogfx_device* device);
/* Call after nogfx_wait_idle, outside an acquired frame. */
NOGFX_API nogfx_error nogfx_set_swapchain_format(nogfx_device* device, nogfx_format format, nogfx_color_space color_space);

NOGFX_API nogfx_timeline_semaphore* nogfx_create_timeline_semaphore(nogfx_device* device, uint64_t initial_value);
NOGFX_API void nogfx_destroy_timeline_semaphore(nogfx_timeline_semaphore* semaphore);
NOGFX_API uint64_t nogfx_timeline_completed_value(const nogfx_timeline_semaphore* semaphore);
NOGFX_API void nogfx_wait_timeline(nogfx_timeline_point point);
NOGFX_API void nogfx_wait_idle(nogfx_device* device);

/* ---- Presentation ------------------------------------------------------------------------------ */
/* Acquire outside a render pass. A nonempty acquire must be submitted with nogfx_submit_and_present on queue zero. */

NOGFX_API nogfx_swapchain_frame nogfx_acquire(nogfx_command_buffer* commands);
NOGFX_API void nogfx_submit_and_present(nogfx_device* device, const nogfx_submit_desc* desc);

/* ---- Memory and textures ----------------------------------------------------------------------- */
/* Every non-NULL returned pointer is 16-byte aligned. GPU heaps are raw blocks for application-side
 * suballocation; some configurations allow at most 64 live GPU heaps per device. */

NOGFX_API nogfx_gpu_heap nogfx_create_gpu_heap(nogfx_device* device, uint64_t byte_count, nogfx_memory_type memory);
NOGFX_API void nogfx_destroy_gpu_heap(const nogfx_gpu_heap* heap);

static inline nogfx_gpu_range nogfx_gpu_range_of(nogfx_gpu_cpu_range range)
{
    nogfx_gpu_range result;
    result.gpu = range.gpu;
    result.size = range.size;
    return result;
}

static inline nogfx_gpu_range nogfx_gpu_heap_range(const nogfx_gpu_heap* heap)
{
    return nogfx_gpu_range_of(heap->range);
}

/* Texture heaps must outlive every placed texture. Placements must satisfy nogfx_get_texture_size_align(). */
NOGFX_API nogfx_texture_heap nogfx_create_texture_heap(nogfx_device* device, uint64_t byte_count);
NOGFX_API void nogfx_destroy_texture_heap(const nogfx_texture_heap* heap);
NOGFX_API nogfx_size_align nogfx_get_texture_size_align(nogfx_device* device, const nogfx_texture_desc* desc);
/* Creates an uninitialized texture; call nogfx_initialize_texture before first GPU use. */
NOGFX_API nogfx_texture* nogfx_create_texture(nogfx_device* device, const nogfx_texture_desc* desc, const nogfx_texture_heap* heap,
                                              uint64_t offset);
NOGFX_API void nogfx_destroy_texture(nogfx_texture* texture);
NOGFX_API nogfx_render_view* nogfx_create_render_view(nogfx_texture* texture, const nogfx_render_view_desc* desc /* NULL = defaults */);
NOGFX_API void nogfx_destroy_render_view(nogfx_render_view* render_view);

NOGFX_API nogfx_texture_descriptor_heap* nogfx_create_texture_descriptor_heap(nogfx_device* device, uint32_t capacity);
NOGFX_API void nogfx_destroy_texture_descriptor_heap(nogfx_texture_descriptor_heap* heap);
NOGFX_API void nogfx_write_texture_descriptor(nogfx_texture_descriptor_heap* heap, uint32_t index, const nogfx_texture* texture,
                                              nogfx_texture_descriptor_type type,
                                              const nogfx_texture_descriptor_desc* desc /* NULL = defaults */);
NOGFX_API void nogfx_copy_texture_descriptors(const nogfx_texture_descriptor_heap* source, uint32_t source_index,
                                              nogfx_texture_descriptor_heap* destination, uint32_t destination_index, uint32_t count);
NOGFX_API nogfx_sampler_descriptor_heap* nogfx_create_sampler_descriptor_heap(nogfx_device* device, uint32_t capacity);
NOGFX_API void nogfx_destroy_sampler_descriptor_heap(nogfx_sampler_descriptor_heap* heap);
NOGFX_API void nogfx_write_sampler_descriptor(nogfx_sampler_descriptor_heap* heap, uint32_t index,
                                              const nogfx_sampler_desc* desc /* NULL = defaults */);
NOGFX_API void nogfx_copy_sampler_descriptors(const nogfx_sampler_descriptor_heap* source, uint32_t source_index,
                                              nogfx_sampler_descriptor_heap* destination, uint32_t destination_index, uint32_t count);

/* ---- Pipelines --------------------------------------------------------------------------------- */

NOGFX_API nogfx_pso* nogfx_create_graphics_pso(nogfx_device* device, const nogfx_graphics_pso_desc* desc);
NOGFX_API nogfx_pso* nogfx_create_mesh_pso(nogfx_device* device, const nogfx_mesh_pso_desc* desc);
NOGFX_API nogfx_pso* nogfx_create_compute_pso(nogfx_device* device, const nogfx_shader_stage* compute);
NOGFX_API void nogfx_destroy_pso(nogfx_pso* pso);

/* ---- Command recording and submission ---------------------------------------------------------- */
/* Each (device, queue_index) and each command pool is externally synchronized. Reset a pool only after
 * every submitted buffer from it has completed; reset invalidates all its command buffer handles. */

NOGFX_API nogfx_command_pool* nogfx_create_command_pool(nogfx_device* device, uint32_t queue_index);
NOGFX_API void nogfx_destroy_command_pool(nogfx_command_pool* pool);
NOGFX_API void nogfx_reset_command_pool(nogfx_command_pool* pool);
NOGFX_API nogfx_command_buffer* nogfx_begin_commands(nogfx_command_pool* pool);
NOGFX_API void nogfx_end_commands(nogfx_command_buffer* commands);
NOGFX_API void nogfx_submit(nogfx_device* device, const nogfx_submit_desc* desc, uint32_t queue_index);

NOGFX_API void nogfx_set_texture_descriptor_heap(nogfx_command_buffer* commands, nogfx_texture_descriptor_heap* heap);
NOGFX_API void nogfx_set_sampler_descriptor_heap(nogfx_command_buffer* commands, nogfx_sampler_descriptor_heap* heap);

/* Discards contents. Required outside a render pass before first GPU use of a texture. */
NOGFX_API void nogfx_initialize_texture(nogfx_command_buffer* commands, nogfx_texture* texture);

/* Command GPU ranges must lie within one GPU heap. */
NOGFX_API void nogfx_copy_memory(nogfx_command_buffer* commands, nogfx_gpu_range source, nogfx_gpu_range destination);
NOGFX_API void nogfx_copy_memory_to_texture(nogfx_command_buffer* commands, nogfx_gpu_range source, nogfx_texture* destination,
                                            const nogfx_texture_copy_desc* copy /* NULL = defaults */);
NOGFX_API void nogfx_copy_texture_to_memory(nogfx_command_buffer* commands, nogfx_texture* source, nogfx_gpu_range destination,
                                            const nogfx_texture_copy_desc* copy /* NULL = defaults */);

NOGFX_API void nogfx_barrier(nogfx_command_buffer* commands, nogfx_stage before, nogfx_access before_access, nogfx_stage after,
                             nogfx_access after_access);

/* `cpu_destination` is ordinary CPU memory that must stay valid until nogfx_read_timestamps. C++ default stage: ALL_COMMANDS. */
NOGFX_API void nogfx_write_timestamp(nogfx_command_buffer* commands, uint64_t* cpu_destination, nogfx_stage stage);
NOGFX_API void nogfx_read_timestamps(nogfx_command_pool* pool);

NOGFX_API void nogfx_begin_render_pass(nogfx_command_buffer* commands, const nogfx_rendering_desc* desc, nogfx_rendering_flags flags);
NOGFX_API void nogfx_end_render_pass(nogfx_command_buffer* commands);

NOGFX_API void nogfx_set_viewport(nogfx_command_buffer* commands, const nogfx_viewport* viewport);
NOGFX_API void nogfx_set_scissor(nogfx_command_buffer* commands, const nogfx_scissor* scissor);
NOGFX_API void nogfx_set_depth_stencil(nogfx_command_buffer* commands, const nogfx_depth_stencil_state* state);

/* Bind graphics/mesh PSOs inside an active render pass; bind compute PSOs outside render passes. */
NOGFX_API void nogfx_bind_pso(nogfx_command_buffer* commands, const nogfx_pso* pso);

/* `root` is a 16-byte-aligned GPU address using the shared constant-buffer layout, or NULL for rootless
 * shaders. Its storage is application-owned and must be retained through GPU completion.
 * C++ defaults, for reference: instance_count = 1, draw_count = 1, everything else 0. */
NOGFX_API void nogfx_draw(nogfx_command_buffer* commands, const void* root, uint32_t vertex_count, uint32_t instance_count,
                          uint32_t first_vertex, uint32_t first_instance);
NOGFX_API void nogfx_draw_indexed(nogfx_command_buffer* commands, const void* root, nogfx_gpu_range indices, nogfx_index_type type,
                                  uint32_t index_count, uint32_t instance_count, uint32_t first_index, int32_t vertex_offset,
                                  uint32_t first_instance);
NOGFX_API void nogfx_draw_indirect(nogfx_command_buffer* commands, const void* root, nogfx_gpu_range arguments, uint32_t draw_count,
                                   uint32_t stride);
NOGFX_API void nogfx_draw_indexed_indirect(nogfx_command_buffer* commands, const void* root, nogfx_gpu_range indices,
                                           nogfx_index_type type, nogfx_gpu_range arguments, uint32_t draw_count, uint32_t stride);
NOGFX_API void nogfx_dispatch(nogfx_command_buffer* commands, const void* root, nogfx_uint32x3 group_count);
NOGFX_API void nogfx_dispatch_indirect(nogfx_command_buffer* commands, const void* root, nogfx_gpu_range arguments);
NOGFX_API void nogfx_draw_meshlets(nogfx_command_buffer* commands, const void* root, nogfx_uint32x3 group_count);
/* Requires nogfx_device_caps::indirect_mesh_draw. */
NOGFX_API void nogfx_draw_meshlets_indirect(nogfx_command_buffer* commands, const void* root, nogfx_gpu_range arguments,
                                            uint32_t draw_count, uint32_t stride);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* NOGFX_H */
