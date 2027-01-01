#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <string>

#include "rhi_c.h"

namespace {

std::string last_error_message() {
    char buf[512] = {};
    rhi_get_last_error(buf, sizeof(buf));
    return buf;
}

rhi_device_desc_t make_device_desc(uint32_t backend) {
    rhi_device_desc_t desc{};
    desc.struct_size = sizeof(desc);
    desc.backend = backend;
    desc.flags = RHI_DEVICE_VALIDATION;
    desc.adapter_index = 0;
    desc.app_name = "rookie_rhi_compute_tests";
    return desc;
}

rhi_buffer_desc_t make_buffer_desc(uint64_t size, uint32_t usage) {
    rhi_buffer_desc_t desc{};
    desc.struct_size = sizeof(desc);
    desc.size = size;
    desc.usage = usage | RHI_USAGE_HOST_MAPPED;
    desc.memory_type = RHI_MEMORY_HOST_VISIBLE;
    return desc;
}

rhi_compute_pipeline_desc_t make_compute_desc(const char* shader_path) {
    rhi_compute_pipeline_desc_t desc{};
    desc.struct_size = sizeof(desc);
    desc.compute_shader_path = shader_path;
    desc.push_constant_size = 16;
    desc.push_constant_stages = RHI_SHADER_STAGE_COMPUTE;
    return desc;
}

struct ComputeQueueCmd {
    rhi_queue_t queue{nullptr};
    rhi_cmd_t cmd{nullptr};
};

ComputeQueueCmd create_compute_queue_cmd(rhi_device_t device) {
    ComputeQueueCmd out{};
    uint32_t queue_type = RHI_QUEUE_COMPUTE;
    out.queue = rhi_queue_create(device, queue_type);
    if (out.queue == nullptr) {
        queue_type = RHI_QUEUE_GRAPHICS;
        out.queue = rhi_queue_create(device, queue_type);
    }
    if (out.queue != nullptr) {
        out.cmd = rhi_cmd_create(device, queue_type);
    }
    return out;
}

void add_barrier(rhi_cmd_t cmd, rhi_resource_t resource, uint32_t before_stage,
                 uint32_t before_access, uint32_t after_stage, uint32_t after_access) {
    rhi_barrier_desc_t barrier{};
    barrier.struct_size = sizeof(barrier);
    barrier.before_stage_mask = before_stage;
    barrier.before_access_mask = before_access;
    barrier.after_stage_mask = after_stage;
    barrier.after_access_mask = after_access;
    barrier.layout = RHI_LAYOUT_UNDEFINED;
    barrier.resource = resource;
    rhi_cmd_barrier_enhanced(cmd, &barrier, 1);
}

void run_buffer_compute_test(uint32_t backend) {
    rhi_device_desc_t device_desc = make_device_desc(backend);
    rhi_device_t device = rhi_device_create(&device_desc);
    ASSERT_NE(device, nullptr) << last_error_message();

    constexpr uint32_t kCount = 64;
    rhi_buffer_desc_t input_desc = make_buffer_desc(kCount * sizeof(float), RHI_USAGE_STORAGE);
    rhi_buffer_desc_t output_desc = make_buffer_desc(kCount * sizeof(float), RHI_USAGE_STORAGE);
    rhi_resource_t input = rhi_buffer_create(device, &input_desc);
    ASSERT_NE(input, nullptr) << last_error_message();
    rhi_resource_t output = rhi_buffer_create(device, &output_desc);
    ASSERT_NE(output, nullptr) << last_error_message();

    void* mapped = nullptr;
    ASSERT_EQ(rhi_buffer_map(input, 0, kCount * sizeof(float), &mapped), RHI_OK)
        << last_error_message();
    auto* input_values = static_cast<float*>(mapped);
    for (uint32_t i = 0; i < kCount; ++i) {
        input_values[i] = static_cast<float>(i);
    }
    rhi_buffer_unmap(input);

    rhi_compute_pipeline_desc_t pipeline_desc = make_compute_desc("tests/shaders/compute.hlsl");
    rhi_pipeline_t pipeline = rhi_compute_pipeline_create(device, &pipeline_desc);
    ASSERT_NE(pipeline, nullptr) << last_error_message();

    ComputeQueueCmd queue_cmd = create_compute_queue_cmd(device);
    rhi_queue_t queue = queue_cmd.queue;
    ASSERT_NE(queue, nullptr) << last_error_message();
    rhi_cmd_t cmd = queue_cmd.cmd;
    ASSERT_NE(cmd, nullptr) << last_error_message();
    rhi_timeline_t timeline = rhi_timeline_create(device, 0);
    ASSERT_NE(timeline, nullptr) << last_error_message();

    struct Params {
        uint32_t count;
        float scale;
        float bias;
        uint32_t reserved;
    } params{kCount, 2.5F, -1.0F, 0};

    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK) << last_error_message();
    add_barrier(cmd, input, RHI_STAGE_HOST, RHI_ACCESS_HOST_WRITE, RHI_STAGE_COMPUTE_SHADER,
                RHI_ACCESS_SHADER_READ);
    rhi_cmd_bind_pipeline(cmd, pipeline);
    rhi_cmd_bind_buffer(cmd, RHI_BINDING_SRV_SLOT(0), input);
    rhi_cmd_bind_buffer(cmd, RHI_BINDING_UAV_SLOT(0), output);
    rhi_cmd_push_constants(cmd, RHI_SHADER_STAGE_COMPUTE, 0, sizeof(params), &params);
    rhi_cmd_dispatch(cmd, 1, 1, 1);
    add_barrier(cmd, output, RHI_STAGE_COMPUTE_SHADER, RHI_ACCESS_SHADER_WRITE, RHI_STAGE_HOST,
                RHI_ACCESS_HOST_READ);
    ASSERT_EQ(rhi_cmd_end(cmd), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_queue_submit(queue, cmd, timeline, 1), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_timeline_wait_timeout(timeline, 1, 2000000000ull), RHI_OK)
        << last_error_message();

    ASSERT_EQ(rhi_buffer_map(output, 0, kCount * sizeof(float), &mapped), RHI_OK)
        << last_error_message();
    const auto* output_values = static_cast<const float*>(mapped);
    for (uint32_t i = 0; i < kCount; ++i) {
        EXPECT_NEAR(output_values[i], static_cast<float>(i) * 2.5F - 1.0F, 1.0e-5F)
            << "index " << i << " backend " << backend;
    }
    rhi_buffer_unmap(output);

    rhi_cmd_destroy(cmd);
    rhi_timeline_destroy(timeline);
    rhi_queue_destroy(queue);
    rhi_pipeline_destroy(pipeline);
    rhi_resource_destroy(output);
    rhi_resource_destroy(input);
    rhi_device_destroy(device);
}

void run_texture_compute_test(uint32_t backend) {
    rhi_device_desc_t device_desc = make_device_desc(backend);
    rhi_device_t device = rhi_device_create(&device_desc);
    ASSERT_NE(device, nullptr) << last_error_message();

    rhi_texture_desc_t texture_desc{};
    texture_desc.struct_size = sizeof(texture_desc);
    texture_desc.width = 16;
    texture_desc.height = 16;
    texture_desc.depth = 1;
    texture_desc.mip_levels = 1;
    texture_desc.array_layers = 1;
    texture_desc.sample_count = 1;
    texture_desc.format = RHI_FORMAT_RGBA32_FLOAT;
    texture_desc.usage = RHI_USAGE_STORAGE | RHI_USAGE_TRANSFER_SRC;
    rhi_resource_t image = rhi_texture_create(device, &texture_desc);
    ASSERT_NE(image, nullptr) << last_error_message();

    const uint64_t readback_size = 16ull * 16ull * 16ull;
    rhi_buffer_desc_t buffer_desc =
        make_buffer_desc(readback_size, RHI_USAGE_TRANSFER_DST);
    rhi_resource_t readback = rhi_buffer_create(device, &buffer_desc);
    ASSERT_NE(readback, nullptr) << last_error_message();

    rhi_compute_pipeline_desc_t pipeline_desc =
        make_compute_desc("tests/shaders/compute_image.hlsl");
    rhi_pipeline_t pipeline = rhi_compute_pipeline_create(device, &pipeline_desc);
    ASSERT_NE(pipeline, nullptr) << last_error_message();

    ComputeQueueCmd queue_cmd = create_compute_queue_cmd(device);
    rhi_queue_t queue = queue_cmd.queue;
    ASSERT_NE(queue, nullptr) << last_error_message();
    rhi_cmd_t cmd = queue_cmd.cmd;
    ASSERT_NE(cmd, nullptr) << last_error_message();
    rhi_timeline_t timeline = rhi_timeline_create(device, 0);
    ASSERT_NE(timeline, nullptr) << last_error_message();

    struct Params {
        float color[4];
    } params{{0.25F, 0.5F, 0.75F, 1.0F}};

    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK) << last_error_message();
    rhi_barrier_desc_t image_to_general{};
    image_to_general.struct_size = sizeof(image_to_general);
    image_to_general.before_stage_mask = RHI_STAGE_TOP_OF_PIPE;
    image_to_general.after_stage_mask = RHI_STAGE_COMPUTE_SHADER;
    image_to_general.after_access_mask = RHI_ACCESS_SHADER_WRITE;
    image_to_general.layout = RHI_LAYOUT_GENERAL;
    image_to_general.resource = image;
    rhi_cmd_barrier_enhanced(cmd, &image_to_general, 1);
    rhi_cmd_bind_pipeline(cmd, pipeline);
    rhi_cmd_bind_texture(cmd, RHI_BINDING_UAV_SLOT(0), image);
    rhi_cmd_push_constants(cmd, RHI_SHADER_STAGE_COMPUTE, 0, sizeof(params), &params);
    rhi_cmd_dispatch(cmd, 2, 2, 1);
    rhi_barrier_desc_t image_to_transfer{};
    image_to_transfer.struct_size = sizeof(image_to_transfer);
    image_to_transfer.before_stage_mask = RHI_STAGE_COMPUTE_SHADER;
    image_to_transfer.before_access_mask = RHI_ACCESS_SHADER_WRITE;
    image_to_transfer.after_stage_mask = RHI_STAGE_TRANSFER;
    image_to_transfer.after_access_mask = RHI_ACCESS_TRANSFER_READ;
    image_to_transfer.layout = RHI_LAYOUT_TRANSFER_SRC;
    image_to_transfer.resource = image;
    rhi_cmd_barrier_enhanced(cmd, &image_to_transfer, 1);
    rhi_cmd_copy_texture_to_buffer(cmd, image, readback, 0);
    add_barrier(cmd, readback, RHI_STAGE_TRANSFER, RHI_ACCESS_TRANSFER_WRITE, RHI_STAGE_HOST,
                RHI_ACCESS_HOST_READ);
    ASSERT_EQ(rhi_cmd_end(cmd), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_queue_submit(queue, cmd, timeline, 1), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_timeline_wait_timeout(timeline, 1, 2000000000ull), RHI_OK)
        << last_error_message();

    void* mapped = nullptr;
    ASSERT_EQ(rhi_buffer_map(readback, 0, readback_size, &mapped), RHI_OK)
        << last_error_message();
    const auto* values = static_cast<const float*>(mapped);
    const uint64_t float_count = readback_size / sizeof(float);
    ASSERT_GE(float_count, 16ull * 16ull * 4ull);
    for (uint64_t i = 0; i < 16ull * 16ull; ++i) {
        EXPECT_NEAR(values[i * 4 + 0], 0.25F, 1.0e-5F);
        EXPECT_NEAR(values[i * 4 + 1], 0.50F, 1.0e-5F);
        EXPECT_NEAR(values[i * 4 + 2], 0.75F, 1.0e-5F);
        EXPECT_NEAR(values[i * 4 + 3], 1.00F, 1.0e-5F);
    }
    rhi_buffer_unmap(readback);

    rhi_cmd_destroy(cmd);
    rhi_timeline_destroy(timeline);
    rhi_queue_destroy(queue);
    rhi_pipeline_destroy(pipeline);
    rhi_resource_destroy(readback);
    rhi_resource_destroy(image);
    rhi_device_destroy(device);
}

TEST(ComputeTest, PipelineValidation) {
    rhi_device_desc_t desc = make_device_desc(RHI_BACKEND_VULKAN);
    rhi_device_t device = rhi_device_create(&desc);
    ASSERT_NE(device, nullptr) << last_error_message();

    rhi_compute_pipeline_desc_t compute = make_compute_desc("tests/shaders/compute.hlsl");
    EXPECT_EQ(rhi_compute_pipeline_create(nullptr, &compute), nullptr);
    EXPECT_EQ(rhi_compute_pipeline_create(device, nullptr), nullptr);

    rhi_compute_pipeline_desc_t bad = compute;
    bad.struct_size = sizeof(bad) - 1;
    EXPECT_EQ(rhi_compute_pipeline_create(device, &bad), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    bad = compute;
    bad.push_constant_size = 132;
    EXPECT_EQ(rhi_compute_pipeline_create(device, &bad), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    bad = compute;
    bad.push_constant_stages = RHI_SHADER_STAGE_VERTEX;
    EXPECT_EQ(rhi_compute_pipeline_create(device, &bad), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    bad = compute;
    bad.compute_shader_path = "tests/shaders/missing.hlsl";
    EXPECT_EQ(rhi_compute_pipeline_create(device, &bad), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_IO_ERROR);

    rhi_pipeline_t pipeline = rhi_compute_pipeline_create(device, &compute);
    ASSERT_NE(pipeline, nullptr) << last_error_message();

    rhi_cmd_t cmd = rhi_cmd_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_NE(cmd, nullptr) << last_error_message();
    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK) << last_error_message();
    rhi_cmd_dispatch(cmd, 1, 1, 1);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_VALIDATION);
    EXPECT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK) << last_error_message();
    rhi_cmd_bind_pipeline(cmd, pipeline);
    rhi_cmd_dispatch(cmd, 1, 1, 1);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_VALIDATION) << last_error_message();

    rhi_cmd_destroy(cmd);
    rhi_pipeline_destroy(pipeline);
    rhi_device_destroy(device);
}

void run_sampled_texture_compute_test(uint32_t backend) {
    rhi_device_desc_t device_desc = make_device_desc(backend);
    rhi_device_t device = rhi_device_create(&device_desc);
    ASSERT_NE(device, nullptr) << last_error_message();

    rhi_texture_desc_t texture_desc{};
    texture_desc.struct_size = sizeof(texture_desc);
    texture_desc.width = 16;
    texture_desc.height = 16;
    texture_desc.depth = 1;
    texture_desc.mip_levels = 1;
    texture_desc.array_layers = 1;
    texture_desc.sample_count = 1;
    texture_desc.format = RHI_FORMAT_RGBA32_FLOAT;
    texture_desc.usage =
        RHI_USAGE_STORAGE | RHI_USAGE_SAMPLED | RHI_USAGE_TRANSFER_SRC;
    rhi_resource_t source = rhi_texture_create(device, &texture_desc);
    ASSERT_NE(source, nullptr) << last_error_message();
    rhi_resource_t dest = rhi_texture_create(device, &texture_desc);
    ASSERT_NE(dest, nullptr) << last_error_message();

    rhi_sampler_desc_t sampler_desc{};
    sampler_desc.struct_size = sizeof(sampler_desc);
    sampler_desc.min_filter = RHI_FILTER_NEAREST;
    sampler_desc.mag_filter = RHI_FILTER_NEAREST;
    sampler_desc.mip_filter = RHI_FILTER_NEAREST;
    sampler_desc.address_u = RHI_ADDRESS_CLAMP_TO_EDGE;
    sampler_desc.address_v = RHI_ADDRESS_CLAMP_TO_EDGE;
    sampler_desc.address_w = RHI_ADDRESS_CLAMP_TO_EDGE;
    sampler_desc.anisotropy = 1;
    rhi_resource_t sampler = rhi_sampler_create(device, &sampler_desc);
    ASSERT_NE(sampler, nullptr) << last_error_message();

    const uint64_t readback_size = 16ull * 16ull * 16ull;
    rhi_buffer_desc_t readback_desc =
        make_buffer_desc(readback_size, RHI_USAGE_TRANSFER_DST);
    rhi_resource_t readback = rhi_buffer_create(device, &readback_desc);
    ASSERT_NE(readback, nullptr) << last_error_message();

    rhi_compute_pipeline_desc_t fill_desc =
        make_compute_desc("tests/shaders/compute_image.hlsl");
    rhi_pipeline_t fill_pipeline = rhi_compute_pipeline_create(device, &fill_desc);
    ASSERT_NE(fill_pipeline, nullptr) << last_error_message();
    rhi_compute_pipeline_desc_t sample_desc{};
    sample_desc.struct_size = sizeof(sample_desc);
    sample_desc.compute_shader_path = "tests/shaders/compute_sample.hlsl";
    rhi_pipeline_t sample_pipeline = rhi_compute_pipeline_create(device, &sample_desc);
    ASSERT_NE(sample_pipeline, nullptr) << last_error_message();

    ComputeQueueCmd queue_cmd = create_compute_queue_cmd(device);
    rhi_queue_t queue = queue_cmd.queue;
    ASSERT_NE(queue, nullptr) << last_error_message();
    rhi_cmd_t cmd = queue_cmd.cmd;
    ASSERT_NE(cmd, nullptr) << last_error_message();
    rhi_timeline_t timeline = rhi_timeline_create(device, 0);
    ASSERT_NE(timeline, nullptr) << last_error_message();

    struct FillParams {
        float color[4];
    } fill_params{{0.20F, 0.40F, 0.60F, 1.0F}};

    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK) << last_error_message();
    rhi_barrier_desc_t source_to_general{};
    source_to_general.struct_size = sizeof(source_to_general);
    source_to_general.before_stage_mask = RHI_STAGE_TOP_OF_PIPE;
    source_to_general.after_stage_mask = RHI_STAGE_COMPUTE_SHADER;
    source_to_general.after_access_mask = RHI_ACCESS_SHADER_WRITE;
    source_to_general.layout = RHI_LAYOUT_GENERAL;
    source_to_general.resource = source;
    rhi_cmd_barrier_enhanced(cmd, &source_to_general, 1);
    rhi_barrier_desc_t dest_to_general{};
    dest_to_general.struct_size = sizeof(dest_to_general);
    dest_to_general.before_stage_mask = RHI_STAGE_TOP_OF_PIPE;
    dest_to_general.after_stage_mask = RHI_STAGE_COMPUTE_SHADER;
    dest_to_general.after_access_mask = RHI_ACCESS_SHADER_WRITE;
    dest_to_general.layout = RHI_LAYOUT_GENERAL;
    dest_to_general.resource = dest;
    rhi_cmd_barrier_enhanced(cmd, &dest_to_general, 1);

    rhi_cmd_bind_pipeline(cmd, fill_pipeline);
    rhi_cmd_bind_texture(cmd, RHI_BINDING_UAV_SLOT(0), source);
    rhi_cmd_push_constants(cmd, RHI_SHADER_STAGE_COMPUTE, 0, sizeof(fill_params),
                           &fill_params);
    rhi_cmd_dispatch(cmd, 2, 2, 1);

    rhi_barrier_desc_t source_to_read{};
    source_to_read.struct_size = sizeof(source_to_read);
    source_to_read.before_stage_mask = RHI_STAGE_COMPUTE_SHADER;
    source_to_read.before_access_mask = RHI_ACCESS_SHADER_WRITE;
    source_to_read.after_stage_mask = RHI_STAGE_COMPUTE_SHADER;
    source_to_read.after_access_mask = RHI_ACCESS_SHADER_READ;
    source_to_read.layout = RHI_LAYOUT_SHADER_READ_ONLY;
    source_to_read.resource = source;
    rhi_cmd_barrier_enhanced(cmd, &source_to_read, 1);

    rhi_cmd_bind_pipeline(cmd, sample_pipeline);
    rhi_cmd_bind_texture(cmd, RHI_BINDING_SRV_SLOT(0), source);
    rhi_cmd_bind_sampler(cmd, 0, sampler);
    rhi_cmd_bind_texture(cmd, RHI_BINDING_UAV_SLOT(0), dest);
    rhi_cmd_dispatch(cmd, 2, 2, 1);

    rhi_barrier_desc_t dest_to_transfer{};
    dest_to_transfer.struct_size = sizeof(dest_to_transfer);
    dest_to_transfer.before_stage_mask = RHI_STAGE_COMPUTE_SHADER;
    dest_to_transfer.before_access_mask = RHI_ACCESS_SHADER_WRITE;
    dest_to_transfer.after_stage_mask = RHI_STAGE_TRANSFER;
    dest_to_transfer.after_access_mask = RHI_ACCESS_TRANSFER_READ;
    dest_to_transfer.layout = RHI_LAYOUT_TRANSFER_SRC;
    dest_to_transfer.resource = dest;
    rhi_cmd_barrier_enhanced(cmd, &dest_to_transfer, 1);
    rhi_cmd_copy_texture_to_buffer(cmd, dest, readback, 0);
    add_barrier(cmd, readback, RHI_STAGE_TRANSFER, RHI_ACCESS_TRANSFER_WRITE, RHI_STAGE_HOST,
                RHI_ACCESS_HOST_READ);
    ASSERT_EQ(rhi_cmd_end(cmd), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_queue_submit(queue, cmd, timeline, 1), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_timeline_wait_timeout(timeline, 1, 2000000000ull), RHI_OK)
        << last_error_message();

    void* mapped = nullptr;
    ASSERT_EQ(rhi_buffer_map(readback, 0, readback_size, &mapped), RHI_OK)
        << last_error_message();
    const auto* values = static_cast<const float*>(mapped);
    for (uint64_t i = 0; i < 16ull * 16ull; ++i) {
        EXPECT_NEAR(values[i * 4 + 0], 0.20F, 1.0e-5F);
        EXPECT_NEAR(values[i * 4 + 1], 0.40F, 1.0e-5F);
        EXPECT_NEAR(values[i * 4 + 2], 0.60F, 1.0e-5F);
        EXPECT_NEAR(values[i * 4 + 3], 1.00F, 1.0e-5F);
    }
    rhi_buffer_unmap(readback);

    rhi_cmd_destroy(cmd);
    rhi_timeline_destroy(timeline);
    rhi_queue_destroy(queue);
    rhi_pipeline_destroy(sample_pipeline);
    rhi_pipeline_destroy(fill_pipeline);
    rhi_resource_destroy(readback);
    rhi_resource_destroy(sampler);
    rhi_resource_destroy(dest);
    rhi_resource_destroy(source);
    rhi_device_destroy(device);
}

TEST(ComputeTest, VulkanBufferAndTextureCompute) {
    run_buffer_compute_test(RHI_BACKEND_VULKAN);
    run_texture_compute_test(RHI_BACKEND_VULKAN);
    run_sampled_texture_compute_test(RHI_BACKEND_VULKAN);
}

TEST(ComputeTest, GlBufferAndTextureCompute) {
    run_buffer_compute_test(RHI_BACKEND_GL);
    run_texture_compute_test(RHI_BACKEND_GL);
    run_sampled_texture_compute_test(RHI_BACKEND_GL);
}

TEST(ComputeTest, VulkanIndirectDispatch) {
    rhi_device_desc_t device_desc = make_device_desc(RHI_BACKEND_VULKAN);
    rhi_device_t device = rhi_device_create(&device_desc);
    ASSERT_NE(device, nullptr) << last_error_message();
    ASSERT_NE(rhi_device_get_indirect_caps(device) & RHI_INDIRECT_DISPATCH, 0u);

    rhi_buffer_desc_t commands_desc =
        make_buffer_desc(16, RHI_USAGE_INDIRECT);
    rhi_resource_t commands = rhi_buffer_create(device, &commands_desc);
    ASSERT_NE(commands, nullptr) << last_error_message();
    void* mapped = nullptr;
    ASSERT_EQ(rhi_buffer_map(commands, 0, 16, &mapped), RHI_OK) << last_error_message();
    std::memset(mapped, 0, 16);
    rhi_buffer_unmap(commands);

    rhi_compute_pipeline_desc_t pipeline_desc =
        make_compute_desc("tests/shaders/compute_noop.hlsl");
    pipeline_desc.push_constant_size = 0;
    pipeline_desc.push_constant_stages = 0;
    rhi_pipeline_t pipeline = rhi_compute_pipeline_create(device, &pipeline_desc);
    ASSERT_NE(pipeline, nullptr) << last_error_message();

    ComputeQueueCmd queue_cmd = create_compute_queue_cmd(device);
    rhi_queue_t queue = queue_cmd.queue;
    ASSERT_NE(queue, nullptr) << last_error_message();
    rhi_cmd_t cmd = queue_cmd.cmd;
    ASSERT_NE(cmd, nullptr) << last_error_message();
    rhi_timeline_t timeline = rhi_timeline_create(device, 0);
    ASSERT_NE(timeline, nullptr) << last_error_message();

    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK) << last_error_message();
    add_barrier(cmd, commands, RHI_STAGE_HOST, RHI_ACCESS_HOST_WRITE,
                RHI_STAGE_DRAW_INDIRECT, RHI_ACCESS_INDIRECT_READ);
    rhi_cmd_bind_pipeline(cmd, pipeline);
    rhi_cmd_execute_indirect(cmd, commands, 0, nullptr, 0, 1,
                             RHI_INDIRECT_COMMAND_DISPATCH);
    ASSERT_EQ(rhi_cmd_end(cmd), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_queue_submit(queue, cmd, timeline, 1), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_timeline_wait_timeout(timeline, 1, 2000000000ull), RHI_OK)
        << last_error_message();

    rhi_cmd_destroy(cmd);
    rhi_timeline_destroy(timeline);
    rhi_queue_destroy(queue);
    rhi_pipeline_destroy(pipeline);
    rhi_resource_destroy(commands);
    rhi_device_destroy(device);
}

TEST(ComputeTest, BindlessComputeSamplesAndWrites) {
    rhi_device_desc_t device_desc = make_device_desc(RHI_BACKEND_VULKAN);
    rhi_device_t device = rhi_device_create(&device_desc);
    ASSERT_NE(device, nullptr) << last_error_message();
    const uint32_t caps = rhi_device_get_bindless_caps(device);
    ASSERT_NE(caps & RHI_BINDLESS_PARTIALLY_BOUND, 0u);
    ASSERT_NE(caps & RHI_BINDLESS_SAMPLED_IMAGE, 0u);
    ASSERT_NE(caps & RHI_BINDLESS_STORAGE_IMAGE, 0u);
    ASSERT_NE(caps & RHI_BINDLESS_BUFFER, 0u);
    ASSERT_NE(caps & RHI_BINDLESS_SAMPLER, 0u);
    ASSERT_GT(rhi_device_get_bindless_slot_limit(device, RHI_BINDLESS_KIND_SAMPLED_IMAGE), 0u);

    rhi_texture_desc_t texture_desc{};
    texture_desc.struct_size = sizeof(texture_desc);
    texture_desc.width = 16;
    texture_desc.height = 16;
    texture_desc.depth = 1;
    texture_desc.mip_levels = 1;
    texture_desc.array_layers = 1;
    texture_desc.sample_count = 1;
    texture_desc.format = RHI_FORMAT_RGBA32_FLOAT;
    texture_desc.usage = RHI_USAGE_SAMPLED | RHI_USAGE_STORAGE | RHI_USAGE_TRANSFER_SRC;
    rhi_resource_t source = rhi_texture_create(device, &texture_desc);
    ASSERT_NE(source, nullptr) << last_error_message();
    rhi_resource_t dest = rhi_texture_create(device, &texture_desc);
    ASSERT_NE(dest, nullptr) << last_error_message();

    rhi_sampler_desc_t sampler_desc{};
    sampler_desc.struct_size = sizeof(sampler_desc);
    sampler_desc.min_filter = RHI_FILTER_NEAREST;
    sampler_desc.mag_filter = RHI_FILTER_NEAREST;
    sampler_desc.mip_filter = RHI_FILTER_NEAREST;
    sampler_desc.address_u = RHI_ADDRESS_CLAMP_TO_EDGE;
    sampler_desc.address_v = RHI_ADDRESS_CLAMP_TO_EDGE;
    sampler_desc.address_w = RHI_ADDRESS_CLAMP_TO_EDGE;
    sampler_desc.anisotropy = 1;
    rhi_resource_t sampler = rhi_sampler_create(device, &sampler_desc);
    ASSERT_NE(sampler, nullptr) << last_error_message();

    constexpr uint32_t kWidth = 16;
    constexpr uint32_t kHeight = 16;
    constexpr uint32_t kValueFloats = kWidth * 4;
    rhi_buffer_desc_t values_desc =
        make_buffer_desc(kValueFloats * sizeof(float), RHI_USAGE_STORAGE);
    rhi_resource_t values = rhi_buffer_create(device, &values_desc);
    ASSERT_NE(values, nullptr) << last_error_message();
    void* mapped = nullptr;
    ASSERT_EQ(rhi_buffer_map(values, 0, kValueFloats * sizeof(float), &mapped), RHI_OK)
        << last_error_message();
    auto* value_data = static_cast<float*>(mapped);
    for (uint32_t i = 0; i < kValueFloats; ++i) {
        value_data[i] = 0.01F * static_cast<float>(i % 4 + 1);
    }
    rhi_buffer_unmap(values);

    constexpr uint64_t kIndexBytes = 4 * sizeof(uint32_t);
    rhi_buffer_desc_t index_desc = make_buffer_desc(kIndexBytes, RHI_USAGE_STORAGE);
    rhi_resource_t index_buffer = rhi_buffer_create(device, &index_desc);
    ASSERT_NE(index_buffer, nullptr) << last_error_message();

    const rhi_bindless_handle_t texture_handle = rhi_resource_get_bindless_handle(source);
    ASSERT_NE(texture_handle, RHI_BINDLESS_HANDLE_INVALID) << last_error_message();
    const rhi_bindless_handle_t buffer_handle = rhi_resource_get_bindless_handle(values);
    ASSERT_NE(buffer_handle, RHI_BINDLESS_HANDLE_INVALID) << last_error_message();
    const rhi_bindless_handle_t sampler_handle = rhi_resource_get_bindless_handle(sampler);
    ASSERT_NE(sampler_handle, RHI_BINDLESS_HANDLE_INVALID) << last_error_message();
    const rhi_bindless_handle_t output_handle =
        rhi_resource_get_bindless_handle_ex(dest, RHI_BINDLESS_KIND_STORAGE_IMAGE);
    ASSERT_NE(output_handle, RHI_BINDLESS_HANDLE_INVALID) << last_error_message();

    ASSERT_EQ(rhi_buffer_map(index_buffer, 0, kIndexBytes, &mapped), RHI_OK)
        << last_error_message();
    auto* slots = static_cast<uint32_t*>(mapped);
    slots[0] = rhi_bindless_handle_get_slot(texture_handle);
    slots[1] = rhi_bindless_handle_get_slot(buffer_handle);
    slots[2] = rhi_bindless_handle_get_slot(sampler_handle);
    slots[3] = rhi_bindless_handle_get_slot(output_handle);
    rhi_buffer_unmap(index_buffer);

    const uint64_t readback_size =
        static_cast<uint64_t>(kWidth) * kHeight * 4ull * sizeof(float);
    rhi_buffer_desc_t readback_desc =
        make_buffer_desc(readback_size, RHI_USAGE_TRANSFER_DST);
    rhi_resource_t readback = rhi_buffer_create(device, &readback_desc);
    ASSERT_NE(readback, nullptr) << last_error_message();

    rhi_compute_pipeline_desc_t fill_desc =
        make_compute_desc("tests/shaders/compute_image.hlsl");
    rhi_pipeline_t fill_pipeline = rhi_compute_pipeline_create(device, &fill_desc);
    ASSERT_NE(fill_pipeline, nullptr) << last_error_message();

    rhi_compute_pipeline_desc_t bindless_desc{};
    bindless_desc.struct_size = sizeof(bindless_desc);
    bindless_desc.compute_shader_path = "tests/shaders/compute_bindless.hlsl";
    rhi_pipeline_t bindless_pipeline =
        rhi_compute_pipeline_create(device, &bindless_desc);
    ASSERT_NE(bindless_pipeline, nullptr) << last_error_message();

    rhi_pipeline_reflect_t reflect{};
    reflect.struct_size = sizeof(reflect);
    ASSERT_EQ(rhi_pipeline_reflect(bindless_pipeline, &reflect), RHI_OK)
        << last_error_message();
    EXPECT_EQ(reflect.bindless_texture_count, 0u);
    EXPECT_EQ(reflect.bindless_sampler_count, 0u);
    EXPECT_EQ(reflect.bindless_buffer_count, 0u);
    EXPECT_EQ(reflect.bindless_storage_count, 0u);
    EXPECT_NE(reflect.flags & RHI_PIPELINE_REFLECT_HAS_BINDLESS, 0u);
    EXPECT_NE(reflect.flags & RHI_PIPELINE_REFLECT_BINDLESS_UNBOUNDED, 0u);

    rhi_compute_pipeline_desc_t sized_desc{};
    sized_desc.struct_size = sizeof(sized_desc);
    sized_desc.compute_shader_path = "tests/shaders/compute_bindless_sized.hlsl";
    rhi_pipeline_t sized_pipeline = rhi_compute_pipeline_create(device, &sized_desc);
    ASSERT_NE(sized_pipeline, nullptr) << last_error_message();
    rhi_pipeline_reflect_t sized_reflect{};
    sized_reflect.struct_size = sizeof(sized_reflect);
    ASSERT_EQ(rhi_pipeline_reflect(sized_pipeline, &sized_reflect), RHI_OK)
        << last_error_message();
    EXPECT_EQ(sized_reflect.bindless_texture_count, 16u);
    EXPECT_EQ(sized_reflect.bindless_sampler_count, 16u);
    EXPECT_EQ(sized_reflect.bindless_buffer_count, 16u);
    EXPECT_EQ(sized_reflect.bindless_storage_count, 16u);
    EXPECT_NE(sized_reflect.flags & RHI_PIPELINE_REFLECT_HAS_BINDLESS, 0u);
    EXPECT_EQ(sized_reflect.flags & RHI_PIPELINE_REFLECT_BINDLESS_UNBOUNDED, 0u);
    rhi_pipeline_destroy(sized_pipeline);

    ComputeQueueCmd queue_cmd = create_compute_queue_cmd(device);
    rhi_queue_t queue = queue_cmd.queue;
    ASSERT_NE(queue, nullptr) << last_error_message();
    rhi_cmd_t cmd = queue_cmd.cmd;
    ASSERT_NE(cmd, nullptr) << last_error_message();
    rhi_timeline_t timeline = rhi_timeline_create(device, 0);
    ASSERT_NE(timeline, nullptr) << last_error_message();

    struct FillParams {
        float color[4];
    } fill_params{{0.20F, 0.40F, 0.60F, 1.0F}};

    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK) << last_error_message();
    rhi_barrier_desc_t source_to_general{};
    source_to_general.struct_size = sizeof(source_to_general);
    source_to_general.before_stage_mask = RHI_STAGE_TOP_OF_PIPE;
    source_to_general.after_stage_mask = RHI_STAGE_COMPUTE_SHADER;
    source_to_general.after_access_mask = RHI_ACCESS_SHADER_WRITE;
    source_to_general.layout = RHI_LAYOUT_GENERAL;
    source_to_general.resource = source;
    rhi_cmd_barrier_enhanced(cmd, &source_to_general, 1);

    rhi_barrier_desc_t dest_to_general{};
    dest_to_general.struct_size = sizeof(dest_to_general);
    dest_to_general.before_stage_mask = RHI_STAGE_TOP_OF_PIPE;
    dest_to_general.after_stage_mask = RHI_STAGE_COMPUTE_SHADER;
    dest_to_general.after_access_mask = RHI_ACCESS_SHADER_WRITE;
    dest_to_general.layout = RHI_LAYOUT_GENERAL;
    dest_to_general.resource = dest;
    rhi_cmd_barrier_enhanced(cmd, &dest_to_general, 1);

    rhi_cmd_bind_pipeline(cmd, fill_pipeline);
    rhi_cmd_bind_texture(cmd, RHI_BINDING_UAV_SLOT(0), source);
    rhi_cmd_push_constants(cmd, RHI_SHADER_STAGE_COMPUTE, 0, sizeof(fill_params),
                           &fill_params);
    rhi_cmd_dispatch(cmd, 2, 2, 1);

    rhi_barrier_desc_t source_to_read{};
    source_to_read.struct_size = sizeof(source_to_read);
    source_to_read.before_stage_mask = RHI_STAGE_COMPUTE_SHADER;
    source_to_read.before_access_mask = RHI_ACCESS_SHADER_WRITE;
    source_to_read.after_stage_mask = RHI_STAGE_COMPUTE_SHADER;
    source_to_read.after_access_mask = RHI_ACCESS_SHADER_READ;
    source_to_read.layout = RHI_LAYOUT_SHADER_READ_ONLY;
    source_to_read.resource = source;
    rhi_cmd_barrier_enhanced(cmd, &source_to_read, 1);

    add_barrier(cmd, values, RHI_STAGE_HOST, RHI_ACCESS_HOST_WRITE,
                RHI_STAGE_COMPUTE_SHADER, RHI_ACCESS_SHADER_READ);
    add_barrier(cmd, index_buffer, RHI_STAGE_HOST, RHI_ACCESS_HOST_WRITE,
                RHI_STAGE_COMPUTE_SHADER, RHI_ACCESS_SHADER_READ);

    rhi_bindless_dispatch_desc_t bindless{};
    bindless.struct_size = sizeof(bindless);
    bindless.index_buffer = index_buffer;
    bindless.index_offset = 0;
    bindless.root_constant_offset = RHI_BINDLESS_NO_ROOT_CONSTANT;
    rhi_cmd_set_bindless_indices(cmd, &bindless);
    rhi_cmd_bind_pipeline(cmd, bindless_pipeline);
    rhi_cmd_dispatch(cmd, kWidth, kHeight, 1);

    rhi_barrier_desc_t dest_to_transfer{};
    dest_to_transfer.struct_size = sizeof(dest_to_transfer);
    dest_to_transfer.before_stage_mask = RHI_STAGE_COMPUTE_SHADER;
    dest_to_transfer.before_access_mask = RHI_ACCESS_SHADER_WRITE;
    dest_to_transfer.after_stage_mask = RHI_STAGE_TRANSFER;
    dest_to_transfer.after_access_mask = RHI_ACCESS_TRANSFER_READ;
    dest_to_transfer.layout = RHI_LAYOUT_TRANSFER_SRC;
    dest_to_transfer.resource = dest;
    rhi_cmd_barrier_enhanced(cmd, &dest_to_transfer, 1);
    rhi_cmd_copy_texture_to_buffer(cmd, dest, readback, 0);
    add_barrier(cmd, readback, RHI_STAGE_TRANSFER, RHI_ACCESS_TRANSFER_WRITE,
                RHI_STAGE_HOST, RHI_ACCESS_HOST_READ);
    ASSERT_EQ(rhi_cmd_end(cmd), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_queue_submit(queue, cmd, timeline, 1), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_timeline_wait_timeout(timeline, 1, 2000000000ull), RHI_OK)
        << last_error_message();

    ASSERT_EQ(rhi_buffer_map(readback, 0, readback_size, &mapped), RHI_OK)
        << last_error_message();
    const auto* output_values = static_cast<const float*>(mapped);
    for (uint32_t y = 0; y < kHeight; ++y) {
        for (uint32_t x = 0; x < kWidth; ++x) {
            const uint64_t base = (static_cast<uint64_t>(y) * kWidth + x) * 4ull;
            EXPECT_NEAR(output_values[base + 0], 0.20F + 0.01F, 1.0e-5F);
            EXPECT_NEAR(output_values[base + 1], 0.40F + 0.02F, 1.0e-5F);
            EXPECT_NEAR(output_values[base + 2], 0.60F + 0.03F, 1.0e-5F);
            EXPECT_NEAR(output_values[base + 3], 1.00F + 0.04F, 1.0e-5F);
        }
    }
    rhi_buffer_unmap(readback);

    rhi_cmd_destroy(cmd);
    rhi_timeline_destroy(timeline);
    rhi_queue_destroy(queue);
    rhi_pipeline_destroy(bindless_pipeline);
    rhi_pipeline_destroy(fill_pipeline);
    rhi_resource_destroy(readback);
    rhi_resource_destroy(index_buffer);
    rhi_resource_destroy(values);
    rhi_resource_destroy(sampler);
    rhi_resource_destroy(dest);
    rhi_resource_destroy(source);
    rhi_device_destroy(device);
}

void run_uniform_buffer_compute_test(uint32_t backend) {
    rhi_device_desc_t device_desc = make_device_desc(backend);
    rhi_device_t device = rhi_device_create(&device_desc);
    ASSERT_NE(device, nullptr) << last_error_message();

    constexpr uint32_t kCount = 64;
    rhi_buffer_desc_t output_desc = make_buffer_desc(kCount * sizeof(float), RHI_USAGE_STORAGE);
    rhi_buffer_desc_t ubo_desc = make_buffer_desc(16, RHI_USAGE_UNIFORM);
    rhi_resource_t output = rhi_buffer_create(device, &output_desc);
    rhi_resource_t ubo = rhi_buffer_create(device, &ubo_desc);
    ASSERT_NE(output, nullptr) << last_error_message();
    ASSERT_NE(ubo, nullptr) << last_error_message();

    void* mapped = nullptr;
    ASSERT_EQ(rhi_buffer_map(ubo, 0, 16, &mapped), RHI_OK) << last_error_message();
    auto* params = static_cast<float*>(mapped);
    params[0] = 3.0F;
    params[1] = 7.0F;
    params[2] = 0.0F;
    params[3] = 0.0F;
    rhi_buffer_unmap(ubo);

    rhi_compute_pipeline_desc_t pipeline_desc = make_compute_desc("tests/shaders/compute_ubo.hlsl");
    pipeline_desc.push_constant_size = 0;
    pipeline_desc.push_constant_stages = 0;
    rhi_pipeline_t pipeline = rhi_compute_pipeline_create(device, &pipeline_desc);
    ASSERT_NE(pipeline, nullptr) << last_error_message();

    ComputeQueueCmd queue_cmd = create_compute_queue_cmd(device);
    rhi_queue_t queue = queue_cmd.queue;
    ASSERT_NE(queue, nullptr) << last_error_message();
    rhi_cmd_t cmd = queue_cmd.cmd;
    ASSERT_NE(cmd, nullptr) << last_error_message();
    rhi_timeline_t timeline = rhi_timeline_create(device, 0);
    ASSERT_NE(timeline, nullptr) << last_error_message();

    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK) << last_error_message();
    add_barrier(cmd, ubo, RHI_STAGE_HOST, RHI_ACCESS_HOST_WRITE, RHI_STAGE_COMPUTE_SHADER,
                RHI_ACCESS_SHADER_READ);
    rhi_cmd_bind_pipeline(cmd, pipeline);
    rhi_cmd_bind_buffer(cmd, RHI_BINDING_UBO_SLOT(0), ubo);
    rhi_cmd_bind_buffer(cmd, RHI_BINDING_UAV_SLOT(0), output);
    rhi_cmd_dispatch(cmd, 1, 1, 1);
    add_barrier(cmd, output, RHI_STAGE_COMPUTE_SHADER, RHI_ACCESS_SHADER_WRITE, RHI_STAGE_HOST,
                RHI_ACCESS_HOST_READ);
    ASSERT_EQ(rhi_cmd_end(cmd), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_queue_submit(queue, cmd, timeline, 1), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_timeline_wait_timeout(timeline, 1, 2000000000ull), RHI_OK)
        << last_error_message();

    ASSERT_EQ(rhi_buffer_map(output, 0, kCount * sizeof(float), &mapped), RHI_OK)
        << last_error_message();
    const auto* output_values = static_cast<const float*>(mapped);
    for (uint32_t i = 0; i < kCount; ++i) {
        EXPECT_NEAR(output_values[i], static_cast<float>(i) * 3.0F + 7.0F, 1.0e-5F)
            << "index " << i << " backend " << backend;
    }
    rhi_buffer_unmap(output);

    rhi_cmd_destroy(cmd);
    rhi_timeline_destroy(timeline);
    rhi_queue_destroy(queue);
    rhi_pipeline_destroy(pipeline);
    rhi_resource_destroy(ubo);
    rhi_resource_destroy(output);
    rhi_device_destroy(device);
}

TEST(ComputeTest, VulkanUniformBufferCompute) {
    run_uniform_buffer_compute_test(RHI_BACKEND_VULKAN);
}

TEST(ComputeTest, GlUniformBufferCompute) {
    run_uniform_buffer_compute_test(RHI_BACKEND_GL);
}

}  // namespace
