#include "backends/gl/gl_internal.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "rhi_status_bridge.h"

namespace rookie::rhi::gl {
namespace {

uint32_t parse_u32(const char*& cursor) {
    uint32_t value = 0;
    while (*cursor >= '0' && *cursor <= '9') {
        value = value * 10u + static_cast<uint32_t>(*cursor - '0');
        ++cursor;
    }
    return value;
}

bool parse_gl_version(const char* text, uint32_t* major, uint32_t* minor) {
    if (text == nullptr) {
        return false;
    }
    const char* cursor = text;
    while (*cursor == ' ') {
        ++cursor;
    }
    if (*cursor < '0' || *cursor > '9') {
        return false;
    }
    *major = parse_u32(cursor);
    if (*cursor != '.') {
        return false;
    }
    ++cursor;
    if (*cursor < '0' || *cursor > '9') {
        return false;
    }
    *minor = parse_u32(cursor);
    return true;
}

uint32_t parse_driver_version(const char* text, uint32_t fallback) {
    if (text == nullptr) {
        return fallback;
    }
    uint32_t best = fallback;
    bool have_best = false;
    const char* cursor = text;
    while (*cursor != '\0') {
        if (*cursor >= '0' && *cursor <= '9') {
            const char* start = cursor;
            uint32_t parts[3] = {0, 0, 0};
            int part_count = 0;
            while (part_count < 3 && *cursor >= '0' && *cursor <= '9') {
                const uint32_t value = parse_u32(cursor);
                parts[part_count++] = value;
                if (*cursor == '.' && cursor[1] >= '0' && cursor[1] <= '9') {
                    ++cursor;
                    continue;
                }
                break;
            }
            if (part_count >= 2 && cursor > start) {
                best = (parts[0] << 22) | (parts[1] << 12) | (parts[2] & 0xFFFu);
                have_best = true;
            }
            while (*cursor != '\0' && ((*cursor >= '0' && *cursor <= '9') || *cursor == '.')) {
                ++cursor;
            }
        } else {
            ++cursor;
        }
    }
    return have_best ? best : fallback;
}

uint32_t vendor_id_from_string(const char* vendor) {
    if (vendor == nullptr) {
        return 0;
    }
    if (std::strstr(vendor, "NVIDIA") != nullptr) {
        return 0x10DEu;
    }
    if (std::strstr(vendor, "AMD") != nullptr || std::strstr(vendor, "ATI") != nullptr) {
        return 0x1002u;
    }
    if (std::strstr(vendor, "Intel") != nullptr) {
        return 0x8086u;
    }
    return 0;
}

std::string gl_string(GLenum name) {
    const GLubyte* value = glGetString(name);
    return value != nullptr ? reinterpret_cast<const char*>(value) : std::string();
}

}  // namespace

GlDevice::~GlDevice() = default;

base::Status GlDevice::init(const rhi_device_desc_t& desc) {
    if (desc.adapter_index != 0) {
        return base::Status::error(base::ErrorCode::kInvalidArgument,
                                   "gl: adapter_index out of range");
    }
    base::Status status = context_.init((desc.flags & (RHI_DEVICE_DEBUG | RHI_DEVICE_VALIDATION)) != 0);
    if (!status.ok()) {
        return status;
    }
    debug_ = (desc.flags & (RHI_DEVICE_DEBUG | RHI_DEVICE_VALIDATION)) != 0;
    GlContextScope scope(&context_);
    if (!scope.ok()) {
        return make_status(RHI_ERR_BACKEND, "gl: failed to make context current");
    }

    const std::string version_string = gl_string(GL_VERSION);
    const std::string vendor_string = gl_string(GL_VENDOR);
    const std::string renderer_string = gl_string(GL_RENDERER);
    if (!parse_gl_version(version_string.c_str(), &version_major_, &version_minor_)) {
        return make_status(RHI_ERR_BACKEND,
                           "gl: failed to parse GL_VERSION '" + version_string + "'");
    }
    if (version_major_ < 4 || (version_major_ == 4 && version_minor_ < 5)) {
        return make_status(RHI_ERR_UNSUPPORTED,
                           "gl: OpenGL 4.5 core or newer is required");
    }
    name_ = renderer_string.empty() ? "OpenGL" : renderer_string;
    info_.vendor_id = vendor_id_from_string(vendor_string.c_str());
    info_.device_id = 0;
    info_.api_version = (version_major_ << 22) | (version_minor_ << 12);
    info_.driver_name = vendor_string.empty() ? "opengl" : vendor_string;
    info_.driver_info = version_string;
    info_.driver_version = parse_driver_version(version_string.c_str(), info_.api_version);

    while (glGetError() != GL_NO_ERROR) {
    }
    glClipControl(GL_UPPER_LEFT, GL_ZERO_TO_ONE);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glFrontFace(GL_CCW);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    if (glGetError() != GL_NO_ERROR) {
        return make_status(RHI_ERR_BACKEND, "gl: initial state setup failed");
    }

    khr_debug_ = context_.has_extension("GL_KHR_debug");
    disjoint_timer_ = context_.has_extension("GL_EXT_disjoint_timer_query");

    caps_ = BackendCaps{};
    caps_.modern = 0;
    caps_.indirect = 0;
    caps_.bindless = 0;
    caps_.external = 0;
    caps_.timestamp = RHI_TIMESTAMP_PER_QUEUE | RHI_TIMESTAMP_BOTTOM_OF_PIPE |
                      RHI_TIMESTAMP_STAGE_BOUNDARY | RHI_TIMESTAMP_64BIT;
    if (disjoint_timer_) {
        caps_.timestamp |= RHI_TIMESTAMP_DISJOINT;
    }
    caps_.timestamp_period_ns = 1.0;

    if (context_.has_extension("GL_KHR_shader_subgroup")) {
        GLint subgroup_size = 0;
        glGetIntegerv(GL_SUBGROUP_SIZE_KHR, &subgroup_size);
        if (glGetError() == GL_NO_ERROR && subgroup_size > 0) {
            caps_.subgroup = RHI_SUBGROUP_BASIC | RHI_SUBGROUP_BALLOT |
                             RHI_SUBGROUP_SHUFFLE | RHI_SUBGROUP_REDUCE;
            caps_.subgroup_min = static_cast<uint32_t>(subgroup_size);
            caps_.subgroup_max = static_cast<uint32_t>(subgroup_size);
            caps_.subgroup_preferred = static_cast<uint32_t>(subgroup_size);
        }
    }
    return base::Status::success();
}

base::Status GlDevice::get_subgroup_size(uint32_t /*shader_stage*/, uint32_t* min_size,
                                         uint32_t* max_size, uint32_t* preferred_size) {
    if (caps_.subgroup == 0 || caps_.subgroup_min == 0) {
        return make_status(RHI_ERR_UNSUPPORTED, "gl: subgroup size unsupported");
    }
    *min_size = caps_.subgroup_min;
    *max_size = caps_.subgroup_max;
    *preferred_size = caps_.subgroup_preferred;
    return base::Status::success();
}

base::Result<std::unique_ptr<BackendTimeline>> GlDevice::create_timeline(uint64_t initial_value) {
    std::unique_ptr<BackendTimeline> out = std::make_unique<GlTimeline>(initial_value);
    return out;
}

base::Result<std::unique_ptr<BackendTimeline>> GlDevice::import_timeline(
    const rhi_external_timeline_desc_t& /*desc*/) {
    return make_status(RHI_ERR_UNSUPPORTED, "gl: external timeline import unsupported");
}

base::Result<std::unique_ptr<BackendQueue>> GlDevice::create_queue(uint32_t /*queue_type*/,
                                                                   uint32_t /*queue_id*/) {
    std::unique_ptr<BackendQueue> out = std::make_unique<GlQueue>(this);
    return out;
}

base::Result<std::unique_ptr<BackendCommandList>> GlDevice::create_command_list(
    uint32_t queue_type) {
    std::unique_ptr<BackendCommandList> out = std::make_unique<GlCommandList>(this, queue_type);
    return out;
}

base::Result<std::unique_ptr<BackendQueryPool>> GlDevice::create_query_pool(uint32_t capacity) {
    constexpr uint32_t kMaxQueryPoolCapacity = 1u << 20;
    if (capacity == 0) {
        return base::Status::error(base::ErrorCode::kInvalidArgument,
                                   "gl: query pool capacity must be > 0");
    }
    if (capacity > kMaxQueryPoolCapacity) {
        return make_status(RHI_ERR_OUT_OF_MEMORY, "gl: query pool capacity exceeds backend limit");
    }
    auto pool = std::make_unique<GlQueryPool>(this, capacity);
    if (pool->queries_ == nullptr) {
        return make_status(RHI_ERR_BACKEND, "gl: glGenQueries failed");
    }
    std::unique_ptr<BackendQueryPool> out = std::move(pool);
    return out;
}

void GlDevice::wait_idle() {
    GlContextScope scope(&context_);
    if (scope.ok()) {
        glFinish();
    }
}

}  // namespace rookie::rhi::gl

namespace rookie::rhi {

base::Result<std::unique_ptr<BackendDevice>> create_gl_device(const rhi_device_desc_t& desc) {
    auto device = std::make_unique<gl::GlDevice>();
    const base::Status status = device->init(desc);
    if (!status.ok()) {
        return status;
    }
    std::unique_ptr<BackendDevice> out = std::move(device);
    return out;
}

}  // namespace rookie::rhi
