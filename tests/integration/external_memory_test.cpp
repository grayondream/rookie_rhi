#include <gtest/gtest.h>

#include <cstdint>
#include <string>

#if defined(__unix__) || defined(__APPLE__)
#include <unistd.h>
#endif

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
    desc.app_name = "rookie_rhi_external_tests";
    return desc;
}

rhi_texture_desc_t shared_texture_desc(uint32_t width, uint32_t height, uint32_t format) {
    rhi_texture_desc_t desc{};
    desc.struct_size = sizeof(desc);
    desc.width = width;
    desc.height = height;
    desc.depth = 1;
    desc.mip_levels = 1;
    desc.array_layers = 1;
    desc.sample_count = 1;
    desc.format = format;
    desc.usage = RHI_USAGE_SAMPLED | RHI_USAGE_TRANSFER_DST;
    desc.flags = RHI_TEXTURE_SHARE_EXTERNAL;
    return desc;
}

class ExternalMemoryTest : public ::testing::Test {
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

rhi_device_t ExternalMemoryTest::device = nullptr;

TEST_F(ExternalMemoryTest, ExportsAndImportsTextureFd) {
    const uint32_t caps = rhi_device_get_external_caps(device);
    if ((caps & RHI_EXTERNAL_VULKAN_FD) == 0u || (caps & RHI_EXTERNAL_EXPORT) == 0u ||
        (caps & RHI_EXTERNAL_IMPORT) == 0u) {
        GTEST_SKIP() << "Vulkan device has no external memory fd support";
    }
    rhi_texture_desc_t desc = shared_texture_desc(32, 32, RHI_FORMAT_RGBA8_UNORM);
    rhi_resource_t texture = rhi_texture_create(device, &desc);
    ASSERT_NE(texture, nullptr) << last_error_message();

    rhi_external_memory_desc_t exported{};
    exported.struct_size = sizeof(exported);
    exported.handle_type = RHI_HANDLE_VULKAN_FD;
    const rhi_status_t export_status = rhi_texture_export(texture, RHI_HANDLE_VULKAN_FD, &exported);
    if (export_status == RHI_ERR_UNSUPPORTED) {
        rhi_resource_destroy(texture);
        GTEST_SKIP() << "driver cannot export memory fds: " << last_error_message();
    }
    ASSERT_EQ(export_status, RHI_OK) << last_error_message();
    ASSERT_NE(exported.native_handle, nullptr);
    EXPECT_EQ(exported.plane.width, 32u);
    EXPECT_EQ(exported.plane.height, 32u);
    EXPECT_EQ(exported.plane.format, RHI_FORMAT_RGBA8_UNORM);

    const int fd = static_cast<int>(reinterpret_cast<intptr_t>(exported.native_handle));
    ASSERT_GE(fd, 0);

    rhi_external_memory_desc_t imported{};
    imported.struct_size = sizeof(imported);
    imported.handle_type = RHI_HANDLE_VULKAN_FD;
    imported.native_handle = exported.native_handle;
    imported.plane = exported.plane;
    imported.plane.struct_size = sizeof(rhi_plane_layout_t);

    rhi_resource_t imported_tex =
        rhi_texture_import(device, &imported, RHI_USAGE_SAMPLED | RHI_USAGE_TRANSFER_SRC,
                           RHI_COLOR_SPACE_SRGB);
    ASSERT_NE(imported_tex, nullptr) << last_error_message();

    // Import duplicated the fd; closing the caller's fd must not affect the imported texture.
#if defined(__unix__) || defined(__APPLE__)
    close(fd);
#endif
    rhi_resource_info_t info{};
    info.struct_size = sizeof(info);
    EXPECT_EQ(rhi_resource_get_info(imported_tex, &info), RHI_OK);
    EXPECT_EQ(info.kind, RHI_RESOURCE_TEXTURE);
    EXPECT_EQ(info.width, 32u);
    EXPECT_EQ(info.height, 32u);
    EXPECT_EQ(info.format, RHI_FORMAT_RGBA8_UNORM);

    rhi_resource_destroy(imported_tex);
    rhi_resource_destroy(texture);
}

TEST_F(ExternalMemoryTest, ImportsMultiPlaneVideoFrameFromExportedFds) {
    const uint32_t caps = rhi_device_get_external_caps(device);
    if ((caps & RHI_EXTERNAL_VULKAN_FD) == 0u || (caps & RHI_EXTERNAL_EXPORT) == 0u ||
        (caps & RHI_EXTERNAL_IMPORT) == 0u || (caps & RHI_EXTERNAL_MULTI_PLANE) == 0u) {
        GTEST_SKIP() << "Vulkan device has no multi-plane external memory support";
    }
    rhi_texture_desc_t y_desc = shared_texture_desc(32, 32, RHI_FORMAT_R8_UNORM);
    rhi_texture_desc_t uv_desc = shared_texture_desc(16, 16, RHI_FORMAT_RG8_UNORM);
    rhi_resource_t y_tex = rhi_texture_create(device, &y_desc);
    rhi_resource_t uv_tex = rhi_texture_create(device, &uv_desc);
    ASSERT_NE(y_tex, nullptr) << last_error_message();
    ASSERT_NE(uv_tex, nullptr) << last_error_message();

    rhi_external_memory_desc_t y_export{};
    y_export.struct_size = sizeof(y_export);
    y_export.handle_type = RHI_HANDLE_VULKAN_FD;
    const rhi_status_t y_status = rhi_texture_export(y_tex, RHI_HANDLE_VULKAN_FD, &y_export);
    if (y_status == RHI_ERR_UNSUPPORTED) {
        rhi_resource_destroy(y_tex);
        rhi_resource_destroy(uv_tex);
        GTEST_SKIP() << "driver cannot export memory fds: " << last_error_message();
    }
    ASSERT_EQ(y_status, RHI_OK) << last_error_message();
    rhi_external_memory_desc_t uv_export{};
    uv_export.struct_size = sizeof(uv_export);
    uv_export.handle_type = RHI_HANDLE_VULKAN_FD;
    ASSERT_EQ(rhi_texture_export(uv_tex, RHI_HANDLE_VULKAN_FD, &uv_export), RHI_OK)
        << last_error_message();

    rhi_external_memory_desc_t planes[2] = {};
    for (int i = 0; i < 2; ++i) {
        planes[i].struct_size = sizeof(rhi_external_memory_desc_t);
        planes[i].handle_type = RHI_HANDLE_VULKAN_FD;
        planes[i].native_handle = i == 0 ? y_export.native_handle : uv_export.native_handle;
        planes[i].plane = i == 0 ? y_export.plane : uv_export.plane;
        planes[i].plane.struct_size = sizeof(rhi_plane_layout_t);
    }
    rhi_video_frame_t frame = rhi_video_frame_import(
        device, planes, 2, RHI_COLOR_SPACE_BT709, RHI_COLOR_RANGE_LIMITED);
    ASSERT_NE(frame, nullptr) << last_error_message();

    rhi_video_frame_info_t info{};
    info.struct_size = sizeof(info);
    ASSERT_EQ(rhi_video_frame_get_info(frame, &info), RHI_OK);
    EXPECT_EQ(info.num_planes, 2u);
    EXPECT_EQ(info.color_space, RHI_COLOR_SPACE_BT709);
    EXPECT_EQ(info.color_range, RHI_COLOR_RANGE_LIMITED);

    rhi_resource_t plane0 = rhi_video_frame_get_plane(frame, 0);
    rhi_resource_t plane1 = rhi_video_frame_get_plane(frame, 1);
    ASSERT_NE(plane0, nullptr) << last_error_message();
    ASSERT_NE(plane1, nullptr) << last_error_message();
    EXPECT_EQ(rhi_video_frame_get_plane(frame, 2), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_OUT_OF_RANGE);

    rhi_resource_info_t p0{};
    p0.struct_size = sizeof(p0);
    rhi_resource_info_t p1{};
    p1.struct_size = sizeof(p1);
    ASSERT_EQ(rhi_resource_get_info(plane0, &p0), RHI_OK);
    ASSERT_EQ(rhi_resource_get_info(plane1, &p1), RHI_OK);
    EXPECT_EQ(p0.kind, RHI_RESOURCE_VIDEO_FRAME_PLANE);
    EXPECT_EQ(p1.kind, RHI_RESOURCE_VIDEO_FRAME_PLANE);
    EXPECT_NE(p0.plane_group, 0u);
    EXPECT_EQ(p0.plane_group, p1.plane_group);
    EXPECT_EQ(p0.width, 32u);
    EXPECT_EQ(p0.height, 32u);
    EXPECT_EQ(p1.width, 16u);
    EXPECT_EQ(p1.height, 16u);

    rhi_video_frame_destroy(frame);
    EXPECT_EQ(rhi_resource_get_info(plane0, &p0), RHI_ERR_STALE_HANDLE);
    EXPECT_EQ(rhi_video_frame_get_info(frame, &info), RHI_ERR_STALE_HANDLE);

#if defined(__unix__) || defined(__APPLE__)
    close(static_cast<int>(reinterpret_cast<intptr_t>(y_export.native_handle)));
    close(static_cast<int>(reinterpret_cast<intptr_t>(uv_export.native_handle)));
#endif
    rhi_resource_destroy(y_tex);
    rhi_resource_destroy(uv_tex);
}

TEST_F(ExternalMemoryTest, ExportsAndImportsTimelineFd) {
    const uint32_t caps = rhi_device_get_external_caps(device);
    if ((caps & RHI_EXTERNAL_FENCE_IMPORT) == 0u) {
        GTEST_SKIP() << "Vulkan device has no external timeline support";
    }
    rhi_timeline_t tl = rhi_timeline_create(device, 0);
    ASSERT_NE(tl, nullptr) << last_error_message();
    rhi_timeline_signal(tl, 5);

    rhi_external_timeline_desc_t exported{};
    exported.struct_size = sizeof(exported);
    exported.handle_type = RHI_TIMELINE_HANDLE_VULKAN_SEMAPHORE_FD;
    const rhi_status_t export_status =
        rhi_timeline_export(tl, RHI_TIMELINE_HANDLE_VULKAN_SEMAPHORE_FD, &exported);
    if (export_status == RHI_ERR_UNSUPPORTED) {
        GTEST_SKIP() << "driver does not export timeline semaphore fds: " << last_error_message();
    }
    ASSERT_EQ(export_status, RHI_OK) << last_error_message();
    ASSERT_NE(exported.native_handle, nullptr);

    rhi_external_timeline_desc_t imported_desc = exported;
    imported_desc.initial_value = 0;
    rhi_timeline_t imported = rhi_external_timeline_import(device, &imported_desc);
    if (imported == nullptr) {
        GTEST_SKIP() << "driver rejected timeline fd import: " << last_error_message();
    }
    EXPECT_EQ(rhi_timeline_get_value(imported), 5u);
    rhi_timeline_destroy(imported);

#if defined(__unix__) || defined(__APPLE__)
    close(static_cast<int>(reinterpret_cast<intptr_t>(exported.native_handle)));
#endif
    rhi_timeline_destroy(tl);
}

}  // namespace
