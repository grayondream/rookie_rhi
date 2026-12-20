#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "fuzz_engine.h"
#include "rhi_c.h"

namespace {

constexpr uint32_t kFuzzOpCount = 47;

uint64_t next_splitmix(uint64_t& state) {
    uint64_t z = (state += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

std::vector<uint8_t> make_random_bytes(uint64_t seed, size_t size) {
    std::vector<uint8_t> bytes(size);
    uint64_t state = seed;
    for (size_t i = 0; i < size; ++i) {
        bytes[i] = static_cast<uint8_t>(next_splitmix(state) >> 56);
    }
    return bytes;
}

class FuzzTest : public ::testing::Test {
protected:
    static void SetUpTestSuite() {
        session = std::make_unique<rhi_fuzz::FuzzSession>(
            RHI_DEVICE_VALIDATION | RHI_DEVICE_PERF_MARKERS);
    }

    static void TearDownTestSuite() { session.reset(); }

    static std::unique_ptr<rhi_fuzz::FuzzSession> session;
};

std::unique_ptr<rhi_fuzz::FuzzSession> FuzzTest::session;

TEST_F(FuzzTest, RandomSeedsStayStable) {
    if (!session->ok()) {
        GTEST_SKIP() << "Vulkan device unavailable: " << session->error();
    }
    for (uint64_t seed = 0; seed < 6; ++seed) {
        rhi_fuzz::FuzzConfig config;
        config.max_steps = 900;
        const rhi_fuzz::FuzzResult result = session->run_seed(seed + 0x5EED1234ull, config);
        EXPECT_FALSE(result.skipped);
        EXPECT_EQ(result.failures, 0u) << "seed " << seed << ": " << result.first_failure;
        EXPECT_EQ(result.steps, config.max_steps) << "seed " << seed;
    }
}

TEST_F(FuzzTest, ArbitraryByteStreamsDoNotCrash) {
    if (!session->ok()) {
        GTEST_SKIP() << "Vulkan device unavailable: " << session->error();
    }
    const std::array<size_t, 12> sizes = {0, 1, 2, 7, 31, 64, 257, 1024, 2048, 4096, 8192, 16384};
    for (size_t index = 0; index < sizes.size(); ++index) {
        const std::vector<uint8_t> bytes = make_random_bytes(0xC0FFEEull + index, sizes[index]);
        rhi_fuzz::FuzzConfig config;
        config.max_steps = 2048;
        const rhi_fuzz::FuzzResult result =
            session->run_bytes(bytes.empty() ? nullptr : bytes.data(), bytes.size(), config);
        EXPECT_FALSE(result.skipped);
        EXPECT_EQ(result.failures, 0u) << "size " << sizes[index] << ": " << result.first_failure;
        if (sizes[index] == 0) {
            EXPECT_EQ(result.steps, 0u);
        } else {
            EXPECT_GT(result.steps, 0u);
        }
    }
}

TEST_F(FuzzTest, EveryOpcodeWithAdversarialPatterns) {
    if (!session->ok()) {
        GTEST_SKIP() << "Vulkan device unavailable: " << session->error();
    }
    // A stream whose first byte selects every handler, followed by zero/0xFF/pattern bytes.
    for (uint32_t op = 0; op < kFuzzOpCount; ++op) {
        for (uint32_t pattern = 0; pattern < 3; ++pattern) {
            std::vector<uint8_t> bytes(48, 0);
            bytes[0] = static_cast<uint8_t>(op);
            for (size_t i = 1; i < bytes.size(); ++i) {
                if (pattern == 0) {
                    bytes[i] = 0;
                } else if (pattern == 1) {
                    bytes[i] = 0xFF;
                } else {
                    bytes[i] = static_cast<uint8_t>((i * 37u + op * 11u) & 0xFFu);
                }
            }
            rhi_fuzz::FuzzConfig config;
            config.max_steps = 48;
            const rhi_fuzz::FuzzResult result =
                session->run_bytes(bytes.data(), bytes.size(), config);
            EXPECT_FALSE(result.skipped);
            EXPECT_EQ(result.failures, 0u)
                << "op " << op << " pattern " << pattern << ": " << result.first_failure;
        }
    }
}

TEST_F(FuzzTest, MutatedCorpusStreams) {
    if (!session->ok()) {
        GTEST_SKIP() << "Vulkan device unavailable: " << session->error();
    }
    uint64_t state = 0xABCDEF0123456789ull;
    for (uint32_t iteration = 0; iteration < 64; ++iteration) {
        const size_t size = 64 + (next_splitmix(state) % 1024u);
        std::vector<uint8_t> bytes = make_random_bytes(next_splitmix(state), size);
        // Flip a handful of bytes to exercise short input mutations.
        const uint32_t flips = 1 + static_cast<uint32_t>(next_splitmix(state) % 16u);
        for (uint32_t i = 0; i < flips; ++i) {
            bytes[next_splitmix(state) % bytes.size()] =
                static_cast<uint8_t>(next_splitmix(state) >> 56);
        }
        rhi_fuzz::FuzzConfig config;
        config.max_steps = 1024;
        const rhi_fuzz::FuzzResult result = session->run_bytes(bytes.data(), bytes.size(), config);
        EXPECT_FALSE(result.skipped);
        EXPECT_EQ(result.failures, 0u) << "iteration " << iteration << ": " << result.first_failure;
    }
}

TEST_F(FuzzTest, CrossDeviceHandlesAreRejected) {
    if (!session->ok()) {
        GTEST_SKIP() << "Vulkan device unavailable: " << session->error();
    }
    rhi_fuzz::FuzzSession second(RHI_DEVICE_VALIDATION | RHI_DEVICE_PERF_MARKERS);
    if (!second.ok()) {
        GTEST_SKIP() << "second Vulkan device unavailable: " << second.error();
    }
    rhi_device_t a = session->device();
    rhi_device_t b = second.device();

    rhi_texture_desc_t tex_desc{};
    tex_desc.struct_size = sizeof(tex_desc);
    tex_desc.width = 16;
    tex_desc.height = 16;
    tex_desc.depth = 1;
    tex_desc.mip_levels = 1;
    tex_desc.array_layers = 1;
    tex_desc.sample_count = 1;
    tex_desc.format = RHI_FORMAT_RGBA8_UNORM;
    tex_desc.usage = RHI_USAGE_SAMPLED | RHI_USAGE_TRANSFER_DST;
    rhi_resource_t res_a = rhi_texture_create(a, &tex_desc);
    rhi_resource_t res_b = rhi_texture_create(b, &tex_desc);
    ASSERT_NE(res_a, nullptr);
    ASSERT_NE(res_b, nullptr);

    rhi_buffer_desc_t buf_desc{};
    buf_desc.struct_size = sizeof(buf_desc);
    buf_desc.size = 64;
    buf_desc.usage = RHI_USAGE_STORAGE | RHI_USAGE_INDIRECT;
    rhi_resource_t buf_a = rhi_buffer_create(a, &buf_desc);
    rhi_resource_t buf_b = rhi_buffer_create(b, &buf_desc);
    ASSERT_NE(buf_a, nullptr);
    ASSERT_NE(buf_b, nullptr);

    rhi_memory_desc_t mem_desc{};
    mem_desc.struct_size = sizeof(mem_desc);
    mem_desc.size = 65536;
    mem_desc.memory_type = RHI_MEMORY_DEVICE_LOCAL;
    mem_desc.flags = RHI_MEMORY_ALIASABLE;
    rhi_memory_t mem_a = rhi_memory_create(a, &mem_desc);
    rhi_memory_t mem_b = rhi_memory_create(b, &mem_desc);
    ASSERT_NE(mem_a, nullptr);
    ASSERT_NE(mem_b, nullptr);
    rhi_buffer_desc_t alias_desc{};
    alias_desc.struct_size = sizeof(alias_desc);
    alias_desc.size = 64;
    alias_desc.usage = RHI_USAGE_STORAGE;
    EXPECT_EQ(rhi_buffer_create_aliased(a, &alias_desc, mem_b, 0), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_STALE_HANDLE);
    EXPECT_EQ(rhi_texture_create_aliased(a, &tex_desc, mem_b, 0), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_STALE_HANDLE);

    rhi_queue_t qa = rhi_queue_create(a, RHI_QUEUE_GRAPHICS);
    rhi_queue_t qb = rhi_queue_create(b, RHI_QUEUE_GRAPHICS);
    rhi_cmd_t ca = rhi_cmd_create(a, RHI_QUEUE_GRAPHICS);
    rhi_cmd_t cb = rhi_cmd_create(b, RHI_QUEUE_GRAPHICS);
    rhi_timeline_t ta = rhi_timeline_create(a, 0);
    rhi_timeline_t tb = rhi_timeline_create(b, 0);
    rhi_query_pool_t pa = rhi_query_pool_create(a, 16);
    rhi_query_pool_t pb = rhi_query_pool_create(b, 16);
    ASSERT_NE(qa, nullptr);
    ASSERT_NE(qb, nullptr);
    ASSERT_NE(ca, nullptr);
    ASSERT_NE(cb, nullptr);
    ASSERT_NE(ta, nullptr);
    ASSERT_NE(tb, nullptr);
    ASSERT_NE(pa, nullptr);
    ASSERT_NE(pb, nullptr);

    ASSERT_EQ(rhi_cmd_begin(ca), RHI_OK);
    rhi_barrier_desc_t bdesc{};
    bdesc.struct_size = sizeof(bdesc);
    bdesc.before_stage_mask = RHI_STAGE_TRANSFER;
    bdesc.after_stage_mask = RHI_STAGE_ALL_COMMANDS;
    bdesc.after_access_mask = RHI_ACCESS_MEMORY_READ;
    bdesc.resource = res_b;
    rhi_cmd_barrier_enhanced(ca, &bdesc, 1);
    rhi_cmd_bind_texture(ca, 0, res_b);
    rhi_cmd_bind_buffer(ca, 0, buf_b);
    rhi_cmd_bind_sampler(ca, 0, res_b);
    rhi_bindless_dispatch_desc_t bd{};
    bd.struct_size = sizeof(bd);
    bd.index_buffer = buf_b;
    bd.index_offset = 0;
    bd.root_constant_offset = RHI_BINDLESS_NO_ROOT_CONSTANT;
    rhi_cmd_set_bindless_indices(ca, &bd);
    rhi_cmd_execute_indirect(ca, buf_b, 0, nullptr, 0, 1, RHI_INDIRECT_COMMAND_DRAW);
    rhi_cmd_write_timestamp(ca, pb, 0);
    rhi_cmd_wait_timeline(ca, tb, 0);
    rhi_cmd_signal_timeline(ca, tb, 1);
    rhi_perf_scope_t scope = rhi_cmd_perf_begin(ca, "cross", 0, pb);
    scope = rhi_cmd_perf_end(ca, scope);
    EXPECT_EQ(rhi_cmd_end(ca), RHI_ERR_STALE_HANDLE);

    // External descriptors with a fence from the other device are rejected.
    rhi_plane_layout_t plane{};
    plane.struct_size = sizeof(plane);
    plane.width = 16;
    plane.height = 16;
    plane.format = RHI_FORMAT_R8_UNORM;
    rhi_external_memory_desc_t external{};
    external.struct_size = sizeof(external);
    external.handle_type = RHI_HANDLE_VULKAN_FD;
    external.native_handle = reinterpret_cast<void*>(static_cast<intptr_t>(0x7FFFFFFF));
    external.external_fence = tb;
    external.plane = plane;
    EXPECT_EQ(rhi_video_frame_import(a, &external, 1, RHI_COLOR_SPACE_BT709,
                                     RHI_COLOR_RANGE_LIMITED),
              nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_STALE_HANDLE);
    EXPECT_EQ(rhi_texture_import(a, &external, RHI_USAGE_SAMPLED, RHI_COLOR_SPACE_SRGB), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_STALE_HANDLE);

    // Submitting a command list from device A onto a queue from device B fails.
    ASSERT_EQ(rhi_cmd_begin(cb), RHI_OK);
    ASSERT_EQ(rhi_cmd_end(cb), RHI_OK);
    EXPECT_EQ(rhi_queue_submit(qb, ca, tb, 1), RHI_ERR_STALE_HANDLE);
    EXPECT_EQ(rhi_queue_submit(qa, cb, ta, 1), RHI_ERR_STALE_HANDLE);
    EXPECT_EQ(rhi_queue_submit_batch(qb, &ca, 1, tb, 1), RHI_ERR_STALE_HANDLE);

    rhi_resource_t stale_buf = buf_b;
    rhi_queue_destroy(qb);
    rhi_queue_destroy(qa);
    rhi_timeline_destroy(tb);
    rhi_timeline_destroy(ta);
    rhi_query_pool_destroy(pb);
    rhi_query_pool_destroy(pa);
    rhi_cmd_destroy(cb);
    rhi_cmd_destroy(ca);
    rhi_resource_destroy(buf_b);
    rhi_resource_destroy(buf_a);
    rhi_resource_destroy(res_b);
    rhi_resource_destroy(res_a);
    rhi_memory_destroy(mem_b);
    rhi_memory_destroy(mem_a);
    EXPECT_EQ(rhi_resource_get_info(stale_buf, nullptr), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_query_pool_begin_frame(pb, 0, nullptr), RHI_ERR_STALE_HANDLE);
}

}  // namespace
