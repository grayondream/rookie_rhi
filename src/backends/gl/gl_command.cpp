#include "backends/gl/gl_internal.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "rhi_status_bridge.h"

namespace rookie::rhi::gl {
namespace {

void format_to_vertex_attrib(uint32_t format, GLint* components, GLenum* type, GLboolean* normalized) {
    *normalized = GL_FALSE;
    switch (format) {
        case RHI_VERTEX_FORMAT_FLOAT2:
            *components = 2;
            *type = GL_FLOAT;
            break;
        case RHI_VERTEX_FORMAT_FLOAT3:
            *components = 3;
            *type = GL_FLOAT;
            break;
        case RHI_VERTEX_FORMAT_FLOAT4:
            *components = 4;
            *type = GL_FLOAT;
            break;
        case RHI_VERTEX_FORMAT_UBYTE4_UNORM:
            *components = 4;
            *type = GL_UNSIGNED_BYTE;
            *normalized = GL_TRUE;
            break;
        default:
            *components = 0;
            *type = GL_FLOAT;
            break;
    }
}

bool bind_vao_for_draw(GlResource* vertex_buffer, uint64_t vertex_offset, GlPipeline* pipeline,
                       GlResource* index_buffer) {
    if (pipeline == nullptr || vertex_buffer == nullptr || pipeline->vao_ == 0 ||
        vertex_buffer->buffer_ == 0) {
        return false;
    }
    glBindVertexArray(pipeline->vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vertex_buffer->buffer_);
    for (const rhi_vertex_attribute_desc_t& attribute : pipeline->attributes_) {
        GLint components = 0;
        GLenum type = GL_FLOAT;
        GLboolean normalized = GL_FALSE;
        format_to_vertex_attrib(attribute.format, &components, &type, &normalized);
        if (components == 0) {
            continue;
        }
        glEnableVertexAttribArray(attribute.location);
        const uintptr_t offset = static_cast<uintptr_t>(vertex_offset + attribute.offset);
        glVertexAttribPointer(attribute.location, components, type, normalized,
                              static_cast<GLsizei>(pipeline->vertex_stride_),
                              reinterpret_cast<const void*>(offset));
    }
    if (index_buffer != nullptr && index_buffer->buffer_ != 0) {
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, index_buffer->buffer_);
    }
    return true;
}

GLenum to_gl_compare_op(uint32_t op) {
    switch (op) {
        case RHI_COMPARE_NEVER:
            return GL_NEVER;
        case RHI_COMPARE_LESS:
            return GL_LESS;
        case RHI_COMPARE_EQUAL:
            return GL_EQUAL;
        case RHI_COMPARE_LESS_EQUAL:
            return GL_LEQUAL;
        case RHI_COMPARE_GREATER:
            return GL_GREATER;
        case RHI_COMPARE_NOT_EQUAL:
            return GL_NOTEQUAL;
        case RHI_COMPARE_GREATER_EQUAL:
            return GL_GEQUAL;
        case RHI_COMPARE_ALWAYS:
        default:
            return GL_ALWAYS;
    }
}

base::Status check_gl_error(const char* call) {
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

base::Status apply_compute_bindings(
    GlPipeline* pipeline, const std::array<GlResource*, 64>& textures,
    const std::array<GlResource*, 32>& samplers,
    const std::array<GlResource*, RHI_BINDING_UBO_BASE + RHI_BINDING_SLOTS_PER_CLASS>& buffers) {
    if (pipeline == nullptr || !pipeline->is_compute()) {
        return make_status(RHI_ERR_VALIDATION, "gl: dispatch requires a compute pipeline");
    }
    for (uint32_t slot = 0; slot < 64; ++slot) {
        const int32_t unit = pipeline->sampled_texture_units_[slot];
        if (unit >= 0) {
            GlResource* texture = textures[slot];
            if (texture == nullptr || texture->texture_ == 0) {
                return make_status(RHI_ERR_VALIDATION,
                                   "gl: compute sampled texture binding is not set");
            }
            if ((texture->usage_ & RHI_USAGE_SAMPLED) == 0u) {
                return make_status(RHI_ERR_VALIDATION,
                                   "gl: compute sampled texture usage is invalid");
            }
            glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
            glBindTexture(texture->target_, texture->texture_);
        }
        const int32_t image_unit = pipeline->storage_image_units_[slot];
        if (image_unit >= 0) {
            GlResource* texture = textures[slot];
            if (texture == nullptr || texture->texture_ == 0) {
                return make_status(RHI_ERR_VALIDATION,
                                   "gl: compute storage image binding is not set");
            }
            if ((texture->usage_ & RHI_USAGE_STORAGE) == 0u) {
                return make_status(RHI_ERR_VALIDATION,
                                   "gl: compute storage image usage is invalid");
            }
            glBindImageTexture(static_cast<GLuint>(image_unit), texture->texture_, 0, GL_FALSE, 0,
                               GL_READ_WRITE, texture->gl_internal_format_);
        }
        const int32_t binding = pipeline->buffer_bindings_[slot];
        if (binding >= 0) {
            GlResource* buffer = buffers[slot];
            if (buffer == nullptr || buffer->buffer_ == 0) {
                return make_status(RHI_ERR_VALIDATION,
                                   "gl: compute storage buffer binding is not set");
            }
            if ((buffer->usage_ & RHI_USAGE_STORAGE) == 0u) {
                return make_status(RHI_ERR_VALIDATION,
                                   "gl: compute storage buffer usage is invalid");
            }
            glBindBufferBase(GL_SHADER_STORAGE_BUFFER, static_cast<GLuint>(binding),
                             buffer->buffer_);
        }
    }
    for (uint32_t slot = RHI_BINDING_UBO_BASE;
         slot < RHI_BINDING_UBO_BASE + RHI_BINDING_SLOTS_PER_CLASS; ++slot) {
        const int32_t binding = pipeline->buffer_bindings_[slot];
        if (binding < 0) {
            continue;
        }
        GlResource* buffer = buffers[slot];
        if (buffer == nullptr || buffer->buffer_ == 0) {
            return make_status(RHI_ERR_VALIDATION,
                               "gl: compute uniform buffer binding is not set");
        }
        if ((buffer->usage_ & RHI_USAGE_UNIFORM) == 0u) {
            return make_status(RHI_ERR_VALIDATION,
                               "gl: compute uniform buffer usage is invalid");
        }
        glBindBufferBase(GL_UNIFORM_BUFFER, static_cast<GLuint>(binding), buffer->buffer_);
    }
    for (uint32_t slot = 0; slot < 32; ++slot) {
        if (pipeline->sampler_texture_units_[slot].empty()) {
            continue;
        }
        GlResource* sampler = samplers[slot];
        if (sampler == nullptr || sampler->sampler_ == 0) {
            return make_status(RHI_ERR_VALIDATION,
                               "gl: compute sampler binding is not set");
        }
        for (GLuint unit : pipeline->sampler_texture_units_[slot]) {
            glBindSampler(unit, sampler->sampler_);
        }
    }
    return base::Status::success();
}

}  // namespace

GlCommandList::GlCommandList(GlDevice* device, uint32_t queue_type)
    : device_(device), queue_type_(queue_type) {}

GlCommandList::~GlCommandList() = default;

base::Status GlCommandList::begin() {
    commands_.clear();
    waits_.clear();
    signals_.clear();
    recording_ = true;
    return base::Status::success();
}

base::Status GlCommandList::end() {
    if (!recording_) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "gl: command list is not recording");
    }
    recording_ = false;
    return base::Status::success();
}

base::Status GlCommandList::reset() {
    commands_.clear();
    waits_.clear();
    signals_.clear();
    recording_ = false;
    return base::Status::success();
}

void GlCommandList::wait_timeline(BackendTimeline* timeline, uint64_t value) {
    if (timeline != nullptr) {
        waits_.push_back({timeline, value});
    }
}

void GlCommandList::signal_timeline(BackendTimeline* timeline, uint64_t value) {
    if (timeline != nullptr) {
        signals_.push_back({timeline, value});
    }
}

void GlCommandList::barrier(const BackendBarrierOp& op) {
    if (!recording_) {
        return;
    }
    Command command{};
    command.type = Command::Type::Barrier;
    command.resource = op.resource;
    commands_.push_back(std::move(command));
}

void GlCommandList::set_bindless_indices(BackendResource* /*index_buffer*/, uint64_t /*offset*/,
                                         uint32_t /*root_constant_offset*/) {}

void GlCommandList::bind_texture(uint32_t slot, BackendResource* resource) {
    if (!recording_) {
        return;
    }
    Command command{};
    command.type = Command::Type::BindTexture;
    command.a = slot;
    command.resource = resource;
    commands_.push_back(std::move(command));
}

void GlCommandList::bind_sampler(uint32_t slot, BackendResource* resource) {
    if (!recording_) {
        return;
    }
    Command command{};
    command.type = Command::Type::BindSampler;
    command.a = slot;
    command.resource = resource;
    commands_.push_back(std::move(command));
}

void GlCommandList::bind_buffer(uint32_t slot, BackendResource* resource) {
    if (!recording_) {
        return;
    }
    Command command{};
    command.type = Command::Type::BindBuffer;
    command.a = slot;
    command.resource = resource;
    commands_.push_back(std::move(command));
}

base::Status GlCommandList::execute_indirect(BackendResource* commands, uint64_t commands_offset,
                                             BackendResource* /*count*/, uint64_t /*count_offset*/,
                                             uint32_t /*max_count*/, uint32_t command_type) {
    if (!recording_) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "gl: command list is not recording");
    }
    if (command_type != RHI_INDIRECT_COMMAND_DISPATCH) {
        return base::Status::success();
    }
    if (commands == nullptr) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "gl: indirect dispatch buffer is null");
    }
    Command command{};
    command.type = Command::Type::DispatchIndirect;
    command.resource = commands;
    command.offset = commands_offset;
    commands_.push_back(std::move(command));
    return base::Status::success();
}

void GlCommandList::write_timestamp(BackendQueryPool* pool, uint32_t index) {
    if (!recording_) {
        return;
    }
    Command command{};
    command.type = Command::Type::WriteTimestamp;
    command.query_pool = pool;
    command.a = index;
    commands_.push_back(std::move(command));
}

void GlCommandList::begin_marker(const char* name, uint32_t color) {
    if (!recording_) {
        return;
    }
    Command command{};
    command.type = Command::Type::BeginMarker;
    command.text = name != nullptr ? name : "";
    command.color = color;
    commands_.push_back(std::move(command));
}

void GlCommandList::end_marker() {
    if (!recording_) {
        return;
    }
    Command command{};
    command.type = Command::Type::EndMarker;
    commands_.push_back(std::move(command));
}

void GlCommandList::marker_msg(const char* msg, uint32_t color) {
    if (!recording_) {
        return;
    }
    Command command{};
    command.type = Command::Type::MarkerMsg;
    command.text = msg != nullptr ? msg : "";
    command.color = color;
    commands_.push_back(std::move(command));
}

void GlCommandList::begin_render(BackendResource* color_texture, BackendResource* depth_texture,
                                 uint32_t load_op, const float clear_color[4],
                                 uint32_t depth_load_op, float clear_depth,
                                 uint32_t clear_stencil, uint32_t width, uint32_t height) {
    if (!recording_ || color_texture == nullptr) {
        return;
    }
    Command command{};
    command.type = Command::Type::BeginRender;
    command.resource = color_texture;
    command.resource2 = depth_texture;
    command.a = load_op;
    command.b = width;
    command.c = height;
    command.d = depth_load_op;
    command.clear_depth = clear_depth;
    command.clear_stencil = clear_stencil;
    if (clear_color != nullptr) {
        std::memcpy(command.clear, clear_color, sizeof(command.clear));
    }
    commands_.push_back(std::move(command));
}

void GlCommandList::end_render() {
    if (!recording_) {
        return;
    }
    Command command{};
    command.type = Command::Type::EndRender;
    commands_.push_back(std::move(command));
}

void GlCommandList::set_viewport(const rhi_viewport_t& viewport) {
    if (!recording_) {
        return;
    }
    Command command{};
    command.type = Command::Type::SetViewport;
    command.f[0] = viewport.x;
    command.f[1] = viewport.y;
    command.f[2] = viewport.width;
    command.f[3] = viewport.height;
    command.f[4] = viewport.min_depth;
    command.f[5] = viewport.max_depth;
    commands_.push_back(std::move(command));
}

void GlCommandList::set_scissor(const rhi_scissor_t& scissor) {
    if (!recording_) {
        return;
    }
    Command command{};
    command.type = Command::Type::SetScissor;
    command.i[0] = scissor.x;
    command.i[1] = scissor.y;
    command.i[2] = static_cast<int32_t>(scissor.width);
    command.i[3] = static_cast<int32_t>(scissor.height);
    commands_.push_back(std::move(command));
}

void GlCommandList::bind_pipeline(BackendPipeline* pipeline) {
    if (!recording_ || pipeline == nullptr) {
        return;
    }
    Command command{};
    command.type = Command::Type::BindPipeline;
    command.pipeline = pipeline;
    commands_.push_back(std::move(command));
}

void GlCommandList::bind_vertex_buffer(BackendResource* buffer, uint64_t offset) {
    if (!recording_ || buffer == nullptr) {
        return;
    }
    Command command{};
    command.type = Command::Type::BindVertexBuffer;
    command.resource = buffer;
    command.offset = offset;
    commands_.push_back(std::move(command));
}

void GlCommandList::bind_index_buffer(BackendResource* buffer, uint64_t offset,
                                      uint32_t index_type) {
    if (!recording_ || buffer == nullptr) {
        return;
    }
    Command command{};
    command.type = Command::Type::BindIndexBuffer;
    command.resource = buffer;
    command.offset = offset;
    command.a = index_type;
    commands_.push_back(std::move(command));
}

void GlCommandList::push_constants(uint32_t stage_mask, uint32_t offset, uint32_t size,
                                   const void* data) {
    if (!recording_ || data == nullptr || size == 0 ||
        size > RHI_PIPELINE_PUSH_CONSTANT_MAX_SIZE) {
        return;
    }
    Command command{};
    command.type = Command::Type::PushConstants;
    command.a = stage_mask;
    command.b = offset;
    command.c = size;
    std::memcpy(command.push_data.data(), data, size);
    commands_.push_back(std::move(command));
}

void GlCommandList::draw(uint32_t vertex_count, uint32_t instance_count, uint32_t first_vertex,
                         uint32_t first_instance) {
    if (!recording_) {
        return;
    }
    Command command{};
    command.type = Command::Type::Draw;
    command.a = vertex_count;
    command.b = instance_count;
    command.c = first_vertex;
    command.d = first_instance;
    commands_.push_back(std::move(command));
}

void GlCommandList::draw_indexed(uint32_t index_count, uint32_t instance_count,
                                 uint32_t first_index, int32_t vertex_offset,
                                 uint32_t first_instance) {
    if (!recording_) {
        return;
    }
    Command command{};
    command.type = Command::Type::DrawIndexed;
    command.a = index_count;
    command.b = instance_count;
    command.c = first_index;
    command.si = vertex_offset;
    command.d = first_instance;
    commands_.push_back(std::move(command));
}

base::Status GlCommandList::dispatch(uint32_t group_count_x, uint32_t group_count_y,
                                     uint32_t group_count_z) {
    if (!recording_) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "gl: command list is not recording");
    }
    Command command{};
    command.type = Command::Type::Dispatch;
    command.a = group_count_x;
    command.b = group_count_y;
    command.c = group_count_z;
    commands_.push_back(std::move(command));
    return base::Status::success();
}

void GlCommandList::copy_texture_to_buffer(BackendResource* texture, BackendResource* buffer,
                                           uint64_t buffer_offset) {
    if (!recording_ || texture == nullptr || buffer == nullptr) {
        return;
    }
    Command command{};
    command.type = Command::Type::CopyTextureToBuffer;
    command.resource = texture;
    command.resource2 = buffer;
    command.offset = buffer_offset;
    commands_.push_back(std::move(command));
}

base::Status replay_gl_command_list(GlDevice* device, GlCommandList* cmd) {
    if (device == nullptr || cmd == nullptr) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "gl: invalid command list replay");
    }
    GlPipeline* current_pipeline = nullptr;
    GlResource* vertex_buffer = nullptr;
    uint64_t vertex_offset = 0;
    GlResource* index_buffer = nullptr;
    uint64_t index_offset = 0;
    uint32_t index_type = RHI_INDEX_TYPE_UINT16;
    bool in_render = false;
    GlResource* active_depth = nullptr;
    GLenum active_depth_attachment = 0;
    std::array<GlResource*, 64> bound_textures{};
    std::array<GlResource*, RHI_BINDING_UBO_BASE + RHI_BINDING_SLOTS_PER_CLASS> bound_buffers{};
    std::array<GlResource*, 32> bound_samplers{};

    for (const GlCommandList::Command& command : cmd->commands_) {
        switch (command.type) {
            case GlCommandList::Command::Type::Barrier:
                glMemoryBarrier(GL_ALL_BARRIER_BITS);
                break;
            case GlCommandList::Command::Type::BindTexture: {
                auto* texture = static_cast<GlResource*>(command.resource);
                if (command.a < bound_textures.size()) {
                    bound_textures[command.a] = texture;
                }
                if (command.a < RHI_BINDING_UAV_BASE) {
                    glActiveTexture(GL_TEXTURE0 + command.a);
                    if (texture != nullptr && texture->texture_ != 0) {
                        glBindTexture(texture->target_, texture->texture_);
                    } else {
                        glBindTexture(GL_TEXTURE_2D, 0);
                    }
                }
                break;
            }
            case GlCommandList::Command::Type::BindSampler: {
                auto* sampler = static_cast<GlResource*>(command.resource);
                if (command.a < bound_samplers.size()) {
                    bound_samplers[command.a] = sampler;
                }
                if (current_pipeline == nullptr || !current_pipeline->is_compute()) {
                    glBindSampler(command.a, sampler != nullptr ? sampler->sampler_ : 0);
                }
                break;
            }
            case GlCommandList::Command::Type::BindBuffer: {
                auto* buffer = static_cast<GlResource*>(command.resource);
                if (command.a < bound_buffers.size()) {
                    bound_buffers[command.a] = buffer;
                }
                if (command.a < RHI_BINDING_UAV_BASE && current_pipeline != nullptr &&
                    !current_pipeline->is_compute()) {
                    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, command.a,
                                     buffer != nullptr ? buffer->buffer_ : 0);
                }
                break;
            }
            case GlCommandList::Command::Type::WriteTimestamp: {
                auto* pool = static_cast<GlQueryPool*>(command.query_pool);
                if (pool != nullptr && pool->queries_ != nullptr &&
                    command.a < pool->capacity_) {
                    glQueryCounter(pool->queries_[command.a], GL_TIMESTAMP);
                }
                break;
            }
            case GlCommandList::Command::Type::BeginMarker:
                if (device->khr_debug()) {
                    glPushDebugGroup(GL_DEBUG_SOURCE_APPLICATION, 0, -1, command.text.c_str());
                }
                break;
            case GlCommandList::Command::Type::EndMarker:
                if (device->khr_debug()) {
                    glPopDebugGroup();
                }
                break;
            case GlCommandList::Command::Type::MarkerMsg:
                if (device->khr_debug()) {
                    glDebugMessageInsert(GL_DEBUG_SOURCE_APPLICATION, GL_DEBUG_TYPE_MARKER, 0,
                                         GL_DEBUG_SEVERITY_NOTIFICATION, -1,
                                         command.text.c_str());
                }
                break;
            case GlCommandList::Command::Type::BeginRender: {
                auto* target = static_cast<GlResource*>(command.resource);
                if (target == nullptr || target->fbo_ == 0) {
                    return make_status(RHI_ERR_BACKEND,
                                       "gl: render target has no framebuffer");
                }
                glBindFramebuffer(GL_FRAMEBUFFER, target->fbo_);
                auto* depth = static_cast<GlResource*>(command.resource2);
                if (depth != nullptr && depth->texture_ != 0) {
                    active_depth = depth;
                    active_depth_attachment =
                        depth->format_ == RHI_FORMAT_D24_UNORM_S8_UINT
                            ? GL_DEPTH_STENCIL_ATTACHMENT
                            : GL_DEPTH_ATTACHMENT;
                    if (depth->target_ == GL_TEXTURE_2D) {
                        glFramebufferTexture2D(GL_FRAMEBUFFER, active_depth_attachment,
                                               GL_TEXTURE_2D, depth->texture_, 0);
                    } else {
                        glFramebufferTextureLayer(GL_FRAMEBUFFER, active_depth_attachment,
                                                  depth->target_, depth->texture_, 0);
                    }
                    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
                        return make_status(RHI_ERR_BACKEND,
                                           "gl: depth framebuffer attachment is incomplete");
                    }
                }
                glViewport(0, 0, static_cast<GLsizei>(command.b),
                           static_cast<GLsizei>(command.c));
                glScissor(0, 0, static_cast<GLsizei>(command.b),
                          static_cast<GLsizei>(command.c));
                glEnable(GL_SCISSOR_TEST);
                if (target->is_srgb_) {
                    glEnable(GL_FRAMEBUFFER_SRGB);
                } else {
                    glDisable(GL_FRAMEBUFFER_SRGB);
                }
                glDisable(GL_DEPTH_TEST);
                glDisable(GL_BLEND);
                glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
                glDepthMask(GL_TRUE);
                glFrontFace(GL_CCW);
                if (command.a == RHI_LOAD_OP_CLEAR) {
                    glClearColor(command.clear[0], command.clear[1], command.clear[2],
                                 command.clear[3]);
                    glClear(GL_COLOR_BUFFER_BIT);
                }
                if (depth != nullptr && command.d == RHI_LOAD_OP_CLEAR) {
                    glClearDepth(static_cast<GLdouble>(command.clear_depth));
                    glClearStencil(static_cast<GLint>(command.clear_stencil));
                    GLbitfield clear_bits = GL_DEPTH_BUFFER_BIT;
                    if (depth->format_ == RHI_FORMAT_D24_UNORM_S8_UINT) {
                        clear_bits |= GL_STENCIL_BUFFER_BIT;
                    }
                    glClear(clear_bits);
                }
                in_render = true;
                break;
            }
            case GlCommandList::Command::Type::EndRender:
                if (in_render) {
                    if (active_depth != nullptr) {
                        if (active_depth->target_ == GL_TEXTURE_2D) {
                            glFramebufferTexture2D(GL_FRAMEBUFFER, active_depth_attachment,
                                                   GL_TEXTURE_2D, 0, 0);
                        } else {
                            glFramebufferTextureLayer(GL_FRAMEBUFFER, active_depth_attachment,
                                                      active_depth->target_, 0, 0);
                        }
                        active_depth = nullptr;
                    }
                    glDisable(GL_FRAMEBUFFER_SRGB);
                    glDisable(GL_SCISSOR_TEST);
                    glBindFramebuffer(GL_FRAMEBUFFER, 0);
                    in_render = false;
                }
                break;
            case GlCommandList::Command::Type::SetViewport:
                if (in_render) {
                    glViewport(static_cast<GLint>(command.f[0]), static_cast<GLint>(command.f[1]),
                               static_cast<GLsizei>(command.f[2]),
                               static_cast<GLsizei>(command.f[3]));
                    glDepthRange(static_cast<GLdouble>(command.f[4]),
                                 static_cast<GLdouble>(command.f[5]));
                }
                break;
            case GlCommandList::Command::Type::SetScissor:
                if (in_render) {
                    glScissor(command.i[0], command.i[1], command.i[2], command.i[3]);
                }
                break;
            case GlCommandList::Command::Type::BindPipeline: {
                current_pipeline = static_cast<GlPipeline*>(command.pipeline);
                if (current_pipeline != nullptr && current_pipeline->program_ != 0) {
                    glUseProgram(current_pipeline->program_);
                    if (current_pipeline->cull_mode_ == RHI_CULL_NONE) {
                        glDisable(GL_CULL_FACE);
                    } else {
                        glEnable(GL_CULL_FACE);
                        glCullFace(current_pipeline->cull_mode_ == RHI_CULL_FRONT ? GL_FRONT
                                                                                  : GL_BACK);
                        glFrontFace(GL_CCW);
                    }
                    if (current_pipeline->depth_test_enable_ != 0u) {
                        glEnable(GL_DEPTH_TEST);
                        glDepthFunc(to_gl_compare_op(current_pipeline->depth_compare_op_));
                    } else {
                        glDisable(GL_DEPTH_TEST);
                    }
                    glDepthMask(current_pipeline->depth_write_enable_ != 0u ? GL_TRUE
                                                                            : GL_FALSE);
                    if (current_pipeline->push_ubo_ != 0) {
                        glBindBufferBase(GL_UNIFORM_BUFFER, 0, current_pipeline->push_ubo_);
                    }
                }
                break;
            }
            case GlCommandList::Command::Type::BindVertexBuffer:
                vertex_buffer = static_cast<GlResource*>(command.resource);
                vertex_offset = command.offset;
                break;
            case GlCommandList::Command::Type::BindIndexBuffer:
                index_buffer = static_cast<GlResource*>(command.resource);
                index_offset = command.offset;
                index_type = command.a;
                break;
            case GlCommandList::Command::Type::PushConstants: {
                if (current_pipeline == nullptr || current_pipeline->push_ubo_ == 0) {
                    break;
                }
                if (command.b + command.c >
                    sizeof(current_pipeline->push_data_)) {
                    return make_status(RHI_ERR_BACKEND, "gl: push constant overflow");
                }
                std::memcpy(current_pipeline->push_data_.data() + command.b,
                            command.push_data.data(), command.c);
                glBindBuffer(GL_UNIFORM_BUFFER, current_pipeline->push_ubo_);
                glBufferSubData(GL_UNIFORM_BUFFER, static_cast<GLintptr>(command.b),
                                static_cast<GLsizeiptr>(command.c), command.push_data.data());
                glBindBuffer(GL_UNIFORM_BUFFER, 0);
                glBindBufferBase(GL_UNIFORM_BUFFER, 0, current_pipeline->push_ubo_);
                break;
            }
            case GlCommandList::Command::Type::Draw:
                if (in_render && bind_vao_for_draw(vertex_buffer, vertex_offset, current_pipeline,
                                                   nullptr)) {
                    glDrawArraysInstancedBaseInstance(
                        GL_TRIANGLES, static_cast<GLint>(command.c),
                        static_cast<GLsizei>(command.a),
                        static_cast<GLsizei>(command.b), command.d);
                }
                break;
            case GlCommandList::Command::Type::DrawIndexed:
                if (in_render &&
                    bind_vao_for_draw(vertex_buffer, vertex_offset, current_pipeline,
                                      index_buffer) &&
                    index_buffer != nullptr && index_buffer->buffer_ != 0) {
                    const uint32_t index_size =
                        index_type == RHI_INDEX_TYPE_UINT32 ? 4u : 2u;
                    const uint64_t byte_offset =
                        index_offset + static_cast<uint64_t>(command.c) * index_size;
                    const GLenum gl_type =
                        index_type == RHI_INDEX_TYPE_UINT32 ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT;
                    glDrawElementsInstancedBaseVertexBaseInstance(
                        GL_TRIANGLES, static_cast<GLsizei>(command.a), gl_type,
                        reinterpret_cast<const void*>(static_cast<uintptr_t>(byte_offset)),
                        static_cast<GLsizei>(command.b), static_cast<GLint>(command.si),
                        command.d);
                }
                break;
            case GlCommandList::Command::Type::Dispatch: {
                const base::Status bind_status =
                    apply_compute_bindings(current_pipeline, bound_textures, bound_samplers,
                                           bound_buffers);
                if (!bind_status.ok()) {
                    return bind_status;
                }
                glDispatchCompute(command.a, command.b, command.c);
                break;
            }
            case GlCommandList::Command::Type::DispatchIndirect: {
                const base::Status bind_status =
                    apply_compute_bindings(current_pipeline, bound_textures, bound_samplers,
                                           bound_buffers);
                if (!bind_status.ok()) {
                    return bind_status;
                }
                auto* commands = static_cast<GlResource*>(command.resource);
                if (commands == nullptr || commands->buffer_ == 0) {
                    return make_status(RHI_ERR_VALIDATION,
                                       "gl: indirect dispatch commands buffer is invalid");
                }
                glBindBuffer(GL_DISPATCH_INDIRECT_BUFFER, commands->buffer_);
                glDispatchComputeIndirect(static_cast<GLintptr>(command.offset));
                glBindBuffer(GL_DISPATCH_INDIRECT_BUFFER, 0);
                break;
            }
            case GlCommandList::Command::Type::CopyTextureToBuffer: {
                if (in_render) {
                    break;
                }
                auto* texture = static_cast<GlResource*>(command.resource);
                auto* buffer = static_cast<GlResource*>(command.resource2);
                if (texture == nullptr || buffer == nullptr || texture->texture_ == 0 ||
                    buffer->buffer_ == 0) {
                    return make_status(RHI_ERR_BACKEND, "gl: invalid readback resources");
                }
                glPixelStorei(GL_PACK_ALIGNMENT, 1);
                glBindBuffer(GL_PIXEL_PACK_BUFFER, buffer->buffer_);
                const uint64_t remaining =
                    command.offset < buffer->size_bytes_ ? buffer->size_bytes_ - command.offset : 0;
                const uint64_t byte_count =
                    std::min<uint64_t>(remaining, static_cast<uint64_t>(texture->width_) *
                                                       texture->height_ * texture->depth_ *
                                                       gl_format_bytes(texture->format_));
                glGetTextureImage(
                    texture->texture_, 0, texture->read_format_, texture->read_type_,
                    static_cast<GLsizei>(std::min<uint64_t>(byte_count, 0x7FFFFFFFu)),
                    reinterpret_cast<void*>(static_cast<uintptr_t>(command.offset)));
                glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
                break;
            }
        }
    }
    glBindVertexArray(0);
    glUseProgram(0);
    return check_gl_error("command replay");
}

}  // namespace rookie::rhi::gl
