#include <memory>
#include <string>

#include "backends/backend_factory.h"
#include "rhi_status_bridge.h"

namespace rookie::rhi {

base::Result<std::unique_ptr<BackendDevice>> create_unsupported_backend(uint32_t backend) {
    std::string message = backend_name(backend);
    message += ": backend is not available on this platform (not compiled in this build)";
    return make_status(RHI_ERR_UNSUPPORTED, std::move(message));
}

}  // namespace rookie::rhi
