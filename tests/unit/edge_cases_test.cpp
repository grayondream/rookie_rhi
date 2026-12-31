#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <limits>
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
    desc.flags = RHI_DEVICE_VALIDATION | RHI_DEVICE_PERF_MARKERS;
    desc.adapter_index = 0;
    desc.app_name = "rookie_rhi_edge_tests";
    return desc;
}

rhi_texture_desc_t make_texture_desc() {
    rhi_texture_desc_t desc{};
    desc.struct_size = sizeof(desc);
    desc.width = 16;
    desc.height = 16;
    desc.depth = 1;
    desc.mip_levels = 1;
    desc.array_layers = 1;
    desc.sample_count = 1;
    desc.format = RHI_FORMAT_RGBA8_UNORM;
    desc.usage = RHI_USAGE_SAMPLED | RHI_USAGE_TRANSFER_DST;
    return desc;
}

rhi_buffer_desc_t make_buffer_desc(uint64_t size = 64,
                                   uint32_t usage = RHI_USAGE_STORAGE | RHI_USAGE_INDIRECT) {
    rhi_buffer_desc_t desc{};
    desc.struct_size = sizeof(desc);
    desc.size = size;
    desc.usage = usage;
    return desc;
}

class EdgeCaseTest : public ::testing::Test {
protected:
    static void SetUpTestSuite() {
        rhi_device_desc_t desc = make_device_desc();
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

rhi_device_t EdgeCaseTest::device = nullptr;

TEST_F(EdgeCaseTest, WrongTypeHandlesAreRejectedWithoutMutatingObjects) {
    rhi_texture_desc_t tex_desc = make_texture_desc();
    rhi_resource_t texture = rhi_texture_create(device, &tex_desc);
    rhi_queue_t queue = rhi_queue_create(device, RHI_QUEUE_GRAPHICS);
    rhi_timeline_t timeline = rhi_timeline_create(device, 3);
    rhi_query_pool_t pool = rhi_query_pool_create(device, 16);
    rhi_cmd_t cmd = rhi_cmd_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_NE(texture, nullptr);
    ASSERT_NE(queue, nullptr);
    ASSERT_NE(timeline, nullptr);
    ASSERT_NE(pool, nullptr);
    ASSERT_NE(cmd, nullptr);

    // Resource token passed where another handle type is expected.
    rhi_queue_t fake_queue = reinterpret_cast<rhi_queue_t>(texture);
    EXPECT_EQ(rhi_queue_get_id(fake_queue), 0u);
    rhi_queue_destroy(fake_queue);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_STALE_HANDLE);

    rhi_cmd_t fake_cmd = reinterpret_cast<rhi_cmd_t>(texture);
    EXPECT_EQ(rhi_cmd_begin(fake_cmd), RHI_ERR_STALE_HANDLE);
    EXPECT_EQ(rhi_cmd_end(fake_cmd), RHI_ERR_STALE_HANDLE);
    EXPECT_EQ(rhi_cmd_reset(fake_cmd), RHI_ERR_STALE_HANDLE);

    rhi_timeline_t fake_timeline = reinterpret_cast<rhi_timeline_t>(texture);
    EXPECT_EQ(rhi_timeline_get_value(fake_timeline), 0u);
    EXPECT_EQ(rhi_timeline_wait_timeout(fake_timeline, 0, 0), RHI_ERR_STALE_HANDLE);
    rhi_timeline_signal(fake_timeline, 9);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_STALE_HANDLE);

    rhi_query_pool_t fake_pool = reinterpret_cast<rhi_query_pool_t>(texture);
    uint32_t base = 0xDEADBEEFu;
    EXPECT_EQ(rhi_query_pool_begin_frame(fake_pool, 0, &base), RHI_ERR_STALE_HANDLE);
    EXPECT_EQ(base, 0xDEADBEEFu);
    rhi_timestamp_readback_t rb = rhi_query_pool_resolve(fake_pool, 0, 1);
    EXPECT_EQ(rb.count, 0u);
    EXPECT_EQ(rb.values, nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_STALE_HANDLE);

    rhi_memory_t fake_memory = reinterpret_cast<rhi_memory_t>(texture);
    rhi_memory_make_aliasable(fake_memory, 0, 1);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_STALE_HANDLE);
    rhi_memory_destroy(fake_memory);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_STALE_HANDLE);

    rhi_video_frame_t fake_frame = reinterpret_cast<rhi_video_frame_t>(texture);
    rhi_video_frame_info_t fake_frame_info{};
    fake_frame_info.struct_size = sizeof(fake_frame_info);
    EXPECT_EQ(rhi_video_frame_get_info(fake_frame, &fake_frame_info), RHI_ERR_STALE_HANDLE);
    EXPECT_EQ(rhi_video_frame_get_plane(fake_frame, 0), nullptr);
    rhi_video_frame_destroy(fake_frame);

    // The original objects must remain valid after all rejected wrong-type calls.
    rhi_resource_info_t info{};
    info.struct_size = sizeof(info);
    EXPECT_EQ(rhi_resource_get_info(texture, &info), RHI_OK);
    EXPECT_EQ(info.kind, RHI_RESOURCE_TEXTURE);
    EXPECT_GE(rhi_queue_get_id(queue), 1u);
    EXPECT_EQ(rhi_timeline_get_value(timeline), 3u);

    // Queue token passed as a resource.
    rhi_resource_t fake_resource = reinterpret_cast<rhi_resource_t>(queue);
    EXPECT_EQ(rhi_resource_get_info(fake_resource, &info), RHI_ERR_STALE_HANDLE);
    void* ptr = nullptr;
    EXPECT_EQ(rhi_buffer_map(fake_resource, 0, 1, &ptr), RHI_ERR_STALE_HANDLE);
    EXPECT_EQ(rhi_resource_get_bindless_handle(fake_resource), RHI_BINDLESS_HANDLE_INVALID);
    rhi_resource_destroy(fake_resource);
    EXPECT_GE(rhi_queue_get_id(queue), 1u);

    // Command token passed as a query pool / timeline / resource.
    rhi_query_pool_begin_frame(reinterpret_cast<rhi_query_pool_t>(cmd), 0, &base);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_STALE_HANDLE);
    rhi_timeline_wait_timeout(reinterpret_cast<rhi_timeline_t>(cmd), 0, 0);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_STALE_HANDLE);
    rhi_resource_destroy(reinterpret_cast<rhi_resource_t>(pool));
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_STALE_HANDLE);

    rhi_cmd_destroy(cmd);
    rhi_query_pool_destroy(pool);
    rhi_timeline_destroy(timeline);
    rhi_queue_destroy(queue);
    rhi_resource_destroy(texture);
}

TEST_F(EdgeCaseTest, StaleTimelineReferenceRejectsSubmit) {
    rhi_queue_t queue = rhi_queue_create(device, RHI_QUEUE_GRAPHICS);
    rhi_timeline_t timeline = rhi_timeline_create(device, 0);
    rhi_cmd_t cmd = rhi_cmd_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_NE(queue, nullptr);
    ASSERT_NE(timeline, nullptr);
    ASSERT_NE(cmd, nullptr);

    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_wait_timeline(cmd, timeline, 7);
    rhi_cmd_signal_timeline(cmd, timeline, 9);
    ASSERT_EQ(rhi_cmd_end(cmd), RHI_OK);
    rhi_timeline_destroy(timeline);

    EXPECT_EQ(rhi_queue_submit(queue, cmd, nullptr, 0), RHI_ERR_STALE_HANDLE);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_STALE_HANDLE);
    EXPECT_EQ(rhi_queue_get_last_submitted_frame_index(queue), 0xFFFFFFFFu);
    EXPECT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    rhi_cmd_destroy(cmd);
    rhi_queue_destroy(queue);
}

TEST_F(EdgeCaseTest, HugeQueryPoolCapacityFailsWithoutTouchingOut) {
    rhi_query_pool_t pool = reinterpret_cast<rhi_query_pool_t>(static_cast<uintptr_t>(0x1234));
    const rhi_status_t status =
        rhi_query_pool_create_ex(device, std::numeric_limits<uint32_t>::max(), 1, &pool);
    EXPECT_EQ(status, RHI_ERR_OUT_OF_MEMORY);
    EXPECT_EQ(pool, reinterpret_cast<rhi_query_pool_t>(static_cast<uintptr_t>(0x1234)));
    // out was untouched; do not pass the sentinel back into the API, which would be a bogus
    // pointer rather than a valid API handle.
    rhi_timestamp_readback_t rb = rhi_query_pool_resolve(nullptr, 0, 1);
    EXPECT_EQ(rb.count, 0u);
    rhi_timestamp_readback_release(rb);
}

TEST_F(EdgeCaseTest, NullHandleSweepIsSafe) {
    // Device.
    rhi_device_destroy(nullptr);
    rhi_subgroup_size_t subgroup{};
    subgroup.struct_size = sizeof(subgroup);
    EXPECT_EQ(rhi_device_get_subgroup_size(nullptr, 0, &subgroup), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_device_get_texture_memory_requirements(nullptr, nullptr, nullptr),
              RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_device_get_buffer_memory_requirements(nullptr, nullptr, nullptr),
              RHI_ERR_INVALID_ARGUMENT);

    // Queue / command.
    rhi_queue_destroy(nullptr);
    EXPECT_EQ(rhi_queue_get_id(nullptr), 0u);
    EXPECT_EQ(rhi_queue_get_last_submitted_frame_index(nullptr), 0xFFFFFFFFu);
    EXPECT_EQ(rhi_queue_submit(nullptr, nullptr, nullptr, 0), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_queue_submit_batch(nullptr, nullptr, 0, nullptr, 0), RHI_ERR_INVALID_ARGUMENT);
    rhi_frame_stats_t stats{};
    stats.struct_size = sizeof(stats);
    rhi_queue_get_frame_stats(nullptr, 0, &stats);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);
    rhi_cmd_destroy(nullptr);
    EXPECT_EQ(rhi_cmd_begin(nullptr), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_cmd_end(nullptr), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_cmd_reset(nullptr), RHI_ERR_INVALID_ARGUMENT);
    rhi_cmd_wait_timeline(nullptr, nullptr, 0);
    rhi_cmd_signal_timeline(nullptr, nullptr, 0);
    rhi_cmd_barrier_enhanced(nullptr, nullptr, 0);
    rhi_cmd_set_bindless_indices(nullptr, nullptr);
    rhi_cmd_bind_texture(nullptr, 0, nullptr);
    rhi_cmd_bind_sampler(nullptr, 0, nullptr);
    rhi_cmd_bind_buffer(nullptr, 0, nullptr);
    rhi_cmd_execute_indirect(nullptr, nullptr, 0, nullptr, 0, 0, 0);
    rhi_cmd_write_timestamp(nullptr, nullptr, 0);
    rhi_cmd_begin_marker(nullptr, "x", 0);
    rhi_cmd_end_marker(nullptr);
    rhi_cmd_marker_msg(nullptr, "x", 0);
    rhi_perf_scope_t scope = rhi_cmd_perf_begin(nullptr, "x", 0, nullptr);
    EXPECT_EQ(scope.begin_index, 0xFFFFFFFFu);
    scope = rhi_cmd_perf_end(nullptr, scope);
    EXPECT_EQ(scope.end_index, 0xFFFFFFFFu);

    // Resource / memory / frame.
    rhi_resource_destroy(nullptr);
    rhi_buffer_unmap(nullptr);
    rhi_resource_info_t info{};
    info.struct_size = sizeof(info);
    EXPECT_EQ(rhi_resource_get_info(nullptr, &info), RHI_ERR_INVALID_ARGUMENT);
    void* ptr = nullptr;
    EXPECT_EQ(rhi_buffer_map(nullptr, 0, 1, &ptr), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_resource_get_bindless_handle(nullptr), RHI_BINDLESS_HANDLE_INVALID);
    EXPECT_EQ(rhi_resource_get_bindless_handle_ex(nullptr, 1), RHI_BINDLESS_HANDLE_INVALID);
    rhi_external_memory_desc_t external{};
    external.struct_size = sizeof(external);
    EXPECT_EQ(rhi_texture_export(nullptr, RHI_HANDLE_VULKAN_FD, &external),
              RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_texture_import(nullptr, nullptr, 0, 0), nullptr);
    rhi_memory_destroy(nullptr);
    rhi_memory_make_aliasable(nullptr, 0, 0);
    EXPECT_EQ(rhi_memory_create(nullptr, nullptr), nullptr);
    EXPECT_EQ(rhi_resource_get_info(nullptr, &info), RHI_ERR_INVALID_ARGUMENT);
    rhi_video_frame_destroy(nullptr);
    rhi_video_frame_info_t frame_info{};
    frame_info.struct_size = sizeof(frame_info);
    EXPECT_EQ(rhi_video_frame_get_info(nullptr, &frame_info), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_video_frame_get_plane(nullptr, 0), nullptr);

    // Timeline / query pool.
    rhi_timeline_destroy(nullptr);
    rhi_timeline_signal(nullptr, 0);
    rhi_timeline_wait(nullptr, 0);
    EXPECT_EQ(rhi_timeline_wait_timeout(nullptr, 0, 0), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_timeline_get_value(nullptr), 0u);
    EXPECT_EQ(rhi_external_timeline_import(nullptr, nullptr), nullptr);
    rhi_external_timeline_desc_t tdesc{};
    tdesc.struct_size = sizeof(tdesc);
    EXPECT_EQ(rhi_timeline_export(nullptr, RHI_TIMELINE_HANDLE_VULKAN_SEMAPHORE_FD, &tdesc),
              RHI_ERR_INVALID_ARGUMENT);
    rhi_query_pool_destroy(nullptr);
    uint32_t base = 0;
    EXPECT_EQ(rhi_query_pool_begin_frame(nullptr, 0, &base), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_query_pool_get_segment(nullptr, 0, &base, &base), RHI_ERR_INVALID_ARGUMENT);
    rhi_timestamp_readback_t rb = rhi_query_pool_resolve(nullptr, 0, 1);
    EXPECT_EQ(rb.count, 0u);
    rhi_timestamp_readback_release(rb);
    rhi_timestamp_readback_release(rhi_timestamp_readback_t{nullptr, nullptr, 0});
}

TEST_F(EdgeCaseTest, DescriptorBoundaryAndOverflowValidation) {
    rhi_texture_desc_t tex = make_texture_desc();
    tex.width = 32769;
    EXPECT_EQ(rhi_texture_create(device, &tex), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_UNSUPPORTED);

    tex = make_texture_desc();
    tex.mip_levels = 0;
    EXPECT_EQ(rhi_texture_create(device, &tex), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    rhi_memory_requirements_t req{};
    EXPECT_EQ(rhi_device_get_texture_memory_requirements(device, &tex, &req),
              RHI_ERR_INVALID_ARGUMENT);
    req.struct_size = sizeof(req);
    EXPECT_EQ(rhi_device_get_texture_memory_requirements(device, nullptr, &req),
              RHI_ERR_INVALID_ARGUMENT);

    rhi_buffer_desc_t buf_desc = make_buffer_desc(64, RHI_USAGE_INDIRECT | RHI_USAGE_STORAGE);
    rhi_resource_t buffer = rhi_buffer_create(device, &buf_desc);
    ASSERT_NE(buffer, nullptr) << last_error_message();
    void* ptr = nullptr;
    EXPECT_EQ(rhi_buffer_map(buffer, std::numeric_limits<uint64_t>::max(), 1, &ptr),
              RHI_ERR_UNSUPPORTED);  // buffer is not HOST_MAPPED
    EXPECT_EQ(rhi_buffer_map(buffer, 0, 1, &ptr), RHI_ERR_UNSUPPORTED);

    rhi_queue_t queue = rhi_queue_create(device, RHI_QUEUE_GRAPHICS);
    rhi_cmd_t cmd = rhi_cmd_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_NE(queue, nullptr);
    ASSERT_NE(cmd, nullptr);
    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_execute_indirect(cmd, buffer, std::numeric_limits<uint64_t>::max(), nullptr, 0, 1,
                             RHI_INDIRECT_COMMAND_DRAW);
    rhi_bindless_dispatch_desc_t bindless{};
    bindless.struct_size = sizeof(bindless);
    bindless.index_buffer = buffer;
    bindless.index_offset = std::numeric_limits<uint64_t>::max() - 1;
    bindless.root_constant_offset = RHI_BINDLESS_NO_ROOT_CONSTANT;
    rhi_cmd_set_bindless_indices(cmd, &bindless);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_TRUE(last_error_message().find("indirect") != std::string::npos ||
                last_error_message().find("offset") != std::string::npos ||
                last_error_message().find("bounds") != std::string::npos)
        << last_error_message();
    ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    // A buffer without HOST_MAPPED must reject map even with an otherwise valid range.
    buf_desc = make_buffer_desc(64, RHI_USAGE_TRANSFER_SRC);
    rhi_resource_t plain = rhi_buffer_create(device, &buf_desc);
    ASSERT_NE(plain, nullptr);
    EXPECT_EQ(rhi_buffer_map(plain, 0, 1, &ptr), RHI_ERR_UNSUPPORTED);
    rhi_resource_destroy(plain);

    rhi_cmd_destroy(cmd);
    rhi_queue_destroy(queue);
    rhi_resource_destroy(buffer);
}

TEST_F(EdgeCaseTest, AcceptsTrailingStructBytesForForwardCompatibility) {
    struct ExtendedTextureDesc {
        rhi_texture_desc_t desc;
        uint32_t extra_fields[4];
    };
    ExtendedTextureDesc extended{};
    extended.desc = make_texture_desc();
    extended.desc.struct_size = sizeof(extended);
    rhi_resource_t texture = rhi_texture_create(device, &extended.desc);
    ASSERT_NE(texture, nullptr) << last_error_message();

    struct ExtendedResourceInfo {
        rhi_resource_info_t info;
        uint32_t extra;
    };
    ExtendedResourceInfo info{};
    info.info.struct_size = sizeof(info);
    info.extra = 0xA5A5A5A5u;
    ASSERT_EQ(rhi_resource_get_info(texture, &info.info), RHI_OK) << last_error_message();
    EXPECT_EQ(info.info.kind, RHI_RESOURCE_TEXTURE);
    EXPECT_EQ(info.info.width, 16u);
    EXPECT_EQ(info.extra, 0xA5A5A5A5u);
    rhi_resource_destroy(texture);

    // A struct smaller than the library's known prefix is still rejected.
    rhi_buffer_desc_t small = make_buffer_desc();
    small.struct_size = sizeof(small) - 1;
    EXPECT_EQ(rhi_buffer_create(device, &small), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);
}

}  // namespace
