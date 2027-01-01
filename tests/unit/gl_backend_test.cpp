#include <gtest/gtest.h>

#include <cstring>
#include <string>

#include "rhi_c.h"

namespace {

std::string last_error_message() {
    char buf[512] = {};
    rhi_get_last_error(buf, sizeof(buf));
    return buf;
}

rhi_device_desc_t gl_device_desc() {
    rhi_device_desc_t desc{};
    desc.struct_size = sizeof(desc);
    desc.backend = RHI_BACKEND_GL;
    desc.flags = RHI_DEVICE_VALIDATION | RHI_DEVICE_PERF_MARKERS;
    desc.adapter_index = 0;
    desc.app_name = "rookie_rhi_gl_backend_tests";
    return desc;
}

rhi_texture_desc_t color_target_desc(uint32_t width = 16, uint32_t height = 16) {
    rhi_texture_desc_t desc{};
    desc.struct_size = sizeof(desc);
    desc.width = width;
    desc.height = height;
    desc.depth = 1;
    desc.mip_levels = 1;
    desc.array_layers = 1;
    desc.sample_count = 1;
    desc.format = RHI_FORMAT_RGBA8_UNORM;
    desc.usage = RHI_USAGE_COLOR_ATTACHMENT | RHI_USAGE_TRANSFER_SRC | RHI_USAGE_SAMPLED;
    return desc;
}

rhi_buffer_desc_t host_buffer_desc(uint64_t size, uint32_t usage = RHI_USAGE_VERTEX) {
    rhi_buffer_desc_t desc{};
    desc.struct_size = sizeof(desc);
    desc.size = size;
    desc.usage = usage | RHI_USAGE_HOST_MAPPED;
    desc.memory_type = RHI_MEMORY_HOST_VISIBLE;
    return desc;
}

TEST(GlBackend, CreatesDeviceReportsCapsAndInfo) {
    rhi_device_desc_t desc = gl_device_desc();
    rhi_device_t device = rhi_device_create(&desc);
    ASSERT_NE(device, nullptr) << last_error_message();
    EXPECT_EQ(rhi_device_get_backend(device), RHI_BACKEND_GL);
    ASSERT_NE(rhi_device_get_name(device), nullptr);
    EXPECT_GT(std::strlen(rhi_device_get_name(device)), 0u);

    EXPECT_EQ(rhi_device_get_bindless_caps(device), 0u);
    EXPECT_EQ(rhi_device_get_indirect_caps(device), 0u);
    EXPECT_EQ(rhi_device_get_modern_caps(device) & RHI_MODERN_MEMORY_ALIASING, 0u);
    EXPECT_EQ(rhi_device_get_modern_caps(device) & RHI_MODERN_ENHANCED_BARRIERS, 0u);
    EXPECT_EQ(rhi_device_get_external_caps(device), 0u);
    EXPECT_NE(rhi_device_get_timestamp_caps(device) & RHI_TIMESTAMP_PER_QUEUE, 0u);
    EXPECT_DOUBLE_EQ(rhi_device_get_timestamp_period_ns(device), 1.0);

    rhi_device_info_t info{};
    info.struct_size = sizeof(info);
    ASSERT_EQ(rhi_device_get_info(device, &info), RHI_OK) << last_error_message();
    EXPECT_EQ(info.backend, RHI_BACKEND_GL);
    EXPECT_GT(info.api_version, 0u);
    EXPECT_GT(std::strlen(info.device_name), 0u);
    EXPECT_GT(std::strlen(info.driver_name), 0u);
    EXPECT_GT(std::strlen(info.driver_info), 0u);

    rhi_subgroup_size_t size{};
    size.struct_size = sizeof(size);
    const rhi_status_t subgroup_status = rhi_device_get_subgroup_size(device, 0, &size);
    if (subgroup_status == RHI_OK) {
        EXPECT_GE(size.max_size, size.min_size);
        EXPECT_GE(size.min_size, 1u);
    } else {
        EXPECT_EQ(subgroup_status, RHI_ERR_UNSUPPORTED);
    }

    // Non-zero adapter index is rejected explicitly.
    rhi_device_desc_t bad = desc;
    bad.adapter_index = 1;
    EXPECT_EQ(rhi_device_create(&bad), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    rhi_device_destroy(device);
}

TEST(GlBackend, DepthAttachmentClearReadback) {
    rhi_device_desc_t device_desc = gl_device_desc();
    rhi_device_t device = rhi_device_create(&device_desc);
    ASSERT_NE(device, nullptr) << last_error_message();

    rhi_texture_desc_t color_desc = color_target_desc(8, 8);
    rhi_resource_t color = rhi_texture_create(device, &color_desc);
    ASSERT_NE(color, nullptr) << last_error_message();

    rhi_texture_desc_t depth_desc{};
    depth_desc.struct_size = sizeof(depth_desc);
    depth_desc.width = 8;
    depth_desc.height = 8;
    depth_desc.depth = 1;
    depth_desc.mip_levels = 1;
    depth_desc.array_layers = 1;
    depth_desc.sample_count = 1;
    depth_desc.format = RHI_FORMAT_D32_FLOAT;
    depth_desc.usage = RHI_USAGE_DEPTH_STENCIL | RHI_USAGE_TRANSFER_SRC;
    rhi_resource_t depth = rhi_texture_create(device, &depth_desc);
    ASSERT_NE(depth, nullptr) << last_error_message();

    rhi_buffer_desc_t readback_desc = host_buffer_desc(8 * 8 * 4, RHI_USAGE_TRANSFER_DST);
    rhi_resource_t readback = rhi_buffer_create(device, &readback_desc);
    ASSERT_NE(readback, nullptr) << last_error_message();

    rhi_shader_desc_t shader_desc{};
    shader_desc.struct_size = sizeof(shader_desc);
    shader_desc.shader_path = "tests/shaders/pbr.hlsl";
    shader_desc.stage = RHI_SHADER_STAGE_VERTEX;
    shader_desc.entry_point = "VSMain";
    rhi_shader_t vs = rhi_shader_compile(device, &shader_desc);
    shader_desc.stage = RHI_SHADER_STAGE_FRAGMENT;
    shader_desc.entry_point = "PSMain";
    rhi_shader_t fs = rhi_shader_compile(device, &shader_desc);
    ASSERT_NE(vs, nullptr) << last_error_message();
    ASSERT_NE(fs, nullptr) << last_error_message();

    static const rhi_vertex_attribute_desc_t attrs[] = {
        {0, RHI_VERTEX_FORMAT_FLOAT2, 0},
        {1, RHI_VERTEX_FORMAT_FLOAT2, 8},
    };
    rhi_pipeline_desc_t pipeline_desc{};
    pipeline_desc.struct_size = sizeof(pipeline_desc);
    uint64_t vertex_size = 0;
    uint64_t fragment_size = 0;
    pipeline_desc.vertex_spirv = rhi_shader_get_spirv(vs, &vertex_size);
    pipeline_desc.vertex_spirv_size = vertex_size;
    pipeline_desc.fragment_spirv = rhi_shader_get_spirv(fs, &fragment_size);
    pipeline_desc.fragment_spirv_size = fragment_size;
    pipeline_desc.vertex_stride = 16;
    pipeline_desc.vertex_attributes = attrs;
    pipeline_desc.vertex_attribute_count = 2;
    pipeline_desc.color_format = RHI_FORMAT_RGBA8_UNORM;
    pipeline_desc.push_constant_size = 48;
    pipeline_desc.push_constant_stages = RHI_SHADER_STAGE_VERTEX | RHI_SHADER_STAGE_FRAGMENT;
    pipeline_desc.cull_mode = RHI_CULL_NONE;
    pipeline_desc.vertex_entry_point = "VSMain";
    pipeline_desc.fragment_entry_point = "PSMain";
    pipeline_desc.depth_format = RHI_FORMAT_D32_FLOAT;
    pipeline_desc.depth_test_enable = 1;
    pipeline_desc.depth_write_enable = 1;
    pipeline_desc.depth_compare_op = RHI_COMPARE_LESS_EQUAL;
    rhi_pipeline_t pipeline = rhi_pipeline_create(device, &pipeline_desc);
    ASSERT_NE(pipeline, nullptr) << last_error_message();

    rhi_queue_t queue = rhi_queue_create(device, RHI_QUEUE_GRAPHICS);
    rhi_timeline_t timeline = rhi_timeline_create(device, 0);
    rhi_cmd_t cmd = rhi_cmd_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_barrier_desc_t to_color{};
    to_color.struct_size = sizeof(to_color);
    to_color.before_stage_mask = RHI_STAGE_TOP_OF_PIPE;
    to_color.after_stage_mask = RHI_STAGE_COLOR_ATTACHMENT;
    to_color.after_access_mask = RHI_ACCESS_COLOR_ATTACHMENT_WRITE;
    to_color.layout = RHI_LAYOUT_COLOR_ATTACHMENT;
    to_color.resource = color;
    rhi_cmd_barrier_enhanced(cmd, &to_color, 1);
    rhi_barrier_desc_t to_depth{};
    to_depth.struct_size = sizeof(to_depth);
    to_depth.before_stage_mask = RHI_STAGE_TOP_OF_PIPE;
    to_depth.after_stage_mask = RHI_STAGE_EARLY_DEPTH | RHI_STAGE_LATE_DEPTH;
    to_depth.after_access_mask = RHI_ACCESS_DEPTH_STENCIL_WRITE;
    to_depth.layout = RHI_LAYOUT_DEPTH_STENCIL_ATTACHMENT;
    to_depth.resource = depth;
    rhi_cmd_barrier_enhanced(cmd, &to_depth, 1);
    rhi_render_target_desc_t target{};
    target.struct_size = sizeof(target);
    target.color_texture = color;
    target.load_op = RHI_LOAD_OP_CLEAR;
    target.clear_color[3] = 1.0F;
    target.depth_texture = depth;
    target.depth_load_op = RHI_LOAD_OP_CLEAR;
    target.clear_depth = 0.25F;
    rhi_cmd_begin_render(cmd, &target);
    rhi_cmd_bind_pipeline(cmd, pipeline);
    rhi_cmd_end_render(cmd);
    rhi_barrier_desc_t to_transfer{};
    to_transfer.struct_size = sizeof(to_transfer);
    to_transfer.before_stage_mask = RHI_STAGE_LATE_DEPTH;
    to_transfer.before_access_mask = RHI_ACCESS_DEPTH_STENCIL_WRITE;
    to_transfer.after_stage_mask = RHI_STAGE_TRANSFER;
    to_transfer.after_access_mask = RHI_ACCESS_TRANSFER_READ;
    to_transfer.layout = RHI_LAYOUT_TRANSFER_SRC;
    to_transfer.resource = depth;
    rhi_cmd_barrier_enhanced(cmd, &to_transfer, 1);
    rhi_cmd_copy_texture_to_buffer(cmd, depth, readback, 0);
    ASSERT_EQ(rhi_cmd_end(cmd), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_queue_submit(queue, cmd, timeline, 1), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_timeline_wait_timeout(timeline, 1, 1000000000ull), RHI_OK)
        << last_error_message();

    void* pixels = nullptr;
    ASSERT_EQ(rhi_buffer_map(readback, 0, 8 * 8 * 4, &pixels), RHI_OK) << last_error_message();
    const float* depths = static_cast<const float*>(pixels);
    for (int i = 0; i < 64; ++i) {
        EXPECT_NEAR(depths[i], 0.25F, 1e-4F) << "depth pixel " << i;
    }
    rhi_buffer_unmap(readback);

    rhi_cmd_destroy(cmd);
    rhi_timeline_destroy(timeline);
    rhi_queue_destroy(queue);
    rhi_pipeline_destroy(pipeline);
    rhi_shader_destroy(vs);
    rhi_shader_destroy(fs);
    rhi_resource_destroy(readback);
    rhi_resource_destroy(depth);
    rhi_resource_destroy(color);
    rhi_device_destroy(device);
}

TEST(GlBackend, ResourcesMapAndUnsupportedCapabilities) {
    rhi_device_desc_t desc = gl_device_desc();
    rhi_device_t device = rhi_device_create(&desc);
    ASSERT_NE(device, nullptr) << last_error_message();

    rhi_texture_desc_t tex_desc = color_target_desc(32, 32);
    rhi_resource_t texture = rhi_texture_create(device, &tex_desc);
    ASSERT_NE(texture, nullptr) << last_error_message();
    rhi_resource_info_t info{};
    info.struct_size = sizeof(info);
    ASSERT_EQ(rhi_resource_get_info(texture, &info), RHI_OK);
    EXPECT_EQ(info.kind, RHI_RESOURCE_TEXTURE);
    EXPECT_EQ(info.width, 32u);
    EXPECT_EQ(info.height, 32u);
    EXPECT_EQ(info.format, RHI_FORMAT_RGBA8_UNORM);
    EXPECT_GT(info.size_bytes, 0u);

    rhi_buffer_desc_t buf_desc = host_buffer_desc(256);
    rhi_resource_t buffer = rhi_buffer_create(device, &buf_desc);
    ASSERT_NE(buffer, nullptr) << last_error_message();
    void* mapped = nullptr;
    ASSERT_EQ(rhi_buffer_map(buffer, 0, 64, &mapped), RHI_OK) << last_error_message();
    ASSERT_NE(mapped, nullptr);
    std::memset(mapped, 0x5A, 64);
    rhi_buffer_unmap(buffer);

    ASSERT_EQ(rhi_buffer_map(buffer, 16, 32, &mapped), RHI_OK) << last_error_message();
    ASSERT_NE(mapped, nullptr);
    EXPECT_EQ(static_cast<unsigned char*>(mapped)[0], 0x5A);
    rhi_buffer_unmap(buffer);

    rhi_sampler_desc_t sampler_desc{};
    sampler_desc.struct_size = sizeof(sampler_desc);
    sampler_desc.min_filter = RHI_FILTER_LINEAR;
    sampler_desc.mag_filter = RHI_FILTER_LINEAR;
    sampler_desc.mip_filter = RHI_FILTER_LINEAR_MIPMAP_LINEAR;
    sampler_desc.address_u = RHI_ADDRESS_REPEAT;
    sampler_desc.address_v = RHI_ADDRESS_REPEAT;
    sampler_desc.address_w = RHI_ADDRESS_REPEAT;
    sampler_desc.anisotropy = 2;
    sampler_desc.max_lod = 4.0F;
    rhi_resource_t sampler = rhi_sampler_create(device, &sampler_desc);
    ASSERT_NE(sampler, nullptr) << last_error_message();

    EXPECT_EQ(rhi_resource_get_bindless_handle(sampler), RHI_BINDLESS_HANDLE_INVALID);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_UNSUPPORTED);

    rhi_memory_desc_t memory_desc{};
    memory_desc.struct_size = sizeof(memory_desc);
    memory_desc.size = 1024;
    memory_desc.memory_type = RHI_MEMORY_DEVICE_LOCAL;
    memory_desc.flags = RHI_MEMORY_ALIASABLE;
    EXPECT_EQ(rhi_memory_create(device, &memory_desc), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_UNSUPPORTED);

    rhi_texture_desc_t shared = tex_desc;
    shared.flags = RHI_TEXTURE_SHARE_EXTERNAL;
    EXPECT_EQ(rhi_texture_create(device, &shared), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_UNSUPPORTED);

    rhi_external_memory_desc_t external{};
    external.struct_size = sizeof(external);
    external.handle_type = RHI_HANDLE_EGL_IMAGE;
    external.native_handle = reinterpret_cast<void*>(static_cast<uintptr_t>(0x1234));
    external.plane.struct_size = sizeof(external.plane);
    external.plane.width = 16;
    external.plane.height = 16;
    external.plane.format = RHI_FORMAT_RGBA8_UNORM;
    EXPECT_EQ(rhi_texture_import(device, &external, RHI_USAGE_SAMPLED, RHI_COLOR_SPACE_SRGB),
              nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_UNSUPPORTED);

    rhi_resource_destroy(sampler);
    rhi_resource_destroy(buffer);
    rhi_resource_destroy(texture);
    rhi_device_destroy(device);
}

TEST(GlBackend, RendersClearTargetAndReadsBackThroughBuffer) {
    rhi_device_desc_t desc = gl_device_desc();
    rhi_device_t device = rhi_device_create(&desc);
    ASSERT_NE(device, nullptr) << last_error_message();

    rhi_texture_desc_t target_desc = color_target_desc(8, 8);
    rhi_resource_t target = rhi_texture_create(device, &target_desc);
    ASSERT_NE(target, nullptr) << last_error_message();

    const uint64_t readback_bytes = 8ull * 8ull * 4ull;
    rhi_buffer_desc_t readback_desc{};
    readback_desc.struct_size = sizeof(readback_desc);
    readback_desc.size = readback_bytes;
    readback_desc.usage = RHI_USAGE_TRANSFER_DST | RHI_USAGE_HOST_MAPPED;
    readback_desc.memory_type = RHI_MEMORY_HOST_VISIBLE;
    rhi_resource_t readback = rhi_buffer_create(device, &readback_desc);
    ASSERT_NE(readback, nullptr) << last_error_message();

    rhi_queue_t queue = rhi_queue_create(device, RHI_QUEUE_GRAPHICS);
    rhi_cmd_t cmd = rhi_cmd_create(device, RHI_QUEUE_GRAPHICS);
    rhi_timeline_t timeline = rhi_timeline_create(device, 0);
    ASSERT_NE(queue, nullptr) << last_error_message();
    ASSERT_NE(cmd, nullptr) << last_error_message();
    ASSERT_NE(timeline, nullptr) << last_error_message();

    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK) << last_error_message();
    rhi_barrier_desc_t to_color{};
    to_color.struct_size = sizeof(to_color);
    to_color.before_stage_mask = RHI_STAGE_TOP_OF_PIPE;
    to_color.after_stage_mask = RHI_STAGE_COLOR_ATTACHMENT;
    to_color.after_access_mask = RHI_ACCESS_COLOR_ATTACHMENT_WRITE;
    to_color.layout = RHI_LAYOUT_COLOR_ATTACHMENT;
    to_color.resource = target;
    rhi_cmd_barrier_enhanced(cmd, &to_color, 1);

    rhi_render_target_desc_t render_target{};
    render_target.struct_size = sizeof(render_target);
    render_target.color_texture = target;
    render_target.load_op = RHI_LOAD_OP_CLEAR;
    render_target.clear_color[0] = 16.0F / 255.0F;
    render_target.clear_color[1] = 20.0F / 255.0F;
    render_target.clear_color[2] = 28.0F / 255.0F;
    render_target.clear_color[3] = 1.0F;
    rhi_cmd_begin_render(cmd, &render_target);
    rhi_cmd_begin_marker(cmd, "gl-clear", 0);
    rhi_cmd_marker_msg(cmd, "point", 0);
    rhi_cmd_end_marker(cmd);
    rhi_cmd_end_render(cmd);

    rhi_barrier_desc_t to_transfer{};
    to_transfer.struct_size = sizeof(to_transfer);
    to_transfer.before_stage_mask = RHI_STAGE_COLOR_ATTACHMENT;
    to_transfer.before_access_mask = RHI_ACCESS_COLOR_ATTACHMENT_WRITE;
    to_transfer.after_stage_mask = RHI_STAGE_TRANSFER;
    to_transfer.after_access_mask = RHI_ACCESS_TRANSFER_READ;
    to_transfer.layout = RHI_LAYOUT_TRANSFER_SRC;
    to_transfer.resource = target;
    rhi_cmd_barrier_enhanced(cmd, &to_transfer, 1);
    rhi_cmd_copy_texture_to_buffer(cmd, target, readback, 0);
    ASSERT_EQ(rhi_cmd_end(cmd), RHI_OK) << last_error_message();

    ASSERT_EQ(rhi_queue_submit(queue, cmd, timeline, 1), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_timeline_wait_timeout(timeline, 1, 1000000000ull), RHI_OK)
        << last_error_message();
    EXPECT_EQ(rhi_timeline_get_value(timeline), 1u);
    EXPECT_EQ(rhi_timeline_wait_timeout(timeline, 2, 0), RHI_ERR_TIMEOUT);

    void* pixels = nullptr;
    ASSERT_EQ(rhi_buffer_map(readback, 0, readback_bytes, &pixels), RHI_OK)
        << last_error_message();
    ASSERT_NE(pixels, nullptr);
    const uint8_t* bytes = static_cast<const uint8_t*>(pixels);
    for (int i = 0; i < 64; ++i) {
        EXPECT_EQ(bytes[i * 4 + 0], 16) << "pixel " << i;
        EXPECT_EQ(bytes[i * 4 + 1], 20) << "pixel " << i;
        EXPECT_EQ(bytes[i * 4 + 2], 28) << "pixel " << i;
        EXPECT_EQ(bytes[i * 4 + 3], 255) << "pixel " << i;
    }
    rhi_buffer_unmap(readback);

    const uint32_t frame_index = rhi_queue_get_last_submitted_frame_index(queue);
    rhi_frame_stats_t stats{};
    stats.struct_size = sizeof(stats);
    rhi_queue_get_frame_stats(queue, frame_index, &stats);
    EXPECT_EQ(stats.markers, 3u);

    // GL queues do not advertise GPU timeline waits; recording the wait is rejected through
    // the capability contract rather than failing late during submit.
    ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);
    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_wait_timeline(cmd, timeline, 7);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_UNSUPPORTED);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_UNSUPPORTED);
    ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    rhi_timeline_destroy(timeline);
    rhi_cmd_destroy(cmd);
    rhi_queue_destroy(queue);
    rhi_resource_destroy(readback);
    rhi_resource_destroy(target);
    rhi_device_destroy(device);
}

TEST(GlBackend, CreatesPipelineFromHlslPathsAndRecordsTimestamps) {
    rhi_device_desc_t desc = gl_device_desc();
    rhi_device_t device = rhi_device_create(&desc);
    ASSERT_NE(device, nullptr) << last_error_message();

    rhi_pipeline_desc_t pipeline_desc{};
    pipeline_desc.struct_size = sizeof(pipeline_desc);
    pipeline_desc.vertex_shader_path = "tests/shaders/pbr.hlsl";
    pipeline_desc.fragment_shader_path = "tests/shaders/pbr.hlsl";
    static const rhi_vertex_attribute_desc_t attrs[] = {
        {0, RHI_VERTEX_FORMAT_FLOAT2, 0},
        {1, RHI_VERTEX_FORMAT_FLOAT2, 8},
    };
    pipeline_desc.vertex_stride = 16;
    pipeline_desc.vertex_attributes = attrs;
    pipeline_desc.vertex_attribute_count = 2;
    pipeline_desc.color_format = RHI_FORMAT_RGBA8_UNORM;
    pipeline_desc.push_constant_size = 48;
    pipeline_desc.push_constant_stages = RHI_SHADER_STAGE_VERTEX | RHI_SHADER_STAGE_FRAGMENT;
    pipeline_desc.cull_mode = RHI_CULL_NONE;
    rhi_pipeline_t pipeline = rhi_pipeline_create(device, &pipeline_desc);
    ASSERT_NE(pipeline, nullptr) << last_error_message();

    rhi_query_pool_t pool = nullptr;
    ASSERT_EQ(rhi_query_pool_create_ex(device, 8, 1, &pool), RHI_OK) << last_error_message();
    uint32_t base = 0;
    ASSERT_EQ(rhi_query_pool_begin_frame(pool, 0, &base), RHI_OK) << last_error_message();

    rhi_queue_t queue = rhi_queue_create(device, RHI_QUEUE_GRAPHICS);
    rhi_cmd_t cmd = rhi_cmd_create(device, RHI_QUEUE_GRAPHICS);
    rhi_timeline_t timeline = rhi_timeline_create(device, 0);
    ASSERT_NE(queue, nullptr);
    ASSERT_NE(cmd, nullptr);
    ASSERT_NE(timeline, nullptr);

    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_write_timestamp(cmd, pool, base);
    ASSERT_EQ(rhi_cmd_end(cmd), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_queue_submit(queue, cmd, timeline, 1), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_timeline_wait_timeout(timeline, 1, 1000000000ull), RHI_OK)
        << last_error_message();
    rhi_timestamp_readback_t rb = rhi_query_pool_resolve(pool, base, 1);
    ASSERT_EQ(rb.count, 1u) << last_error_message();
    ASSERT_NE(rb.values, nullptr);
    ASSERT_NE(rb.available, nullptr);
    if (rb.available[0] != 0u) {
        EXPECT_GT(rb.values[0], 0u);
    }
    rhi_timestamp_readback_release(rb);

    rhi_pipeline_destroy(pipeline);
    rhi_timeline_destroy(timeline);
    rhi_cmd_destroy(cmd);
    rhi_queue_destroy(queue);
    rhi_query_pool_destroy(pool);
    rhi_device_destroy(device);
}

}  // namespace
