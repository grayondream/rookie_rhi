#include <gtest/gtest.h>

#include <chrono>
#include <cstring>
#include <string>

#include "rhi_c.h"

namespace {

std::string last_error_message() {
    char buf[512] = {};
    rhi_get_last_error(buf, sizeof(buf));
    return buf;
}

rhi_device_desc_t device_desc() {
    rhi_device_desc_t desc{};
    desc.struct_size = sizeof(desc);
    desc.backend = RHI_BACKEND_VULKAN;
    desc.flags = RHI_DEVICE_VALIDATION;
    desc.adapter_index = 0;
    desc.app_name = "rookie_rhi_command_tests";
    return desc;
}

rhi_texture_desc_t texture_desc() {
    rhi_texture_desc_t desc{};
    desc.struct_size = sizeof(desc);
    desc.width = 32;
    desc.height = 32;
    desc.depth = 1;
    desc.mip_levels = 1;
    desc.array_layers = 1;
    desc.sample_count = 1;
    desc.format = RHI_FORMAT_RGBA8_UNORM;
    desc.usage = RHI_USAGE_SAMPLED | RHI_USAGE_TRANSFER_DST;
    return desc;
}

rhi_buffer_desc_t buffer_desc(uint64_t size, uint32_t usage) {
    rhi_buffer_desc_t desc{};
    desc.struct_size = sizeof(desc);
    desc.size = size;
    desc.usage = usage;
    return desc;
}

class CommandTest : public ::testing::Test {
protected:
    static void SetUpTestSuite() {
        rhi_device_desc_t desc = device_desc();
        device = rhi_device_create(&desc);
        ASSERT_NE(device, nullptr) << last_error_message();
    }

    static void TearDownTestSuite() {
        if (device != nullptr) {
            rhi_device_destroy(device);
            device = nullptr;
        }
    }

    static rhi_device_t device;
};

rhi_device_t CommandTest::device = nullptr;

TEST_F(CommandTest, TimelineSignalWaitAndTimeout) {
    rhi_timeline_t tl = rhi_timeline_create(device, 5);
    ASSERT_NE(tl, nullptr) << last_error_message();
    EXPECT_EQ(rhi_timeline_get_value(tl), 5u);

    rhi_timeline_signal(tl, 3);
    EXPECT_EQ(rhi_timeline_get_value(tl), 5u);
    rhi_timeline_signal(tl, 8);
    EXPECT_EQ(rhi_timeline_get_value(tl), 8u);
    EXPECT_EQ(rhi_timeline_wait_timeout(tl, 8, 0), RHI_OK);
    EXPECT_EQ(rhi_timeline_wait_timeout(tl, 9, 1000000), RHI_ERR_TIMEOUT);
    rhi_timeline_wait(tl, 8);
    EXPECT_EQ(rhi_timeline_wait_timeout(nullptr, 0, 0), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_timeline_get_value(nullptr), 0u);
    rhi_timeline_destroy(tl);
    rhi_timeline_destroy(nullptr);
}

TEST_F(CommandTest, QueueIdsAndCommandLifecycle) {
    rhi_queue_t queue = rhi_queue_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_NE(queue, nullptr) << last_error_message();
    const uint32_t id = rhi_queue_get_id(queue);
    EXPECT_GE(id, 1u);
    rhi_queue_t queue2 = rhi_queue_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_NE(queue2, nullptr) << last_error_message();
    EXPECT_NE(rhi_queue_get_id(queue2), id);
    rhi_queue_destroy(queue2);
    EXPECT_EQ(rhi_queue_get_id(nullptr), 0u);

    rhi_timeline_t tl = rhi_timeline_create(device, 0);
    ASSERT_NE(tl, nullptr);
    rhi_cmd_t cmd = rhi_cmd_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_NE(cmd, nullptr) << last_error_message();
    EXPECT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    EXPECT_EQ(rhi_cmd_begin(cmd), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_queue_submit(queue, cmd, tl, 1), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_OK);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_queue_submit(queue, cmd, tl, 5), RHI_OK) << last_error_message();
    EXPECT_EQ(rhi_queue_get_last_submitted_frame_index(queue), 0u);
    EXPECT_EQ(rhi_timeline_wait_timeout(tl, 5, 1000000000ull), RHI_OK);
    EXPECT_GE(rhi_timeline_get_value(tl), 5u);
    EXPECT_EQ(rhi_cmd_reset(cmd), RHI_OK);
    rhi_cmd_destroy(cmd);
    rhi_timeline_destroy(tl);
    rhi_queue_destroy(queue);
}

TEST_F(CommandTest, BatchSubmitSharesFrameIndex) {
    rhi_queue_t queue = rhi_queue_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_NE(queue, nullptr) << last_error_message();
    rhi_timeline_t tl = rhi_timeline_create(device, 0);
    ASSERT_NE(tl, nullptr);

    rhi_cmd_t cmd1 = rhi_cmd_create(device, RHI_QUEUE_GRAPHICS);
    rhi_cmd_t cmd2 = rhi_cmd_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_NE(cmd1, nullptr);
    ASSERT_NE(cmd2, nullptr);
    ASSERT_EQ(rhi_cmd_begin(cmd1), RHI_OK);
    ASSERT_EQ(rhi_cmd_end(cmd1), RHI_OK);
    ASSERT_EQ(rhi_cmd_begin(cmd2), RHI_OK);
    ASSERT_EQ(rhi_cmd_end(cmd2), RHI_OK);

    const rhi_cmd_t cmds[] = {cmd1, cmd2};
    EXPECT_EQ(rhi_queue_submit_batch(queue, cmds, 2, tl, 7), RHI_OK) << last_error_message();
    EXPECT_EQ(rhi_queue_get_last_submitted_frame_index(queue), 0u);
    EXPECT_EQ(rhi_timeline_wait_timeout(tl, 7, 1000000000ull), RHI_OK);

    EXPECT_EQ(rhi_queue_submit_batch(queue, cmds, 0, nullptr, 0), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_queue_submit_batch(queue, nullptr, 1, nullptr, 0), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_queue_submit_batch(queue, cmds, 2, nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    ASSERT_EQ(rhi_cmd_reset(cmd1), RHI_OK);
    ASSERT_EQ(rhi_cmd_reset(cmd2), RHI_OK);
    rhi_cmd_destroy(cmd1);
    rhi_cmd_destroy(cmd2);
    rhi_timeline_destroy(tl);
    rhi_queue_destroy(queue);
}

TEST_F(CommandTest, FirstErrorPoisonsCommandUntilReset) {
    rhi_queue_t queue = rhi_queue_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_NE(queue, nullptr);
    rhi_timeline_t tl = rhi_timeline_create(device, 0);
    ASSERT_NE(tl, nullptr);
    rhi_cmd_t cmd = rhi_cmd_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_NE(cmd, nullptr);

    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_barrier_enhanced(cmd, nullptr, 1);  // first error: INVALID_ARGUMENT
    rhi_barrier_desc_t global{};
    global.struct_size = sizeof(global);
    global.after_stage_mask = RHI_STAGE_ALL_COMMANDS;
    global.after_access_mask = RHI_ACCESS_MEMORY_READ;
    rhi_cmd_barrier_enhanced(cmd, &global, 1);  // valid but must not overwrite first error
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_queue_submit(queue, cmd, tl, 1), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(last_error_message().find("null") != std::string::npos ||
                  last_error_message().find("barrier") != std::string::npos,
              true);

    EXPECT_EQ(rhi_cmd_reset(cmd), RHI_OK);
    EXPECT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_barrier_enhanced(cmd, &global, 1);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_OK);
    EXPECT_EQ(rhi_queue_submit(queue, cmd, tl, 2), RHI_OK);
    EXPECT_EQ(rhi_timeline_wait_timeout(tl, 2, 1000000000ull), RHI_OK);
    EXPECT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    rhi_cmd_destroy(cmd);
    rhi_timeline_destroy(tl);
    rhi_queue_destroy(queue);
}

TEST_F(CommandTest, BarrierValidationAndSubmission) {
    const rhi_stage_bits_t all_stages = static_cast<rhi_stage_bits_t>(
        RHI_STAGE_FRAGMENT_SHADER | RHI_STAGE_COMPUTE_SHADER | RHI_STAGE_TRANSFER);
    rhi_texture_desc_t tex_desc = texture_desc();
    rhi_resource_t texture = rhi_texture_create(device, &tex_desc);
    ASSERT_NE(texture, nullptr) << last_error_message();

    rhi_queue_t queue = rhi_queue_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_NE(queue, nullptr);
    rhi_timeline_t tl = rhi_timeline_create(device, 0);
    rhi_cmd_t cmd = rhi_cmd_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_NE(cmd, nullptr);

    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_barrier_desc_t barrier{};
    barrier.struct_size = sizeof(barrier);
    barrier.before_stage_mask = RHI_STAGE_TRANSFER;
    barrier.before_access_mask = RHI_ACCESS_TRANSFER_WRITE;
    barrier.after_stage_mask = all_stages;
    barrier.after_access_mask = RHI_ACCESS_SHADER_READ;
    barrier.layout = RHI_LAYOUT_SHADER_READ_ONLY;
    barrier.resource = texture;
    rhi_cmd_barrier_enhanced(cmd, &barrier, 1);
    rhi_cmd_barrier_enhanced(cmd, nullptr, 0);  // no-op
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_OK) << last_error_message();
    EXPECT_EQ(rhi_queue_submit(queue, cmd, tl, 3), RHI_OK) << last_error_message();
    EXPECT_EQ(rhi_timeline_wait_timeout(tl, 3, 1000000000ull), RHI_OK);
    ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    // Invalid: texture barrier rejecting non-undefined layout for a buffer.
    rhi_buffer_desc_t buf_desc = buffer_desc(64, RHI_USAGE_STORAGE);
    rhi_resource_t buffer = rhi_buffer_create(device, &buf_desc);
    ASSERT_NE(buffer, nullptr) << last_error_message();
    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    barrier.resource = buffer;
    barrier.layout = RHI_LAYOUT_GENERAL;
    rhi_cmd_barrier_enhanced(cmd, &barrier, 1);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    // Invalid: global barrier with non-undefined layout.
    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    barrier.resource = nullptr;
    barrier.layout = RHI_LAYOUT_GENERAL;
    barrier.src_queue = 0;
    barrier.dst_queue = 0;
    rhi_cmd_barrier_enhanced(cmd, &barrier, 1);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    // Invalid: unknown stage bits.
    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_barrier_desc_t bad_global{};
    bad_global.struct_size = sizeof(bad_global);
    bad_global.before_stage_mask = 1u << 31;
    rhi_cmd_barrier_enhanced(cmd, &bad_global, 1);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    rhi_cmd_destroy(cmd);
    rhi_timeline_destroy(tl);
    rhi_queue_destroy(queue);
    rhi_resource_destroy(buffer);
    rhi_resource_destroy(texture);
}

TEST_F(CommandTest, BindlessIndexAndBindingValidation) {
    rhi_buffer_desc_t index_desc = buffer_desc(256, RHI_USAGE_STORAGE | RHI_USAGE_UNIFORM);
    rhi_resource_t index_buffer = rhi_buffer_create(device, &index_desc);
    ASSERT_NE(index_buffer, nullptr) << last_error_message();
    rhi_texture_desc_t tex_desc = texture_desc();
    rhi_resource_t texture = rhi_texture_create(device, &tex_desc);
    ASSERT_NE(texture, nullptr) << last_error_message();
    rhi_sampler_desc_t sampler_desc{};
    sampler_desc.struct_size = sizeof(sampler_desc);
    sampler_desc.min_filter = RHI_FILTER_NEAREST;
    sampler_desc.mag_filter = RHI_FILTER_NEAREST;
    sampler_desc.mip_filter = RHI_FILTER_NEAREST;
    sampler_desc.anisotropy = 1;
    rhi_resource_t sampler = rhi_sampler_create(device, &sampler_desc);
    ASSERT_NE(sampler, nullptr) << last_error_message();

    rhi_queue_t queue = rhi_queue_create(device, RHI_QUEUE_GRAPHICS);
    rhi_timeline_t tl = rhi_timeline_create(device, 0);
    rhi_cmd_t cmd = rhi_cmd_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_NE(cmd, nullptr);

    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_bindless_dispatch_desc_t bindless{};
    bindless.struct_size = sizeof(bindless);
    bindless.index_buffer = index_buffer;
    bindless.index_offset = 8;
    bindless.root_constant_offset = RHI_BINDLESS_NO_ROOT_CONSTANT;
    rhi_cmd_set_bindless_indices(cmd, &bindless);
    rhi_cmd_bind_texture(cmd, 0, texture);
    rhi_cmd_bind_sampler(cmd, 0, sampler);
    rhi_cmd_bind_buffer(cmd, 1, index_buffer);
    if (rhi_device_get_bindless_caps(device) == RHI_BINDLESS_NONE) {
        EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_UNSUPPORTED);
        EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_UNSUPPORTED);
    } else {
        EXPECT_EQ(rhi_cmd_end(cmd), RHI_OK) << last_error_message();
    }
    ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    // Misaligned index offset still wins over the capability check.
    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    bindless.index_offset = 4;
    rhi_cmd_set_bindless_indices(cmd, &bindless);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    // Stale resource.
    rhi_resource_destroy(sampler);
    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_bind_sampler(cmd, 0, sampler);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_STALE_HANDLE);
    EXPECT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    rhi_cmd_destroy(cmd);
    rhi_timeline_destroy(tl);
    rhi_queue_destroy(queue);
    rhi_resource_destroy(index_buffer);
    rhi_resource_destroy(texture);
}

TEST_F(CommandTest, ExecuteIndirectCapabilitiesAndValidation) {
    const uint32_t caps = rhi_device_get_indirect_caps(device);
    ASSERT_NE(caps & RHI_INDIRECT_DRAW, 0u);
    ASSERT_NE(caps & RHI_INDIRECT_DISPATCH, 0u);
    ASSERT_NE(caps & RHI_INDIRECT_LAYOUT_VULKAN, 0u);

    rhi_buffer_desc_t commands_desc =
        buffer_desc(1024, RHI_USAGE_INDIRECT | RHI_USAGE_STORAGE | RHI_USAGE_TRANSFER_DST);
    rhi_resource_t commands = rhi_buffer_create(device, &commands_desc);
    ASSERT_NE(commands, nullptr) << last_error_message();
    rhi_buffer_desc_t count_desc = buffer_desc(16, RHI_USAGE_INDIRECT | RHI_USAGE_STORAGE);
    rhi_resource_t count = rhi_buffer_create(device, &count_desc);
    ASSERT_NE(count, nullptr) << last_error_message();
    rhi_buffer_desc_t plain_desc = buffer_desc(64, RHI_USAGE_STORAGE);
    rhi_resource_t plain = rhi_buffer_create(device, &plain_desc);
    ASSERT_NE(plain, nullptr) << last_error_message();

    rhi_queue_t queue = rhi_queue_create(device, RHI_QUEUE_GRAPHICS);
    rhi_timeline_t tl = rhi_timeline_create(device, 0);
    rhi_cmd_t cmd = rhi_cmd_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_NE(cmd, nullptr);

    // Indirect dispatch requires a bound compute pipeline.
    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_execute_indirect(cmd, commands, 16, nullptr, 0, 2, RHI_INDIRECT_COMMAND_DISPATCH);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_VALIDATION);
    ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    // Graphics indirect draw must be recorded inside a render pass with a graphics pipeline.
    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_execute_indirect(cmd, commands, 0, nullptr, 0, 4, RHI_INDIRECT_COMMAND_DRAW);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_VALIDATION);
    ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);
    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_execute_indirect(cmd, commands, 0, nullptr, 0, 0, RHI_INDIRECT_COMMAND_DRAW);
    if ((caps & RHI_INDIRECT_COUNT_NATIVE) == 0u) {
        rhi_cmd_execute_indirect(cmd, commands, 0, count, 0, 4, RHI_INDIRECT_COMMAND_DRAW);
        EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_UNSUPPORTED);
        ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);
    } else {
        rhi_cmd_execute_indirect(cmd, commands, 0, count, 0, 4, RHI_INDIRECT_COMMAND_DRAW);
        EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_VALIDATION);
        ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);
    }

    // Missing INDIRECT usage in debug/validation mode.
    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_execute_indirect(cmd, plain, 0, nullptr, 0, 1, RHI_INDIRECT_COMMAND_DRAW);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_VALIDATION);
    EXPECT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    // Out-of-bounds commands range.
    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_execute_indirect(cmd, commands, 1000, nullptr, 0, 4, RHI_INDIRECT_COMMAND_DRAW);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    // Unknown command type.
    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_execute_indirect(cmd, commands, 0, nullptr, 0, 1, 99);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    // Null commands buffer.
    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_execute_indirect(cmd, nullptr, 0, nullptr, 0, 1, RHI_INDIRECT_COMMAND_DRAW);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    rhi_cmd_destroy(cmd);
    rhi_timeline_destroy(tl);
    rhi_queue_destroy(queue);
    rhi_resource_destroy(plain);
    rhi_resource_destroy(count);
    rhi_resource_destroy(commands);
}

TEST_F(CommandTest, NullHandlesAreRejected) {
    rhi_queue_destroy(nullptr);
    EXPECT_EQ(rhi_cmd_begin(nullptr), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_cmd_end(nullptr), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_cmd_reset(nullptr), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_queue_submit(nullptr, nullptr, nullptr, 0), RHI_ERR_INVALID_ARGUMENT);
}

}  // namespace
