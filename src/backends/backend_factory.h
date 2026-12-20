#pragma once

#include <memory>

#include "core/backend.h"

namespace rookie::rhi {

[[nodiscard]] const char* backend_name(uint32_t backend) noexcept;

base::Result<std::unique_ptr<BackendDevice>> create_backend_device(
    uint32_t backend, const rhi_device_desc_t& desc);

base::Result<std::unique_ptr<BackendDevice>> create_vulkan_device(const rhi_device_desc_t& desc);
base::Result<std::unique_ptr<BackendDevice>> create_gl_device(const rhi_device_desc_t& desc);

base::Result<std::unique_ptr<BackendDevice>> create_unsupported_backend(uint32_t backend);

}  // namespace rookie::rhi
