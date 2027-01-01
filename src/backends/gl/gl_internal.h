#pragma once

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "GL/glcorearb.h"
#include "core/backend.h"

namespace rookie::rhi::gl {

class GlDevice;

#define RHI_GL_FUNCTION_LIST(X)                                                                    \
    X(PFNGLGETSTRINGPROC, p_glGetString)                                                             \
    X(PFNGLGETSTRINGIPROC, p_glGetStringi)                                                           \
    X(PFNGLGETINTEGERVPROC, p_glGetIntegerv)                                                         \
    X(PFNGLGETINTEGER64VPROC, p_glGetInteger64v)                                                     \
    X(PFNGLGETERRORPROC, p_glGetError)                                                               \
    X(PFNGLENABLEPROC, p_glEnable)                                                                   \
    X(PFNGLDISABLEPROC, p_glDisable)                                                                 \
    X(PFNGLCLEARCOLORPROC, p_glClearColor)                                                           \
    X(PFNGLCLEARDEPTHPROC, p_glClearDepth)                                                           \
    X(PFNGLCLEARSTENCILPROC, p_glClearStencil)                                                       \
    X(PFNGLCLEARPROC, p_glClear)                                                                     \
    X(PFNGLVIEWPORTPROC, p_glViewport)                                                               \
    X(PFNGLSCISSORPROC, p_glScissor)                                                                 \
    X(PFNGLCOLORMASKPROC, p_glColorMask)                                                             \
    X(PFNGLDEPTHMASKPROC, p_glDepthMask)                                                             \
    X(PFNGLDEPTHFUNCPROC, p_glDepthFunc)                                                             \
    X(PFNGLDEPTHRANGEPROC, p_glDepthRange)                                                           \
    X(PFNGLCLIPCONTROLPROC, p_glClipControl)                                                         \
    X(PFNGLGENBUFFERSPROC, p_glGenBuffers)                                                           \
    X(PFNGLDELETEBUFFERSPROC, p_glDeleteBuffers)                                                     \
    X(PFNGLBINDBUFFERPROC, p_glBindBuffer)                                                           \
    X(PFNGLBUFFERDATAPROC, p_glBufferData)                                                           \
    X(PFNGLBUFFERSUBDATAPROC, p_glBufferSubData)                                                     \
    X(PFNGLMAPBUFFERRANGEPROC, p_glMapBufferRange)                                                   \
    X(PFNGLUNMAPBUFFERPROC, p_glUnmapBuffer)                                                         \
    X(PFNGLGENVERTEXARRAYSPROC, p_glGenVertexArrays)                                                 \
    X(PFNGLDELETEVERTEXARRAYSPROC, p_glDeleteVertexArrays)                                           \
    X(PFNGLBINDVERTEXARRAYPROC, p_glBindVertexArray)                                                 \
    X(PFNGLENABLEVERTEXATTRIBARRAYPROC, p_glEnableVertexAttribArray)                                 \
    X(PFNGLDISABLEVERTEXATTRIBARRAYPROC, p_glDisableVertexAttribArray)                               \
    X(PFNGLVERTEXATTRIBPOINTERPROC, p_glVertexAttribPointer)                                         \
    X(PFNGLGENTEXTURESPROC, p_glGenTextures)                                                         \
    X(PFNGLDELETETEXTURESPROC, p_glDeleteTextures)                                                   \
    X(PFNGLBINDTEXTUREPROC, p_glBindTexture)                                                         \
    X(PFNGLACTIVETEXTUREPROC, p_glActiveTexture)                                                     \
    X(PFNGLTEXSTORAGE2DPROC, p_glTexStorage2D)                                                       \
    X(PFNGLTEXSTORAGE3DPROC, p_glTexStorage3D)                                                       \
    X(PFNGLTEXSTORAGE2DMULTISAMPLEPROC, p_glTexStorage2DMultisample)                                 \
    X(PFNGLTEXPARAMETERIPROC, p_glTexParameteri)                                                     \
    X(PFNGLTEXPARAMETERFPROC, p_glTexParameterf)                                                     \
    X(PFNGLPIXELSTOREIPROC, p_glPixelStorei)                                                         \
    X(PFNGLGETTEXTUREIMAGEPROC, p_glGetTextureImage)                                                 \
    X(PFNGLGENSAMPLERSPROC, p_glGenSamplers)                                                         \
    X(PFNGLDELETESAMPLERSPROC, p_glDeleteSamplers)                                                   \
    X(PFNGLBINDSAMPLERPROC, p_glBindSampler)                                                         \
    X(PFNGLSAMPLERPARAMETERIPROC, p_glSamplerParameteri)                                             \
    X(PFNGLSAMPLERPARAMETERFPROC, p_glSamplerParameterf)                                             \
    X(PFNGLSAMPLERPARAMETERFVPROC, p_glSamplerParameterfv)                                           \
    X(PFNGLGENFRAMEBUFFERSPROC, p_glGenFramebuffers)                                                 \
    X(PFNGLDELETEFRAMEBUFFERSPROC, p_glDeleteFramebuffers)                                           \
    X(PFNGLBINDFRAMEBUFFERPROC, p_glBindFramebuffer)                                                 \
    X(PFNGLFRAMEBUFFERTEXTURE2DPROC, p_glFramebufferTexture2D)                                       \
    X(PFNGLFRAMEBUFFERTEXTURELAYERPROC, p_glFramebufferTextureLayer)                                 \
    X(PFNGLCHECKFRAMEBUFFERSTATUSPROC, p_glCheckFramebufferStatus)                                   \
    X(PFNGLCREATESHADERPROC, p_glCreateShader)                                                       \
    X(PFNGLSHADERSOURCEPROC, p_glShaderSource)                                                       \
    X(PFNGLCOMPILESHADERPROC, p_glCompileShader)                                                     \
    X(PFNGLGETSHADERIVPROC, p_glGetShaderiv)                                                         \
    X(PFNGLGETSHADERINFOLOGPROC, p_glGetShaderInfoLog)                                               \
    X(PFNGLDELETESHADERPROC, p_glDeleteShader)                                                       \
    X(PFNGLCREATEPROGRAMPROC, p_glCreateProgram)                                                     \
    X(PFNGLATTACHSHADERPROC, p_glAttachShader)                                                       \
    X(PFNGLLINKPROGRAMPROC, p_glLinkProgram)                                                         \
    X(PFNGLGETPROGRAMIVPROC, p_glGetProgramiv)                                                       \
    X(PFNGLGETPROGRAMINFOLOGPROC, p_glGetProgramInfoLog)                                             \
    X(PFNGLDELETEPROGRAMPROC, p_glDeleteProgram)                                                     \
    X(PFNGLUSEPROGRAMPROC, p_glUseProgram)                                                           \
    X(PFNGLGETUNIFORMBLOCKINDEXPROC, p_glGetUniformBlockIndex)                                       \
    X(PFNGLUNIFORMBLOCKBINDINGPROC, p_glUniformBlockBinding)                                         \
    X(PFNGLGETACTIVEUNIFORMBLOCKIVPROC, p_glGetActiveUniformBlockiv)                                 \
    X(PFNGLGETACTIVEUNIFORMBLOCKNAMEPROC, p_glGetActiveUniformBlockName)                             \
    X(PFNGLBINDBUFFERBASEPROC, p_glBindBufferBase)                                                   \
    X(PFNGLBINDIMAGETEXTUREPROC, p_glBindImageTexture)                                               \
    X(PFNGLDISPATCHCOMPUTEPROC, p_glDispatchCompute)                                                 \
    X(PFNGLDISPATCHCOMPUTEINDIRECTPROC, p_glDispatchComputeIndirect)                                 \
    X(PFNGLDRAWARRAYSINSTANCEDBASEINSTANCEPROC, p_glDrawArraysInstancedBaseInstance)                 \
    X(PFNGLDRAWELEMENTSINSTANCEDBASEVERTEXBASEINSTANCEPROC,                                        \
      p_glDrawElementsInstancedBaseVertexBaseInstance)                                               \
    X(PFNGLCULLFACEPROC, p_glCullFace)                                                               \
    X(PFNGLFRONTFACEPROC, p_glFrontFace)                                                             \
    X(PFNGLMEMORYBARRIERPROC, p_glMemoryBarrier)                                                     \
    X(PFNGLFINISHPROC, p_glFinish)                                                                   \
    X(PFNGLGENQUERIESPROC, p_glGenQueries)                                                           \
    X(PFNGLDELETEQUERIESPROC, p_glDeleteQueries)                                                     \
    X(PFNGLQUERYCOUNTERPROC, p_glQueryCounter)                                                       \
    X(PFNGLGETQUERYOBJECTUI64VPROC, p_glGetQueryObjectui64v)                                         \
    X(PFNGLPUSHDEBUGGROUPPROC, p_glPushDebugGroup)                                                   \
    X(PFNGLPOPDEBUGGROUPPROC, p_glPopDebugGroup)                                                     \
    X(PFNGLDEBUGMESSAGEINSERTPROC, p_glDebugMessageInsert)

struct GlFunctions {
#define RHI_GL_DECLARE(type, name) type name = nullptr;
    RHI_GL_FUNCTION_LIST(RHI_GL_DECLARE)
#undef RHI_GL_DECLARE
};

extern thread_local GlFunctions* g_active_gl;

#define glGetString (g_active_gl->p_glGetString)
#define glGetStringi (g_active_gl->p_glGetStringi)
#define glGetIntegerv (g_active_gl->p_glGetIntegerv)
#define glGetInteger64v (g_active_gl->p_glGetInteger64v)
#define glGetError (g_active_gl->p_glGetError)
#define glEnable (g_active_gl->p_glEnable)
#define glDisable (g_active_gl->p_glDisable)
#define glClearColor (g_active_gl->p_glClearColor)
#define glClearDepth (g_active_gl->p_glClearDepth)
#define glClearStencil (g_active_gl->p_glClearStencil)
#define glClear (g_active_gl->p_glClear)
#define glViewport (g_active_gl->p_glViewport)
#define glScissor (g_active_gl->p_glScissor)
#define glColorMask (g_active_gl->p_glColorMask)
#define glDepthMask (g_active_gl->p_glDepthMask)
#define glDepthFunc (g_active_gl->p_glDepthFunc)
#define glDepthRange (g_active_gl->p_glDepthRange)
#define glClipControl (g_active_gl->p_glClipControl)
#define glGenBuffers (g_active_gl->p_glGenBuffers)
#define glDeleteBuffers (g_active_gl->p_glDeleteBuffers)
#define glBindBuffer (g_active_gl->p_glBindBuffer)
#define glBufferData (g_active_gl->p_glBufferData)
#define glBufferSubData (g_active_gl->p_glBufferSubData)
#define glMapBufferRange (g_active_gl->p_glMapBufferRange)
#define glUnmapBuffer (g_active_gl->p_glUnmapBuffer)
#define glGenVertexArrays (g_active_gl->p_glGenVertexArrays)
#define glDeleteVertexArrays (g_active_gl->p_glDeleteVertexArrays)
#define glBindVertexArray (g_active_gl->p_glBindVertexArray)
#define glEnableVertexAttribArray (g_active_gl->p_glEnableVertexAttribArray)
#define glDisableVertexAttribArray (g_active_gl->p_glDisableVertexAttribArray)
#define glVertexAttribPointer (g_active_gl->p_glVertexAttribPointer)
#define glGenTextures (g_active_gl->p_glGenTextures)
#define glDeleteTextures (g_active_gl->p_glDeleteTextures)
#define glBindTexture (g_active_gl->p_glBindTexture)
#define glActiveTexture (g_active_gl->p_glActiveTexture)
#define glTexStorage2D (g_active_gl->p_glTexStorage2D)
#define glTexStorage3D (g_active_gl->p_glTexStorage3D)
#define glTexStorage2DMultisample (g_active_gl->p_glTexStorage2DMultisample)
#define glTexParameteri (g_active_gl->p_glTexParameteri)
#define glTexParameterf (g_active_gl->p_glTexParameterf)
#define glPixelStorei (g_active_gl->p_glPixelStorei)
#define glGetTextureImage (g_active_gl->p_glGetTextureImage)
#define glGenSamplers (g_active_gl->p_glGenSamplers)
#define glDeleteSamplers (g_active_gl->p_glDeleteSamplers)
#define glBindSampler (g_active_gl->p_glBindSampler)
#define glSamplerParameteri (g_active_gl->p_glSamplerParameteri)
#define glSamplerParameterf (g_active_gl->p_glSamplerParameterf)
#define glSamplerParameterfv (g_active_gl->p_glSamplerParameterfv)
#define glGenFramebuffers (g_active_gl->p_glGenFramebuffers)
#define glDeleteFramebuffers (g_active_gl->p_glDeleteFramebuffers)
#define glBindFramebuffer (g_active_gl->p_glBindFramebuffer)
#define glFramebufferTexture2D (g_active_gl->p_glFramebufferTexture2D)
#define glFramebufferTextureLayer (g_active_gl->p_glFramebufferTextureLayer)
#define glCheckFramebufferStatus (g_active_gl->p_glCheckFramebufferStatus)
#define glCreateShader (g_active_gl->p_glCreateShader)
#define glShaderSource (g_active_gl->p_glShaderSource)
#define glCompileShader (g_active_gl->p_glCompileShader)
#define glGetShaderiv (g_active_gl->p_glGetShaderiv)
#define glGetShaderInfoLog (g_active_gl->p_glGetShaderInfoLog)
#define glDeleteShader (g_active_gl->p_glDeleteShader)
#define glCreateProgram (g_active_gl->p_glCreateProgram)
#define glAttachShader (g_active_gl->p_glAttachShader)
#define glLinkProgram (g_active_gl->p_glLinkProgram)
#define glGetProgramiv (g_active_gl->p_glGetProgramiv)
#define glGetProgramInfoLog (g_active_gl->p_glGetProgramInfoLog)
#define glDeleteProgram (g_active_gl->p_glDeleteProgram)
#define glUseProgram (g_active_gl->p_glUseProgram)
#define glGetUniformBlockIndex (g_active_gl->p_glGetUniformBlockIndex)
#define glUniformBlockBinding (g_active_gl->p_glUniformBlockBinding)
#define glGetActiveUniformBlockiv (g_active_gl->p_glGetActiveUniformBlockiv)
#define glGetActiveUniformBlockName (g_active_gl->p_glGetActiveUniformBlockName)
#define glBindBufferBase (g_active_gl->p_glBindBufferBase)
#define glBindImageTexture (g_active_gl->p_glBindImageTexture)
#define glDispatchCompute (g_active_gl->p_glDispatchCompute)
#define glDispatchComputeIndirect (g_active_gl->p_glDispatchComputeIndirect)
#define glDrawArraysInstancedBaseInstance (g_active_gl->p_glDrawArraysInstancedBaseInstance)
#define glDrawElementsInstancedBaseVertexBaseInstance                                                  \
    (g_active_gl->p_glDrawElementsInstancedBaseVertexBaseInstance)
#define glCullFace (g_active_gl->p_glCullFace)
#define glFrontFace (g_active_gl->p_glFrontFace)
#define glMemoryBarrier (g_active_gl->p_glMemoryBarrier)
#define glFinish (g_active_gl->p_glFinish)
#define glGenQueries (g_active_gl->p_glGenQueries)
#define glDeleteQueries (g_active_gl->p_glDeleteQueries)
#define glQueryCounter (g_active_gl->p_glQueryCounter)
#define glGetQueryObjectui64v (g_active_gl->p_glGetQueryObjectui64v)
#define glPushDebugGroup (g_active_gl->p_glPushDebugGroup)
#define glPopDebugGroup (g_active_gl->p_glPopDebugGroup)
#define glDebugMessageInsert (g_active_gl->p_glDebugMessageInsert)

// Extension constants not present in glcorearb.h.
#ifndef GL_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_TEXTURE_MAX_ANISOTROPY_EXT 0x84FE
#endif
#ifndef GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT 0x84FF
#endif
#ifndef GL_GPU_DISJOINT_EXT
#define GL_GPU_DISJOINT_EXT 0x8FBB
#endif
#ifndef GL_SUBGROUP_SIZE_KHR
#define GL_SUBGROUP_SIZE_KHR 0x9532
#endif

class GlContext {
public:
    GlContext();
    ~GlContext();
    GlContext(const GlContext&) = delete;
    GlContext& operator=(const GlContext&) = delete;

    base::Status init(bool debug);
    base::Status make_current();
    void release_current();
    [[nodiscard]] const GlFunctions& functions() const { return functions_; }
    [[nodiscard]] GlFunctions* functions_ptr() { return &functions_; }
    [[nodiscard]] std::recursive_mutex& mutex() { return mutex_; }
    [[nodiscard]] bool valid() const { return valid_; }
    [[nodiscard]] bool has_extension(const char* name) const;
    [[nodiscard]] bool is_linux_egl() const;
    [[nodiscard]] bool is_windows_wgl() const;

private:
    struct Platform;
    std::unique_ptr<Platform> platform_;
    GlFunctions functions_;
    std::recursive_mutex mutex_;
    std::vector<std::string> extensions_;
    bool valid_{false};
};

class GlContextScope {
public:
    explicit GlContextScope(GlContext* context);
    ~GlContextScope();
    GlContextScope(const GlContextScope&) = delete;
    GlContextScope& operator=(const GlContextScope&) = delete;

    [[nodiscard]] bool ok() const { return ok_; }

private:
    std::unique_lock<std::recursive_mutex> lock_;
    GlContext* context_{nullptr};
    bool ok_{false};
    bool owns_current_{false};
};

class GlTimeline final : public BackendTimeline {
public:
    explicit GlTimeline(uint64_t initial_value);
    [[nodiscard]] uint64_t value() const override;
    base::Status signal_cpu(uint64_t value) override;
    base::Status wait_cpu(uint64_t value, uint64_t timeout_ns) override;
    base::Status export_external(uint32_t handle_type,
                                 rhi_external_timeline_desc_t* out) override;

private:
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    uint64_t value_{0};
};

class GlResource final : public BackendResource {
public:
    GlResource(GlDevice* device, uint32_t kind);
    ~GlResource() override;

    [[nodiscard]] uint32_t kind() const override { return kind_; }
    [[nodiscard]] rhi_resource_info_t info() const override { return info_; }
    base::Status map(uint64_t offset, uint64_t size, void** out_ptr) override;
    void unmap() override;
    base::Status bindless_write(uint32_t slot, uint32_t kind) override;
    base::Status export_external(uint32_t handle_type, rhi_external_memory_desc_t* out) override;

    GlDevice* device_;
    uint32_t kind_{RHI_RESOURCE_UNKNOWN};
    rhi_resource_info_t info_{};
    GLuint buffer_{0};
    GLuint texture_{0};
    GLuint sampler_{0};
    GLuint fbo_{0};
    GLenum target_{0};
    GLenum gl_internal_format_{0};
    GLenum read_format_{GL_RGBA};
    GLenum read_type_{GL_UNSIGNED_BYTE};
    uint32_t format_{RHI_FORMAT_UNKNOWN};
    uint32_t usage_{0};
    uint32_t flags_{0};
    uint32_t width_{0};
    uint32_t height_{0};
    uint32_t depth_{0};
    uint32_t sample_count_{1};
    uint64_t size_bytes_{0};
    bool mapped_{false};
    bool is_bgr_{false};
    bool is_srgb_{false};
};

class GlPipeline final : public BackendPipeline {
public:
    GlPipeline(GlDevice* device, const rhi_pipeline_desc_t& desc);
    GlPipeline(GlDevice* device, const rhi_compute_pipeline_desc_t& desc);
    ~GlPipeline() override;

    [[nodiscard]] bool is_compute() const override { return is_compute_; }
    [[nodiscard]] uint32_t color_format() const override { return color_format_; }
    [[nodiscard]] uint32_t push_constant_size() const override { return push_constant_size_; }
    [[nodiscard]] uint32_t push_constant_stages() const override {
        return push_constant_stages_;
    }

    GlDevice* device_;
    GLuint program_{0};
    GLuint vao_{0};
    GLuint push_ubo_{0};
    GLint push_block_index_{-1};
    bool is_compute_{false};
    uint32_t color_format_{0};
    uint32_t depth_format_{0};
    uint32_t depth_test_enable_{0};
    uint32_t depth_write_enable_{0};
    uint32_t depth_compare_op_{RHI_COMPARE_LESS};
    uint32_t push_constant_size_{0};
    uint32_t push_constant_stages_{0};
    uint32_t vertex_stride_{0};
    uint32_t cull_mode_{RHI_CULL_NONE};
    std::array<uint8_t, RHI_PIPELINE_PUSH_CONSTANT_MAX_SIZE> push_data_{};
    std::vector<rhi_vertex_attribute_desc_t> attributes_;
    std::array<int32_t, RHI_BINDING_UBO_BASE + RHI_BINDING_SLOTS_PER_CLASS> buffer_bindings_{};
    std::array<int32_t, 64> sampled_texture_units_{};
    std::array<int32_t, 64> storage_image_units_{};
    std::array<std::vector<GLuint>, 32> sampler_texture_units_{};
};

class GlQueue final : public BackendQueue {
public:
    explicit GlQueue(GlDevice* device);
    ~GlQueue() override;

    base::Status submit(const std::vector<BackendCommandList*>& cmds, BackendTimeline* timeline,
                        uint64_t signal_value) override;
    [[nodiscard]] bool is_idle() const override { return true; }
    void wait_idle() override;
    void poll_completed() override {}
    [[nodiscard]] uint32_t family_index() const override { return 0; }

private:
    GlDevice* device_;
};

class GlQueryPool final : public BackendQueryPool {
public:
    GlQueryPool(GlDevice* device, uint32_t capacity);
    ~GlQueryPool() override;

    void reset_segment(uint32_t base, uint32_t count) override;
    BackendTimestampResult resolve(uint32_t start, uint32_t count) override;

    GlDevice* device_;
    GLuint* queries_{nullptr};
    uint32_t capacity_{0};
};

class GlCommandList final : public BackendCommandList {
public:
    GlCommandList(GlDevice* device, uint32_t queue_type);
    ~GlCommandList() override;

    base::Status begin() override;
    base::Status end() override;
    base::Status reset() override;
    void wait_timeline(BackendTimeline* timeline, uint64_t value) override;
    void signal_timeline(BackendTimeline* timeline, uint64_t value) override;
    void barrier(const BackendBarrierOp& op) override;
    void set_bindless_indices(BackendResource* index_buffer, uint64_t offset,
                              uint32_t root_constant_offset) override;
    void bind_texture(uint32_t slot, BackendResource* resource) override;
    void bind_sampler(uint32_t slot, BackendResource* resource) override;
    void bind_buffer(uint32_t slot, BackendResource* resource) override;
    base::Status execute_indirect(BackendResource* commands, uint64_t commands_offset,
                                  BackendResource* count, uint64_t count_offset,
                                  uint32_t max_count, uint32_t command_type) override;
    void write_timestamp(BackendQueryPool* pool, uint32_t index) override;
    void begin_marker(const char* name, uint32_t color) override;
    void end_marker() override;
    void marker_msg(const char* msg, uint32_t color) override;
    void begin_render(BackendResource* color_texture, BackendResource* depth_texture,
                      uint32_t load_op, const float clear_color[4], uint32_t depth_load_op,
                      float clear_depth, uint32_t clear_stencil, uint32_t width,
                      uint32_t height) override;
    void end_render() override;
    void set_viewport(const rhi_viewport_t& viewport) override;
    void set_scissor(const rhi_scissor_t& scissor) override;
    void bind_pipeline(BackendPipeline* pipeline) override;
    void bind_vertex_buffer(BackendResource* buffer, uint64_t offset) override;
    void bind_index_buffer(BackendResource* buffer, uint64_t offset, uint32_t index_type) override;
    void push_constants(uint32_t stage_mask, uint32_t offset, uint32_t size,
                        const void* data) override;
    void draw(uint32_t vertex_count, uint32_t instance_count, uint32_t first_vertex,
              uint32_t first_instance) override;
    void draw_indexed(uint32_t index_count, uint32_t instance_count, uint32_t first_index,
                      int32_t vertex_offset, uint32_t first_instance) override;
    base::Status dispatch(uint32_t group_count_x, uint32_t group_count_y,
                          uint32_t group_count_z) override;
    void copy_texture_to_buffer(BackendResource* texture, BackendResource* buffer,
                                uint64_t buffer_offset) override;

    struct Wait {
        BackendTimeline* timeline;
        uint64_t value;
    };
    struct Signal {
        BackendTimeline* timeline;
        uint64_t value;
    };

    struct Command {
        enum class Type {
            Barrier,
            BindTexture,
            BindSampler,
            BindBuffer,
            WriteTimestamp,
            BeginMarker,
            EndMarker,
            MarkerMsg,
            BeginRender,
            EndRender,
            SetViewport,
            SetScissor,
            BindPipeline,
            BindVertexBuffer,
            BindIndexBuffer,
            PushConstants,
            Draw,
            DrawIndexed,
            Dispatch,
            DispatchIndirect,
            CopyTextureToBuffer,
        };
        Type type{Type::Barrier};
        BackendResource* resource{nullptr};
        BackendResource* resource2{nullptr};
        BackendPipeline* pipeline{nullptr};
        BackendQueryPool* query_pool{nullptr};
        uint64_t offset{0};
        uint32_t a{0};
        uint32_t b{0};
        uint32_t c{0};
        uint32_t d{0};
        int32_t si{0};
        uint64_t u64{0};
        float clear_depth{1.0F};
        uint32_t clear_stencil{0};
        float f[6]{0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F};
        int32_t i[4]{0, 0, 0, 0};
        float clear[4]{0.0F, 0.0F, 0.0F, 0.0F};
        std::string text;
        uint32_t color{0};
        std::array<uint8_t, RHI_PIPELINE_PUSH_CONSTANT_MAX_SIZE> push_data{};
    };

    GlDevice* device_;
    uint32_t queue_type_;
    bool recording_{false};
    std::vector<Command> commands_;
    std::vector<Wait> waits_;
    std::vector<Signal> signals_;
};

struct GlFormatInfo {
    GLenum internal_format{0};
    GLenum format{0};
    GLenum type{0};
    uint32_t bytes_per_pixel{0};
    bool depth{false};
    bool bgr{false};
    bool srgb{false};
};

bool gl_format_info(uint32_t format, GlFormatInfo* out);
uint32_t gl_format_bytes(uint32_t format);
const char* gl_error_name(GLenum error);

class GlDevice final : public BackendDevice {
public:
    GlDevice() = default;
    ~GlDevice() override;

    base::Status init(const rhi_device_desc_t& desc);

    [[nodiscard]] const std::string& name() const override { return name_; }
    [[nodiscard]] uint32_t backend() const override { return RHI_BACKEND_GL; }
    [[nodiscard]] const BackendCaps& caps() const override { return caps_; }
    [[nodiscard]] BackendDeviceInfo info() const override { return info_; }
    base::Status get_subgroup_size(uint32_t shader_stage, uint32_t* min_size, uint32_t* max_size,
                                   uint32_t* preferred_size) override;

    base::Result<BackendMemoryRequirements> texture_memory_requirements(
        const rhi_texture_desc_t& desc) override;
    base::Result<BackendMemoryRequirements> buffer_memory_requirements(
        const rhi_buffer_desc_t& desc) override;
    base::Result<std::unique_ptr<BackendResource>> create_texture(
        const rhi_texture_desc_t& desc, BackendMemory* alias_memory, uint64_t offset) override;
    base::Result<std::unique_ptr<BackendResource>> create_buffer(
        const rhi_buffer_desc_t& desc, BackendMemory* alias_memory, uint64_t offset) override;
    base::Result<std::unique_ptr<BackendResource>> create_sampler(
        const rhi_sampler_desc_t& desc) override;
    base::Result<std::unique_ptr<BackendResource>> import_texture(
        const rhi_external_memory_desc_t& desc, uint32_t usage, uint32_t color_space) override;
    base::Result<std::unique_ptr<BackendMemory>> create_memory(
        const rhi_memory_desc_t& desc) override;
    void make_aliasable(BackendMemory* memory, uint64_t offset, uint64_t size) override;
    base::Result<std::unique_ptr<BackendTimeline>> create_timeline(uint64_t initial_value) override;
    base::Result<std::unique_ptr<BackendTimeline>> import_timeline(
        const rhi_external_timeline_desc_t& desc) override;
    base::Result<std::unique_ptr<BackendQueue>> create_queue(uint32_t queue_type,
                                                              uint32_t queue_id) override;
    base::Result<std::unique_ptr<BackendCommandList>> create_command_list(
        uint32_t queue_type) override;
    base::Result<std::unique_ptr<BackendQueryPool>> create_query_pool(uint32_t capacity) override;
    base::Result<std::unique_ptr<BackendPipeline>> create_pipeline(
        const rhi_pipeline_desc_t& desc) override;
    base::Result<std::unique_ptr<BackendPipeline>> create_compute_pipeline(
        const rhi_compute_pipeline_desc_t& desc) override;
    void wait_idle() override;

    [[nodiscard]] GlContext& context() { return context_; }
    [[nodiscard]] const GlFunctions& gl() const { return context_.functions(); }
    [[nodiscard]] bool debug_enabled() const { return debug_; }
    [[nodiscard]] bool khr_debug() const { return khr_debug_; }
    [[nodiscard]] bool disjoint_timer() const { return disjoint_timer_; }

private:
    GlContext context_;
    std::string name_;
    BackendCaps caps_{};
    BackendDeviceInfo info_{};
    bool debug_{false};
    bool khr_debug_{false};
    bool disjoint_timer_{false};
    uint32_t version_major_{0};
    uint32_t version_minor_{0};
};

base::Result<std::unique_ptr<BackendDevice>> create_gl_device_impl(const rhi_device_desc_t& desc);
base::Status replay_gl_command_list(GlDevice* device, GlCommandList* cmd);

}  // namespace rookie::rhi::gl
