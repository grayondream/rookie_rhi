#include "backends/gl/gl_internal.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <spirv_cross/spirv_cross_util.hpp>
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
        compiler.build_combined_image_samplers();
        spirv_cross_util::inherit_combined_sampler_bindings(compiler);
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

bool translate_compute_spirv(const uint32_t* words, uint64_t size_bytes, const char* entry_point,
                             GlPipeline* pipeline, uint32_t max_ssbo_bindings,
                             uint32_t max_image_units, uint32_t max_texture_units,
                             uint32_t max_ubo_bindings, std::string* out_source,
                             std::string* error) {
    if (words == nullptr || size_bytes == 0 || (size_bytes % sizeof(uint32_t)) != 0 ||
        pipeline == nullptr || error == nullptr) {
        if (error != nullptr) {
            *error = "gl: invalid compute SPIR-V input";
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
        compiler.set_entry_point(entry, spv::ExecutionModelGLCompute);

        const spirv_cross::ShaderResources resources = compiler.get_shader_resources();
        if (!resources.atomic_counters.empty() || !resources.acceleration_structures.empty() ||
            !resources.subpass_inputs.empty() || !resources.shader_record_buffers.empty()) {
            *error = "gl: compute shader uses unsupported descriptor resources";
            return false;
        }

        uint32_t next_ssbo = 0;
        for (const auto& resource : resources.storage_buffers) {
            const uint32_t binding =
                compiler.get_decoration(resource.id, spv::DecorationBinding);
            if (binding >= 64) {
                *error = "gl: compute buffer binding is out of range";
                return false;
            }
            if (next_ssbo >= max_ssbo_bindings) {
                *error = "gl: compute shader exceeds GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS";
                return false;
            }
            pipeline->buffer_bindings_[binding] = static_cast<int32_t>(next_ssbo);
            compiler.set_decoration(resource.id, spv::DecorationBinding, next_ssbo);
            ++next_ssbo;
        }

        uint32_t next_ubo = 1;  // Binding point 0 is reserved for the push-constant block.
        for (const auto& resource : resources.uniform_buffers) {
            const uint32_t binding =
                compiler.get_decoration(resource.id, spv::DecorationBinding);
            constexpr uint32_t kUniformBase =
                RHI_BINDING_UAV_BASE + RHI_BINDING_SLOTS_PER_CLASS +
                RHI_BINDING_SLOTS_PER_CLASS;
            if (binding < kUniformBase) {
                *error = "gl: uniform buffer binding must be compiled in HLSL space0 through RHI";
                return false;
            }
            const uint32_t ubo_slot = binding - kUniformBase;
            if (ubo_slot >= RHI_BINDING_SLOTS_PER_CLASS) {
                *error = "gl: uniform buffer binding is out of range";
                return false;
            }
            if (next_ubo >= max_ubo_bindings) {
                *error = "gl: compute shader exceeds GL_MAX_UNIFORM_BUFFER_BINDINGS";
                return false;
            }
            const uint32_t slot = RHI_BINDING_UBO_BASE + ubo_slot;
            pipeline->buffer_bindings_[slot] = static_cast<int32_t>(next_ubo);
            compiler.set_decoration(resource.id, spv::DecorationBinding, next_ubo);
            ++next_ubo;
        }

        uint32_t next_texture = 0;
        uint32_t next_image = 0;
        std::unordered_set<uint32_t> seen_images;
        std::unordered_map<uint32_t, uint32_t> image_unit_by_id;
        auto add_sampled_image = [&](const spirv_cross::Resource& resource) -> bool {
            if (!seen_images.insert(resource.id).second) {
                return true;
            }
            const uint32_t binding =
                compiler.get_decoration(resource.id, spv::DecorationBinding);
            if (binding >= RHI_BINDING_UAV_BASE) {
                *error = "gl: sampled texture binding must use SRV slots";
                return false;
            }
            if (next_texture >= max_texture_units) {
                *error = "gl: compute shader exceeds GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS";
                return false;
            }
            const uint32_t unit = next_texture++;
            pipeline->sampled_texture_units_[binding] = static_cast<int32_t>(unit);
            image_unit_by_id[resource.id] = unit;
            compiler.set_decoration(resource.id, spv::DecorationBinding, unit);
            return true;
        };
        for (const auto& resource : resources.sampled_images) {
            if (!add_sampled_image(resource)) {
                return false;
            }
        }
        for (const auto& resource : resources.separate_images) {
            if (!add_sampled_image(resource)) {
                return false;
            }
        }

        for (const auto& resource : resources.storage_images) {
            const uint32_t binding =
                compiler.get_decoration(resource.id, spv::DecorationBinding);
            if (binding < RHI_BINDING_UAV_BASE ||
                binding >= RHI_BINDING_UAV_BASE + RHI_BINDING_SLOTS_PER_CLASS) {
                *error = "gl: storage image binding must use UAV slots";
                return false;
            }
            if (next_image >= max_image_units) {
                *error = "gl: compute shader exceeds GL_MAX_IMAGE_UNITS";
                return false;
            }
            const uint32_t unit = next_image++;
            pipeline->storage_image_units_[binding] = static_cast<int32_t>(unit);
            compiler.set_decoration(resource.id, spv::DecorationBinding, unit);
        }

        std::unordered_map<uint32_t, uint32_t> sampler_slot_by_id;
        for (const auto& resource : resources.separate_samplers) {
            const uint32_t binding =
                compiler.get_decoration(resource.id, spv::DecorationBinding);
            const uint32_t slot = binding >= RHI_BINDING_UAV_BASE + RHI_BINDING_SLOTS_PER_CLASS
                                      ? binding - (RHI_BINDING_UAV_BASE + RHI_BINDING_SLOTS_PER_CLASS)
                                      : binding;
            if (slot >= RHI_BINDING_SLOTS_PER_CLASS) {
                *error = "gl: compute sampler binding is out of range";
                return false;
            }
            sampler_slot_by_id[resource.id] = slot;
        }

        compiler.build_combined_image_samplers();
        spirv_cross_util::inherit_combined_sampler_bindings(compiler);
        for (const auto& combined : compiler.get_combined_image_samplers()) {
            const auto image_it = image_unit_by_id.find(combined.image_id);
            const auto sampler_it = sampler_slot_by_id.find(combined.sampler_id);
            if (image_it != image_unit_by_id.end() &&
                sampler_it != sampler_slot_by_id.end()) {
                pipeline->sampler_texture_units_[sampler_it->second].push_back(image_it->second);
            }
        }
        *out_source = compiler.compile();
        return true;
    } catch (const std::exception& exception) {
        *error = std::string("gl: compute SPIR-V to GLSL translation failed: ") +
                 exception.what();
        return false;
    }
}

}  // namespace

GlPipeline::GlPipeline(GlDevice* device, const rhi_pipeline_desc_t& desc) : device_(device) {
    buffer_bindings_.fill(-1);
    sampled_texture_units_.fill(-1);
    storage_image_units_.fill(-1);
    color_format_ = desc.color_format;
    if (desc.struct_size >= sizeof(rhi_pipeline_desc_t)) {
        depth_format_ = desc.depth_format;
        depth_test_enable_ = desc.depth_test_enable;
        depth_write_enable_ = desc.depth_write_enable;
        depth_compare_op_ = desc.depth_compare_op;
    }
    push_constant_size_ = desc.push_constant_size;
    push_constant_stages_ = desc.push_constant_stages;
    vertex_stride_ = desc.vertex_stride;
    cull_mode_ = desc.cull_mode;
    if (desc.vertex_attribute_count > 0 && desc.vertex_attributes != nullptr) {
        attributes_.assign(desc.vertex_attributes,
                           desc.vertex_attributes + desc.vertex_attribute_count);
    }
}

GlPipeline::GlPipeline(GlDevice* device, const rhi_compute_pipeline_desc_t& desc)
    : device_(device) {
    buffer_bindings_.fill(-1);
    sampled_texture_units_.fill(-1);
    storage_image_units_.fill(-1);
    is_compute_ = true;
    color_format_ = 0;
    push_constant_size_ = desc.push_constant_size;
    push_constant_stages_ = desc.push_constant_stages;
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
    if (desc.struct_size >= sizeof(rhi_pipeline_desc_t) && desc.depth_format != 0) {
        GlFormatInfo depth_info{};
        if (!gl_format_info(desc.depth_format, &depth_info) || !depth_info.depth) {
            return make_status(RHI_ERR_UNSUPPORTED, "gl: unsupported pipeline depth_format");
        }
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

base::Result<std::unique_ptr<BackendPipeline>> GlDevice::create_compute_pipeline(
    const rhi_compute_pipeline_desc_t& desc) {
    GlContextScope scope(&context_);
    if (!scope.ok()) {
        return make_status(RHI_ERR_BACKEND, "gl: failed to make context current");
    }
    GLint max_ssbo = 0;
    GLint max_images = 0;
    GLint max_textures = 0;
    GLint max_ubos = 0;
    glGetIntegerv(GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS, &max_ssbo);
    glGetIntegerv(GL_MAX_IMAGE_UNITS, &max_images);
    glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS, &max_textures);
    glGetIntegerv(GL_MAX_UNIFORM_BUFFER_BINDINGS, &max_ubos);
    if (max_ssbo <= 0 || max_images <= 0 || max_textures <= 0 || max_ubos <= 1) {
        return make_status(RHI_ERR_UNSUPPORTED, "gl: compute limits are unavailable");
    }

    auto pipeline = std::make_unique<GlPipeline>(this, desc);
    std::string compute_glsl;
    std::string error;
    if (!translate_compute_spirv(desc.compute_spirv, desc.compute_spirv_size,
                                 desc.compute_entry_point, pipeline.get(),
                                 static_cast<uint32_t>(max_ssbo),
                                 static_cast<uint32_t>(max_images),
                                 static_cast<uint32_t>(max_textures),
                                 static_cast<uint32_t>(max_ubos), &compute_glsl, &error)) {
        return make_status(RHI_ERR_VALIDATION, error);
    }
    GLuint shader = compile_shader(GL_COMPUTE_SHADER, compute_glsl, &error);
    if (shader == 0) {
        return make_status(RHI_ERR_VALIDATION, error);
    }
    GLuint program = glCreateProgram();
    if (program == 0) {
        glDeleteShader(shader);
        return make_status(RHI_ERR_BACKEND, "gl: glCreateProgram failed");
    }
    glAttachShader(program, shader);
    glLinkProgram(program);
    glDeleteShader(shader);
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
        return make_status(RHI_ERR_VALIDATION, "gl: compute program link failed: " + log);
    }
    pipeline->program_ = program;

    if (desc.push_constant_size > 0) {
        GLint block_count = 0;
        glGetProgramiv(program, GL_ACTIVE_UNIFORM_BLOCKS, &block_count);
        if (block_count <= 0) {
            return make_status(RHI_ERR_VALIDATION,
                               "gl: compute push constant uniform block not found");
        }
        GLint chosen_block = 0;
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
    base::Status status = gl_error_status("gl compute pipeline setup");
    if (!status.ok()) {
        return status;
    }
    std::unique_ptr<BackendPipeline> out = std::move(pipeline);
    return out;
}

}  // namespace rookie::rhi::gl
