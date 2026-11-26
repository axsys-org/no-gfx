// C shim over gpu:: (sebbbi/NoGraphicsAPI).
//
// The C structs in nogfx.h are declared to be layout-identical to the C++ ones, so the shim passes
// pointers straight through (this file is built with -fno-strict-aliasing) and bit-copies return
// values. The static_asserts below are what keep that honest: if upstream reorders a field or an
// enumerator, this file stops compiling instead of silently corrupting arguments.

#include <nogfx/nogfx.h>

#include <NoGraphicsAPI/NoGraphicsAPI.hpp>

#include <stddef.h>
#include <string.h>

namespace
{

// ---- Enumerator values --------------------------------------------------------------------------

#define ENUM_TYPE(c_type, cpp_type) static_assert(sizeof(c_type) == sizeof(gpu::cpp_type) && alignof(c_type) == alignof(gpu::cpp_type))
#define ENUM_VALUE(c_value, cpp_value) static_assert(static_cast<uint64>(c_value) == static_cast<uint64>(gpu::cpp_value))

ENUM_TYPE(nogfx_error, Error);
ENUM_VALUE(NOGFX_ERROR_NONE, Error::none);
ENUM_VALUE(NOGFX_ERROR_UNSUPPORTED, Error::unsupported);
ENUM_VALUE(NOGFX_ERROR_DEVICE_LOST, Error::device_lost);
ENUM_VALUE(NOGFX_ERROR_DRIVER_ERROR, Error::driver_error);
ENUM_VALUE(NOGFX_ERROR_OUT_OF_MEMORY, Error::out_of_memory);

ENUM_TYPE(nogfx_memory_type, MemoryType);
ENUM_VALUE(NOGFX_MEMORY_TYPE_CPU_VISIBLE, MemoryType::cpu_visible);
ENUM_VALUE(NOGFX_MEMORY_TYPE_GPU_ONLY, MemoryType::gpu_only);
ENUM_VALUE(NOGFX_MEMORY_TYPE_READBACK, MemoryType::readback);

ENUM_TYPE(nogfx_format, Format);
ENUM_VALUE(NOGFX_FORMAT_R8_SRGB, Format::r8_srgb);
ENUM_VALUE(NOGFX_FORMAT_RG8_SRGB, Format::rg8_srgb);
ENUM_VALUE(NOGFX_FORMAT_RGBA8_SRGB, Format::rgba8_srgb);
ENUM_VALUE(NOGFX_FORMAT_BGRA8_SRGB, Format::bgra8_srgb);
ENUM_VALUE(NOGFX_FORMAT_RGBA4_UNORM, Format::rgba4_unorm);
ENUM_VALUE(NOGFX_FORMAT_R5G5B5A1_UNORM, Format::r5g5b5a1_unorm);
ENUM_VALUE(NOGFX_FORMAT_R5G6B5_UNORM, Format::r5g6b5_unorm);
ENUM_VALUE(NOGFX_FORMAT_R8_UNORM, Format::r8_unorm);
ENUM_VALUE(NOGFX_FORMAT_RG8_UNORM, Format::rg8_unorm);
ENUM_VALUE(NOGFX_FORMAT_RGBA8_UNORM, Format::rgba8_unorm);
ENUM_VALUE(NOGFX_FORMAT_BGRA8_UNORM, Format::bgra8_unorm);
ENUM_VALUE(NOGFX_FORMAT_R16_UNORM, Format::r16_unorm);
ENUM_VALUE(NOGFX_FORMAT_RG16_UNORM, Format::rg16_unorm);
ENUM_VALUE(NOGFX_FORMAT_RGBA16_UNORM, Format::rgba16_unorm);
ENUM_VALUE(NOGFX_FORMAT_R8_UINT, Format::r8_uint);
ENUM_VALUE(NOGFX_FORMAT_RG8_UINT, Format::rg8_uint);
ENUM_VALUE(NOGFX_FORMAT_RGBA8_UINT, Format::rgba8_uint);
ENUM_VALUE(NOGFX_FORMAT_BGRA8_UINT, Format::bgra8_uint);
ENUM_VALUE(NOGFX_FORMAT_R16_UINT, Format::r16_uint);
ENUM_VALUE(NOGFX_FORMAT_RG16_UINT, Format::rg16_uint);
ENUM_VALUE(NOGFX_FORMAT_RGBA16_UINT, Format::rgba16_uint);
ENUM_VALUE(NOGFX_FORMAT_R32_UINT, Format::r32_uint);
ENUM_VALUE(NOGFX_FORMAT_RG32_UINT, Format::rg32_uint);
ENUM_VALUE(NOGFX_FORMAT_RGBA32_UINT, Format::rgba32_uint);
ENUM_VALUE(NOGFX_FORMAT_R16_FLOAT, Format::r16_float);
ENUM_VALUE(NOGFX_FORMAT_RG16_FLOAT, Format::rg16_float);
ENUM_VALUE(NOGFX_FORMAT_RGBA16_FLOAT, Format::rgba16_float);
ENUM_VALUE(NOGFX_FORMAT_R32_FLOAT, Format::r32_float);
ENUM_VALUE(NOGFX_FORMAT_RG32_FLOAT, Format::rg32_float);
ENUM_VALUE(NOGFX_FORMAT_RGBA32_FLOAT, Format::rgba32_float);
ENUM_VALUE(NOGFX_FORMAT_RGB10A2_UNORM, Format::rgb10a2_unorm);
ENUM_VALUE(NOGFX_FORMAT_RG11B10_FLOAT, Format::rg11b10_float);
ENUM_VALUE(NOGFX_FORMAT_D16_UNORM, Format::d16_unorm);
ENUM_VALUE(NOGFX_FORMAT_D24_UNORM_S8_UINT, Format::d24_unorm_s8_uint);
ENUM_VALUE(NOGFX_FORMAT_D32_FLOAT, Format::d32_float);
ENUM_VALUE(NOGFX_FORMAT_S8_UINT, Format::s8_uint);
ENUM_VALUE(NOGFX_FORMAT_D32_FLOAT_S8_UINT, Format::d32_float_s8_uint);
ENUM_VALUE(NOGFX_FORMAT_EAC_RG, Format::eac_rg);
ENUM_VALUE(NOGFX_FORMAT_ASTC_4X4_SRGB, Format::astc_4x4_srgb);
ENUM_VALUE(NOGFX_FORMAT_ASTC_4X4_UNORM, Format::astc_4x4_unorm);
ENUM_VALUE(NOGFX_FORMAT_BC3_SRGB, Format::bc3_srgb);
ENUM_VALUE(NOGFX_FORMAT_BC3_UNORM, Format::bc3_unorm);
ENUM_VALUE(NOGFX_FORMAT_BC5_RG, Format::bc5_rg);
ENUM_VALUE(NOGFX_FORMAT_BC6H_UFLOAT, Format::bc6h_ufloat);
ENUM_VALUE(NOGFX_FORMAT_BC6H_SFLOAT, Format::bc6h_sfloat);
ENUM_VALUE(NOGFX_FORMAT_BC7_SRGB, Format::bc7_srgb);
ENUM_VALUE(NOGFX_FORMAT_BC7_UNORM, Format::bc7_unorm);
ENUM_VALUE(NOGFX_FORMAT_UNDEFINED, Format::undefined);

ENUM_TYPE(nogfx_texture_type, TextureType);
ENUM_VALUE(NOGFX_TEXTURE_TYPE_1D, TextureType::one_d);
ENUM_VALUE(NOGFX_TEXTURE_TYPE_2D, TextureType::two_d);
ENUM_VALUE(NOGFX_TEXTURE_TYPE_3D, TextureType::three_d);
ENUM_VALUE(NOGFX_TEXTURE_TYPE_CUBE, TextureType::cube);
ENUM_VALUE(NOGFX_TEXTURE_TYPE_2D_ARRAY, TextureType::two_d_array);
ENUM_VALUE(NOGFX_TEXTURE_TYPE_CUBE_ARRAY, TextureType::cube_array);

ENUM_TYPE(nogfx_texture_usage, TextureUsage);
ENUM_VALUE(NOGFX_TEXTURE_USAGE_NONE, TextureUsage::none);
ENUM_VALUE(NOGFX_TEXTURE_USAGE_SAMPLED, TextureUsage::sampled);
ENUM_VALUE(NOGFX_TEXTURE_USAGE_STORAGE, TextureUsage::storage);
ENUM_VALUE(NOGFX_TEXTURE_USAGE_COLOR_ATTACHMENT, TextureUsage::color_attachment);
ENUM_VALUE(NOGFX_TEXTURE_USAGE_DEPTH_STENCIL_ATTACHMENT, TextureUsage::depth_stencil_attachment);
ENUM_VALUE(NOGFX_TEXTURE_USAGE_TRANSFER_SOURCE, TextureUsage::transfer_source);
ENUM_VALUE(NOGFX_TEXTURE_USAGE_TRANSFER_DESTINATION, TextureUsage::transfer_destination);

ENUM_TYPE(nogfx_texture_descriptor_type, TextureDescriptorType);
ENUM_VALUE(NOGFX_TEXTURE_DESCRIPTOR_TYPE_SAMPLED, TextureDescriptorType::sampled);
ENUM_VALUE(NOGFX_TEXTURE_DESCRIPTOR_TYPE_STORAGE, TextureDescriptorType::storage);

ENUM_TYPE(nogfx_texture_aspect, TextureAspect);
ENUM_VALUE(NOGFX_TEXTURE_ASPECT_AUTOMATIC, TextureAspect::automatic);
ENUM_VALUE(NOGFX_TEXTURE_ASPECT_COLOR, TextureAspect::color);
ENUM_VALUE(NOGFX_TEXTURE_ASPECT_DEPTH, TextureAspect::depth);
ENUM_VALUE(NOGFX_TEXTURE_ASPECT_STENCIL, TextureAspect::stencil);

ENUM_TYPE(nogfx_filter, Filter);
ENUM_VALUE(NOGFX_FILTER_NEAREST, Filter::nearest);
ENUM_VALUE(NOGFX_FILTER_LINEAR, Filter::linear);

ENUM_TYPE(nogfx_address_mode, AddressMode);
ENUM_VALUE(NOGFX_ADDRESS_MODE_REPEAT, AddressMode::repeat);
ENUM_VALUE(NOGFX_ADDRESS_MODE_MIRRORED_REPEAT, AddressMode::mirrored_repeat);
ENUM_VALUE(NOGFX_ADDRESS_MODE_CLAMP_TO_EDGE, AddressMode::clamp_to_edge);

ENUM_TYPE(nogfx_compare_op, CompareOp);
ENUM_VALUE(NOGFX_COMPARE_OP_NEVER, CompareOp::never);
ENUM_VALUE(NOGFX_COMPARE_OP_LESS, CompareOp::less);
ENUM_VALUE(NOGFX_COMPARE_OP_EQUAL, CompareOp::equal);
ENUM_VALUE(NOGFX_COMPARE_OP_LESS_EQUAL, CompareOp::less_equal);
ENUM_VALUE(NOGFX_COMPARE_OP_GREATER, CompareOp::greater);
ENUM_VALUE(NOGFX_COMPARE_OP_NOT_EQUAL, CompareOp::not_equal);
ENUM_VALUE(NOGFX_COMPARE_OP_GREATER_EQUAL, CompareOp::greater_equal);
ENUM_VALUE(NOGFX_COMPARE_OP_ALWAYS, CompareOp::always);

ENUM_TYPE(nogfx_cull_mode, CullMode);
ENUM_VALUE(NOGFX_CULL_MODE_NONE, CullMode::none);
ENUM_VALUE(NOGFX_CULL_MODE_CLOCKWISE, CullMode::clockwise);
ENUM_VALUE(NOGFX_CULL_MODE_COUNTER_CLOCKWISE, CullMode::counter_clockwise);

ENUM_TYPE(nogfx_blend_factor, BlendFactor);
ENUM_VALUE(NOGFX_BLEND_FACTOR_ZERO, BlendFactor::zero);
ENUM_VALUE(NOGFX_BLEND_FACTOR_ONE, BlendFactor::one);
ENUM_VALUE(NOGFX_BLEND_FACTOR_SOURCE_COLOR, BlendFactor::source_color);
ENUM_VALUE(NOGFX_BLEND_FACTOR_ONE_MINUS_SOURCE_COLOR, BlendFactor::one_minus_source_color);
ENUM_VALUE(NOGFX_BLEND_FACTOR_DESTINATION_COLOR, BlendFactor::destination_color);
ENUM_VALUE(NOGFX_BLEND_FACTOR_ONE_MINUS_DESTINATION_COLOR, BlendFactor::one_minus_destination_color);
ENUM_VALUE(NOGFX_BLEND_FACTOR_SOURCE_ALPHA, BlendFactor::source_alpha);
ENUM_VALUE(NOGFX_BLEND_FACTOR_ONE_MINUS_SOURCE_ALPHA, BlendFactor::one_minus_source_alpha);
ENUM_VALUE(NOGFX_BLEND_FACTOR_DESTINATION_ALPHA, BlendFactor::destination_alpha);
ENUM_VALUE(NOGFX_BLEND_FACTOR_ONE_MINUS_DESTINATION_ALPHA, BlendFactor::one_minus_destination_alpha);
ENUM_VALUE(NOGFX_BLEND_FACTOR_SOURCE_ALPHA_SATURATE, BlendFactor::source_alpha_saturate);

ENUM_TYPE(nogfx_blend_op, BlendOp);
ENUM_VALUE(NOGFX_BLEND_OP_ADD, BlendOp::add);
ENUM_VALUE(NOGFX_BLEND_OP_SUBTRACT, BlendOp::subtract);
ENUM_VALUE(NOGFX_BLEND_OP_REVERSE_SUBTRACT, BlendOp::reverse_subtract);
ENUM_VALUE(NOGFX_BLEND_OP_MINIMUM, BlendOp::minimum);
ENUM_VALUE(NOGFX_BLEND_OP_MAXIMUM, BlendOp::maximum);

ENUM_TYPE(nogfx_index_type, IndexType);
ENUM_VALUE(NOGFX_INDEX_TYPE_UINT16, IndexType::uint16);
ENUM_VALUE(NOGFX_INDEX_TYPE_UINT32, IndexType::uint32);

ENUM_TYPE(nogfx_load_op, LoadOp);
ENUM_VALUE(NOGFX_LOAD_OP_LOAD, LoadOp::load);
ENUM_VALUE(NOGFX_LOAD_OP_CLEAR, LoadOp::clear);
ENUM_VALUE(NOGFX_LOAD_OP_DISCARD, LoadOp::discard);

ENUM_TYPE(nogfx_store_op, StoreOp);
ENUM_VALUE(NOGFX_STORE_OP_STORE, StoreOp::store);
ENUM_VALUE(NOGFX_STORE_OP_DISCARD, StoreOp::discard);

ENUM_TYPE(nogfx_stencil_op, StencilOp);
ENUM_VALUE(NOGFX_STENCIL_OP_KEEP, StencilOp::keep);
ENUM_VALUE(NOGFX_STENCIL_OP_ZERO, StencilOp::zero);
ENUM_VALUE(NOGFX_STENCIL_OP_REPLACE, StencilOp::replace);
ENUM_VALUE(NOGFX_STENCIL_OP_INCREMENT_CLAMP, StencilOp::increment_clamp);
ENUM_VALUE(NOGFX_STENCIL_OP_DECREMENT_CLAMP, StencilOp::decrement_clamp);
ENUM_VALUE(NOGFX_STENCIL_OP_INVERT, StencilOp::invert);
ENUM_VALUE(NOGFX_STENCIL_OP_INCREMENT_WRAP, StencilOp::increment_wrap);
ENUM_VALUE(NOGFX_STENCIL_OP_DECREMENT_WRAP, StencilOp::decrement_wrap);

ENUM_TYPE(nogfx_stage, Stage);
ENUM_VALUE(NOGFX_STAGE_NONE, Stage::none);
ENUM_VALUE(NOGFX_STAGE_INDIRECT, Stage::indirect);
ENUM_VALUE(NOGFX_STAGE_INDEX_INPUT, Stage::index_input);
ENUM_VALUE(NOGFX_STAGE_VERTEX, Stage::vertex);
ENUM_VALUE(NOGFX_STAGE_TASK, Stage::task);
ENUM_VALUE(NOGFX_STAGE_MESH, Stage::mesh);
ENUM_VALUE(NOGFX_STAGE_DEPTH_STENCIL_TESTS, Stage::depth_stencil_tests);
ENUM_VALUE(NOGFX_STAGE_FRAGMENT, Stage::fragment);
ENUM_VALUE(NOGFX_STAGE_COLOR_OUTPUT, Stage::color_output);
ENUM_VALUE(NOGFX_STAGE_COMPUTE, Stage::compute);
ENUM_VALUE(NOGFX_STAGE_TRANSFER, Stage::transfer);
ENUM_VALUE(NOGFX_STAGE_HOST, Stage::host);
ENUM_VALUE(NOGFX_STAGE_ALL_COMMANDS, Stage::all_commands);

ENUM_TYPE(nogfx_access, Access);
ENUM_VALUE(NOGFX_ACCESS_NONE, Access::none);
ENUM_VALUE(NOGFX_ACCESS_TRANSFER_READ, Access::transfer_read);
ENUM_VALUE(NOGFX_ACCESS_TRANSFER_WRITE, Access::transfer_write);
ENUM_VALUE(NOGFX_ACCESS_SHADER_READ, Access::shader_read);
ENUM_VALUE(NOGFX_ACCESS_SHADER_WRITE, Access::shader_write);
ENUM_VALUE(NOGFX_ACCESS_COLOR_READ, Access::color_read);
ENUM_VALUE(NOGFX_ACCESS_COLOR_WRITE, Access::color_write);
ENUM_VALUE(NOGFX_ACCESS_DEPTH_STENCIL_READ, Access::depth_stencil_read);
ENUM_VALUE(NOGFX_ACCESS_DEPTH_STENCIL_WRITE, Access::depth_stencil_write);
ENUM_VALUE(NOGFX_ACCESS_INDIRECT_READ, Access::indirect_read);
ENUM_VALUE(NOGFX_ACCESS_INDEX_READ, Access::index_read);
ENUM_VALUE(NOGFX_ACCESS_HOST_READ, Access::host_read);
ENUM_VALUE(NOGFX_ACCESS_DESCRIPTOR_READ, Access::descriptor_read);

ENUM_TYPE(nogfx_color_space, ColorSpace);
ENUM_VALUE(NOGFX_COLOR_SPACE_SRGB, ColorSpace::srgb);
ENUM_VALUE(NOGFX_COLOR_SPACE_EXTENDED_SRGB_LINEAR, ColorSpace::extended_srgb_linear);

ENUM_TYPE(nogfx_rendering_flags, RenderingFlags);
ENUM_VALUE(NOGFX_RENDERING_FLAGS_NONE, RenderingFlags::none);
ENUM_VALUE(NOGFX_RENDERING_FLAGS_SUSPENDING, RenderingFlags::suspending);
ENUM_VALUE(NOGFX_RENDERING_FLAGS_RESUMING, RenderingFlags::resuming);

// ---- Struct layout ------------------------------------------------------------------------------

template<typename C, typename Cpp>
inline constexpr bool same_shape = sizeof(C) == sizeof(Cpp) && alignof(C) == alignof(Cpp) && __is_trivially_copyable(Cpp);

#define LAYOUT(c_type, cpp_type) static_assert(same_shape<c_type, gpu::cpp_type>, "size/alignment mismatch: " #c_type)
#define FIELD2(c_type, c_field, cpp_type, cpp_field)                                              \
    static_assert(offsetof(c_type, c_field) == offsetof(gpu::cpp_type, cpp_field) &&              \
                      sizeof(static_cast<c_type*>(nullptr)->c_field) == sizeof(static_cast<gpu::cpp_type*>(nullptr)->cpp_field), \
                  "field mismatch: " #c_type "." #c_field)
#define FIELD(c_type, cpp_type, field) FIELD2(c_type, field, cpp_type, field)
// A gpu::Span / gpu::ByteSpan member corresponds to a (pointer, count) pair of C fields.
#define SPAN(c_type, c_pointer, c_count, cpp_type, cpp_field)                                     \
    static_assert(offsetof(c_type, c_pointer) == offsetof(gpu::cpp_type, cpp_field) &&            \
                      offsetof(c_type, c_count) == offsetof(gpu::cpp_type, cpp_field) + sizeof(void*) && \
                      sizeof(static_cast<gpu::cpp_type*>(nullptr)->cpp_field) == sizeof(void*) + sizeof(size_t), \
                  "span mismatch: " #c_type "." #c_pointer)

static_assert(offsetof(gpu::Span<int>, data) == 0 && offsetof(gpu::Span<int>, size) == sizeof(void*));
static_assert(offsetof(gpu::ByteSpan, data) == 0 && offsetof(gpu::ByteSpan, size) == sizeof(void*));

LAYOUT(nogfx_uint32x2, uint32x2);
FIELD(nogfx_uint32x2, uint32x2, x);
FIELD(nogfx_uint32x2, uint32x2, y);

LAYOUT(nogfx_uint32x3, uint32x3);
FIELD(nogfx_uint32x3, uint32x3, x);
FIELD(nogfx_uint32x3, uint32x3, y);
FIELD(nogfx_uint32x3, uint32x3, z);

LAYOUT(nogfx_size_align, SizeAlign);
FIELD(nogfx_size_align, SizeAlign, size);
FIELD(nogfx_size_align, SizeAlign, align);

LAYOUT(nogfx_gpu_range, GpuRange);
FIELD(nogfx_gpu_range, GpuRange, gpu);
FIELD(nogfx_gpu_range, GpuRange, size);

LAYOUT(nogfx_gpu_cpu_range, GpuCpuRange<gpu::byte>);
FIELD(nogfx_gpu_cpu_range, GpuCpuRange<gpu::byte>, cpu);
FIELD(nogfx_gpu_cpu_range, GpuCpuRange<gpu::byte>, gpu);
FIELD(nogfx_gpu_cpu_range, GpuCpuRange<gpu::byte>, size);

LAYOUT(nogfx_gpu_heap, GpuHeap);
FIELD(nogfx_gpu_heap, GpuHeap, range);
FIELD(nogfx_gpu_heap, GpuHeap, owner);

LAYOUT(nogfx_texture_heap, TextureHeap);
FIELD(nogfx_texture_heap, TextureHeap, size);
FIELD(nogfx_texture_heap, TextureHeap, owner);

LAYOUT(nogfx_timeline_point, TimelinePoint);
FIELD(nogfx_timeline_point, TimelinePoint, semaphore);
FIELD(nogfx_timeline_point, TimelinePoint, value);

LAYOUT(nogfx_submit_desc, SubmitDesc);
SPAN(nogfx_submit_desc, commands, command_count, SubmitDesc, commands);
SPAN(nogfx_submit_desc, waits, wait_count, SubmitDesc, waits);
FIELD(nogfx_submit_desc, SubmitDesc, completion);

LAYOUT(nogfx_texture_format_info, TextureFormatInfo);
FIELD(nogfx_texture_format_info, TextureFormatInfo, block_extent);
FIELD(nogfx_texture_format_info, TextureFormatInfo, bytes_per_block);
FIELD(nogfx_texture_format_info, TextureFormatInfo, depth);
FIELD(nogfx_texture_format_info, TextureFormatInfo, stencil);

LAYOUT(nogfx_device_caps, DeviceCaps);
FIELD(nogfx_device_caps, DeviceCaps, device_name);
FIELD(nogfx_device_caps, DeviceCaps, queue_count);
FIELD(nogfx_device_caps, DeviceCaps, general_queue_count);
FIELD(nogfx_device_caps, DeviceCaps, compute_queue_count);
FIELD(nogfx_device_caps, DeviceCaps, copy_queue_count);
FIELD(nogfx_device_caps, DeviceCaps, copy_texture_granularity);
FIELD(nogfx_device_caps, DeviceCaps, max_push_data_size);
FIELD(nogfx_device_caps, DeviceCaps, texture_heap_alignment);
FIELD(nogfx_device_caps, DeviceCaps, timestamp_period_ns);
FIELD(nogfx_device_caps, DeviceCaps, sub_texel_precision_bits);
FIELD(nogfx_device_caps, DeviceCaps, texture_compression_bc);
FIELD(nogfx_device_caps, DeviceCaps, texture_compression_astc);
FIELD(nogfx_device_caps, DeviceCaps, storage_input_output16);
FIELD(nogfx_device_caps, DeviceCaps, indirect_mesh_draw);

LAYOUT(nogfx_device_desc, DeviceDesc);
FIELD(nogfx_device_desc, DeviceDesc, window);
FIELD(nogfx_device_desc, DeviceDesc, swapchain_format);
FIELD(nogfx_device_desc, DeviceDesc, swapchain_color_space);
FIELD(nogfx_device_desc, DeviceDesc, desired_swapchain_image_count);
FIELD(nogfx_device_desc, DeviceDesc, steam_overlay_compatibility);
FIELD(nogfx_device_desc, DeviceDesc, desired_queue_count);
FIELD(nogfx_device_desc, DeviceDesc, desired_compute_queue_count);
FIELD(nogfx_device_desc, DeviceDesc, desired_copy_queue_count);
FIELD(nogfx_device_desc, DeviceDesc, timestamp_query_count);

LAYOUT(nogfx_device_init, DeviceInit);
FIELD(nogfx_device_init, DeviceInit, device);
FIELD(nogfx_device_init, DeviceInit, error);

LAYOUT(nogfx_swapchain_frame, SwapchainFrame);
FIELD(nogfx_swapchain_frame, SwapchainFrame, render_view);
FIELD(nogfx_swapchain_frame, SwapchainFrame, extent);

LAYOUT(nogfx_texture_desc, TextureDesc);
FIELD(nogfx_texture_desc, TextureDesc, type);
FIELD(nogfx_texture_desc, TextureDesc, extent);
FIELD(nogfx_texture_desc, TextureDesc, mip_levels);
FIELD(nogfx_texture_desc, TextureDesc, layer_count);
FIELD(nogfx_texture_desc, TextureDesc, format);
FIELD(nogfx_texture_desc, TextureDesc, mutable_format);
FIELD(nogfx_texture_desc, TextureDesc, usage);

LAYOUT(nogfx_render_view_desc, RenderViewDesc);
FIELD(nogfx_render_view_desc, RenderViewDesc, mip_level);
FIELD(nogfx_render_view_desc, RenderViewDesc, slice);

LAYOUT(nogfx_texture_descriptor_desc, TextureDescriptorDesc);
FIELD(nogfx_texture_descriptor_desc, TextureDescriptorDesc, format);
FIELD(nogfx_texture_descriptor_desc, TextureDescriptorDesc, aspect);
FIELD(nogfx_texture_descriptor_desc, TextureDescriptorDesc, base_mip);
FIELD(nogfx_texture_descriptor_desc, TextureDescriptorDesc, mip_count);
FIELD(nogfx_texture_descriptor_desc, TextureDescriptorDesc, base_layer);
FIELD(nogfx_texture_descriptor_desc, TextureDescriptorDesc, layer_count);

LAYOUT(nogfx_texture_copy_desc, TextureCopyDesc);
FIELD(nogfx_texture_copy_desc, TextureCopyDesc, mip_level);
FIELD(nogfx_texture_copy_desc, TextureCopyDesc, base_slice);
FIELD(nogfx_texture_copy_desc, TextureCopyDesc, slice_count);
FIELD(nogfx_texture_copy_desc, TextureCopyDesc, offset);
FIELD(nogfx_texture_copy_desc, TextureCopyDesc, extent);
FIELD(nogfx_texture_copy_desc, TextureCopyDesc, row_pitch_bytes);
FIELD(nogfx_texture_copy_desc, TextureCopyDesc, slice_pitch_bytes);

LAYOUT(nogfx_sampler_desc, SamplerDesc);
FIELD(nogfx_sampler_desc, SamplerDesc, min_filter);
FIELD(nogfx_sampler_desc, SamplerDesc, mag_filter);
FIELD(nogfx_sampler_desc, SamplerDesc, mip_filter);
FIELD(nogfx_sampler_desc, SamplerDesc, address_u);
FIELD(nogfx_sampler_desc, SamplerDesc, address_v);
FIELD(nogfx_sampler_desc, SamplerDesc, address_w);
FIELD(nogfx_sampler_desc, SamplerDesc, anisotropic);
FIELD(nogfx_sampler_desc, SamplerDesc, compare_enabled);
FIELD(nogfx_sampler_desc, SamplerDesc, compare);

LAYOUT(nogfx_blend_component_state, BlendComponentState);
FIELD(nogfx_blend_component_state, BlendComponentState, source);
FIELD(nogfx_blend_component_state, BlendComponentState, destination);
FIELD(nogfx_blend_component_state, BlendComponentState, operation);

LAYOUT(nogfx_blend_state, BlendState);
FIELD(nogfx_blend_state, BlendState, enabled);
FIELD(nogfx_blend_state, BlendState, color);
FIELD(nogfx_blend_state, BlendState, alpha);

LAYOUT(nogfx_color_target_desc, ColorTargetDesc);
FIELD(nogfx_color_target_desc, ColorTargetDesc, format);
FIELD(nogfx_color_target_desc, ColorTargetDesc, blend);
FIELD(nogfx_color_target_desc, ColorTargetDesc, write_mask);

LAYOUT(nogfx_rasterization_state, RasterizationState);
FIELD(nogfx_rasterization_state, RasterizationState, cull);
FIELD(nogfx_rasterization_state, RasterizationState, depth_bias_constant);
FIELD(nogfx_rasterization_state, RasterizationState, depth_bias_clamp);
FIELD(nogfx_rasterization_state, RasterizationState, depth_bias_slope);

LAYOUT(nogfx_viewport, Viewport);
FIELD(nogfx_viewport, Viewport, x);
FIELD(nogfx_viewport, Viewport, y);
FIELD(nogfx_viewport, Viewport, width);
FIELD(nogfx_viewport, Viewport, height);
FIELD(nogfx_viewport, Viewport, min_depth);
FIELD(nogfx_viewport, Viewport, max_depth);

LAYOUT(nogfx_scissor, Scissor);
FIELD(nogfx_scissor, Scissor, x);
FIELD(nogfx_scissor, Scissor, y);
FIELD(nogfx_scissor, Scissor, width);
FIELD(nogfx_scissor, Scissor, height);

LAYOUT(nogfx_stencil_face_state, StencilFaceState);
FIELD(nogfx_stencil_face_state, StencilFaceState, compare);
FIELD(nogfx_stencil_face_state, StencilFaceState, fail);
FIELD(nogfx_stencil_face_state, StencilFaceState, pass);
FIELD(nogfx_stencil_face_state, StencilFaceState, depth_fail);
FIELD(nogfx_stencil_face_state, StencilFaceState, reference);

LAYOUT(nogfx_depth_stencil_state, DepthStencilState);
FIELD(nogfx_depth_stencil_state, DepthStencilState, depth_test);
FIELD(nogfx_depth_stencil_state, DepthStencilState, depth_write);
FIELD(nogfx_depth_stencil_state, DepthStencilState, depth_compare);
FIELD(nogfx_depth_stencil_state, DepthStencilState, stencil_test);
FIELD(nogfx_depth_stencil_state, DepthStencilState, stencil_read_mask);
FIELD(nogfx_depth_stencil_state, DepthStencilState, stencil_write_mask);
FIELD(nogfx_depth_stencil_state, DepthStencilState, front);
FIELD(nogfx_depth_stencil_state, DepthStencilState, back);

LAYOUT(nogfx_shader_stage, ShaderStage);
SPAN(nogfx_shader_stage, code, code_size, ShaderStage, code);
FIELD(nogfx_shader_stage, ShaderStage, entry_point);
FIELD(nogfx_shader_stage, ShaderStage, threadgroup_size);

LAYOUT(nogfx_graphics_pso_desc, GraphicsPSODesc);
FIELD(nogfx_graphics_pso_desc, GraphicsPSODesc, vertex);
FIELD(nogfx_graphics_pso_desc, GraphicsPSODesc, fragment);
SPAN(nogfx_graphics_pso_desc, color_targets, color_target_count, GraphicsPSODesc, color_targets);
FIELD(nogfx_graphics_pso_desc, GraphicsPSODesc, depth_format);
FIELD(nogfx_graphics_pso_desc, GraphicsPSODesc, stencil_format);
FIELD(nogfx_graphics_pso_desc, GraphicsPSODesc, rasterization);

LAYOUT(nogfx_mesh_pso_desc, MeshPSODesc);
FIELD(nogfx_mesh_pso_desc, MeshPSODesc, task);
FIELD(nogfx_mesh_pso_desc, MeshPSODesc, mesh);
FIELD(nogfx_mesh_pso_desc, MeshPSODesc, fragment);
SPAN(nogfx_mesh_pso_desc, color_targets, color_target_count, MeshPSODesc, color_targets);
FIELD(nogfx_mesh_pso_desc, MeshPSODesc, depth_format);
FIELD(nogfx_mesh_pso_desc, MeshPSODesc, stencil_format);
FIELD(nogfx_mesh_pso_desc, MeshPSODesc, rasterization);

LAYOUT(nogfx_clear_color, ClearColor);
FIELD(nogfx_clear_color, ClearColor, x);
FIELD(nogfx_clear_color, ClearColor, y);
FIELD(nogfx_clear_color, ClearColor, z);
FIELD(nogfx_clear_color, ClearColor, w);

LAYOUT(nogfx_color_attachment, ColorAttachment);
FIELD(nogfx_color_attachment, ColorAttachment, render_view);
FIELD(nogfx_color_attachment, ColorAttachment, load);
FIELD(nogfx_color_attachment, ColorAttachment, store);
FIELD(nogfx_color_attachment, ColorAttachment, clear);

LAYOUT(nogfx_depth_attachment, DepthAttachment);
FIELD(nogfx_depth_attachment, DepthAttachment, render_view);
FIELD(nogfx_depth_attachment, DepthAttachment, load);
FIELD(nogfx_depth_attachment, DepthAttachment, store);
FIELD(nogfx_depth_attachment, DepthAttachment, clear);

LAYOUT(nogfx_stencil_attachment, StencilAttachment);
FIELD(nogfx_stencil_attachment, StencilAttachment, render_view);
FIELD(nogfx_stencil_attachment, StencilAttachment, load);
FIELD(nogfx_stencil_attachment, StencilAttachment, store);
FIELD(nogfx_stencil_attachment, StencilAttachment, clear);

LAYOUT(nogfx_rendering_desc, RenderingDesc);
SPAN(nogfx_rendering_desc, colors, color_count, RenderingDesc, colors);
FIELD(nogfx_rendering_desc, RenderingDesc, depth);
FIELD(nogfx_rendering_desc, RenderingDesc, stencil);

// ---- Conversions --------------------------------------------------------------------------------

// Bit-copy between layout-identical value types.
template<typename To, typename From>
[[nodiscard]] inline To bits(const From& from) noexcept
{
    static_assert(sizeof(To) == sizeof(From) && __is_trivially_copyable(To) && __is_trivially_copyable(From));
    To to;
    memcpy(static_cast<void*>(&to), static_cast<const void*>(&from), sizeof(To));
    return to;
}

// View a C struct as its C++ counterpart.
template<typename Cpp, typename C>
[[nodiscard]] inline const Cpp& view(const C* c) noexcept
{
    static_assert(same_shape<C, Cpp>);
    return *reinterpret_cast<const Cpp*>(c);
}

// Opaque handles: nogfx_x* and gpu::X* are the same pointer.
template<typename Cpp, typename C>
[[nodiscard]] inline Cpp* handle(C* c) noexcept
{
    return reinterpret_cast<Cpp*>(c);
}
template<typename Cpp, typename C>
[[nodiscard]] inline const Cpp* handle(const C* c) noexcept
{
    return reinterpret_cast<const Cpp*>(c);
}

[[nodiscard]] inline gpu::GpuRange range(nogfx_gpu_range r) noexcept
{
    return {.gpu = r.gpu, .size = r.size};
}
[[nodiscard]] inline gpu::uint32x3 x3(nogfx_uint32x3 v) noexcept
{
    return {.x = v.x, .y = v.y, .z = v.z};
}

inline gpu::Device* dev(nogfx_device* d) noexcept { return handle<gpu::Device>(d); }
inline const gpu::Device* dev(const nogfx_device* d) noexcept { return handle<gpu::Device>(d); }
inline gpu::CommandBuffer* cmd(nogfx_command_buffer* c) noexcept { return handle<gpu::CommandBuffer>(c); }

thread_local nogfx_error_callback c_error_callback = nullptr;

void error_trampoline(const char* message, bool fatal) noexcept
{
    if (nogfx_error_callback callback = c_error_callback)
    {
        callback(message, fatal);
    }
}

} // namespace

extern "C" {

// ---- Defaults -----------------------------------------------------------------------------------

#define NOGFX_DEFAULT(c_name, cpp_type) \
    nogfx_##c_name nogfx_default_##c_name(void) { return bits<nogfx_##c_name>(gpu::cpp_type{}); }

NOGFX_DEFAULT(submit_desc, SubmitDesc)
NOGFX_DEFAULT(device_desc, DeviceDesc)
NOGFX_DEFAULT(texture_desc, TextureDesc)
NOGFX_DEFAULT(render_view_desc, RenderViewDesc)
NOGFX_DEFAULT(texture_descriptor_desc, TextureDescriptorDesc)
NOGFX_DEFAULT(texture_copy_desc, TextureCopyDesc)
NOGFX_DEFAULT(sampler_desc, SamplerDesc)
NOGFX_DEFAULT(blend_state, BlendState)
NOGFX_DEFAULT(color_target_desc, ColorTargetDesc)
NOGFX_DEFAULT(rasterization_state, RasterizationState)
NOGFX_DEFAULT(viewport, Viewport)
NOGFX_DEFAULT(scissor, Scissor)
NOGFX_DEFAULT(stencil_face_state, StencilFaceState)
NOGFX_DEFAULT(depth_stencil_state, DepthStencilState)
NOGFX_DEFAULT(shader_stage, ShaderStage)
NOGFX_DEFAULT(graphics_pso_desc, GraphicsPSODesc)
NOGFX_DEFAULT(mesh_pso_desc, MeshPSODesc)
NOGFX_DEFAULT(color_attachment, ColorAttachment)
NOGFX_DEFAULT(depth_attachment, DepthAttachment)
NOGFX_DEFAULT(stencil_attachment, StencilAttachment)
NOGFX_DEFAULT(rendering_desc, RenderingDesc)

// ---- Diagnostics --------------------------------------------------------------------------------

nogfx_backend nogfx_get_backend(void)
{
#if defined(__APPLE__)
    return NOGFX_BACKEND_METAL;
#else
    return NOGFX_BACKEND_VULKAN;
#endif
}

void nogfx_set_error_callback(nogfx_error_callback callback)
{
    c_error_callback = callback;
    gpu::set_error_callback(callback ? error_trampoline : nullptr);
}

nogfx_texture_format_info nogfx_get_texture_format_info(nogfx_format format)
{
    return bits<nogfx_texture_format_info>(gpu::get_texture_format_info(static_cast<gpu::Format>(format)));
}

// ---- Device -------------------------------------------------------------------------------------

nogfx_device_init nogfx_create_device(const nogfx_device_desc* desc)
{
    return bits<nogfx_device_init>(desc ? gpu::create_device(view<gpu::DeviceDesc>(desc)) : gpu::create_device());
}

void nogfx_destroy_device(nogfx_device* device)
{
    gpu::destroy_device(dev(device));
}

const nogfx_device_caps* nogfx_get_device_caps(const nogfx_device* device)
{
    return reinterpret_cast<const nogfx_device_caps*>(&gpu::get_device_caps(dev(device)));
}

bool nogfx_supports_texture_format(const nogfx_device* device, nogfx_format format, nogfx_texture_usage usage)
{
    return gpu::supports_texture_format(dev(device), static_cast<gpu::Format>(format), static_cast<gpu::TextureUsage>(usage));
}

nogfx_uint32x2 nogfx_get_drawable_extent(nogfx_device* device)
{
    return bits<nogfx_uint32x2>(gpu::get_drawable_extent(dev(device)));
}

nogfx_error nogfx_set_swapchain_format(nogfx_device* device, nogfx_format format, nogfx_color_space color_space)
{
    return static_cast<nogfx_error>(
        gpu::set_swapchain_format(dev(device), static_cast<gpu::Format>(format), static_cast<gpu::ColorSpace>(color_space)));
}

nogfx_timeline_semaphore* nogfx_create_timeline_semaphore(nogfx_device* device, uint64_t initial_value)
{
    return handle<nogfx_timeline_semaphore>(gpu::create_timeline_semaphore(dev(device), initial_value));
}

void nogfx_destroy_timeline_semaphore(nogfx_timeline_semaphore* semaphore)
{
    gpu::destroy_timeline_semaphore(handle<gpu::TimelineSemaphore>(semaphore));
}

uint64_t nogfx_timeline_completed_value(const nogfx_timeline_semaphore* semaphore)
{
    return gpu::timeline_completed_value(handle<gpu::TimelineSemaphore>(semaphore));
}

void nogfx_wait_timeline(nogfx_timeline_point point)
{
    gpu::wait_timeline(bits<gpu::TimelinePoint>(point));
}

void nogfx_wait_idle(nogfx_device* device)
{
    gpu::wait_idle(dev(device));
}

// ---- Presentation -------------------------------------------------------------------------------

nogfx_swapchain_frame nogfx_acquire(nogfx_command_buffer* commands)
{
    return bits<nogfx_swapchain_frame>(gpu::acquire(cmd(commands)));
}

void nogfx_submit_and_present(nogfx_device* device, const nogfx_submit_desc* desc)
{
    gpu::submit_and_present(dev(device), view<gpu::SubmitDesc>(desc));
}

// ---- Memory and textures ------------------------------------------------------------------------

nogfx_gpu_heap nogfx_create_gpu_heap(nogfx_device* device, uint64_t byte_count, nogfx_memory_type memory)
{
    return bits<nogfx_gpu_heap>(gpu::create_gpu_heap(dev(device), byte_count, static_cast<gpu::MemoryType>(memory)));
}

void nogfx_destroy_gpu_heap(const nogfx_gpu_heap* heap)
{
    gpu::destroy_gpu_heap(view<gpu::GpuHeap>(heap));
}

nogfx_texture_heap nogfx_create_texture_heap(nogfx_device* device, uint64_t byte_count)
{
    return bits<nogfx_texture_heap>(gpu::create_texture_heap(dev(device), byte_count));
}

void nogfx_destroy_texture_heap(const nogfx_texture_heap* heap)
{
    gpu::destroy_texture_heap(view<gpu::TextureHeap>(heap));
}

nogfx_size_align nogfx_get_texture_size_align(nogfx_device* device, const nogfx_texture_desc* desc)
{
    return bits<nogfx_size_align>(gpu::get_texture_size_align(dev(device), view<gpu::TextureDesc>(desc)));
}

nogfx_texture* nogfx_create_texture(nogfx_device* device, const nogfx_texture_desc* desc, const nogfx_texture_heap* heap, uint64_t offset)
{
    return handle<nogfx_texture>(gpu::create_texture(dev(device), view<gpu::TextureDesc>(desc), view<gpu::TextureHeap>(heap), offset));
}

void nogfx_destroy_texture(nogfx_texture* texture)
{
    gpu::destroy_texture(handle<gpu::Texture>(texture));
}

nogfx_render_view* nogfx_create_render_view(nogfx_texture* texture, const nogfx_render_view_desc* desc)
{
    gpu::Texture* t = handle<gpu::Texture>(texture);
    return handle<nogfx_render_view>(desc ? gpu::create_render_view(t, view<gpu::RenderViewDesc>(desc)) : gpu::create_render_view(t));
}

void nogfx_destroy_render_view(nogfx_render_view* render_view)
{
    gpu::destroy_render_view(handle<gpu::RenderView>(render_view));
}

nogfx_texture_descriptor_heap* nogfx_create_texture_descriptor_heap(nogfx_device* device, uint32_t capacity)
{
    return handle<nogfx_texture_descriptor_heap>(gpu::create_texture_descriptor_heap(dev(device), capacity));
}

void nogfx_destroy_texture_descriptor_heap(nogfx_texture_descriptor_heap* heap)
{
    gpu::destroy_texture_descriptor_heap(handle<gpu::TextureDescriptorHeap>(heap));
}

void nogfx_write_texture_descriptor(nogfx_texture_descriptor_heap* heap, uint32_t index, const nogfx_texture* texture,
                                    nogfx_texture_descriptor_type type, const nogfx_texture_descriptor_desc* desc)
{
    gpu::write_texture_descriptor(handle<gpu::TextureDescriptorHeap>(heap), index, handle<gpu::Texture>(texture),
                                  static_cast<gpu::TextureDescriptorType>(type),
                                  desc ? view<gpu::TextureDescriptorDesc>(desc) : gpu::TextureDescriptorDesc{});
}

void nogfx_copy_texture_descriptors(const nogfx_texture_descriptor_heap* source, uint32_t source_index,
                                    nogfx_texture_descriptor_heap* destination, uint32_t destination_index, uint32_t count)
{
    gpu::copy_texture_descriptors(handle<gpu::TextureDescriptorHeap>(source), source_index, handle<gpu::TextureDescriptorHeap>(destination),
                                  destination_index, count);
}

nogfx_sampler_descriptor_heap* nogfx_create_sampler_descriptor_heap(nogfx_device* device, uint32_t capacity)
{
    return handle<nogfx_sampler_descriptor_heap>(gpu::create_sampler_descriptor_heap(dev(device), capacity));
}

void nogfx_destroy_sampler_descriptor_heap(nogfx_sampler_descriptor_heap* heap)
{
    gpu::destroy_sampler_descriptor_heap(handle<gpu::SamplerDescriptorHeap>(heap));
}

void nogfx_write_sampler_descriptor(nogfx_sampler_descriptor_heap* heap, uint32_t index, const nogfx_sampler_desc* desc)
{
    gpu::write_sampler_descriptor(handle<gpu::SamplerDescriptorHeap>(heap), index,
                                  desc ? view<gpu::SamplerDesc>(desc) : gpu::SamplerDesc{});
}

void nogfx_copy_sampler_descriptors(const nogfx_sampler_descriptor_heap* source, uint32_t source_index,
                                    nogfx_sampler_descriptor_heap* destination, uint32_t destination_index, uint32_t count)
{
    gpu::copy_sampler_descriptors(handle<gpu::SamplerDescriptorHeap>(source), source_index, handle<gpu::SamplerDescriptorHeap>(destination),
                                  destination_index, count);
}

// ---- Pipelines ----------------------------------------------------------------------------------

nogfx_pso* nogfx_create_graphics_pso(nogfx_device* device, const nogfx_graphics_pso_desc* desc)
{
    return handle<nogfx_pso>(gpu::create_graphics_pso(dev(device), view<gpu::GraphicsPSODesc>(desc)));
}

nogfx_pso* nogfx_create_mesh_pso(nogfx_device* device, const nogfx_mesh_pso_desc* desc)
{
    return handle<nogfx_pso>(gpu::create_mesh_pso(dev(device), view<gpu::MeshPSODesc>(desc)));
}

nogfx_pso* nogfx_create_compute_pso(nogfx_device* device, const nogfx_shader_stage* compute)
{
    return handle<nogfx_pso>(gpu::create_compute_pso(dev(device), view<gpu::ShaderStage>(compute)));
}

void nogfx_destroy_pso(nogfx_pso* pso)
{
    gpu::destroy_pso(handle<gpu::PSO>(pso));
}

// ---- Command recording and submission -----------------------------------------------------------

nogfx_command_pool* nogfx_create_command_pool(nogfx_device* device, uint32_t queue_index)
{
    return handle<nogfx_command_pool>(gpu::create_command_pool(dev(device), queue_index));
}

void nogfx_destroy_command_pool(nogfx_command_pool* pool)
{
    gpu::destroy_command_pool(handle<gpu::CommandPool>(pool));
}

void nogfx_reset_command_pool(nogfx_command_pool* pool)
{
    gpu::reset_command_pool(handle<gpu::CommandPool>(pool));
}

nogfx_command_buffer* nogfx_begin_commands(nogfx_command_pool* pool)
{
    return handle<nogfx_command_buffer>(gpu::begin_commands(handle<gpu::CommandPool>(pool)));
}

void nogfx_end_commands(nogfx_command_buffer* commands)
{
    gpu::end_commands(cmd(commands));
}

void nogfx_submit(nogfx_device* device, const nogfx_submit_desc* desc, uint32_t queue_index)
{
    gpu::submit(dev(device), view<gpu::SubmitDesc>(desc), queue_index);
}

void nogfx_set_texture_descriptor_heap(nogfx_command_buffer* commands, nogfx_texture_descriptor_heap* heap)
{
    gpu::set_texture_descriptor_heap(cmd(commands), handle<gpu::TextureDescriptorHeap>(heap));
}

void nogfx_set_sampler_descriptor_heap(nogfx_command_buffer* commands, nogfx_sampler_descriptor_heap* heap)
{
    gpu::set_sampler_descriptor_heap(cmd(commands), handle<gpu::SamplerDescriptorHeap>(heap));
}

void nogfx_initialize_texture(nogfx_command_buffer* commands, nogfx_texture* texture)
{
    gpu::initialize_texture(cmd(commands), handle<gpu::Texture>(texture));
}

void nogfx_copy_memory(nogfx_command_buffer* commands, nogfx_gpu_range source, nogfx_gpu_range destination)
{
    gpu::copy_memory(cmd(commands), range(source), range(destination));
}

void nogfx_copy_memory_to_texture(nogfx_command_buffer* commands, nogfx_gpu_range source, nogfx_texture* destination,
                                  const nogfx_texture_copy_desc* copy)
{
    gpu::copy_memory_to_texture(cmd(commands), range(source), handle<gpu::Texture>(destination),
                                copy ? view<gpu::TextureCopyDesc>(copy) : gpu::TextureCopyDesc{});
}

void nogfx_copy_texture_to_memory(nogfx_command_buffer* commands, nogfx_texture* source, nogfx_gpu_range destination,
                                  const nogfx_texture_copy_desc* copy)
{
    gpu::copy_texture_to_memory(cmd(commands), handle<gpu::Texture>(source), range(destination),
                                copy ? view<gpu::TextureCopyDesc>(copy) : gpu::TextureCopyDesc{});
}

void nogfx_barrier(nogfx_command_buffer* commands, nogfx_stage before, nogfx_access before_access, nogfx_stage after,
                   nogfx_access after_access)
{
    gpu::barrier(cmd(commands), static_cast<gpu::Stage>(before), static_cast<gpu::Access>(before_access), static_cast<gpu::Stage>(after),
                 static_cast<gpu::Access>(after_access));
}

void nogfx_write_timestamp(nogfx_command_buffer* commands, uint64_t* cpu_destination, nogfx_stage stage)
{
    static_assert(sizeof(uint64_t) == sizeof(gpu::uint64));
    gpu::write_timestamp(cmd(commands), reinterpret_cast<gpu::uint64*>(cpu_destination), static_cast<gpu::Stage>(stage));
}

void nogfx_read_timestamps(nogfx_command_pool* pool)
{
    gpu::read_timestamps(handle<gpu::CommandPool>(pool));
}

void nogfx_begin_render_pass(nogfx_command_buffer* commands, const nogfx_rendering_desc* desc, nogfx_rendering_flags flags)
{
    gpu::begin_render_pass(cmd(commands), view<gpu::RenderingDesc>(desc), static_cast<gpu::RenderingFlags>(flags));
}

void nogfx_end_render_pass(nogfx_command_buffer* commands)
{
    gpu::end_render_pass(cmd(commands));
}

void nogfx_set_viewport(nogfx_command_buffer* commands, const nogfx_viewport* viewport)
{
    gpu::set_viewport(cmd(commands), view<gpu::Viewport>(viewport));
}

void nogfx_set_scissor(nogfx_command_buffer* commands, const nogfx_scissor* scissor)
{
    gpu::set_scissor(cmd(commands), view<gpu::Scissor>(scissor));
}

void nogfx_set_depth_stencil(nogfx_command_buffer* commands, const nogfx_depth_stencil_state* state)
{
    gpu::set_depth_stencil(cmd(commands), view<gpu::DepthStencilState>(state));
}

void nogfx_bind_pso(nogfx_command_buffer* commands, const nogfx_pso* pso)
{
    gpu::bind_pso(cmd(commands), handle<gpu::PSO>(pso));
}

void nogfx_draw(nogfx_command_buffer* commands, const void* root, uint32_t vertex_count, uint32_t instance_count, uint32_t first_vertex,
                uint32_t first_instance)
{
    gpu::draw(cmd(commands), root, vertex_count, instance_count, first_vertex, first_instance);
}

void nogfx_draw_indexed(nogfx_command_buffer* commands, const void* root, nogfx_gpu_range indices, nogfx_index_type type,
                        uint32_t index_count, uint32_t instance_count, uint32_t first_index, int32_t vertex_offset, uint32_t first_instance)
{
    gpu::draw_indexed(cmd(commands), root, range(indices), static_cast<gpu::IndexType>(type), index_count, instance_count, first_index,
                      vertex_offset, first_instance);
}

void nogfx_draw_indirect(nogfx_command_buffer* commands, const void* root, nogfx_gpu_range arguments, uint32_t draw_count, uint32_t stride)
{
    gpu::draw_indirect(cmd(commands), root, range(arguments), draw_count, stride);
}

void nogfx_draw_indexed_indirect(nogfx_command_buffer* commands, const void* root, nogfx_gpu_range indices, nogfx_index_type type,
                                 nogfx_gpu_range arguments, uint32_t draw_count, uint32_t stride)
{
    gpu::draw_indexed_indirect(cmd(commands), root, range(indices), static_cast<gpu::IndexType>(type), range(arguments), draw_count, stride);
}

void nogfx_dispatch(nogfx_command_buffer* commands, const void* root, nogfx_uint32x3 group_count)
{
    gpu::dispatch(cmd(commands), root, x3(group_count));
}

void nogfx_dispatch_indirect(nogfx_command_buffer* commands, const void* root, nogfx_gpu_range arguments)
{
    gpu::dispatch_indirect(cmd(commands), root, range(arguments));
}

void nogfx_draw_meshlets(nogfx_command_buffer* commands, const void* root, nogfx_uint32x3 group_count)
{
    gpu::draw_meshlets(cmd(commands), root, x3(group_count));
}

void nogfx_draw_meshlets_indirect(nogfx_command_buffer* commands, const void* root, nogfx_gpu_range arguments, uint32_t draw_count,
                                  uint32_t stride)
{
    gpu::draw_meshlets_indirect(cmd(commands), root, range(arguments), draw_count, stride);
}

} // extern "C"
