#include "backends/vulkan/vulkan_internal.h"

#include <algorithm>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include <spirv_cross/spirv_cross.hpp>

#include "rhi_status_bridge.h"

namespace rookie::rhi::vk {
namespace {

base::Status vk_error(const char* call, VkResult result) {
    if (result == VK_ERROR_OUT_OF_DEVICE_MEMORY || result == VK_ERROR_OUT_OF_HOST_MEMORY) {
        return make_status(RHI_ERR_OUT_OF_MEMORY,
                           std::string("vulkan: ") + call + " failed (VkResult " +
                               std::to_string(result) + ")");
    }
    if (result == VK_ERROR_DEVICE_LOST) {
        return make_status(RHI_ERR_DEVICE_LOST,
                           std::string("vulkan: ") + call + " failed (VkResult " +
                               std::to_string(result) + ")");
    }
    return make_status(RHI_ERR_BACKEND, std::string("vulkan: ") + call + " failed (VkResult " +
                                             std::to_string(result) + ")");
}

VkFormat to_vk_color_format(uint32_t format) {
    switch (format) {
        case RHI_FORMAT_R8_UNORM:
            return VK_FORMAT_R8_UNORM;
        case RHI_FORMAT_R8_SNORM:
            return VK_FORMAT_R8_SNORM;
        case RHI_FORMAT_R8_UINT:
            return VK_FORMAT_R8_UINT;
        case RHI_FORMAT_RG8_UNORM:
            return VK_FORMAT_R8G8_UNORM;
        case RHI_FORMAT_RG8_SNORM:
            return VK_FORMAT_R8G8_SNORM;
        case RHI_FORMAT_RG8_UINT:
            return VK_FORMAT_R8G8_UINT;
        case RHI_FORMAT_RGBA8_UNORM:
            return VK_FORMAT_R8G8B8A8_UNORM;
        case RHI_FORMAT_RGBA8_SRGB:
            return VK_FORMAT_R8G8B8A8_SRGB;
        case RHI_FORMAT_BGRA8_UNORM:
            return VK_FORMAT_B8G8R8A8_UNORM;
        case RHI_FORMAT_BGRA8_SRGB:
            return VK_FORMAT_B8G8R8A8_SRGB;
        case RHI_FORMAT_RGBA16_UNORM:
            return VK_FORMAT_R16G16B16A16_UNORM;
        case RHI_FORMAT_RGBA16_FLOAT:
            return VK_FORMAT_R16G16B16A16_SFLOAT;
        case RHI_FORMAT_R32_FLOAT:
            return VK_FORMAT_R32_SFLOAT;
        case RHI_FORMAT_RG16_FLOAT:
            return VK_FORMAT_R16G16_SFLOAT;
        case RHI_FORMAT_RGBA32_FLOAT:
            return VK_FORMAT_R32G32B32A32_SFLOAT;
        default:
            return VK_FORMAT_UNDEFINED;
    }
}

VkFormat to_vk_depth_format(uint32_t format) {
    switch (format) {
        case RHI_FORMAT_D32_FLOAT:
            return VK_FORMAT_D32_SFLOAT;
        case RHI_FORMAT_D24_UNORM_S8_UINT:
            return VK_FORMAT_D24_UNORM_S8_UINT;
        default:
            return VK_FORMAT_UNDEFINED;
    }
}

VkCompareOp to_vk_compare_op(uint32_t op) {
    switch (op) {
        case RHI_COMPARE_NEVER:
            return VK_COMPARE_OP_NEVER;
        case RHI_COMPARE_LESS:
            return VK_COMPARE_OP_LESS;
        case RHI_COMPARE_EQUAL:
            return VK_COMPARE_OP_EQUAL;
        case RHI_COMPARE_LESS_EQUAL:
            return VK_COMPARE_OP_LESS_OR_EQUAL;
        case RHI_COMPARE_GREATER:
            return VK_COMPARE_OP_GREATER;
        case RHI_COMPARE_NOT_EQUAL:
            return VK_COMPARE_OP_NOT_EQUAL;
        case RHI_COMPARE_GREATER_EQUAL:
            return VK_COMPARE_OP_GREATER_OR_EQUAL;
        case RHI_COMPARE_ALWAYS:
        default:
            return VK_COMPARE_OP_ALWAYS;
    }
}

VkFormat to_vk_vertex_format(uint32_t format) {
    switch (format) {
        case RHI_VERTEX_FORMAT_FLOAT2:
            return VK_FORMAT_R32G32_SFLOAT;
        case RHI_VERTEX_FORMAT_FLOAT3:
            return VK_FORMAT_R32G32B32_SFLOAT;
        case RHI_VERTEX_FORMAT_FLOAT4:
            return VK_FORMAT_R32G32B32A32_SFLOAT;
        case RHI_VERTEX_FORMAT_UBYTE4_UNORM:
            return VK_FORMAT_R8G8B8A8_UNORM;
        default:
            return VK_FORMAT_UNDEFINED;
    }
}

VkShaderStageFlags to_vk_shader_stages(uint32_t mask) {
    VkShaderStageFlags flags = 0;
    if ((mask & RHI_SHADER_STAGE_VERTEX) != 0u) {
        flags |= VK_SHADER_STAGE_VERTEX_BIT;
    }
    if ((mask & RHI_SHADER_STAGE_FRAGMENT) != 0u) {
        flags |= VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    if ((mask & RHI_SHADER_STAGE_COMPUTE) != 0u) {
        flags |= VK_SHADER_STAGE_COMPUTE_BIT;
    }
    return flags;
}

VkCullModeFlags to_vk_cull_mode(uint32_t mode) {
    switch (mode) {
        case RHI_CULL_FRONT:
            return VK_CULL_MODE_FRONT_BIT;
        case RHI_CULL_BACK:
            return VK_CULL_MODE_BACK_BIT;
        case RHI_CULL_NONE:
        default:
            return VK_CULL_MODE_NONE;
    }
}

base::Result<VkShaderModule> create_shader_module(VkDevice device, const uint32_t* code,
                                                  uint64_t size_bytes) {
    VkShaderModuleCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    info.codeSize = static_cast<size_t>(size_bytes);
    info.pCode = code;
    VkShaderModule module = VK_NULL_HANDLE;
    const VkResult result = vkCreateShaderModule(device, &info, nullptr, &module);
    if (result != VK_SUCCESS) {
        return vk_error("vkCreateShaderModule", result);
    }
    return module;
}

base::Status collect_compute_bindings(const uint32_t* words, uint64_t size_bytes,
                                      const char* entry_point,
                                      std::vector<VulkanDescriptorBinding>* out) {
    if (words == nullptr || size_bytes == 0 || (size_bytes % sizeof(uint32_t)) != 0 ||
        out == nullptr) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "vulkan: invalid compute SPIR-V input");
    }
    out->clear();
    try {
        const size_t word_count = static_cast<size_t>(size_bytes / sizeof(uint32_t));
        std::vector<uint32_t> spirv(words, words + word_count);
        spirv_cross::Compiler compiler(spirv);
        const char* entry = entry_point != nullptr ? entry_point : "main";
        compiler.set_entry_point(entry, spv::ExecutionModelGLCompute);
        const spirv_cross::ShaderResources resources = compiler.get_shader_resources();
        if (!resources.atomic_counters.empty() || !resources.acceleration_structures.empty() ||
            !resources.subpass_inputs.empty() || !resources.shader_record_buffers.empty()) {
            return make_status(RHI_ERR_UNSUPPORTED,
                               "vulkan: compute shader uses unsupported descriptor resources");
        }

        std::unordered_set<uint32_t> seen_bindings;
        std::unordered_set<uint32_t> seen_ids;
        auto add_resource = [&](const spirv_cross::Resource& resource, VkDescriptorType type,
                                uint32_t sampler_base) -> base::Status {
            if (!seen_ids.insert(resource.id).second) {
                return base::Status::success();
            }
            const uint32_t set =
                compiler.get_decoration(resource.id, spv::DecorationDescriptorSet);
            if (set == kBindlessSetIndex || set == kBindlessIndexSetIndex) {
                return base::Status::success();
            }
            if (set != 0) {
                return make_status(RHI_ERR_VALIDATION,
                                   "vulkan: compute shader uses an unsupported descriptor set");
            }
            const spirv_cross::SPIRType& resource_type =
                compiler.get_type(resource.type_id);
            if (!resource_type.array.empty()) {
                return make_status(
                    RHI_ERR_VALIDATION,
                    "vulkan: direct compute bindings cannot be descriptor arrays; use "
                    "bindless arrays in register space1");
            }
            const uint32_t binding = compiler.get_decoration(resource.id, spv::DecorationBinding);
            if (!seen_bindings.insert(binding).second) {
                return make_status(
                    RHI_ERR_VALIDATION,
                    "vulkan: compute shader has colliding descriptor bindings; recompile HLSL "
                    "through RHI");
            }
            uint32_t slot = binding;
            if (type == VK_DESCRIPTOR_TYPE_SAMPLER) {
                if (binding >= sampler_base) {
                    slot = binding - sampler_base;
                }
                if (slot >= RHI_BINDING_SLOTS_PER_CLASS) {
                    return make_status(RHI_ERR_VALIDATION,
                                       "vulkan: compute sampler binding is out of range");
                }
            } else if (type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER) {
                constexpr uint32_t kUniformBase =
                    RHI_BINDING_UAV_BASE + RHI_BINDING_SLOTS_PER_CLASS +
                    RHI_BINDING_SLOTS_PER_CLASS;
                if (binding < kUniformBase) {
                    return make_status(
                        RHI_ERR_VALIDATION,
                        "vulkan: uniform buffer binding must be compiled in HLSL space0 through RHI");
                }
                slot = binding - kUniformBase + RHI_BINDING_UBO_BASE;
                if (slot >= RHI_BINDING_UBO_BASE + RHI_BINDING_SLOTS_PER_CLASS) {
                    return make_status(RHI_ERR_VALIDATION,
                                       "vulkan: compute uniform buffer binding is out of range");
                }
            } else if (slot >= RHI_BINDING_UAV_BASE + RHI_BINDING_SLOTS_PER_CLASS) {
                return make_status(RHI_ERR_VALIDATION,
                                   "vulkan: compute resource binding is out of range");
            }
            out->push_back(VulkanDescriptorBinding{binding, slot, type});
            return base::Status::success();
        };

        constexpr uint32_t kSamplerBase = RHI_BINDING_UAV_BASE + RHI_BINDING_SLOTS_PER_CLASS;
        for (const auto& resource : resources.uniform_buffers) {
            const base::Status status =
                add_resource(resource, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kSamplerBase);
            if (!status.ok()) {
                return status;
            }
        }
        for (const auto& resource : resources.storage_buffers) {
            const base::Status status =
                add_resource(resource, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, kSamplerBase);
            if (!status.ok()) {
                return status;
            }
        }
        for (const auto& resource : resources.sampled_images) {
            const base::Status status =
                add_resource(resource, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, kSamplerBase);
            if (!status.ok()) {
                return status;
            }
        }
        for (const auto& resource : resources.separate_images) {
            const base::Status status =
                add_resource(resource, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, kSamplerBase);
            if (!status.ok()) {
                return status;
            }
        }
        for (const auto& resource : resources.storage_images) {
            const base::Status status =
                add_resource(resource, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, kSamplerBase);
            if (!status.ok()) {
                return status;
            }
        }
        for (const auto& resource : resources.separate_samplers) {
            const base::Status status =
                add_resource(resource, VK_DESCRIPTOR_TYPE_SAMPLER, kSamplerBase);
            if (!status.ok()) {
                return status;
            }
        }
        std::sort(out->begin(), out->end(),
                  [](const VulkanDescriptorBinding& a, const VulkanDescriptorBinding& b) {
                      return a.binding < b.binding;
                  });
        return base::Status::success();
    } catch (const std::exception& exception) {
        return make_status(RHI_ERR_VALIDATION,
                           std::string("vulkan: compute shader reflection failed: ") +
                               exception.what());
    }
}

}  // namespace

VulkanPipeline::VulkanPipeline(VulkanDevice* device, VkPipeline pipeline, VkPipelineLayout layout,
                               const rhi_pipeline_desc_t& desc)
    : device_(device),
      pipeline_(pipeline),
      layout_(layout),
      is_compute_(false),
      color_format_(desc.color_format),
      push_constant_size_(desc.push_constant_size),
      push_constant_stages_(desc.push_constant_stages) {}

VulkanPipeline::VulkanPipeline(VulkanDevice* device, VkPipeline pipeline, VkPipelineLayout layout,
                               VkDescriptorSetLayout descriptor_set_layout,
                               const rhi_compute_pipeline_desc_t& desc,
                               std::vector<VulkanDescriptorBinding> descriptor_bindings)
    : device_(device),
      pipeline_(pipeline),
      layout_(layout),
      descriptor_set_layout_(descriptor_set_layout),
      descriptor_bindings_(std::move(descriptor_bindings)),
      is_compute_(true),
      color_format_(0),
      push_constant_size_(desc.push_constant_size),
      push_constant_stages_(desc.push_constant_stages) {}

VulkanPipeline::~VulkanPipeline() {
    if (device_ == nullptr) {
        return;
    }
    if (pipeline_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(device_->vk_device(), pipeline_, nullptr);
    }
    if (layout_ != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(device_->vk_device(), layout_, nullptr);
    }
    if (descriptor_set_layout_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(device_->vk_device(), descriptor_set_layout_, nullptr);
    }
}

base::Result<std::unique_ptr<BackendPipeline>> VulkanDevice::create_pipeline(
    const rhi_pipeline_desc_t& desc) {
    if (!dynamic_rendering_enabled_) {
        return make_status(RHI_ERR_UNSUPPORTED,
                           "vulkan: dynamic rendering is not supported by device");
    }
    const VkFormat color_format = to_vk_color_format(desc.color_format);
    if (color_format == VK_FORMAT_UNDEFINED) {
        return make_status(RHI_ERR_UNSUPPORTED,
                           "vulkan: unsupported pipeline color_format");
    }
    VkFormat depth_format = VK_FORMAT_UNDEFINED;
    if (desc.depth_format != 0) {
        depth_format = to_vk_depth_format(desc.depth_format);
        if (depth_format == VK_FORMAT_UNDEFINED) {
            return make_status(RHI_ERR_UNSUPPORTED,
                               "vulkan: unsupported pipeline depth_format");
        }
    }

    auto vertex_module = create_shader_module(device_, desc.vertex_spirv,
                                              desc.vertex_spirv_size);
    if (!vertex_module.ok()) {
        return vertex_module.status();
    }
    auto fragment_module = create_shader_module(device_, desc.fragment_spirv,
                                                desc.fragment_spirv_size);
    if (!fragment_module.ok()) {
        vkDestroyShaderModule(device_, vertex_module.value(), nullptr);
        return fragment_module.status();
    }

    VkPushConstantRange push_range{};
    push_range.stageFlags = to_vk_shader_stages(desc.push_constant_stages);
    push_range.offset = 0;
    push_range.size = desc.push_constant_size;
    std::vector<VkDescriptorSetLayout> set_layouts;
    if (bindless_descriptor_set_layout_ != VK_NULL_HANDLE) {
        set_layouts.push_back(empty_descriptor_set_layout_);
        set_layouts.push_back(bindless_descriptor_set_layout_);
        set_layouts.push_back(index_descriptor_set_layout_);
    }
    VkPipelineLayoutCreateInfo layout_info{};
    layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    if (!set_layouts.empty()) {
        layout_info.setLayoutCount = static_cast<uint32_t>(set_layouts.size());
        layout_info.pSetLayouts = set_layouts.data();
    }
    if (desc.push_constant_size > 0) {
        layout_info.pushConstantRangeCount = 1;
        layout_info.pPushConstantRanges = &push_range;
    }
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkResult result = vkCreatePipelineLayout(device_, &layout_info, nullptr, &layout);
    if (result != VK_SUCCESS) {
        vkDestroyShaderModule(device_, vertex_module.value(), nullptr);
        vkDestroyShaderModule(device_, fragment_module.value(), nullptr);
        return vk_error("vkCreatePipelineLayout", result);
    }

    VkVertexInputBindingDescription binding{};
    binding.binding = 0;
    binding.stride = desc.vertex_stride;
    binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

    std::vector<VkVertexInputAttributeDescription> attributes;
    attributes.reserve(desc.vertex_attribute_count);
    for (uint32_t i = 0; i < desc.vertex_attribute_count; ++i) {
        const rhi_vertex_attribute_desc_t& attr = desc.vertex_attributes[i];
        VkVertexInputAttributeDescription out{};
        out.location = attr.location;
        out.binding = 0;
        out.format = to_vk_vertex_format(attr.format);
        out.offset = attr.offset;
        attributes.push_back(out);
    }

    VkPipelineVertexInputStateCreateInfo vertex_input{};
    vertex_input.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertex_input.vertexBindingDescriptionCount = 1;
    vertex_input.pVertexBindingDescriptions = &binding;
    vertex_input.vertexAttributeDescriptionCount = static_cast<uint32_t>(attributes.size());
    vertex_input.pVertexAttributeDescriptions = attributes.empty() ? nullptr : attributes.data();

    VkPipelineInputAssemblyStateCreateInfo input_assembly{};
    input_assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    input_assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    input_assembly.primitiveRestartEnable = VK_FALSE;

    VkPipelineViewportStateCreateInfo viewport_state{};
    viewport_state.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport_state.viewportCount = 1;
    viewport_state.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rasterization{};
    rasterization.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterization.depthClampEnable = VK_FALSE;
    rasterization.rasterizerDiscardEnable = VK_FALSE;
    rasterization.polygonMode = VK_POLYGON_MODE_FILL;
    rasterization.cullMode = to_vk_cull_mode(desc.cull_mode);
    rasterization.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rasterization.depthBiasEnable = VK_FALSE;
    rasterization.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo multisample{};
    multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    multisample.sampleShadingEnable = VK_FALSE;

    VkPipelineColorBlendAttachmentState blend_attachment{};
    blend_attachment.blendEnable = VK_FALSE;
    blend_attachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                      VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo color_blend{};
    color_blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    color_blend.logicOpEnable = VK_FALSE;
    color_blend.attachmentCount = 1;
    color_blend.pAttachments = &blend_attachment;

    const VkDynamicState dynamic_states[] = {VK_DYNAMIC_STATE_VIEWPORT,
                                             VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic_state{};
    dynamic_state.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic_state.dynamicStateCount = 2;
    dynamic_state.pDynamicStates = dynamic_states;

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertex_module.value();
    stages[0].pName = desc.vertex_entry_point != nullptr ? desc.vertex_entry_point : "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragment_module.value();
    stages[1].pName = desc.fragment_entry_point != nullptr ? desc.fragment_entry_point : "main";

    VkPipelineRenderingCreateInfo rendering_info{};
    rendering_info.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    rendering_info.colorAttachmentCount = 1;
    rendering_info.pColorAttachmentFormats = &color_format;
    rendering_info.depthAttachmentFormat = depth_format;
    if (depth_format == VK_FORMAT_D24_UNORM_S8_UINT) {
        rendering_info.stencilAttachmentFormat = depth_format;
    }

    VkPipelineDepthStencilStateCreateInfo depth_stencil{};
    depth_stencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depth_stencil.depthTestEnable = desc.depth_test_enable != 0u ? VK_TRUE : VK_FALSE;
    depth_stencil.depthWriteEnable = desc.depth_write_enable != 0u ? VK_TRUE : VK_FALSE;
    depth_stencil.depthCompareOp = to_vk_compare_op(desc.depth_compare_op);
    depth_stencil.depthBoundsTestEnable = VK_FALSE;
    depth_stencil.stencilTestEnable = VK_FALSE;
    depth_stencil.minDepthBounds = 0.0f;
    depth_stencil.maxDepthBounds = 1.0f;

    VkGraphicsPipelineCreateInfo pipeline_info{};
    pipeline_info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipeline_info.pNext = &rendering_info;
    pipeline_info.stageCount = 2;
    pipeline_info.pStages = stages;
    pipeline_info.pVertexInputState = &vertex_input;
    pipeline_info.pInputAssemblyState = &input_assembly;
    pipeline_info.pViewportState = &viewport_state;
    pipeline_info.pRasterizationState = &rasterization;
    pipeline_info.pMultisampleState = &multisample;
    pipeline_info.pDepthStencilState = &depth_stencil;
    pipeline_info.pColorBlendState = &color_blend;
    pipeline_info.pDynamicState = &dynamic_state;
    pipeline_info.layout = layout;
    pipeline_info.renderPass = VK_NULL_HANDLE;
    pipeline_info.subpass = 0;
    pipeline_info.basePipelineHandle = VK_NULL_HANDLE;
    pipeline_info.basePipelineIndex = -1;

    VkPipeline pipeline = VK_NULL_HANDLE;
    result = vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &pipeline_info, nullptr,
                                       &pipeline);
    vkDestroyShaderModule(device_, vertex_module.value(), nullptr);
    vkDestroyShaderModule(device_, fragment_module.value(), nullptr);
    if (result != VK_SUCCESS) {
        vkDestroyPipelineLayout(device_, layout, nullptr);
        return vk_error("vkCreateGraphicsPipelines", result);
    }

    std::unique_ptr<BackendPipeline> out =
        std::make_unique<VulkanPipeline>(this, pipeline, layout, desc);
    return out;
}

base::Result<std::unique_ptr<BackendPipeline>> VulkanDevice::create_compute_pipeline(
    const rhi_compute_pipeline_desc_t& desc) {
    std::vector<VulkanDescriptorBinding> descriptor_bindings;
    const base::Status reflect_status =
        collect_compute_bindings(desc.compute_spirv, desc.compute_spirv_size,
                                 desc.compute_entry_point, &descriptor_bindings);
    if (!reflect_status.ok()) {
        return reflect_status;
    }

    VkDescriptorSetLayout descriptor_set_layout = VK_NULL_HANDLE;
    if (!descriptor_bindings.empty()) {
        std::vector<VkDescriptorSetLayoutBinding> layout_bindings;
        layout_bindings.reserve(descriptor_bindings.size());
        for (const VulkanDescriptorBinding& binding : descriptor_bindings) {
            VkDescriptorSetLayoutBinding out{};
            out.binding = binding.binding;
            out.descriptorType = binding.type;
            out.descriptorCount = 1;
            out.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
            layout_bindings.push_back(out);
        }
        VkDescriptorSetLayoutCreateInfo set_layout_info{};
        set_layout_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        set_layout_info.bindingCount = static_cast<uint32_t>(layout_bindings.size());
        set_layout_info.pBindings = layout_bindings.data();
        const VkResult result = vkCreateDescriptorSetLayout(device_, &set_layout_info, nullptr,
                                                            &descriptor_set_layout);
        if (result != VK_SUCCESS) {
            return vk_error("vkCreateDescriptorSetLayout", result);
        }
    }

    auto module_result = create_shader_module(device_, desc.compute_spirv,
                                              desc.compute_spirv_size);
    if (!module_result.ok()) {
        if (descriptor_set_layout != VK_NULL_HANDLE) {
            vkDestroyDescriptorSetLayout(device_, descriptor_set_layout, nullptr);
        }
        return module_result.status();
    }

    VkPushConstantRange push_range{};
    push_range.stageFlags = to_vk_shader_stages(desc.push_constant_stages);
    push_range.offset = 0;
    push_range.size = desc.push_constant_size;
    std::vector<VkDescriptorSetLayout> set_layouts;
    if (bindless_descriptor_set_layout_ != VK_NULL_HANDLE) {
        set_layouts.push_back(descriptor_set_layout != VK_NULL_HANDLE
                                  ? descriptor_set_layout
                                  : empty_descriptor_set_layout_);
        set_layouts.push_back(bindless_descriptor_set_layout_);
        set_layouts.push_back(index_descriptor_set_layout_);
    } else if (descriptor_set_layout != VK_NULL_HANDLE) {
        set_layouts.push_back(descriptor_set_layout);
    }
    VkPipelineLayoutCreateInfo layout_info{};
    layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    if (!set_layouts.empty()) {
        layout_info.setLayoutCount = static_cast<uint32_t>(set_layouts.size());
        layout_info.pSetLayouts = set_layouts.data();
    }
    if (desc.push_constant_size > 0) {
        layout_info.pushConstantRangeCount = 1;
        layout_info.pPushConstantRanges = &push_range;
    }
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkResult result = vkCreatePipelineLayout(device_, &layout_info, nullptr, &layout);
    if (result != VK_SUCCESS) {
        vkDestroyShaderModule(device_, module_result.value(), nullptr);
        if (descriptor_set_layout != VK_NULL_HANDLE) {
            vkDestroyDescriptorSetLayout(device_, descriptor_set_layout, nullptr);
        }
        return vk_error("vkCreatePipelineLayout", result);
    }

    VkPipelineShaderStageCreateInfo stage{};
    stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    stage.module = module_result.value();
    stage.pName = desc.compute_entry_point != nullptr ? desc.compute_entry_point : "main";

    VkComputePipelineCreateInfo pipeline_info{};
    pipeline_info.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    pipeline_info.stage = stage;
    pipeline_info.layout = layout;
    pipeline_info.basePipelineHandle = VK_NULL_HANDLE;
    pipeline_info.basePipelineIndex = -1;

    VkPipeline pipeline = VK_NULL_HANDLE;
    result = vkCreateComputePipelines(device_, VK_NULL_HANDLE, 1, &pipeline_info, nullptr,
                                      &pipeline);
    vkDestroyShaderModule(device_, module_result.value(), nullptr);
    if (result != VK_SUCCESS) {
        vkDestroyPipelineLayout(device_, layout, nullptr);
        if (descriptor_set_layout != VK_NULL_HANDLE) {
            vkDestroyDescriptorSetLayout(device_, descriptor_set_layout, nullptr);
        }
        return vk_error("vkCreateComputePipelines", result);
    }

    std::unique_ptr<BackendPipeline> out = std::make_unique<VulkanPipeline>(
        this, pipeline, layout, descriptor_set_layout, desc, std::move(descriptor_bindings));
    return out;
}

}  // namespace rookie::rhi::vk
