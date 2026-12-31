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

rhi_device_desc_t device_desc() {
    rhi_device_desc_t desc{};
    desc.struct_size = sizeof(desc);
    desc.backend = RHI_BACKEND_VULKAN;
    desc.flags = RHI_DEVICE_VALIDATION | RHI_DEVICE_PERF_MARKERS;
    desc.adapter_index = 0;
    desc.app_name = "rookie_rhi_perf_tests";
    return desc;
}

rhi_texture_desc_t texture_desc() {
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

class PerfTest : public ::testing::Test {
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

rhi_device_t PerfTest::device = nullptr;

TEST_F(PerfTest, QueryPoolRingAndSegmentStateMachine) {
    const uint32_t caps = rhi_device_get_timestamp_caps(device);
    ASSERT_NE(caps & RHI_TIMESTAMP_PER_QUEUE, 0u);

    rhi_query_pool_t pool = nullptr;
    EXPECT_EQ(rhi_query_pool_create_ex(device, 0, 3, &pool), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(pool, nullptr);
    EXPECT_EQ(rhi_query_pool_create_ex(device, 12, 0, &pool), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_query_pool_create_ex(device, 2, 3, &pool), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_query_pool_create_ex(device, 12, 3, nullptr), RHI_ERR_INVALID_ARGUMENT);

    ASSERT_EQ(rhi_query_pool_create_ex(device, 12, 3, &pool), RHI_OK)
        << last_error_message();
    ASSERT_NE(pool, nullptr);

    uint32_t base = 0xDEADBEEFu;
    EXPECT_EQ(rhi_query_pool_get_segment(pool, 0, &base, nullptr), RHI_ERR_INVALID_ARGUMENT);
    ASSERT_EQ(rhi_query_pool_get_segment(pool, 0, &base, nullptr), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(base, 0xDEADBEEFu);

    uint32_t count = 0;
    EXPECT_EQ(rhi_query_pool_get_segment(pool, 0, &base, &count), RHI_ERR_NOT_READY);

    base = 0xDEADBEEFu;
    ASSERT_EQ(rhi_query_pool_begin_frame(pool, 0, &base), RHI_OK) << last_error_message();
    EXPECT_EQ(base, 0u);
    ASSERT_EQ(rhi_query_pool_get_segment(pool, 0, &base, &count), RHI_OK);
    EXPECT_EQ(base, 0u);
    EXPECT_EQ(count, 4u);
    EXPECT_EQ(rhi_query_pool_get_segment(pool, 1, &base, &count), RHI_ERR_NOT_READY);

    // Reusing a recording (unresolved) segment fails in validation builds.
    uint32_t untouched = 0xDEADBEEFu;
    EXPECT_EQ(rhi_query_pool_begin_frame(pool, 3, &untouched), RHI_ERR_NOT_READY);
    EXPECT_EQ(untouched, 0xDEADBEEFu);

    // Resolving before submission yields available=0 and OK.
    rhi_timestamp_readback_t rb = rhi_query_pool_resolve(pool, 0, 4);
    ASSERT_EQ(rb.count, 4u);
    ASSERT_NE(rb.values, nullptr);
    ASSERT_NE(rb.available, nullptr);
    for (uint32_t i = 0; i < rb.count; ++i) {
        EXPECT_EQ(rb.values[i], 0u);
        EXPECT_EQ(rb.available[i], 0u);
    }
    rhi_timestamp_readback_release(rb);

    // Segment is now Resolved -> reusable; old resolve of newly reused unreleased segment is
    // rejected in validation mode until new data is submitted.
    ASSERT_EQ(rhi_query_pool_begin_frame(pool, 3, &base), RHI_OK) << last_error_message();
    EXPECT_EQ(base, 0u);
    rb = rhi_query_pool_resolve(pool, 0, 4);
    EXPECT_EQ(rb.count, 0u);
    EXPECT_EQ(rb.values, nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_NOT_READY);
    rhi_timestamp_readback_release(rb);
    rhi_timestamp_readback_release(rhi_timestamp_readback_t{nullptr, nullptr, 0});

    // Other segments.
    ASSERT_EQ(rhi_query_pool_begin_frame(pool, 1, &base), RHI_OK);
    EXPECT_EQ(base, 4u);
    ASSERT_EQ(rhi_query_pool_begin_frame(pool, 2, &base), RHI_OK);
    EXPECT_EQ(base, 8u);

    // Cross-segment and out-of-range resolve.
    rb = rhi_query_pool_resolve(pool, 2, 4);
    EXPECT_EQ(rb.count, 0u);
    EXPECT_EQ(rb.values, nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);
    rhi_timestamp_readback_release(rb);

    rb = rhi_query_pool_resolve(pool, 11, 2);
    EXPECT_EQ(rb.count, 0u);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);
    rhi_timestamp_readback_release(rb);

    rhi_query_pool_destroy(pool);
}

TEST_F(PerfTest, MarkerBalanceAndCounts) {
    rhi_queue_t queue = rhi_queue_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_NE(queue, nullptr) << last_error_message();
    rhi_timeline_t tl = rhi_timeline_create(device, 0);
    ASSERT_NE(tl, nullptr);
    rhi_cmd_t cmd = rhi_cmd_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_NE(cmd, nullptr);

    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_begin_marker(cmd, "outer", 0);
    rhi_cmd_marker_msg(cmd, "point", 0);
    rhi_cmd_begin_marker(cmd, "inner", 0);
    rhi_cmd_end_marker(cmd);
    rhi_cmd_end_marker(cmd);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_queue_submit(queue, cmd, tl, 1), RHI_OK);
    ASSERT_EQ(rhi_timeline_wait_timeout(tl, 1, 1000000000ull), RHI_OK);
    ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    rhi_frame_stats_t stats{};
    stats.struct_size = sizeof(stats);
    rhi_queue_get_frame_stats(queue, 0, &stats);
    EXPECT_EQ(stats.markers, 5u);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_OK);

    // Unbalanced marker scope is rejected at end in validation builds.
    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_begin_marker(cmd, "unclosed", 0);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_VALIDATION);
    ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    // End marker without begin is an error too.
    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_end_marker(cmd);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_VALIDATION);
    ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    rhi_cmd_destroy(cmd);
    rhi_timeline_destroy(tl);
    rhi_queue_destroy(queue);
}

TEST_F(PerfTest, PerfScopesNestedAndIndexes) {
    rhi_queue_t queue = rhi_queue_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_NE(queue, nullptr) << last_error_message();
    rhi_query_pool_t pool = rhi_query_pool_create(device, 64);
    ASSERT_NE(pool, nullptr) << last_error_message();
    uint32_t base = 0;
    ASSERT_EQ(rhi_query_pool_begin_frame(pool, 0, &base), RHI_OK) << last_error_message();

    rhi_timeline_t tl = rhi_timeline_create(device, 0);
    ASSERT_NE(tl, nullptr);
    rhi_cmd_t cmd = rhi_cmd_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_NE(cmd, nullptr);
    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);

    rhi_perf_scope_t outer = rhi_cmd_perf_begin(cmd, "outer", 0xFF112233u, pool);
    EXPECT_EQ(outer.struct_size, sizeof(outer));
    EXPECT_STREQ(outer.name, "outer");
    EXPECT_EQ(outer.pool, pool);
    EXPECT_EQ(outer.begin_index, base);
    EXPECT_EQ(outer.end_index, 0xFFFFFFFFu);
    rhi_perf_scope_t inner = rhi_cmd_perf_begin(cmd, "inner", 0, pool);
    EXPECT_EQ(inner.begin_index, base + 1u);
    inner = rhi_cmd_perf_end(cmd, inner);
    EXPECT_EQ(inner.end_index, base + 2u);
    outer = rhi_cmd_perf_end(cmd, outer);
    EXPECT_EQ(outer.end_index, base + 3u);

    // pool == NULL scopes only mark and do not allocate timestamp indices.
    rhi_perf_scope_t mark_only = rhi_cmd_perf_begin(cmd, "mark", 0, nullptr);
    EXPECT_EQ(mark_only.begin_index, 0xFFFFFFFFu);
    EXPECT_EQ(mark_only.pool, nullptr);
    mark_only = rhi_cmd_perf_end(cmd, mark_only);
    EXPECT_EQ(mark_only.end_index, 0xFFFFFFFFu);

    EXPECT_EQ(rhi_cmd_end(cmd), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_queue_submit(queue, cmd, tl, 2), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_timeline_wait_timeout(tl, 2, 1000000000ull), RHI_OK);
    ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    rhi_timestamp_readback_t rb = rhi_query_pool_resolve(pool, base, 4);
    ASSERT_EQ(rb.count, 4u) << last_error_message();
    EXPECT_NE(rb.values, nullptr);
    EXPECT_NE(rb.available, nullptr);
    rhi_timestamp_readback_release(rb);

    // Wrong LIFO order fails validation.
    ASSERT_EQ(rhi_query_pool_begin_frame(pool, 1, &base), RHI_OK);
    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_perf_scope_t a = rhi_cmd_perf_begin(cmd, "a", 0, pool);
    rhi_perf_scope_t b = rhi_cmd_perf_begin(cmd, "b", 0, pool);
    (void)rhi_cmd_perf_end(cmd, a);  // wrong: b is on top
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_VALIDATION);
    (void)b;
    ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    rhi_cmd_destroy(cmd);
    rhi_timeline_destroy(tl);
    rhi_query_pool_destroy(pool);
    rhi_queue_destroy(queue);
}

TEST_F(PerfTest, WriteTimestampBoundsAndResolveAvailability) {
    const uint32_t caps = rhi_device_get_timestamp_caps(device);
    ASSERT_NE(caps & RHI_TIMESTAMP_PER_QUEUE, 0u);
    rhi_queue_t queue = rhi_queue_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_NE(queue, nullptr) << last_error_message();

    rhi_query_pool_t pool = rhi_query_pool_create(device, 12);
    ASSERT_NE(pool, nullptr) << last_error_message();
    uint32_t base = 0;
    ASSERT_EQ(rhi_query_pool_begin_frame(pool, 0, &base), RHI_OK);
    rhi_timeline_t tl = rhi_timeline_create(device, 0);
    rhi_cmd_t cmd = rhi_cmd_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_NE(cmd, nullptr);

    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_write_timestamp(cmd, pool, base + 1);
    rhi_cmd_write_timestamp(cmd, pool, base);  // explicit lower index is legal
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_queue_submit(queue, cmd, tl, 3), RHI_OK);
    ASSERT_EQ(rhi_timeline_wait_timeout(tl, 3, 1000000000ull), RHI_OK);
    ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    rhi_timestamp_readback_t rb = rhi_query_pool_resolve(pool, base, 2);
    ASSERT_EQ(rb.count, 2u) << last_error_message();
    ASSERT_NE(rb.values, nullptr);
    ASSERT_NE(rb.available, nullptr);
    EXPECT_EQ(rb.available[0], 1u);
    EXPECT_EQ(rb.available[1], 1u);
    rhi_timestamp_readback_release(rb);

    // Index outside active segment is rejected.
    ASSERT_EQ(rhi_query_pool_begin_frame(pool, 1, &base), RHI_OK);
    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_write_timestamp(cmd, pool, base + 100);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_ERR_INVALID_ARGUMENT);
    ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    rhi_cmd_destroy(cmd);
    rhi_timeline_destroy(tl);
    rhi_query_pool_destroy(pool);
    rhi_queue_destroy(queue);
}

TEST_F(PerfTest, FrameStatsCountersAndRingWrap) {
    rhi_queue_t queue = rhi_queue_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_NE(queue, nullptr) << last_error_message();
    rhi_timeline_t tl = rhi_timeline_create(device, 0);
    ASSERT_NE(tl, nullptr);
    rhi_cmd_t cmd = rhi_cmd_create(device, RHI_QUEUE_GRAPHICS);
    ASSERT_NE(cmd, nullptr);

    rhi_texture_desc_t tex_desc = texture_desc();
    rhi_resource_t texture = rhi_texture_create(device, &tex_desc);
    ASSERT_NE(texture, nullptr);

    // First frame with counters.
    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_begin_marker(cmd, "frame0", 0);
    rhi_barrier_desc_t barrier{};
    barrier.struct_size = sizeof(barrier);
    barrier.before_stage_mask = RHI_STAGE_TRANSFER;
    barrier.before_access_mask = RHI_ACCESS_TRANSFER_WRITE;
    barrier.after_stage_mask = RHI_STAGE_FRAGMENT_SHADER;
    barrier.after_access_mask = RHI_ACCESS_SHADER_READ;
    barrier.layout = RHI_LAYOUT_SHADER_READ_ONLY;
    barrier.resource = texture;
    rhi_cmd_barrier_enhanced(cmd, &barrier, 1);
    rhi_cmd_bind_texture(cmd, 0, texture);
    rhi_cmd_end_marker(cmd);
    EXPECT_EQ(rhi_cmd_end(cmd), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_queue_submit(queue, cmd, tl, 10), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_queue_get_last_submitted_frame_index(queue), 0u);
    ASSERT_EQ(rhi_timeline_wait_timeout(tl, 10, 1000000000ull), RHI_OK);
    ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    rhi_frame_stats_t stats{};
    stats.struct_size = sizeof(stats);
    rhi_queue_get_frame_stats(queue, 0, &stats);
    ASSERT_EQ(rhi_get_last_error(nullptr, 0), RHI_OK) << last_error_message();
    EXPECT_EQ(stats.frame_index, 0u);
    EXPECT_EQ(stats.barriers, 1u);
    EXPECT_EQ(stats.bindless_binds, 1u);
    EXPECT_EQ(stats.markers, 2u);
    EXPECT_EQ(stats.reserved[0], 0u);
    EXPECT_EQ(stats.reserved[1], 0u);

    rhi_frame_stats_t untouched = stats;
    untouched.frame_index = 0xDEADBEEFu;
    rhi_queue_get_frame_stats(queue, 99, &untouched);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_NOT_READY);
    EXPECT_EQ(untouched.frame_index, 0xDEADBEEFu);
    rhi_queue_get_frame_stats(queue, 0, nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    // Submit enough frames to wrap the 8-entry stats ring.
    for (uint32_t i = 1; i <= 9; ++i) {
        ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
        ASSERT_EQ(rhi_cmd_end(cmd), RHI_OK);
        const uint64_t value = 10ull + i;
        ASSERT_EQ(rhi_queue_submit(queue, cmd, tl, value), RHI_OK);
        ASSERT_EQ(rhi_timeline_wait_timeout(tl, value, 1000000000ull), RHI_OK);
        ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);
    }
    EXPECT_EQ(rhi_queue_get_last_submitted_frame_index(queue), 9u);

    rhi_frame_stats_t old{};
    old.struct_size = sizeof(old);
    old.frame_index = 0xDEADBEEFu;
    rhi_queue_get_frame_stats(queue, 0, &old);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_NOT_READY);
    EXPECT_EQ(old.frame_index, 0xDEADBEEFu);

    rhi_frame_stats_t latest{};
    latest.struct_size = sizeof(latest);
    rhi_queue_get_frame_stats(queue, 9, &latest);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_OK);
    EXPECT_EQ(latest.frame_index, 9u);

    rhi_cmd_destroy(cmd);
    rhi_timeline_destroy(tl);
    rhi_resource_destroy(texture);
    rhi_queue_destroy(queue);
}

TEST_F(PerfTest, QueryPoolIsBoundToOneQueueAndPartialResolveKeepsSegmentBusy) {
    rhi_queue_t queue_a = rhi_queue_create(device, RHI_QUEUE_GRAPHICS);
    rhi_queue_t queue_b = rhi_queue_create(device, RHI_QUEUE_GRAPHICS);
    rhi_timeline_t tl = rhi_timeline_create(device, 0);
    rhi_cmd_t cmd = rhi_cmd_create(device, RHI_QUEUE_GRAPHICS);
    rhi_query_pool_t pool = nullptr;
    ASSERT_NE(queue_a, nullptr) << last_error_message();
    ASSERT_NE(queue_b, nullptr) << last_error_message();
    ASSERT_NE(tl, nullptr) << last_error_message();
    ASSERT_NE(cmd, nullptr) << last_error_message();
    ASSERT_EQ(rhi_query_pool_create_ex(device, 8, 2, &pool), RHI_OK) << last_error_message();

    uint32_t base = 0;
    ASSERT_EQ(rhi_query_pool_begin_frame(pool, 0, &base), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_write_timestamp(cmd, pool, base);
    ASSERT_EQ(rhi_cmd_end(cmd), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_queue_submit(queue_a, cmd, tl, 1), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_timeline_wait_timeout(tl, 1, 1000000000ull), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);

    // The same pool cannot be submitted on a second queue.
    ASSERT_EQ(rhi_query_pool_begin_frame(pool, 1, &base), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_write_timestamp(cmd, pool, base);
    ASSERT_EQ(rhi_cmd_end(cmd), RHI_OK) << last_error_message();
    EXPECT_EQ(rhi_queue_submit(queue_b, cmd, nullptr, 0), RHI_ERR_VALIDATION);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_VALIDATION);
    ASSERT_EQ(rhi_cmd_reset(cmd), RHI_OK);
    rhi_query_pool_destroy(pool);

    // A partial resolve of a segment with unsubmitted timestamps must not release it.
    ASSERT_EQ(rhi_query_pool_create_ex(device, 8, 2, &pool), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_query_pool_begin_frame(pool, 0, &base), RHI_OK) << last_error_message();
    ASSERT_EQ(rhi_cmd_begin(cmd), RHI_OK);
    rhi_cmd_write_timestamp(cmd, pool, base);
    rhi_cmd_write_timestamp(cmd, pool, base + 1);
    rhi_cmd_write_timestamp(cmd, pool, base + 2);
    ASSERT_EQ(rhi_cmd_end(cmd), RHI_OK) << last_error_message();
    rhi_timestamp_readback_t rb = rhi_query_pool_resolve(pool, base, 1);
    ASSERT_EQ(rb.count, 1u) << last_error_message();
    rhi_timestamp_readback_release(rb);
    uint32_t untouched = 0xDEADBEEFu;
    EXPECT_EQ(rhi_query_pool_begin_frame(pool, 2, &untouched), RHI_ERR_NOT_READY);
    EXPECT_EQ(untouched, 0xDEADBEEFu);
    rhi_query_pool_resolve(pool, base + 1, 2);
    rhi_query_pool_resolve(pool, base + 2, 1);

    rhi_cmd_destroy(cmd);
    rhi_query_pool_destroy(pool);
    rhi_timeline_destroy(tl);
    rhi_queue_destroy(queue_b);
    rhi_queue_destroy(queue_a);
}

}  // namespace
