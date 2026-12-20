#include "backends/gl/gl_internal.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include <spirv_cross/spirv_glsl.hpp>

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

bool translate_spirv(const uint32_t* words, uint64_t size_bytes, const char* entry_point,
                     GLenum stage, std::string* out_source, std::string* error) {
    if (words == nullptr || size_bytes == 0 || (size_bytes % sizeof(uint32_t)) != 0 || error == nullptr) {
        if (error != nullptr) {
            *error = "gl: invalid SPIR-V input";
        }
        return false;
    }
    try {
        const size_t word_count = static_cast<size_t>(size_bytes / sizeof(uint32_t));
        std::vector<uint32_t> spirv(words, words + word_count);
        spirv_cross::CompilerGLSL compiler(spirv);
        spirv_cross::CompilerGLSL::Options options{};
        options.version = 450;
        options.es = false;
        options.vulkan_semantics = false;
        options.separate_shader_objects = true;
        options.emit_push_constant_as_uniform_buffer = true;
        compiler.set_common_options(options);
        const char* entry = entry_point != nullptr ? entry_point : "main";
        compiler.set_entry_point(
            entry, stage == GL_VERTEX_SHADER ? spv::ExecutionModelVertex
                                             : spv::ExecutionModelFragment);
        *out_source = compiler.compile();
        return true;
    } catch (const std::exception& exception) {
        *error = std::string("gl: SPIR-V to GLSL translation failed: ") + exception.what();
        return false;
    }
}

GLuint compile_shader(GLenum stage, const std::string& source, std::string* error) {
    GLuint shader = glCreateShader(stage);
    if (shader == 0) {
        *error = "gl: glCreateShader failed";
        return 0;
    }
    const char* source_ptr = source.c_str();
    glShaderSource(shader, 1, &source_ptr, nullptr);
    glCompileShader(shader);
    GLint compiled = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (compiled != GL_TRUE) {
        GLint log_length = 0;
        glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &log_length);
        std::string log(static_cast<size_t>(std::max<GLint>(log_length, 1)), '\0');
        GLsizei written = 0;
        glGetShaderInfoLog(shader, static_cast<GLsizei>(log.size()), &written, log.data());
        log.resize(static_cast<size_t>(std::max<GLsizei>(written, 0)));
        *error = "gl: shader compilation failed: " + log;
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

}  // namespace

GlPipeline::GlPipeline(GlDevice* device, const rhi_pipeline_desc_t& desc) : device_(device) {
    color_format_ = desc.color_format;
    push_constant_size_ = desc.push_constant_size;
    push_constant_stages_ = desc.push_constant_stages;
    vertex_stride_ = desc.vertex_stride;
    cull_mode_ = desc.cull_mode;
    if (desc.vertex_attribute_count > 0 && desc.vertex_attributes != nullptr) {
        attributes_.assign(desc.vertex_attributes,
                           desc.vertex_attributes + desc.vertex_attribute_count);
    }
}

GlPipeline::~GlPipeline() {
    if (device_ == nullptr) {
        return;
    }
    GlContextScope scope(&device_->context());
    if (!scope.ok()) {
        return;
    }
    if (program_ != 0) {
        glDeleteProgram(program_);
    }
    if (vao_ != 0) {
        glDeleteVertexArrays(1, &vao_);
    }
    if (push_ubo_ != 0) {
        glDeleteBuffers(1, &push_ubo_);
    }
}

base::Result<std::unique_ptr<BackendPipeline>> GlDevice::create_pipeline(
    const rhi_pipeline_desc_t& desc) {
    GlFormatInfo color_info{};
    if (!gl_format_info(desc.color_format, &color_info) || color_info.depth) {
        return make_status(RHI_ERR_UNSUPPORTED, "gl: unsupported pipeline color_format");
    }
    GlContextScope scope(&context_);
    if (!scope.ok()) {
        return make_status(RHI_ERR_BACKEND, "gl: failed to make context current");
    }

    std::string vertex_glsl;
    std::string fragment_glsl;
    std::string error;
    if (!translate_spirv(desc.vertex_spirv, desc.vertex_spirv_size, desc.vertex_entry_point,
                         GL_VERTEX_SHADER, &vertex_glsl, &error)) {
        return make_status(RHI_ERR_VALIDATION, error);
    }
    if (!translate_spirv(desc.fragment_spirv, desc.fragment_spirv_size, desc.fragment_entry_point,
                         GL_FRAGMENT_SHADER, &fragment_glsl, &error)) {
        return make_status(RHI_ERR_VALIDATION, error);
    }

    GLuint vertex_shader = compile_shader(GL_VERTEX_SHADER, vertex_glsl, &error);
    if (vertex_shader == 0) {
        return make_status(RHI_ERR_VALIDATION, error);
    }
    GLuint fragment_shader = compile_shader(GL_FRAGMENT_SHADER, fragment_glsl, &error);
    if (fragment_shader == 0) {
        glDeleteShader(vertex_shader);
        return make_status(RHI_ERR_VALIDATION, error);
    }
    GLuint program = glCreateProgram();
    if (program == 0) {
        glDeleteShader(vertex_shader);
        glDeleteShader(fragment_shader);
        return make_status(RHI_ERR_BACKEND, "gl: glCreateProgram failed");
    }
    glAttachShader(program, vertex_shader);
    glAttachShader(program, fragment_shader);
    glLinkProgram(program);
    glDeleteShader(vertex_shader);
    glDeleteShader(fragment_shader);
    GLint linked = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (linked != GL_TRUE) {
        GLint log_length = 0;
        glGetProgramiv(program, GL_INFO_LOG_LENGTH, &log_length);
        std::string log(static_cast<size_t>(std::max<GLint>(log_length, 1)), '\0');
        GLsizei written = 0;
        glGetProgramInfoLog(program, static_cast<GLsizei>(log.size()), &written, log.data());
        log.resize(static_cast<size_t>(std::max<GLsizei>(written, 0)));
        glDeleteProgram(program);
        return make_status(RHI_ERR_VALIDATION, "gl: program link failed: " + log);
    }

    auto pipeline = std::make_unique<GlPipeline>(this, desc);
    pipeline->program_ = program;

    glGenVertexArrays(1, &pipeline->vao_);
    if (pipeline->vao_ == 0) {
        return make_status(RHI_ERR_BACKEND, "gl: glGenVertexArrays failed");
    }
    if (desc.push_constant_size > 0) {
        GLint block_count = 0;
        glGetProgramiv(program, GL_ACTIVE_UNIFORM_BLOCKS, &block_count);
        GLint chosen_block = -1;
        for (GLint i = 0; i < block_count; ++i) {
            GLint name_length = 0;
            glGetActiveUniformBlockiv(program, static_cast<GLuint>(i), GL_UNIFORM_BLOCK_NAME_LENGTH,
                                      &name_length);
            std::string name(static_cast<size_t>(std::max<GLint>(name_length, 1)), '\0');
            GLsizei written = 0;
            glGetActiveUniformBlockName(program, static_cast<GLuint>(i),
                                        static_cast<GLsizei>(name.size()), &written, name.data());
            if (written > 0 && name.find("PbrPush") != std::string::npos) {
                chosen_block = i;
                break;
            }
            if (chosen_block < 0) {
                chosen_block = i;
            }
        }
        if (chosen_block < 0) {
            return make_status(RHI_ERR_VALIDATION,
                               "gl: push constant uniform block not found in linked program");
        }
        pipeline->push_block_index_ = chosen_block;
        glUniformBlockBinding(program, static_cast<GLuint>(chosen_block), 0);
        glGenBuffers(1, &pipeline->push_ubo_);
        if (pipeline->push_ubo_ == 0) {
            return make_status(RHI_ERR_BACKEND, "gl: failed to allocate push constant UBO");
        }
        glBindBuffer(GL_UNIFORM_BUFFER, pipeline->push_ubo_);
        glBufferData(GL_UNIFORM_BUFFER,
                     static_cast<GLsizeiptr>(std::max<uint32_t>(desc.push_constant_size, 16u)),
                     nullptr, GL_DYNAMIC_DRAW);
        glBindBuffer(GL_UNIFORM_BUFFER, 0);
    }
    base::Status status = gl_error_status("gl pipeline setup");
    if (!status.ok()) {
        return status;
    }
    std::unique_ptr<BackendPipeline> out = std::move(pipeline);
    return out;
}

}  // namespace rookie::rhi::gl
