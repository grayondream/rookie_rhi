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
    desc.flags = RHI_DEVICE_VALIDATION;
    desc.adapter_index = 0;
    desc.app_name = "rookie_rhi_resource_tests";
    return desc;
}

rhi_texture_desc_t texture_desc(uint32_t width = 64, uint32_t height = 64) {
    rhi_texture_desc_t desc{};
    desc.struct_size = sizeof(desc);
    desc.width = width;
    desc.height = height;
    desc.depth = 1;
    desc.mip_levels = 1;
    desc.array_layers = 1;
    desc.sample_count = 1;
    desc.format = RHI_FORMAT_RGBA8_UNORM;
    desc.usage = RHI_USAGE_SAMPLED | RHI_USAGE_TRANSFER_DST;
    desc.flags = 0;
    desc.plane_group = 0;
    return desc;
}

rhi_buffer_desc_t buffer_desc(uint64_t size = 256, uint32_t usage = RHI_USAGE_STORAGE) {
    rhi_buffer_desc_t desc{};
    desc.struct_size = sizeof(desc);
    desc.size = size;
    desc.usage = usage;
    desc.memory_type = 0;
    return desc;
}

class ResourceTest : public ::testing::Test {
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

rhi_device_t ResourceTest::device = nullptr;

TEST_F(ResourceTest, CreatesTextureBufferAndSampler) {
    rhi_texture_desc_t tex = texture_desc();
    rhi_resource_t texture = rhi_texture_create(device, &tex);
    ASSERT_NE(texture, nullptr) << last_error_message();
    rhi_resource_info_t info{};
    info.struct_size = sizeof(info);
    EXPECT_EQ(rhi_resource_get_info(texture, &info), RHI_OK);
    EXPECT_EQ(info.kind, RHI_RESOURCE_TEXTURE);
    EXPECT_EQ(info.width, 64u);
    EXPECT_EQ(info.height, 64u);
    EXPECT_EQ(info.depth, 1u);
    EXPECT_EQ(info.format, RHI_FORMAT_RGBA8_UNORM);
    EXPECT_GT(info.size_bytes, 0u);

    rhi_buffer_desc_t buf = buffer_desc(256, RHI_USAGE_STORAGE | RHI_USAGE_HOST_MAPPED);
    rhi_resource_t buffer = rhi_buffer_create(device, &buf);
    ASSERT_NE(buffer, nullptr) << last_error_message();
    rhi_resource_info_t binfo{};
    binfo.struct_size = sizeof(binfo);
    EXPECT_EQ(rhi_resource_get_info(buffer, &binfo), RHI_OK);
    EXPECT_EQ(binfo.kind, RHI_RESOURCE_BUFFER);
    EXPECT_EQ(binfo.size_bytes, 256u);

    void* mapped = nullptr;
    ASSERT_EQ(rhi_buffer_map(buffer, 16, 64, &mapped), RHI_OK) << last_error_message();
    ASSERT_NE(mapped, nullptr);
    std::memset(mapped, 0x5A, 64);
    EXPECT_EQ(static_cast<unsigned char*>(mapped)[0], 0x5A);
    rhi_buffer_unmap(buffer);
    EXPECT_EQ(rhi_buffer_map(buffer, 0, 0, &mapped), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_buffer_map(buffer, 250, 16, &mapped), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_buffer_map(buffer, 0, 1, nullptr), RHI_ERR_INVALID_ARGUMENT);

    rhi_sampler_desc_t sampler_desc{};
    sampler_desc.struct_size = sizeof(sampler_desc);
    sampler_desc.min_filter = RHI_FILTER_LINEAR;
    sampler_desc.mag_filter = RHI_FILTER_LINEAR;
    sampler_desc.mip_filter = RHI_FILTER_LINEAR_MIPMAP_LINEAR;
    sampler_desc.address_u = RHI_ADDRESS_REPEAT;
    sampler_desc.address_v = RHI_ADDRESS_REPEAT;
    sampler_desc.address_w = RHI_ADDRESS_REPEAT;
    sampler_desc.anisotropy = 1;
    sampler_desc.min_lod = 0.0f;
    sampler_desc.max_lod = 1.0f;
    rhi_resource_t sampler = rhi_sampler_create(device, &sampler_desc);
    ASSERT_NE(sampler, nullptr) << last_error_message();
    rhi_resource_destroy(sampler);
    rhi_resource_destroy(buffer);
    rhi_resource_destroy(texture);
}

TEST_F(ResourceTest, RejectsInvalidTextureDescriptors) {
    rhi_texture_desc_t desc = texture_desc();
    desc.struct_size = 4;
    EXPECT_EQ(rhi_texture_create(device, &desc), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    desc = texture_desc();
    desc.width = 0;
    EXPECT_EQ(rhi_texture_create(device, &desc), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    desc = texture_desc();
    desc.format = RHI_FORMAT_NV12;
    EXPECT_EQ(rhi_texture_create(device, &desc), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    desc = texture_desc();
    desc.usage = RHI_USAGE_NONE;
    EXPECT_EQ(rhi_texture_create(device, &desc), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    desc = texture_desc();
    desc.usage = RHI_USAGE_COLOR_ATTACHMENT | RHI_USAGE_DEPTH_STENCIL;
    EXPECT_EQ(rhi_texture_create(device, &desc), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    desc = texture_desc();
    desc.depth = 0;
    EXPECT_EQ(rhi_texture_create(device, &desc), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);
}

TEST_F(ResourceTest, RejectsInvalidBufferAndSamplerDescriptors) {
    rhi_buffer_desc_t buf = buffer_desc();
    buf.struct_size = 0;
    EXPECT_EQ(rhi_buffer_create(device, &buf), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    buf = buffer_desc(0);
    EXPECT_EQ(rhi_buffer_create(device, &buf), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    buf = buffer_desc(64, RHI_USAGE_NONE);
    EXPECT_EQ(rhi_buffer_create(device, &buf), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    // Mapping a buffer without HOST_MAPPED is unsupported.
    buf = buffer_desc(64, RHI_USAGE_TRANSFER_SRC);
    rhi_resource_t buffer = rhi_buffer_create(device, &buf);
    ASSERT_NE(buffer, nullptr) << last_error_message();
    void* ptr = nullptr;
    EXPECT_EQ(rhi_buffer_map(buffer, 0, 16, &ptr), RHI_ERR_UNSUPPORTED);
    rhi_resource_destroy(buffer);

    rhi_sampler_desc_t sampler{};
    sampler.struct_size = 1;
    EXPECT_EQ(rhi_sampler_create(device, &sampler), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);
}

TEST_F(ResourceTest, DestroyInvalidatesHandles) {
    rhi_texture_desc_t desc = texture_desc();
    rhi_resource_t first = rhi_texture_create(device, &desc);
    ASSERT_NE(first, nullptr) << last_error_message();
    rhi_resource_destroy(first);

    rhi_resource_info_t info{};
    info.struct_size = sizeof(info);
    EXPECT_EQ(rhi_resource_get_info(first, &info), RHI_ERR_STALE_HANDLE);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_STALE_HANDLE);

    // Reusing a slot must not make the old token valid again.
    rhi_resource_t second = rhi_texture_create(device, &desc);
    ASSERT_NE(second, nullptr) << last_error_message();
    EXPECT_NE(first, second);
    EXPECT_EQ(rhi_resource_get_info(first, &info), RHI_ERR_STALE_HANDLE);
    rhi_resource_destroy(second);

    EXPECT_EQ(rhi_resource_get_info(nullptr, &info), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_resource_get_info(second, nullptr), RHI_ERR_INVALID_ARGUMENT);
}

TEST_F(ResourceTest, MemoryRequirementsAndAliasing) {
    rhi_texture_desc_t tex = texture_desc(128, 128);
    rhi_memory_requirements_t req{};
    req.struct_size = sizeof(req);
    ASSERT_EQ(rhi_device_get_texture_memory_requirements(device, &tex, &req), RHI_OK)
        << last_error_message();
    EXPECT_GT(req.size, 0u);
    EXPECT_GT(req.alignment, 0u);
    EXPECT_EQ(req.memory_type, RHI_MEMORY_DEVICE_LOCAL);

    rhi_buffer_desc_t buf = buffer_desc(512, RHI_USAGE_STORAGE);
    rhi_memory_requirements_t breq{};
    breq.struct_size = sizeof(breq);
    ASSERT_EQ(rhi_device_get_buffer_memory_requirements(device, &buf, &breq), RHI_OK)
        << last_error_message();
    EXPECT_GE(breq.size, 512u);
    EXPECT_GT(breq.alignment, 0u);

    rhi_memory_desc_t mem_desc{};
    mem_desc.struct_size = sizeof(mem_desc);
    mem_desc.size = req.size + breq.size + req.alignment + breq.alignment;
    mem_desc.memory_type = RHI_MEMORY_DEVICE_LOCAL;
    mem_desc.flags = RHI_MEMORY_ALIASABLE;
    rhi_memory_t memory = rhi_memory_create(device, &mem_desc);
    ASSERT_NE(memory, nullptr) << last_error_message();

    uint64_t aligned_offset = breq.alignment;
    rhi_resource_t aliased_buf = rhi_buffer_create_aliased(device, &buf, memory, aligned_offset);
    ASSERT_NE(aliased_buf, nullptr) << last_error_message();
    rhi_resource_info_t info{};
    info.struct_size = sizeof(info);
    EXPECT_EQ(rhi_resource_get_info(aliased_buf, &info), RHI_OK);
    EXPECT_EQ(info.size_bytes, 512u);

    uint64_t tex_offset = aligned_offset + breq.size;
    tex_offset = (tex_offset + req.alignment - 1) / req.alignment * req.alignment;
    rhi_resource_t aliased_tex = rhi_texture_create_aliased(device, &tex, memory, tex_offset);
    ASSERT_NE(aliased_tex, nullptr) << last_error_message();

    // Misaligned and out-of-range offsets fail.
    EXPECT_EQ(rhi_texture_create_aliased(device, &tex, memory, tex_offset + 1), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_buffer_create_aliased(device, &buf, memory, mem_desc.size), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    // A non-aliasable memory object rejects aliased resources.
    rhi_memory_desc_t no_alias = mem_desc;
    no_alias.flags = RHI_MEMORY_NONE;
    rhi_memory_t plain = rhi_memory_create(device, &no_alias);
    ASSERT_NE(plain, nullptr) << last_error_message();
    EXPECT_EQ(rhi_texture_create_aliased(device, &tex, plain, 0), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);
    rhi_memory_destroy(plain);

    rhi_memory_make_aliasable(memory, 0, mem_desc.size);
    rhi_memory_make_aliasable(memory, mem_desc.size, 1);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    rhi_resource_destroy(aliased_tex);
    rhi_resource_destroy(aliased_buf);
    rhi_memory_destroy(memory);
}

TEST_F(ResourceTest, BindlessHandleEncodingAndKindSelection) {
    const uint32_t caps = rhi_device_get_bindless_caps(device);
    if ((caps & RHI_BINDLESS_SAMPLED_IMAGE) == 0u || (caps & RHI_BINDLESS_STORAGE_IMAGE) == 0u) {
        GTEST_SKIP() << "Vulkan device has no descriptor indexing bindless support";
    }

    rhi_texture_desc_t tex = texture_desc();
    tex.usage = RHI_USAGE_SAMPLED | RHI_USAGE_STORAGE;
    rhi_resource_t texture = rhi_texture_create(device, &tex);
    ASSERT_NE(texture, nullptr) << last_error_message();

    const rhi_bindless_handle_t sampled = rhi_resource_get_bindless_handle(texture);
    ASSERT_NE(sampled, RHI_BINDLESS_HANDLE_INVALID) << last_error_message();
    EXPECT_EQ(rhi_bindless_handle_get_kind(sampled), RHI_BINDLESS_KIND_SAMPLED_IMAGE);
    EXPECT_GT(rhi_bindless_handle_get_slot(sampled), 0u);
    EXPECT_EQ(rhi_bindless_handle_get_gen(sampled), 1u);
    EXPECT_EQ(rhi_resource_get_bindless_handle(texture), sampled);
    EXPECT_EQ(rhi_resource_get_bindless_handle_ex(texture, RHI_BINDLESS_KIND_SAMPLED_IMAGE), sampled);

    const rhi_bindless_handle_t storage =
        rhi_resource_get_bindless_handle_ex(texture, RHI_BINDLESS_KIND_STORAGE_IMAGE);
    ASSERT_NE(storage, RHI_BINDLESS_HANDLE_INVALID) << last_error_message();
    EXPECT_EQ(rhi_bindless_handle_get_kind(storage), RHI_BINDLESS_KIND_STORAGE_IMAGE);
    EXPECT_NE(rhi_bindless_handle_get_slot(storage), rhi_bindless_handle_get_slot(sampled));
    EXPECT_EQ(rhi_resource_get_bindless_handle_ex(texture, RHI_BINDLESS_KIND_STORAGE_IMAGE), storage);

    EXPECT_EQ(rhi_resource_get_bindless_handle_ex(texture, 0), RHI_BINDLESS_HANDLE_INVALID);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    rhi_buffer_desc_t buf = buffer_desc(64, RHI_USAGE_STORAGE);
    rhi_resource_t buffer = rhi_buffer_create(device, &buf);
    ASSERT_NE(buffer, nullptr) << last_error_message();
    const rhi_bindless_handle_t buffer_handle = rhi_resource_get_bindless_handle(buffer);
    ASSERT_NE(buffer_handle, RHI_BINDLESS_HANDLE_INVALID) << last_error_message();
    EXPECT_EQ(rhi_bindless_handle_get_kind(buffer_handle), RHI_BINDLESS_KIND_BUFFER);
    rhi_resource_destroy(buffer);

    rhi_sampler_desc_t sampler_desc{};
    sampler_desc.struct_size = sizeof(sampler_desc);
    sampler_desc.min_filter = RHI_FILTER_NEAREST;
    sampler_desc.mag_filter = RHI_FILTER_NEAREST;
    sampler_desc.mip_filter = RHI_FILTER_NEAREST;
    sampler_desc.address_u = RHI_ADDRESS_CLAMP_TO_EDGE;
    sampler_desc.address_v = RHI_ADDRESS_CLAMP_TO_EDGE;
    sampler_desc.address_w = RHI_ADDRESS_CLAMP_TO_EDGE;
    sampler_desc.anisotropy = 1;
    sampler_desc.min_lod = 0.0f;
    sampler_desc.max_lod = 0.0f;
    rhi_resource_t sampler = rhi_sampler_create(device, &sampler_desc);
    ASSERT_NE(sampler, nullptr) << last_error_message();
    const rhi_bindless_handle_t sampler_handle = rhi_resource_get_bindless_handle(sampler);
    ASSERT_NE(sampler_handle, RHI_BINDLESS_HANDLE_INVALID) << last_error_message();
    EXPECT_EQ(rhi_bindless_handle_get_kind(sampler_handle), RHI_BINDLESS_KIND_SAMPLER);
    rhi_resource_destroy(sampler);

    rhi_texture_desc_t transfer_only = texture_desc();
    transfer_only.usage = RHI_USAGE_TRANSFER_SRC;
    rhi_resource_t transfer_tex = rhi_texture_create(device, &transfer_only);
    ASSERT_NE(transfer_tex, nullptr) << last_error_message();
    EXPECT_EQ(rhi_resource_get_bindless_handle(transfer_tex), RHI_BINDLESS_HANDLE_INVALID);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);
    rhi_resource_destroy(transfer_tex);

    // Reusing a freed slot must bump the generation encoded in handles.
    const uint32_t old_slot = rhi_bindless_handle_get_slot(sampled);
    rhi_resource_destroy(texture);
    rhi_texture_desc_t tex2 = tex;
    rhi_resource_t texture2 = rhi_texture_create(device, &tex2);
    ASSERT_NE(texture2, nullptr) << last_error_message();
    const rhi_bindless_handle_t sampled2 = rhi_resource_get_bindless_handle(texture2);
    ASSERT_NE(sampled2, RHI_BINDLESS_HANDLE_INVALID) << last_error_message();
    if (rhi_bindless_handle_get_slot(sampled2) == old_slot) {
        EXPECT_NE(rhi_bindless_handle_get_gen(sampled2), rhi_bindless_handle_get_gen(sampled));
    }
    EXPECT_NE(sampled2, sampled);
    rhi_resource_destroy(texture2);

    EXPECT_EQ(rhi_resource_get_bindless_handle(nullptr), RHI_BINDLESS_HANDLE_INVALID);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);
}

TEST_F(ResourceTest, VideoFrameImportRejectsUnsupportedHandleTypes) {
    rhi_plane_layout_t plane{};
    plane.struct_size = sizeof(plane);
    plane.width = 16;
    plane.height = 16;
    plane.format = RHI_FORMAT_R8_UNORM;
    plane.row_pitch = 16;
    plane.plane_offset = 0;
    plane.modifier = 0;

    rhi_external_memory_desc_t desc{};
    desc.struct_size = sizeof(desc);
    desc.handle_type = RHI_HANDLE_D3D12_SHARED;
    desc.native_handle = reinterpret_cast<void*>(static_cast<uintptr_t>(1));
    desc.plane = plane;

    EXPECT_EQ(rhi_video_frame_import(device, &desc, 1, RHI_COLOR_SPACE_BT709,
                                    RHI_COLOR_RANGE_LIMITED),
              nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_UNSUPPORTED);
    const std::string message = last_error_message();
    EXPECT_NE(message.find("d3d12"), std::string::npos) << message;

    desc.handle_type = RHI_HANDLE_EGL_IMAGE;
    EXPECT_EQ(rhi_video_frame_import(device, &desc, 1, RHI_COLOR_SPACE_BT709,
                                    RHI_COLOR_RANGE_LIMITED),
              nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_UNSUPPORTED);

    desc.handle_type = RHI_HANDLE_VULKAN_FD;
    desc.native_handle = nullptr;
    EXPECT_EQ(rhi_video_frame_import(device, &desc, 1, RHI_COLOR_SPACE_BT709,
                                    RHI_COLOR_RANGE_LIMITED),
              nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    EXPECT_EQ(rhi_video_frame_import(device, nullptr, 1, RHI_COLOR_SPACE_BT709,
                                    RHI_COLOR_RANGE_LIMITED),
              nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    rhi_video_frame_info_t info{};
    info.struct_size = sizeof(info);
    EXPECT_EQ(rhi_video_frame_get_info(nullptr, &info), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_video_frame_get_plane(nullptr, 0), nullptr);
    rhi_video_frame_destroy(nullptr);
}

}  // namespace
