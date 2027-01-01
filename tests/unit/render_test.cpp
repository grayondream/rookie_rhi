#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <string>

#include "rhi_c.h"

namespace {

std::string last_error_message() {
    char buf[512] = {};
    rhi_get_last_error(buf, sizeof(buf));
    return buf;
}

rhi_device_desc_t make_device_desc() {
    rhi_device_desc_t desc{};
    desc.struct_size = sizeof(desc);
    desc.backend = RHI_BACKEND_VULKAN;
    desc.flags = RHI_DEVICE_VALIDATION;
    desc.adapter_index = 0;
    desc.app_name = "rookie_rhi_render_tests";
    return desc;
}

rhi_pipeline_desc_t make_base_pipeline_desc() {
    static const rhi_vertex_attribute_desc_t attrs[] = {
        {0, RHI_VERTEX_FORMAT_FLOAT2, 0},
        {1, RHI_VERTEX_FORMAT_FLOAT2, 8},
    };
    rhi_pipeline_desc_t desc{};
    desc.struct_size = sizeof(desc);
    desc.vertex_stride = 16;
    desc.vertex_attributes = attrs;
    desc.vertex_attribute_count = 2;
    desc.color_format = RHI_FORMAT_RGBA8_UNORM;
    desc.push_constant_size = 48;
    desc.push_constant_stages = RHI_SHADER_STAGE_VERTEX | RHI_SHADER_STAGE_FRAGMENT;
    desc.cull_mode = RHI_CULL_NONE;
    return desc;
}

rhi_pipeline_desc_t make_pipeline_desc(rhi_shader_t vertex_shader, rhi_shader_t fragment_shader) {
    rhi_pipeline_desc_t desc = make_base_pipeline_desc();
    uint64_t vertex_size_bytes = 0;
    uint64_t fragment_size_bytes = 0;
    desc.vertex_spirv = rhi_shader_get_spirv(vertex_shader, &vertex_size_bytes);
    desc.vertex_spirv_size = vertex_size_bytes;
    desc.fragment_spirv = rhi_shader_get_spirv(fragment_shader, &fragment_size_bytes);
    desc.fragment_spirv_size = fragment_size_bytes;
    desc.vertex_entry_point = "VSMain";
    desc.fragment_entry_point = "PSMain";
    return desc;
}

rhi_texture_desc_t make_color_target_desc() {
    rhi_texture_desc_t desc{};
    desc.struct_size = sizeof(desc);
    desc.width = 16;
    desc.height = 16;
    desc.depth = 1;
    desc.mip_levels = 1;
    desc.array_layers = 1;
    desc.sample_count = 1;
    desc.format = RHI_FORMAT_RGBA8_UNORM;
    desc.usage = RHI_USAGE_COLOR_ATTACHMENT | RHI_USAGE_TRANSFER_SRC;
    return desc;
}

rhi_buffer_desc_t make_vertex_buffer_desc() {
    rhi_buffer_desc_t desc{};
    desc.struct_size = sizeof(desc);
    desc.size = 16 * 3;
    desc.usage = RHI_USAGE_VERTEX | RHI_USAGE_HOST_MAPPED;
    desc.memory_type = RHI_MEMORY_HOST_VISIBLE;
    return desc;
}

class RenderTest : public ::testing::Test {
protected:
    static void SetUpTestSuite() {
        rhi_device_desc_t desc = make_device_desc();
        device = rhi_device_create(&desc);
        ASSERT_NE(device, nullptr) << last_error_message();

        rhi_shader_desc_t shader_desc{};
        shader_desc.struct_size = sizeof(shader_desc);
        shader_desc.shader_path = "tests/shaders/pbr.hlsl";
        shader_desc.stage = RHI_SHADER_STAGE_VERTEX;
        shader_desc.entry_point = "VSMain";
        vertex_shader = rhi_shader_compile(device, &shader_desc);
        ASSERT_NE(vertex_shader, nullptr) << last_error_message();

        shader_desc.stage = RHI_SHADER_STAGE_FRAGMENT;
        shader_desc.entry_point = "PSMain";
        fragment_shader = rhi_shader_compile(device, &shader_desc);
        ASSERT_NE(fragment_shader, nullptr) << last_error_message();
    }

    static void TearDownTestSuite() {
        if (vertex_shader != nullptr) {
            rhi_shader_destroy(vertex_shader);
            vertex_shader = nullptr;
        }
        if (fragment_shader != nullptr) {
            rhi_shader_destroy(fragment_shader);
            fragment_shader = nullptr;
        }
        if (device != nullptr) {
            rhi_device_destroy(device);
            device = nullptr;
        }
    }

    static rhi_device_t device;
    static rhi_shader_t vertex_shader;
    static rhi_shader_t fragment_shader;
};

rhi_device_t RenderTest::device = nullptr;
rhi_shader_t RenderTest::vertex_shader = nullptr;
rhi_shader_t RenderTest::fragment_shader = nullptr;

TEST_F(RenderTest, PipelineCreationAcceptsValidShadersAndRejectsInvalidDesc) {
    rhi_pipeline_desc_t valid = make_pipeline_desc(vertex_shader, fragment_shader);
    rhi_pipeline_t pipeline = rhi_pipeline_create(device, &valid);
    ASSERT_NE(pipeline, nullptr) << last_error_message();
    rhi_pipeline_destroy(pipeline);

    rhi_pipeline_desc_t legacy = valid;
    legacy.struct_size = RHI_PIPELINE_DESC_V1_SIZE;
    rhi_pipeline_t legacy_pipeline = rhi_pipeline_create(device, &legacy);
    ASSERT_NE(legacy_pipeline, nullptr) << last_error_message();
    rhi_pipeline_destroy(legacy_pipeline);

    EXPECT_EQ(rhi_pipeline_create(nullptr, &valid), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_pipeline_create(device, nullptr), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    rhi_pipeline_desc_t bad = valid;
    bad.struct_size = sizeof(bad) - 1;
    EXPECT_EQ(rhi_pipeline_create(device, &bad), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    bad = valid;
    bad.vertex_spirv_size = valid.vertex_spirv_size - 2;
    EXPECT_EQ(rhi_pipeline_create(device, &bad), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    bad = valid;
    bad.color_format = RHI_FORMAT_D32_FLOAT;
    EXPECT_EQ(rhi_pipeline_create(device, &bad), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    bad = valid;
    bad.push_constant_size = 132;
    EXPECT_EQ(rhi_pipeline_create(device, &bad), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    bad = valid;
    bad.push_constant_stages = 0;
    EXPECT_EQ(rhi_pipeline_create(device, &bad), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    bad = valid;
    bad.cull_mode = 99;
    EXPECT_EQ(rhi_pipeline_create(device, &bad), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    rhi_vertex_attribute_desc_t bad_attrs[] = {{0, RHI_VERTEX_FORMAT_FLOAT4, 12}};
    bad = valid;
    bad.vertex_attributes = bad_attrs;
    bad.vertex_attribute_count = 1;
    EXPECT_EQ(rhi_pipeline_create(device, &bad), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    rhi_pipeline_destroy(nullptr);
}

TEST_F(RenderTest, PipelineReflectionValidatesArgumentsAndReportsStages) {
    rhi_pipeline_desc_t desc = make_pipeline_desc(vertex_shader, fragment_shader);
    rhi_pipeline_t pipeline = rhi_pipeline_create(device, &desc);
    ASSERT_NE(pipeline, nullptr) << last_error_message();

    rhi_pipeline_reflect_t reflect{};
    reflect.struct_size = sizeof(reflect);
    ASSERT_EQ(rhi_pipeline_reflect(pipeline, &reflect), RHI_OK) << last_error_message();
    EXPECT_EQ(reflect.bindless_texture_count, 0u);
    EXPECT_EQ(reflect.bindless_sampler_count, 0u);
    EXPECT_EQ(reflect.bindless_buffer_count, 0u);
    EXPECT_EQ(reflect.bindless_storage_count, 0u);
    EXPECT_NE(reflect.flags & RHI_PIPELINE_REFLECT_HAS_PUSH_CONSTANTS, 0u);
    EXPECT_EQ(reflect.flags & RHI_PIPELINE_REFLECT_HAS_BINDLESS, 0u);

    EXPECT_EQ(rhi_pipeline_reflect(nullptr, &reflect), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_pipeline_reflect(pipeline, nullptr), RHI_ERR_INVALID_ARGUMENT);
    rhi_pipeline_reflect_t small{};
    small.struct_size = sizeof(small) - 1;
    EXPECT_EQ(rhi_pipeline_reflect(pipeline, &small), RHI_ERR_INVALID_ARGUMENT);

    rhi_pipeline_destroy(pipeline);
    EXPECT_EQ(rhi_pipeline_reflect(pipeline, &reflect), RHI_ERR_STALE_HANDLE);
}

TEST_F(RenderTest, PipelineCreationAcceptsHlslShaderPaths) {
    rhi_pipeline_desc_t desc = make_base_pipeline_desc();
    desc.vertex_shader_path = "tests/shaders/pbr.hlsl";
    desc.fragment_shader_path = "tests/shaders/pbr.hlsl";
    // Entry points are intentionally omitted: RHI defaults to VSMain/PSMain for HLSL paths.
    rhi_pipeline_t pipeline = rhi_pipeline_create(device, &desc);
    ASSERT_NE(pipeline, nullptr) << last_error_message();
    rhi_pipeline_destroy(pipeline);

    desc.vertex_shader_path = "tests/shaders/missing.hlsl";
    EXPECT_EQ(rhi_pipeline_create(device, &desc), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_IO_ERROR);

    desc.vertex_shader_path = "";
    EXPECT_EQ(rhi_pipeline_create(device, &desc), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);
}

TEST_F(RenderTest, RenderRecordingValidatesLayoutStateAndPipelineOrdering) {
    rhi_pipeline_desc_t pipeline_desc = make_pipeline_desc(vertex_shader, fragment_shader);
    rhi_pipeline_t pipeline = rhi_pipeline_create(device, &pipeline_desc);
    ASSERT_NE(pipeline, nullptr) << last_error_message();

    rhi_texture_desc_t tex_desc = make_color_target_desc();
    rhi_resource_t target = rhi_texture_create(device, &tex_desc);
    ASSERT_NE(target, nullptr) << last_error_message();

    rhi_buffer_desc_t vb_desc = make_vertex_buffer_desc();
    rhi_resource_t vertex_buffer = rhi_buffer_create(device, &vb_desc);
    ASSERT_NE(vertex_buffer, nullptr) << last_error_message();

    rhi_cmd_t cmd = rhi_cmd_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_NE(cmd, nullptr) << last_error_message();

    // Recording a render pass before transitioning the attachment must poison the command list.
    rhi_render_target_desc_t target_desc{};
    target_desc.struct_size = sizeof(target_desc);
    target_desc.color_texture = target;
    target_desc.load_op = RHI_LOAD_OP_CLEAR;
    target_desc.clear_color[0] = 16.0F / 255.0F;
    target_desc.clear_color[1] = 20.0F / 255.0F;
    target_desc.clear_color[2] = 28.0F / 255.0F;
    target_desc.clear_color[3] = 1.0F;

    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_begin_render(cmd, &target_desc);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_VALIDATION);
    ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    rhi_barrier_desc_t barrier{};
    barrier.struct_size = sizeof(barrier);
    barrier.before_stage_mask = RHI_STAGE_TOP_OF_PIPE;
    barrier.after_stage_mask = RHI_STAGE_COLOR_ATTACHMENT;
    barrier.after_access_mask = RHI_ACCESS_COLOR_ATTACHMENT_WRITE;
    barrier.layout = RHI_LAYOUT_COLOR_ATTACHMENT;
    barrier.resource = target;

    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_barrier_enhanced(cmd, &barrier, 1);
    rhi_cmd_begin_render(cmd, &target_desc);

    // Push constants / draw require a bound pipeline inside an active render pass.
    float constants[12] = {16.0F, 16.0F, 0.0F, 0.0F, 1.0F, 0.5F, 0.25F, 1.0F, 0.3F, 0.0F, 0.0F,
                           0.0F};
    rhi_cmd_bind_pipeline(cmd, pipeline);
    rhi_cmd_bind_vertex_buffer(cmd, vertex_buffer, 0);
    rhi_cmd_push_constants(cmd, RHI_SHADER_STAGE_VERTEX | RHI_SHADER_STAGE_FRAGMENT, 0,
                           sizeof(constants), constants);
    rhi_cmd_draw(cmd, 3, 1, 0, 0);
    rhi_cmd_end_render(cmd);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    // Drawing without an active render pass is a validation error.
    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_draw(cmd, 3, 1, 0, 0);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_VALIDATION);
    ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    // An unmatched begin_render must fail cmd_end instead of silently leaving a render active.
    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_barrier_enhanced(cmd, &barrier, 1);
    rhi_cmd_begin_render(cmd, &target_desc);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_VALIDATION);
    ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    rhi_cmd_destroy(cmd);
    rhi_resource_destroy(vertex_buffer);
    rhi_resource_destroy(target);
    rhi_pipeline_destroy(pipeline);
}

TEST_F(RenderTest, StalePipelineReferenceRejectsSubmit) {
    rhi_pipeline_desc_t pipeline_desc = make_pipeline_desc(vertex_shader, fragment_shader);
    rhi_pipeline_t pipeline = rhi_pipeline_create(device, &pipeline_desc);
    ASSERT_NE(pipeline, nullptr) << last_error_message();

    rhi_texture_desc_t tex_desc = make_color_target_desc();
    rhi_resource_t target = rhi_texture_create(device, &tex_desc);
    ASSERT_NE(target, nullptr) << last_error_message();

    rhi_queue_t queue = rhi_queue_create(device, RHI_QUEUE_GRAPHICS);
    rhi_cmd_t cmd = rhi_cmd_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_NE(queue, nullptr);
    ASSERT_NE(cmd, nullptr);

    rhi_render_target_desc_t target_desc{};
    target_desc.struct_size = sizeof(target_desc);
    target_desc.color_texture = target;
    target_desc.load_op = RHI_LOAD_OP_CLEAR;
    target_desc.clear_color[3] = 1.0F;

    rhi_barrier_desc_t barrier{};
    barrier.struct_size = sizeof(barrier);
    barrier.before_stage_mask = RHI_STAGE_TOP_OF_PIPE;
    barrier.after_stage_mask = RHI_STAGE_COLOR_ATTACHMENT;
    barrier.after_access_mask = RHI_ACCESS_COLOR_ATTACHMENT_WRITE;
    barrier.layout = RHI_LAYOUT_COLOR_ATTACHMENT;
    barrier.resource = target;

    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_barrier_enhanced(cmd, &barrier, 1);
    rhi_cmd_begin_render(cmd, &target_desc);
    rhi_cmd_bind_pipeline(cmd, pipeline);
    rhi_cmd_end_render(cmd);
    ASSERT_EQ(rhi_cmd_end(cmd), RHI_OK) << last_error_message();

    rhi_pipeline_destroy(pipeline);
    EXPECT_EQ(rhi_queue_submit(queue, cmd, nullptr, 0), RHI_ERR_STALE_HANDLE);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_STALE_HANDLE);
    EXPECT_EQ(rhi_queue_get_last_submitted_frame_index(queue), 0xFFFFFFFFu);
    ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    rhi_cmd_destroy(cmd);
    rhi_queue_destroy(queue);
    rhi_resource_destroy(target);
}

TEST_F(RenderTest, CopyRequiresTransferSrcLayout) {
    rhi_texture_desc_t tex_desc = make_color_target_desc();
    rhi_resource_t target = rhi_texture_create(device, &tex_desc);
    ASSERT_NE(target, nullptr) << last_error_message();

    rhi_buffer_desc_t buf_desc{};
    buf_desc.struct_size = sizeof(buf_desc);
    buf_desc.size = 16 * 16 * 4;
    buf_desc.usage = RHI_USAGE_TRANSFER_DST | RHI_USAGE_HOST_MAPPED;
    buf_desc.memory_type = RHI_MEMORY_HOST_VISIBLE;
    rhi_resource_t readback = rhi_buffer_create(device, &buf_desc);
    ASSERT_NE(readback, nullptr) << last_error_message();

    rhi_cmd_t cmd = rhi_cmd_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_NE(cmd, nullptr);

    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_copy_texture_to_buffer(cmd, target, readback, 0);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_VALIDATION);
    ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    rhi_cmd_destroy(cmd);
    rhi_resource_destroy(readback);
    rhi_resource_destroy(target);
}

TEST_F(RenderTest, NullHandleSweepIsSafe) {
    rhi_pipeline_destroy(nullptr);
    EXPECT_EQ(rhi_pipeline_create(nullptr, nullptr), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);
    rhi_cmd_begin_render(nullptr, nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);
    rhi_cmd_end_render(nullptr);
    rhi_cmd_bind_pipeline(nullptr, nullptr);
    rhi_cmd_bind_vertex_buffer(nullptr, nullptr, 0);
    rhi_cmd_bind_index_buffer(nullptr, nullptr, 0, RHI_INDEX_TYPE_UINT16);
    rhi_cmd_push_constants(nullptr, RHI_SHADER_STAGE_VERTEX, 0, 4, nullptr);
    rhi_cmd_draw(nullptr, 0, 0, 0, 0);
    rhi_cmd_draw_indexed(nullptr, 0, 0, 0, 0, 0);
    rhi_cmd_copy_texture_to_buffer(nullptr, nullptr, nullptr, 0);
    EXPECT_EQ(rhi_shader_compile(nullptr, nullptr), nullptr);
    rhi_shader_destroy(nullptr);
    EXPECT_EQ(rhi_shader_get_spirv(nullptr, nullptr), nullptr);
    EXPECT_EQ(rhi_shader_cache_hit(nullptr), 0u);
}

TEST_F(RenderTest, LayoutIsCommittedAtSubmitAndConflictingRecordingsAreRejected) {
    rhi_texture_desc_t tex_desc = make_color_target_desc();
    rhi_resource_t target = rhi_texture_create(device, &tex_desc);
    ASSERT_NE(target, nullptr) << last_error_message();

    rhi_cmd_t cmd_a = rhi_cmd_create(device, RHI_QUEUE_GRAPHICS);
    rhi_cmd_t cmd_b = rhi_cmd_create(device, RHI_QUEUE_GRAPHICS);
    rhi_queue_t queue = rhi_queue_create(device, RHI_QUEUE_GRAPHICS);
    rhi_timeline_t tl = rhi_timeline_create(device, 0);
    ASSERT_NE(cmd_a, nullptr);
    ASSERT_NE(cmd_b, nullptr);
    ASSERT_NE(queue, nullptr);
    ASSERT_NE(tl, nullptr);

    rhi_barrier_desc_t barrier{};
    barrier.struct_size = sizeof(barrier);
    barrier.before_stage_mask = RHI_STAGE_TOP_OF_PIPE;
    barrier.after_stage_mask = RHI_STAGE_COLOR_ATTACHMENT;
    barrier.after_access_mask = RHI_ACCESS_COLOR_ATTACHMENT_WRITE;
    barrier.resource = target;

    barrier.layout = RHI_LAYOUT_COLOR_ATTACHMENT;
    ASSERT_EQ(rhi_cmd_begin(cmd_a), RHI_OK);
    rhi_cmd_barrier_enhanced(cmd_a, &barrier, 1);
    ASSERT_EQ(rhi_cmd_end(cmd_a), RHI_OK) << last_error_message();

    barrier.layout = RHI_LAYOUT_TRANSFER_SRC;
    ASSERT_EQ(rhi_cmd_begin(cmd_b), RHI_OK);
    rhi_cmd_barrier_enhanced(cmd_b, &barrier, 1);
    ASSERT_EQ(rhi_cmd_end(cmd_b), RHI_OK) << last_error_message();

    // Recording cmd_b while the texture was still UNDEFINED must not mutate global state.
    ASSERT_EQ(rhi_queue_submit(queue, cmd_a, tl, 1), RHI_OK) << last_error_message();
    EXPECT_EQ(rhi_timeline_wait_timeout(tl, 1, 1000000000ull), RHI_OK) << last_error_message();
    EXPECT_EQ(rhi_cmd_reset(cmd_a), RHI_OK);

    // cmd_b was recorded against the old layout, so submitting it now is rejected.
    EXPECT_EQ(rhi_queue_submit(queue, cmd_b, tl, 2), RHI_ERR_VALIDATION);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_VALIDATION);
    ASSERT_EQ(rhi_cmd_reset(cmd_b), RHI_OK);

    rhi_timeline_destroy(tl);
    rhi_cmd_destroy(cmd_b);
    rhi_cmd_destroy(cmd_a);
    rhi_queue_destroy(queue);
    rhi_resource_destroy(target);
}

TEST_F(RenderTest, SubresourceAndBufferBarrierRangesAreTrackedAndValidated) {
    rhi_texture_desc_t tex_desc = make_color_target_desc();
    tex_desc.mip_levels = 2;
    tex_desc.array_layers = 2;
    rhi_resource_t target = rhi_texture_create(device, &tex_desc);
    ASSERT_NE(target, nullptr) << last_error_message();

    rhi_buffer_desc_t buf_desc{};
    buf_desc.struct_size = sizeof(buf_desc);
    buf_desc.size = 64;
    buf_desc.usage = RHI_USAGE_TRANSFER_DST;
    buf_desc.memory_type = RHI_MEMORY_HOST_VISIBLE;
    rhi_resource_t buffer = rhi_buffer_create(device, &buf_desc);
    ASSERT_NE(buffer, nullptr) << last_error_message();

    rhi_queue_t queue = rhi_queue_create(device, RHI_QUEUE_GRAPHICS);
    rhi_timeline_t tl = rhi_timeline_create(device, 0);
    rhi_cmd_t cmd = rhi_cmd_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_NE(queue, nullptr);
    ASSERT_NE(tl, nullptr);
    ASSERT_NE(cmd, nullptr);

    rhi_barrier_desc_t barrier{};
    barrier.struct_size = sizeof(barrier);
    barrier.before_stage_mask = RHI_STAGE_TOP_OF_PIPE;
    barrier.after_stage_mask = RHI_STAGE_TRANSFER;
    barrier.after_access_mask = RHI_ACCESS_TRANSFER_WRITE;
    barrier.resource = target;
    barrier.layout = RHI_LAYOUT_TRANSFER_SRC;
    barrier.base_mip_level = 0;
    barrier.level_count = 1;
    barrier.base_array_layer = 0;
    barrier.layer_count = 1;

    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_barrier_enhanced(cmd, &barrier, 1);
    ASSERT_EQ(rhi_cmd_end(cmd), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_queue_submit(queue, cmd, tl, 1), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_timeline_wait_timeout(tl, 1, 1000000000ull), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    // A whole-resource barrier cannot cover subresources that diverged.
    barrier.base_mip_level = 0;
    barrier.level_count = 0;
    barrier.base_array_layer = 0;
    barrier.layer_count = 0;
    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_barrier_enhanced(cmd, &barrier, 1);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_VALIDATION);
    EXPECT_NE(last_error_message().find("diverged"), std::string::npos);
    ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    // Complete the remaining subresources with separate ranges, then a full barrier succeeds.
    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    barrier.base_mip_level = 1;
    barrier.level_count = 0;
    barrier.base_array_layer = 0;
    barrier.layer_count = 0;
    rhi_cmd_barrier_enhanced(cmd, &barrier, 1);
    barrier.base_mip_level = 0;
    barrier.level_count = 1;
    barrier.base_array_layer = 1;
    barrier.layer_count = 1;
    rhi_cmd_barrier_enhanced(cmd, &barrier, 1);
    barrier.base_mip_level = 0;
    barrier.level_count = 0;
    barrier.base_array_layer = 0;
    barrier.layer_count = 0;
    rhi_cmd_barrier_enhanced(cmd, &barrier, 1);
    ASSERT_EQ(rhi_cmd_end(cmd), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_queue_submit(queue, cmd, tl, 2), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_timeline_wait_timeout(tl, 2, 1000000000ull), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    // Buffer barriers honor byte offset/size and reject out-of-range spans.
    rhi_barrier_desc_t buffer_barrier{};
    buffer_barrier.struct_size = sizeof(buffer_barrier);
    buffer_barrier.before_stage_mask = RHI_STAGE_TOP_OF_PIPE;
    buffer_barrier.after_stage_mask = RHI_STAGE_TRANSFER;
    buffer_barrier.after_access_mask = RHI_ACCESS_TRANSFER_WRITE;
    buffer_barrier.resource = buffer;
    buffer_barrier.buffer_offset = 8;
    buffer_barrier.buffer_size = 16;
    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_barrier_enhanced(cmd, &buffer_barrier, 1);
    ASSERT_EQ(rhi_cmd_end(cmd), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_queue_submit(queue, cmd, tl, 3), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_timeline_wait_timeout(tl, 3, 1000000000ull), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    buffer_barrier.buffer_offset = 60;
    buffer_barrier.buffer_size = 16;
    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_barrier_enhanced(cmd, &buffer_barrier, 1);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_INVALID_ARGUMENT);

    rhi_timeline_destroy(tl);
    rhi_cmd_destroy(cmd);
    rhi_queue_destroy(queue);
    rhi_resource_destroy(buffer);
    rhi_resource_destroy(target);
}

TEST_F(RenderTest, ResourceDestroyedAfterSubmitStaysAliveUntilCompletion) {
    rhi_texture_desc_t tex_desc = make_color_target_desc();
    rhi_resource_t target = rhi_texture_create(device, &tex_desc);
    ASSERT_NE(target, nullptr) << last_error_message();

    rhi_queue_t queue = rhi_queue_create(device, RHI_QUEUE_GRAPHICS);
    rhi_timeline_t tl = rhi_timeline_create(device, 0);
    rhi_cmd_t cmd = rhi_cmd_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_NE(queue, nullptr);
    ASSERT_NE(tl, nullptr);
    ASSERT_NE(cmd, nullptr);

    rhi_render_target_desc_t target_desc{};
    target_desc.struct_size = sizeof(target_desc);
    target_desc.color_texture = target;
    target_desc.load_op = RHI_LOAD_OP_CLEAR;
    target_desc.clear_color[3] = 1.0F;

    rhi_barrier_desc_t barrier{};
    barrier.struct_size = sizeof(barrier);
    barrier.before_stage_mask = RHI_STAGE_TOP_OF_PIPE;
    barrier.after_stage_mask = RHI_STAGE_COLOR_ATTACHMENT;
    barrier.after_access_mask = RHI_ACCESS_COLOR_ATTACHMENT_WRITE;
    barrier.layout = RHI_LAYOUT_COLOR_ATTACHMENT;
    barrier.resource = target;

    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_barrier_enhanced(cmd, &barrier, 1);
    rhi_cmd_begin_render(cmd, &target_desc);
    rhi_cmd_end_render(cmd);
    ASSERT_EQ(rhi_cmd_end(cmd), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_queue_submit(queue, cmd, tl, 1), RHI_OK) << last_error_message();

    // Destroy while the submission is in flight; the command list owns a backend keepalive.
    rhi_resource_destroy(target);
    EXPECT_EQ(rhi_timeline_wait_timeout(tl, 1, 1000000000ull), RHI_OK) << last_error_message();
    EXPECT_EQ(rhi_cmd_reset(cmd), RHI_OK) << last_error_message();

    rhi_cmd_destroy(cmd);
    rhi_timeline_destroy(tl);
    rhi_queue_destroy(queue);
}

TEST_F(RenderTest, TimelineDestroyedAfterSubmitStaysAliveUntilCompletion) {
    rhi_queue_t queue = rhi_queue_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_NE(queue, nullptr) << last_error_message();
    rhi_timeline_t first_tl = rhi_timeline_create(device, 0);
    rhi_timeline_t second_tl = rhi_timeline_create(device, 0);
    ASSERT_NE(first_tl, nullptr);
    ASSERT_NE(second_tl, nullptr);

    rhi_cmd_t first_cmd = rhi_cmd_create(device, RHI_QUEUE_GRAPHICS);
    rhi_cmd_t second_cmd = rhi_cmd_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_NE(first_cmd, nullptr);
    ASSERT_NE(second_cmd, nullptr);
    ASSERT_EQ(rhi_cmd_begin(first_cmd), RHI_OK);
    ASSERT_EQ(rhi_cmd_end(first_cmd), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_queue_submit(queue, first_cmd, first_tl, 1), RHI_OK) << last_error_message();

    // Destroying the timeline while its semaphore is still in flight must defer
    // the backend teardown until the queue drains.
    rhi_timeline_destroy(first_tl);

    ASSERT_EQ(rhi_cmd_begin(second_cmd), RHI_OK);
    ASSERT_EQ(rhi_cmd_end(second_cmd), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_queue_submit(queue, second_cmd, second_tl, 2), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_timeline_wait_timeout(second_tl, 2, 1000000000ull), RHI_OK)
        << last_error_message();

    rhi_cmd_destroy(first_cmd);
    rhi_cmd_destroy(second_cmd);
    rhi_timeline_destroy(second_tl);
    rhi_queue_destroy(queue);
}

TEST_F(RenderTest, ViewportAndScissorRequireActiveRenderPassAndValidRange) {
    rhi_texture_desc_t tex_desc = make_color_target_desc();
    rhi_resource_t target = rhi_texture_create(device, &tex_desc);
    ASSERT_NE(target, nullptr) << last_error_message();

    rhi_cmd_t cmd = rhi_cmd_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_NE(cmd, nullptr) << last_error_message();

    rhi_render_target_desc_t target_desc{};
    target_desc.struct_size = sizeof(target_desc);
    target_desc.color_texture = target;
    target_desc.load_op = RHI_LOAD_OP_CLEAR;

    rhi_barrier_desc_t barrier{};
    barrier.struct_size = sizeof(barrier);
    barrier.before_stage_mask = RHI_STAGE_TOP_OF_PIPE;
    barrier.after_stage_mask = RHI_STAGE_COLOR_ATTACHMENT;
    barrier.after_access_mask = RHI_ACCESS_COLOR_ATTACHMENT_WRITE;
    barrier.layout = RHI_LAYOUT_COLOR_ATTACHMENT;
    barrier.resource = target;

    rhi_viewport_t viewport{0.0F, 0.0F, 8.0F, 8.0F, 0.0F, 1.0F};
    rhi_scissor_t scissor{0, 0, 8, 8};

    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_set_viewport(cmd, &viewport);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_VALIDATION);
    ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_barrier_enhanced(cmd, &barrier, 1);
    rhi_cmd_begin_render(cmd, &target_desc);
    rhi_cmd_set_viewport(cmd, nullptr);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_INVALID_ARGUMENT);
    ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_barrier_enhanced(cmd, &barrier, 1);
    rhi_cmd_begin_render(cmd, &target_desc);
    rhi_viewport_t bad_viewport{0.0F, 0.0F, 0.0F, 8.0F, 0.0F, 1.0F};
    rhi_cmd_set_viewport(cmd, &bad_viewport);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_INVALID_ARGUMENT);
    ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_barrier_enhanced(cmd, &barrier, 1);
    rhi_cmd_begin_render(cmd, &target_desc);
    rhi_cmd_set_viewport(cmd, &viewport);
    rhi_cmd_set_scissor(cmd, &scissor);
    rhi_cmd_end_render(cmd);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_OK) << last_error_message();

    rhi_cmd_destroy(cmd);
    rhi_resource_destroy(target);
}

TEST_F(RenderTest, DepthAttachmentClearReadbackAndPipelineFormatValidation) {
    rhi_texture_desc_t color_desc = make_color_target_desc();
    rhi_resource_t color = rhi_texture_create(device, &color_desc);
    ASSERT_NE(color, nullptr) << last_error_message();

    rhi_texture_desc_t depth_desc{};
    depth_desc.struct_size = sizeof(depth_desc);
    depth_desc.width = 16;
    depth_desc.height = 16;
    depth_desc.depth = 1;
    depth_desc.mip_levels = 1;
    depth_desc.array_layers = 1;
    depth_desc.sample_count = 1;
    depth_desc.format = RHI_FORMAT_D32_FLOAT;
    depth_desc.usage = RHI_USAGE_DEPTH_STENCIL | RHI_USAGE_TRANSFER_SRC;
    rhi_resource_t depth = rhi_texture_create(device, &depth_desc);
    ASSERT_NE(depth, nullptr) << last_error_message();

    rhi_buffer_desc_t readback_desc{};
    readback_desc.struct_size = sizeof(readback_desc);
    readback_desc.size = 16 * 16 * 4;
    readback_desc.usage = RHI_USAGE_TRANSFER_DST | RHI_USAGE_HOST_MAPPED;
    readback_desc.memory_type = RHI_MEMORY_HOST_VISIBLE;
    rhi_resource_t readback = rhi_buffer_create(device, &readback_desc);
    ASSERT_NE(readback, nullptr) << last_error_message();

    rhi_pipeline_desc_t pipeline_desc = make_pipeline_desc(vertex_shader, fragment_shader);
    rhi_pipeline_t mismatched = rhi_pipeline_create(device, &pipeline_desc);
    ASSERT_NE(mismatched, nullptr) << last_error_message();
    pipeline_desc.depth_format = RHI_FORMAT_D32_FLOAT;
    pipeline_desc.depth_test_enable = 1;
    pipeline_desc.depth_write_enable = 1;
    pipeline_desc.depth_compare_op = RHI_COMPARE_LESS_EQUAL;
    rhi_pipeline_t pipeline = rhi_pipeline_create(device, &pipeline_desc);
    ASSERT_NE(pipeline, nullptr) << last_error_message();

    rhi_queue_t queue = rhi_queue_create(device, RHI_QUEUE_GRAPHICS);
    rhi_timeline_t timeline = rhi_timeline_create(device, 0);
    rhi_cmd_t cmd = rhi_cmd_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_NE(queue, nullptr);
    ASSERT_NE(timeline, nullptr);
    ASSERT_NE(cmd, nullptr);

    rhi_barrier_desc_t to_color{};
    to_color.struct_size = sizeof(to_color);
    to_color.before_stage_mask = RHI_STAGE_TOP_OF_PIPE;
    to_color.after_stage_mask = RHI_STAGE_COLOR_ATTACHMENT;
    to_color.after_access_mask = RHI_ACCESS_COLOR_ATTACHMENT_WRITE;
    to_color.layout = RHI_LAYOUT_COLOR_ATTACHMENT;
    to_color.resource = color;

    rhi_barrier_desc_t to_depth{};
    to_depth.struct_size = sizeof(to_depth);
    to_depth.before_stage_mask = RHI_STAGE_TOP_OF_PIPE;
    to_depth.after_stage_mask = RHI_STAGE_EARLY_DEPTH | RHI_STAGE_LATE_DEPTH;
    to_depth.after_access_mask = RHI_ACCESS_DEPTH_STENCIL_WRITE;
    to_depth.layout = RHI_LAYOUT_DEPTH_STENCIL_ATTACHMENT;
    to_depth.resource = depth;

    rhi_barrier_desc_t depth_to_transfer{};
    depth_to_transfer.struct_size = sizeof(depth_to_transfer);
    depth_to_transfer.before_stage_mask = RHI_STAGE_LATE_DEPTH;
    depth_to_transfer.before_access_mask = RHI_ACCESS_DEPTH_STENCIL_WRITE;
    depth_to_transfer.after_stage_mask = RHI_STAGE_TRANSFER;
    depth_to_transfer.after_access_mask = RHI_ACCESS_TRANSFER_READ;
    depth_to_transfer.layout = RHI_LAYOUT_TRANSFER_SRC;
    depth_to_transfer.resource = depth;

    rhi_render_target_desc_t target_desc{};
    target_desc.struct_size = sizeof(target_desc);
    target_desc.color_texture = color;
    target_desc.load_op = RHI_LOAD_OP_CLEAR;
    target_desc.clear_color[3] = 1.0F;
    target_desc.depth_texture = depth;
    target_desc.depth_load_op = RHI_LOAD_OP_CLEAR;
    target_desc.clear_depth = 0.25F;

    // A pipeline without depth_format cannot bind to a render target with a depth attachment.
    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_barrier_enhanced(cmd, &to_color, 1);
    rhi_cmd_begin_render(cmd, &target_desc);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_VALIDATION) << last_error_message();
    ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_barrier_enhanced(cmd, &to_color, 1);
    rhi_cmd_begin_render(cmd, &target_desc);
    rhi_cmd_bind_pipeline(cmd, mismatched);
    rhi_cmd_end_render(cmd);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_VALIDATION) << last_error_message();
    ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_barrier_enhanced(cmd, &to_color, 1);
    rhi_cmd_barrier_enhanced(cmd, &to_depth, 1);
    rhi_cmd_begin_render(cmd, &target_desc);
    rhi_cmd_bind_pipeline(cmd, pipeline);
    rhi_cmd_end_render(cmd);
    rhi_cmd_barrier_enhanced(cmd, &depth_to_transfer, 1);
    rhi_cmd_copy_texture_to_buffer(cmd, depth, readback, 0);
    ASSERT_EQ(rhi_cmd_end(cmd), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_queue_submit(queue, cmd, timeline, 1), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_timeline_wait_timeout(timeline, 1, 1000000000ull), RHI_OK)
        << last_error_message();

    void* pixels = nullptr;
    ASSERT_EQ(rhi_buffer_map(readback, 0, 16 * 16 * 4, &pixels), RHI_OK) << last_error_message();
    const float* depths = static_cast<const float*>(pixels);
    for (int i = 0; i < 256; ++i) {
        EXPECT_NEAR(depths[i], 0.25F, 1e-4F) << "depth pixel " << i;
    }
    rhi_buffer_unmap(readback);

    rhi_cmd_destroy(cmd);
    rhi_timeline_destroy(timeline);
    rhi_queue_destroy(queue);
    rhi_pipeline_destroy(pipeline);
    rhi_pipeline_destroy(mismatched);
    rhi_resource_destroy(readback);
    rhi_resource_destroy(depth);
    rhi_resource_destroy(color);
}

TEST_F(RenderTest, VulkanIndirectDrawRecordsAndSubmits) {
    rhi_pipeline_desc_t pipeline_desc = make_pipeline_desc(vertex_shader, fragment_shader);
    rhi_pipeline_t pipeline = rhi_pipeline_create(device, &pipeline_desc);
    ASSERT_NE(pipeline, nullptr) << last_error_message();

    rhi_texture_desc_t tex_desc = make_color_target_desc();
    rhi_resource_t target = rhi_texture_create(device, &tex_desc);
    ASSERT_NE(target, nullptr) << last_error_message();
    rhi_buffer_desc_t vb_desc = make_vertex_buffer_desc();
    rhi_resource_t vertex_buffer = rhi_buffer_create(device, &vb_desc);
    ASSERT_NE(vertex_buffer, nullptr) << last_error_message();

    rhi_buffer_desc_t indirect_desc{};
    indirect_desc.struct_size = sizeof(indirect_desc);
    indirect_desc.size = sizeof(rhi_indirect_draw_vk_t);
    indirect_desc.usage = RHI_USAGE_INDIRECT | RHI_USAGE_HOST_MAPPED;
    indirect_desc.memory_type = RHI_MEMORY_HOST_VISIBLE;
    rhi_resource_t indirect = rhi_buffer_create(device, &indirect_desc);
    ASSERT_NE(indirect, nullptr) << last_error_message();
    void* mapped = nullptr;
    ASSERT_EQ(rhi_buffer_map(indirect, 0, sizeof(rhi_indirect_draw_vk_t), &mapped), RHI_OK)
        << last_error_message();
    auto* draw = static_cast<rhi_indirect_draw_vk_t*>(mapped);
    draw->vertex_count = 3;
    draw->instance_count = 1;
    draw->first_vertex = 0;
    draw->first_instance = 0;
    rhi_buffer_unmap(indirect);

    rhi_render_target_desc_t target_desc{};
    target_desc.struct_size = sizeof(target_desc);
    target_desc.color_texture = target;
    target_desc.load_op = RHI_LOAD_OP_CLEAR;
    target_desc.clear_color[3] = 1.0F;

    rhi_barrier_desc_t barrier{};
    barrier.struct_size = sizeof(barrier);
    barrier.before_stage_mask = RHI_STAGE_TOP_OF_PIPE;
    barrier.after_stage_mask = RHI_STAGE_COLOR_ATTACHMENT;
    barrier.after_access_mask = RHI_ACCESS_COLOR_ATTACHMENT_WRITE;
    barrier.layout = RHI_LAYOUT_COLOR_ATTACHMENT;
    barrier.resource = target;

    rhi_queue_t queue = rhi_queue_create(device, RHI_QUEUE_GRAPHICS);
    rhi_timeline_t tl = rhi_timeline_create(device, 0);
    rhi_cmd_t cmd = rhi_cmd_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_NE(queue, nullptr);
    ASSERT_NE(tl, nullptr);
    ASSERT_NE(cmd, nullptr);

    float constants[12] = {16.0F, 16.0F, 0.0F, 0.0F, 1.0F, 0.5F, 0.25F, 1.0F, 0.3F, 0.0F, 0.0F,
                           0.0F};
    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_barrier_enhanced(cmd, &barrier, 1);
    rhi_cmd_begin_render(cmd, &target_desc);
    rhi_cmd_bind_pipeline(cmd, pipeline);
    rhi_cmd_bind_vertex_buffer(cmd, vertex_buffer, 0);
    rhi_cmd_push_constants(cmd, RHI_SHADER_STAGE_VERTEX | RHI_SHADER_STAGE_FRAGMENT, 0,
                           sizeof(constants), constants);
    rhi_cmd_execute_indirect(cmd, indirect, 0, nullptr, 0, 1, RHI_INDIRECT_COMMAND_DRAW);
    rhi_cmd_end_render(cmd);
    ASSERT_EQ(rhi_cmd_end(cmd), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_queue_submit(queue, cmd, tl, 1), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_timeline_wait_timeout(tl, 1, 1000000000ull), RHI_OK) << last_error_message();

    rhi_frame_stats_t stats{};
    stats.struct_size = sizeof(stats);
    rhi_queue_get_frame_stats(queue, 0, &stats);
    EXPECT_EQ(stats.draw_calls, 1u);
    ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    rhi_cmd_destroy(cmd);
    rhi_timeline_destroy(tl);
    rhi_queue_destroy(queue);
    rhi_resource_destroy(indirect);
    rhi_resource_destroy(vertex_buffer);
    rhi_resource_destroy(target);
    rhi_pipeline_destroy(pipeline);
}

}  // namespace
