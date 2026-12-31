#include "backends/gl/gl_internal.h"

#include <algorithm>
#include <cstdint>
#include <string>

#include "rhi_status_bridge.h"

namespace rookie::rhi::gl {
namespace {

base::Status gl_error_status(const char* call) {
    const GLenum error = glGetError();
    if (error == GL_NO_ERROR) {
        return base::Status::success();
    }
    if (error == GL_OUT_OF_MEMORY) {
        return make_status(RHI_ERR_OUT_OF_MEMORY,
                           std::string("gl: ") + call + " failed (" + gl_error_name(error) + ")");
    }
    return make_status(RHI_ERR_BACKEND,
                       std::string("gl: ") + call + " failed (" + gl_error_name(error) + ")");
}

GLenum to_gl_filter(uint32_t filter) {
    switch (filter) {
        case RHI_FILTER_NEAREST:
            return GL_NEAREST;
        case RHI_FILTER_LINEAR:
            return GL_LINEAR;
        case RHI_FILTER_LINEAR_MIPMAP_NEAREST:
            return GL_LINEAR_MIPMAP_NEAREST;
        case RHI_FILTER_LINEAR_MIPMAP_LINEAR:
            return GL_LINEAR_MIPMAP_LINEAR;
        default:
            return GL_NEAREST;
    }
}

GLenum to_gl_address(uint32_t mode) {
    switch (mode) {
        case RHI_ADDRESS_MIRRORED_REPEAT:
            return GL_MIRRORED_REPEAT;
        case RHI_ADDRESS_CLAMP_TO_EDGE:
            return GL_CLAMP_TO_EDGE;
        case RHI_ADDRESS_CLAMP_TO_BORDER:
            return GL_CLAMP_TO_BORDER;
        case RHI_ADDRESS_MIRROR_CLAMP_TO_EDGE:
            return GL_MIRROR_CLAMP_TO_EDGE;
        case RHI_ADDRESS_REPEAT:
        default:
            return GL_REPEAT;
    }
}

uint64_t mip_chain_bytes(uint32_t width, uint32_t height, uint32_t depth, uint32_t layers,
                         uint32_t mips, uint32_t bytes_per_pixel) {
    uint64_t total = 0;
    for (uint32_t level = 0; level < mips; ++level) {
        const uint64_t w = std::max<uint32_t>(1, width >> level);
        const uint64_t h = std::max<uint32_t>(1, height >> level);
        const uint64_t d = std::max<uint32_t>(1, depth >> level);
        total += w * h * d * std::max<uint32_t>(1, layers) * bytes_per_pixel;
    }
    return total;
}

}  // namespace

const char* gl_error_name(GLenum error) {
    switch (error) {
        case GL_NO_ERROR:
            return "GL_NO_ERROR";
        case GL_INVALID_ENUM:
            return "GL_INVALID_ENUM";
        case GL_INVALID_VALUE:
            return "GL_INVALID_VALUE";
        case GL_INVALID_OPERATION:
            return "GL_INVALID_OPERATION";
        case GL_OUT_OF_MEMORY:
            return "GL_OUT_OF_MEMORY";
        case GL_INVALID_FRAMEBUFFER_OPERATION:
            return "GL_INVALID_FRAMEBUFFER_OPERATION";
        default:
            return "GL_ERROR_UNKNOWN";
    }
}

bool gl_format_info(uint32_t format, GlFormatInfo* out) {
    if (out == nullptr) {
        return false;
    }
    GlFormatInfo info{};
    switch (format) {
        case RHI_FORMAT_R8_UNORM:
            info = {GL_R8, GL_RED, GL_UNSIGNED_BYTE, 1, false, false, false};
            break;
        case RHI_FORMAT_R8_SNORM:
            info = {GL_R8_SNORM, GL_RED, GL_BYTE, 1, false, false, false};
            break;
        case RHI_FORMAT_R8_UINT:
            info = {GL_R8UI, GL_RED_INTEGER, GL_UNSIGNED_BYTE, 1, false, false, false};
            break;
        case RHI_FORMAT_RG8_UNORM:
            info = {GL_RG8, GL_RG, GL_UNSIGNED_BYTE, 2, false, false, false};
            break;
        case RHI_FORMAT_RG8_SNORM:
            info = {GL_RG8_SNORM, GL_RG, GL_BYTE, 2, false, false, false};
            break;
        case RHI_FORMAT_RG8_UINT:
            info = {GL_RG8UI, GL_RG_INTEGER, GL_UNSIGNED_BYTE, 2, false, false, false};
            break;
        case RHI_FORMAT_RGBA8_UNORM:
            info = {GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, 4, false, false, false};
            break;
        case RHI_FORMAT_RGBA8_SRGB:
            info = {GL_SRGB8_ALPHA8, GL_RGBA, GL_UNSIGNED_BYTE, 4, false, false, true};
            break;
        case RHI_FORMAT_BGRA8_UNORM:
            info = {GL_RGBA8, GL_BGRA, GL_UNSIGNED_BYTE, 4, false, true, false};
            break;
        case RHI_FORMAT_BGRA8_SRGB:
            info = {GL_SRGB8_ALPHA8, GL_BGRA, GL_UNSIGNED_BYTE, 4, false, true, true};
            break;
        case RHI_FORMAT_RGBA16_UNORM:
            info = {GL_RGBA16, GL_RGBA, GL_UNSIGNED_SHORT, 8, false, false, false};
            break;
        case RHI_FORMAT_RGBA16_FLOAT:
            info = {GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, 8, false, false, false};
            break;
        case RHI_FORMAT_R32_FLOAT:
            info = {GL_R32F, GL_RED, GL_FLOAT, 4, false, false, false};
            break;
        case RHI_FORMAT_RG16_FLOAT:
            info = {GL_RG16F, GL_RG, GL_HALF_FLOAT, 4, false, false, false};
            break;
        case RHI_FORMAT_RGBA32_FLOAT:
            info = {GL_RGBA32F, GL_RGBA, GL_FLOAT, 16, false, false, false};
            break;
        case RHI_FORMAT_D32_FLOAT:
            info = {GL_DEPTH_COMPONENT32F, GL_DEPTH_COMPONENT, GL_FLOAT, 4, true, false, false};
            break;
        case RHI_FORMAT_D24_UNORM_S8_UINT:
            info = {GL_DEPTH24_STENCIL8, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, 4, true,
                    false, false};
            break;
        default:
            return false;
    }
    *out = info;
    return true;
}

uint32_t gl_format_bytes(uint32_t format) {
    GlFormatInfo info{};
    return gl_format_info(format, &info) ? info.bytes_per_pixel : 0u;
}

GlResource::GlResource(GlDevice* device, uint32_t kind) : device_(device), kind_(kind) {
    info_.struct_size = sizeof(rhi_resource_info_t);
    info_.kind = kind;
}

GlResource::~GlResource() {
    if (device_ == nullptr) {
        return;
    }
    GlContextScope scope(&device_->context());
    if (!scope.ok()) {
        return;
    }
    if (fbo_ != 0) {
        glDeleteFramebuffers(1, &fbo_);
    }
    if (sampler_ != 0) {
        glDeleteSamplers(1, &sampler_);
    }
    if (texture_ != 0) {
        glDeleteTextures(1, &texture_);
    }
    if (buffer_ != 0) {
        glDeleteBuffers(1, &buffer_);
    }
}

base::Status GlResource::map(uint64_t offset, uint64_t size, void** out_ptr) {
    if ((usage_ & RHI_USAGE_HOST_MAPPED) == 0u || buffer_ == 0) {
        return make_status(RHI_ERR_UNSUPPORTED, "gl: resource is not host mapped");
    }
    if (mapped_) {
        return base::Status::error(base::ErrorCode::kAlreadyExists, "buffer is already mapped");
    }
    if (out_ptr == nullptr) {
        return base::Status::error(base::ErrorCode::kInvalidArgument, "out_ptr is null");
    }
    GlContextScope scope(&device_->context());
    if (!scope.ok()) {
        return make_status(RHI_ERR_BACKEND, "gl: failed to make context current");
    }
    glBindBuffer(GL_ARRAY_BUFFER, buffer_);
    void* ptr = glMapBufferRange(GL_ARRAY_BUFFER, static_cast<GLintptr>(offset),
                                 static_cast<GLsizeiptr>(size),
                                 GL_MAP_READ_BIT | GL_MAP_WRITE_BIT);
    if (ptr == nullptr) {
        return gl_error_status("glMapBufferRange");
    }
    mapped_ = true;
    *out_ptr = ptr;
    return base::Status::success();
}

void GlResource::unmap() {
    if (!mapped_ || buffer_ == 0 || device_ == nullptr) {
        return;
    }
    GlContextScope scope(&device_->context());
    if (!scope.ok()) {
        return;
    }
    glBindBuffer(GL_ARRAY_BUFFER, buffer_);
    glUnmapBuffer(GL_ARRAY_BUFFER);
    mapped_ = false;
}

base::Status GlResource::bindless_write(uint32_t /*slot*/, uint32_t /*kind*/) {
    return make_status(RHI_ERR_UNSUPPORTED, "gl: bindless is not supported");
}

base::Status GlResource::export_external(uint32_t /*handle_type*/,
                                         rhi_external_memory_desc_t* /*out*/) {
    return make_status(RHI_ERR_UNSUPPORTED, "gl: external texture export unsupported");
}

base::Result<BackendMemoryRequirements> GlDevice::texture_memory_requirements(
    const rhi_texture_desc_t& desc) {
    GlFormatInfo format{};
    if (!gl_format_info(desc.format, &format)) {
        return make_status(RHI_ERR_UNSUPPORTED, "gl: unsupported texture format");
    }
    if (desc.sample_count != 1) {
        return make_status(RHI_ERR_UNSUPPORTED, "gl: multisample textures are not supported");
    }
    BackendMemoryRequirements out{};
    out.size = mip_chain_bytes(desc.width, desc.height, desc.depth, desc.array_layers,
                               desc.mip_levels, format.bytes_per_pixel);
    out.alignment = 1;
    out.memory_type = RHI_MEMORY_DEVICE_LOCAL;
    return out;
}

base::Result<BackendMemoryRequirements> GlDevice::buffer_memory_requirements(
    const rhi_buffer_desc_t& desc) {
    BackendMemoryRequirements out{};
    out.size = desc.size;
    out.alignment = 1;
    out.memory_type = (desc.memory_type == RHI_MEMORY_HOST_VISIBLE ||
                       (desc.usage & RHI_USAGE_HOST_MAPPED) != 0u)
                          ? RHI_MEMORY_HOST_VISIBLE
                          : RHI_MEMORY_DEVICE_LOCAL;
    return out;
}

base::Result<std::unique_ptr<BackendResource>> GlDevice::create_texture(
    const rhi_texture_desc_t& desc, BackendMemory* alias_memory, uint64_t /*offset*/) {
    if (alias_memory != nullptr) {
        return make_status(RHI_ERR_UNSUPPORTED, "gl: memory aliasing unsupported");
    }
    GlFormatInfo format{};
    if (!gl_format_info(desc.format, &format)) {
        return make_status(RHI_ERR_UNSUPPORTED, "gl: unsupported texture format");
    }
    if (desc.sample_count != 1) {
        return make_status(RHI_ERR_UNSUPPORTED, "gl: multisample textures are not supported");
    }
    if (desc.depth > 1 && desc.array_layers > 1) {
        return make_status(RHI_ERR_UNSUPPORTED,
                           "gl: combined 3D/array textures are not supported");
    }
    GlContextScope scope(&context_);
    if (!scope.ok()) {
        return make_status(RHI_ERR_BACKEND, "gl: failed to make context current");
    }
    GLuint texture = 0;
    glGenTextures(1, &texture);
    if (texture == 0) {
        return make_status(RHI_ERR_BACKEND, "gl: glGenTextures failed");
    }
    GLenum target = GL_TEXTURE_2D;
    if (desc.depth > 1) {
        target = GL_TEXTURE_3D;
    } else if (desc.array_layers > 1) {
        target = GL_TEXTURE_2D_ARRAY;
    }
    glBindTexture(target, texture);
    glTexParameteri(target, GL_TEXTURE_BASE_LEVEL, 0);
    glTexParameteri(target, GL_TEXTURE_MAX_LEVEL, static_cast<GLint>(desc.mip_levels - 1));
    glTexParameteri(target, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    if (desc.depth > 1) {
        glTexStorage3D(target, static_cast<GLsizei>(desc.mip_levels), format.internal_format,
                       static_cast<GLsizei>(desc.width), static_cast<GLsizei>(desc.height),
                       static_cast<GLsizei>(desc.depth));
    } else if (desc.array_layers > 1) {
        glTexStorage3D(target, static_cast<GLsizei>(desc.mip_levels), format.internal_format,
                       static_cast<GLsizei>(desc.width), static_cast<GLsizei>(desc.height),
                       static_cast<GLsizei>(desc.array_layers));
    } else {
        glTexStorage2D(target, static_cast<GLsizei>(desc.mip_levels), format.internal_format,
                       static_cast<GLsizei>(desc.width), static_cast<GLsizei>(desc.height));
    }
    base::Status status = gl_error_status("glTexStorage");
    if (!status.ok()) {
        glDeleteTextures(1, &texture);
        return status;
    }

    GLuint fbo = 0;
    if ((desc.usage & RHI_USAGE_COLOR_ATTACHMENT) != 0u) {
        if (format.depth) {
            glDeleteTextures(1, &texture);
            return make_status(RHI_ERR_UNSUPPORTED,
                               "gl: depth format cannot be a color attachment");
        }
        glGenFramebuffers(1, &fbo);
        if (fbo == 0) {
            glDeleteTextures(1, &texture);
            return make_status(RHI_ERR_BACKEND, "gl: glGenFramebuffers failed");
        }
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        if (target == GL_TEXTURE_2D) {
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
        } else if (target == GL_TEXTURE_2D_ARRAY) {
            glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, texture, 0, 0);
        } else {
            glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, texture, 0, 0);
        }
        const GLenum fbo_status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        if (fbo_status != GL_FRAMEBUFFER_COMPLETE) {
            glDeleteFramebuffers(1, &fbo);
            glDeleteTextures(1, &texture);
            return make_status(RHI_ERR_BACKEND,
                               "gl: render target framebuffer is incomplete");
        }
    }

    auto resource = std::make_unique<GlResource>(this, RHI_RESOURCE_TEXTURE);
    resource->texture_ = texture;
    resource->fbo_ = fbo;
    resource->target_ = target;
    resource->gl_internal_format_ = format.internal_format;
    resource->read_format_ = format.format;
    resource->read_type_ = format.type;
    resource->format_ = desc.format;
    resource->usage_ = desc.usage;
    resource->flags_ = desc.flags;
    resource->width_ = desc.width;
    resource->height_ = desc.height;
    resource->depth_ = desc.depth;
    resource->sample_count_ = desc.sample_count;
    resource->is_bgr_ = format.bgr;
    resource->is_srgb_ = format.srgb;
    resource->size_bytes_ =
        mip_chain_bytes(desc.width, desc.height, desc.depth, desc.array_layers, desc.mip_levels,
                        format.bytes_per_pixel);
    resource->info_.kind = RHI_RESOURCE_TEXTURE;
    resource->info_.size_bytes = resource->size_bytes_;
    resource->info_.format = desc.format;
    resource->info_.width = desc.width;
    resource->info_.height = desc.height;
    resource->info_.depth = desc.depth;
    resource->info_.plane_group = desc.plane_group;
    std::unique_ptr<BackendResource> out = std::move(resource);
    return out;
}

base::Result<std::unique_ptr<BackendResource>> GlDevice::create_buffer(
    const rhi_buffer_desc_t& desc, BackendMemory* alias_memory, uint64_t /*offset*/) {
    if (alias_memory != nullptr) {
        return make_status(RHI_ERR_UNSUPPORTED, "gl: memory aliasing unsupported");
    }
    GlContextScope scope(&context_);
    if (!scope.ok()) {
        return make_status(RHI_ERR_BACKEND, "gl: failed to make context current");
    }
    GLuint buffer = 0;
    glGenBuffers(1, &buffer);
    if (buffer == 0) {
        return make_status(RHI_ERR_BACKEND, "gl: glGenBuffers failed");
    }
    glBindBuffer(GL_ARRAY_BUFFER, buffer);
    const GLenum usage = (desc.memory_type == RHI_MEMORY_HOST_VISIBLE ||
                          (desc.usage & RHI_USAGE_HOST_MAPPED) != 0u)
                             ? GL_DYNAMIC_DRAW
                             : GL_STATIC_DRAW;
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(desc.size), nullptr, usage);
    base::Status status = gl_error_status("glBufferData");
    if (!status.ok()) {
        glDeleteBuffers(1, &buffer);
        return status;
    }
    auto resource = std::make_unique<GlResource>(this, RHI_RESOURCE_BUFFER);
    resource->buffer_ = buffer;
    resource->usage_ = desc.usage;
    resource->size_bytes_ = desc.size;
    resource->info_.kind = RHI_RESOURCE_BUFFER;
    resource->info_.size_bytes = desc.size;
    std::unique_ptr<BackendResource> out = std::move(resource);
    return out;
}

base::Result<std::unique_ptr<BackendResource>> GlDevice::create_sampler(
    const rhi_sampler_desc_t& desc) {
    GlContextScope scope(&context_);
    if (!scope.ok()) {
        return make_status(RHI_ERR_BACKEND, "gl: failed to make context current");
    }
    GLuint sampler = 0;
    glGenSamplers(1, &sampler);
    if (sampler == 0) {
        return make_status(RHI_ERR_BACKEND, "gl: glGenSamplers failed");
    }
    glSamplerParameteri(sampler, GL_TEXTURE_MIN_FILTER, static_cast<GLint>(to_gl_filter(desc.min_filter)));
    glSamplerParameteri(sampler, GL_TEXTURE_MAG_FILTER, static_cast<GLint>(to_gl_filter(desc.mag_filter)));
    glSamplerParameteri(sampler, GL_TEXTURE_WRAP_S, static_cast<GLint>(to_gl_address(desc.address_u)));
    glSamplerParameteri(sampler, GL_TEXTURE_WRAP_T, static_cast<GLint>(to_gl_address(desc.address_v)));
    glSamplerParameteri(sampler, GL_TEXTURE_WRAP_R, static_cast<GLint>(to_gl_address(desc.address_w)));
    GLint max_aniso = 1;
    glGetIntegerv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &max_aniso);
    if (max_aniso < 1) {
        max_aniso = 1;
    }
    const GLint anisotropy = desc.anisotropy > 1
                                 ? static_cast<GLint>(std::min<uint32_t>(desc.anisotropy,
                                                                        static_cast<uint32_t>(max_aniso)))
                                 : 1;
    glSamplerParameteri(sampler, GL_TEXTURE_MAX_ANISOTROPY_EXT, anisotropy);
    glSamplerParameterf(sampler, GL_TEXTURE_LOD_BIAS, desc.lod_bias);
    glSamplerParameterf(sampler, GL_TEXTURE_MIN_LOD, desc.min_lod);
    glSamplerParameterf(sampler, GL_TEXTURE_MAX_LOD, desc.max_lod);
    base::Status status = gl_error_status("glSamplerParameter");
    if (!status.ok()) {
        glDeleteSamplers(1, &sampler);
        return status;
    }
    auto resource = std::make_unique<GlResource>(this, RHI_RESOURCE_UNKNOWN);
    resource->sampler_ = sampler;
    resource->info_.kind = RHI_RESOURCE_UNKNOWN;
    std::unique_ptr<BackendResource> out = std::move(resource);
    return out;
}

base::Result<std::unique_ptr<BackendResource>> GlDevice::import_texture(
    const rhi_external_memory_desc_t& /*desc*/, uint32_t /*usage*/, uint32_t /*color_space*/) {
    return make_status(RHI_ERR_UNSUPPORTED, "gl: external texture import unsupported");
}

base::Result<std::unique_ptr<BackendMemory>> GlDevice::create_memory(
    const rhi_memory_desc_t& /*desc*/) {
    return make_status(RHI_ERR_UNSUPPORTED, "gl: explicit memory objects are unsupported");
}

void GlDevice::make_aliasable(BackendMemory* /*memory*/, uint64_t /*offset*/, uint64_t /*size*/) {}

}  // namespace rookie::rhi::gl
