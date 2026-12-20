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

rhi_device_desc_t make_desc(uint32_t backend, uint32_t flags = 0) {
    rhi_device_desc_t desc{};
    desc.struct_size = sizeof(desc);
    desc.backend = backend;
    desc.flags = flags;
    desc.adapter_index = 0;
    desc.app_name = "rookie_rhi_tests";
    return desc;
}

TEST(Device, RejectsInvalidDescAndBackend) {
    EXPECT_EQ(rhi_device_create(nullptr), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    rhi_device_desc_t desc = make_desc(RHI_BACKEND_VULKAN);
    desc.struct_size = sizeof(desc) - 1;
    EXPECT_EQ(rhi_device_create(&desc), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    desc = make_desc(1234);
    EXPECT_EQ(rhi_device_create(&desc), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    desc = make_desc(RHI_BACKEND_VULKAN);
    desc.adapter_index = 9999;
    EXPECT_EQ(rhi_device_create(&desc), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);
}

TEST(Device, UnsupportedBackendsReportCapabilityError) {
    const uint32_t backends[] = {RHI_BACKEND_D3D12, RHI_BACKEND_METAL, RHI_BACKEND_GL,
                                 RHI_BACKEND_GLES};
    const char* names[] = {"d3d12", "metal", "gl", "gles"};
    for (size_t i = 0; i < 4; ++i) {
        rhi_device_desc_t desc = make_desc(backends[i]);
        EXPECT_EQ(rhi_device_create(&desc), nullptr);
        EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_UNSUPPORTED);
        const std::string message = last_error_message();
        EXPECT_NE(message.find(names[i]), std::string::npos) << message;
    }
}

TEST(Device, NullQueriesAreSafe) {
    EXPECT_EQ(rhi_device_get_name(nullptr), nullptr);
    EXPECT_EQ(rhi_device_get_backend(nullptr), 0u);
    EXPECT_EQ(rhi_device_get_bindless_caps(nullptr), 0u);
    EXPECT_EQ(rhi_device_get_modern_caps(nullptr), 0u);
    EXPECT_EQ(rhi_device_get_subgroup_caps(nullptr), 0u);
    EXPECT_EQ(rhi_device_get_timestamp_caps(nullptr), 0u);
    EXPECT_EQ(rhi_device_get_external_caps(nullptr), 0u);
    EXPECT_EQ(rhi_device_get_indirect_caps(nullptr), 0u);
    EXPECT_EQ(rhi_device_get_timestamp_period_ns(nullptr), 0.0);
    EXPECT_EQ(rhi_device_get_bindless_slot_limit(nullptr, RHI_BINDLESS_KIND_SAMPLED_IMAGE), 0u);
}

TEST(Device, VulkanHeadlessDeviceAndImmutability) {
    rhi_device_desc_t desc = make_desc(RHI_BACKEND_VULKAN, RHI_DEVICE_VALIDATION);
    rhi_device_t device = rhi_device_create(&desc);
    ASSERT_NE(device, nullptr) << last_error_message();

    ASSERT_NE(rhi_device_get_name(device), nullptr);
    EXPECT_GT(std::strlen(rhi_device_get_name(device)), 0u);
    EXPECT_EQ(rhi_device_get_backend(device), RHI_BACKEND_VULKAN);

    const uint32_t bindless = rhi_device_get_bindless_caps(device);
    const uint32_t modern = rhi_device_get_modern_caps(device);
    const uint32_t subgroup = rhi_device_get_subgroup_caps(device);
    const uint32_t timestamp = rhi_device_get_timestamp_caps(device);
    const uint32_t external = rhi_device_get_external_caps(device);
    const uint32_t indirect = rhi_device_get_indirect_caps(device);

    // Caps are immutable.
    EXPECT_EQ(rhi_device_get_bindless_caps(device), bindless);
    EXPECT_EQ(rhi_device_get_modern_caps(device), modern);
    EXPECT_EQ(rhi_device_get_subgroup_caps(device), subgroup);
    EXPECT_EQ(rhi_device_get_timestamp_caps(device), timestamp);
    EXPECT_EQ(rhi_device_get_external_caps(device), external);
    EXPECT_EQ(rhi_device_get_indirect_caps(device), indirect);

    EXPECT_NE(modern & RHI_MODERN_MEMORY_ALIASING, 0u);
    EXPECT_NE(modern & RHI_MODERN_ENHANCED_BARRIERS, 0u);
    EXPECT_NE(indirect & RHI_INDIRECT_DRAW, 0u);
    EXPECT_NE(indirect & RHI_INDIRECT_DISPATCH, 0u);
    EXPECT_NE(indirect & RHI_INDIRECT_LAYOUT_VULKAN, 0u);
    EXPECT_EQ(indirect & RHI_INDIRECT_LAYOUT_D3D12, 0u);
    EXPECT_NE(timestamp & RHI_TIMESTAMP_PER_QUEUE, 0u);
    EXPECT_GT(rhi_device_get_timestamp_period_ns(device), 0.0);

    for (uint32_t kind = RHI_BINDLESS_KIND_SAMPLED_IMAGE; kind <= RHI_BINDLESS_KIND_SAMPLER;
         ++kind) {
        const uint32_t limit = rhi_device_get_bindless_slot_limit(device, kind);
        if ((bindless & RHI_BINDLESS_SAMPLED_IMAGE) != 0u && kind == RHI_BINDLESS_KIND_SAMPLED_IMAGE) {
            EXPECT_GT(limit, 0u);
        }
    }

    rhi_subgroup_size_t size{};
    size.struct_size = sizeof(size);
    const rhi_status_t status = rhi_device_get_subgroup_size(device, 0, &size);
    if (status == RHI_OK) {
        EXPECT_GE(size.max_size, size.min_size);
        EXPECT_GE(size.min_size, 1u);
    } else {
        EXPECT_EQ(status, RHI_ERR_UNSUPPORTED);
    }

    rhi_device_info_t info{};
    info.struct_size = sizeof(info);
    const rhi_status_t info_status = rhi_device_get_info(device, &info);
    EXPECT_EQ(info_status, RHI_OK) << last_error_message();
    EXPECT_EQ(info.backend, RHI_BACKEND_VULKAN);
    EXPECT_GT(info.api_version, 0u);
    EXPECT_GT(std::strlen(info.device_name), 0u);
    EXPECT_GT(std::strlen(info.driver_name), 0u);

    rhi_device_destroy(device);
    // Destroying null is a no-op.
    rhi_device_destroy(nullptr);
}

TEST(Device, InfoQueryValidatesArguments) {
    EXPECT_EQ(rhi_device_get_info(nullptr, nullptr), RHI_ERR_INVALID_ARGUMENT);

    rhi_device_desc_t desc = make_desc(RHI_BACKEND_VULKAN);
    rhi_device_t device = rhi_device_create(&desc);
    ASSERT_NE(device, nullptr) << last_error_message();

    EXPECT_EQ(rhi_device_get_info(device, nullptr), RHI_ERR_INVALID_ARGUMENT);
    rhi_device_info_t info{};
    info.struct_size = sizeof(info) - 1;
    EXPECT_EQ(rhi_device_get_info(device, &info), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_device_get_info(device, &info), RHI_ERR_INVALID_ARGUMENT);
    info.struct_size = sizeof(info);
    EXPECT_EQ(rhi_device_get_info(device, &info), RHI_OK);
    EXPECT_EQ(info.backend, RHI_BACKEND_VULKAN);
    EXPECT_GT(info.api_version, 0u);
    EXPECT_GT(std::strlen(info.device_name), 0u);
    EXPECT_GT(std::strlen(info.driver_name), 0u);
    rhi_device_destroy(device);
}

TEST(Device, AutoSelectsVulkan) {
    rhi_device_desc_t desc = make_desc(RHI_BACKEND_AUTO);
    rhi_device_t device = rhi_device_create(&desc);
    ASSERT_NE(device, nullptr) << last_error_message();
    EXPECT_EQ(rhi_device_get_backend(device), RHI_BACKEND_VULKAN);
    rhi_device_destroy(device);
}

TEST(Device, SubgroupSizeArgumentValidation) {
    rhi_device_desc_t desc = make_desc(RHI_BACKEND_VULKAN);
    rhi_device_t device = rhi_device_create(&desc);
    ASSERT_NE(device, nullptr);
    EXPECT_EQ(rhi_device_get_subgroup_size(device, 0, nullptr), RHI_ERR_INVALID_ARGUMENT);
    rhi_subgroup_size_t bad{};
    bad.struct_size = 4;
    EXPECT_EQ(rhi_device_get_subgroup_size(device, 0, &bad), RHI_ERR_INVALID_ARGUMENT);
    rhi_device_destroy(device);
}

}  // namespace
