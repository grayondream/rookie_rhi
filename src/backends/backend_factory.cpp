#include "backends/backend_factory.h"

#include "rhi_status_bridge.h"

namespace rookie::rhi {

const char* backend_name(uint32_t backend) noexcept {
    switch (backend) {
        case RHI_BACKEND_D3D12:
            return "d3d12";
        case RHI_BACKEND_VULKAN:
            return "vulkan";
        case RHI_BACKEND_METAL:
            return "metal";
        case RHI_BACKEND_GL:
            return "gl";
        case RHI_BACKEND_GLES:
            return "gles";
        case RHI_BACKEND_AUTO:
            return "auto";
        default:
            return "unknown";
    }
}

base::Result<std::unique_ptr<BackendDevice>> create_backend_device(
    uint32_t backend, const rhi_device_desc_t& desc) {
    switch (backend) {
        case RHI_BACKEND_VULKAN:
            return create_vulkan_device(desc);
        case RHI_BACKEND_GL:
            return create_gl_device(desc);
        case RHI_BACKEND_D3D12:
        case RHI_BACKEND_METAL:
        case RHI_BACKEND_GLES:
            return create_unsupported_backend(backend);
        default:
            return make_status(RHI_ERR_INVALID_ARGUMENT, "unknown backend");
    }
}

}  // namespace rookie::rhi
