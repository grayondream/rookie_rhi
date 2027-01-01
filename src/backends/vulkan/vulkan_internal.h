#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "backends/vulkan/khronos/vulkan.h"
#include "core/backend.h"

namespace rookie::rhi::vk {

// Bindless descriptor convention (HLSL register spaces):
//   set 1:  binding 0 = sampled images (t0, space1)
//           binding 1 = storage buffers (t1, space1)
//           binding 32 = storage images (u0, space1)
//           binding 64 = samplers (s0, space1)
//   set 2:  binding 0 = bindless index buffer (t0, space2)
constexpr uint32_t kBindlessSetIndex = 1;
constexpr uint32_t kBindlessIndexSetIndex = 2;
constexpr uint32_t kBindlessBindingSampledImage = 0;
constexpr uint32_t kBindlessBindingBuffer = 1;
constexpr uint32_t kBindlessBindingStorageImage = 32;
constexpr uint32_t kBindlessBindingSampler = 64;
constexpr uint32_t kBindlessIndexBinding = 0;

class VulkanDevice;
class VulkanResource;

struct VulkanMemoryAllocation {
    VkDeviceMemory memory{VK_NULL_HANDLE};
    uint64_t size{0};
    uint32_t memory_type_index{0};
    VkMemoryPropertyFlags property_flags{0};
    bool host_visible{false};
};

class VulkanMemory final : public BackendMemory {
public:
    VulkanMemory(VulkanDevice* device, VulkanMemoryAllocation allocation, uint32_t memory_type,
                 uint32_t flags);
    ~VulkanMemory() override;

    [[nodiscard]] uint64_t size() const override { return allocation_.size; }
    [[nodiscard]] uint32_t memory_type() const override { return memory_type_; }
    [[nodiscard]] uint32_t flags() const override { return flags_; }
    [[nodiscard]] VkDeviceMemory vk_memory() const { return allocation_.memory; }
    [[nodiscard]] uint32_t memory_type_index() const { return allocation_.memory_type_index; }
    [[nodiscard]] bool host_visible() const { return allocation_.host_visible; }
    [[nodiscard]] bool host_coherent() const {
        return (allocation_.property_flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0u;
    }

private:
    VulkanDevice* device_;
    VulkanMemoryAllocation allocation_;
    uint32_t memory_type_;
    uint32_t flags_;
};

class VulkanResource final : public BackendResource {
public:
    VulkanResource(VulkanDevice* device, uint32_t kind);
    ~VulkanResource() override;

    [[nodiscard]] uint32_t kind() const override { return kind_; }
    [[nodiscard]] rhi_resource_info_t info() const override { return info_; }
    base::Status map(uint64_t offset, uint64_t size, void** out_ptr) override;
    void unmap() override;
    base::Status bindless_write(uint32_t slot, uint32_t kind) override;
    base::Status export_external(uint32_t handle_type, rhi_external_memory_desc_t* out) override;

    [[nodiscard]] VkBuffer vk_buffer() const { return buffer_; }
    [[nodiscard]] VkImage vk_image() const { return image_; }
    [[nodiscard]] VkImageView vk_image_view() const { return image_view_; }
    [[nodiscard]] VkSampler vk_sampler() const { return sampler_; }
    [[nodiscard]] bool host_coherent() const { return host_coherent_; }
    [[nodiscard]] VkFormat vk_format() const { return vk_format_; }
    [[nodiscard]] uint32_t aspect_mask() const;
    [[nodiscard]] uint32_t usage() const { return usage_; }
    [[nodiscard]] bool is_external() const { return external_; }
    [[nodiscard]] bool host_visible() const { return host_visible_; }
    [[nodiscard]] uint64_t device_size() const { return device_size_; }

    VulkanDevice* device_;
    uint32_t kind_{RHI_RESOURCE_UNKNOWN};
    rhi_resource_info_t info_{};
    VkBuffer buffer_{VK_NULL_HANDLE};
    VkImage image_{VK_NULL_HANDLE};
    VkImageView image_view_{VK_NULL_HANDLE};
    VkSampler sampler_{VK_NULL_HANDLE};
    VkDeviceMemory memory_{VK_NULL_HANDLE};
    VkFormat vk_format_{VK_FORMAT_UNDEFINED};
    uint32_t usage_{0};
    uint32_t flags_{0};
    uint64_t device_size_{0};
    uint64_t memory_offset_{0};
    bool owns_memory_{false};
    bool external_{false};
    bool host_visible_{false};
    bool host_coherent_{true};
    bool mapped_{false};
    void* mapped_ptr_{nullptr};
    uint64_t map_offset_{0};
    uint64_t map_size_{0};
};

struct VulkanDescriptorBinding {
    uint32_t binding{0};
    uint32_t slot{0};
    VkDescriptorType type{VK_DESCRIPTOR_TYPE_MAX_ENUM};
};

class VulkanPipeline final : public BackendPipeline {
public:
    VulkanPipeline(VulkanDevice* device, VkPipeline pipeline, VkPipelineLayout layout,
                   const rhi_pipeline_desc_t& desc);
    VulkanPipeline(VulkanDevice* device, VkPipeline pipeline, VkPipelineLayout layout,
                   VkDescriptorSetLayout descriptor_set_layout,
                   const rhi_compute_pipeline_desc_t& desc,
                   std::vector<VulkanDescriptorBinding> descriptor_bindings);
    ~VulkanPipeline() override;

    [[nodiscard]] bool is_compute() const override { return is_compute_; }
    [[nodiscard]] uint32_t color_format() const override { return color_format_; }
    [[nodiscard]] uint32_t push_constant_size() const override { return push_constant_size_; }
    [[nodiscard]] uint32_t push_constant_stages() const override {
        return push_constant_stages_;
    }
    [[nodiscard]] VkPipeline vk_pipeline() const { return pipeline_; }
    [[nodiscard]] VkPipelineLayout vk_layout() const { return layout_; }
    [[nodiscard]] VkDescriptorSetLayout vk_descriptor_set_layout() const {
        return descriptor_set_layout_;
    }
    [[nodiscard]] const std::vector<VulkanDescriptorBinding>& descriptor_bindings() const {
        return descriptor_bindings_;
    }

private:
    VulkanDevice* device_;
    VkPipeline pipeline_{VK_NULL_HANDLE};
    VkPipelineLayout layout_{VK_NULL_HANDLE};
    VkDescriptorSetLayout descriptor_set_layout_{VK_NULL_HANDLE};
    std::vector<VulkanDescriptorBinding> descriptor_bindings_;
    bool is_compute_{false};
    uint32_t color_format_{0};
    uint32_t push_constant_size_{0};
    uint32_t push_constant_stages_{0};
};

class VulkanTimeline final : public BackendTimeline {
public:
    VulkanTimeline(VulkanDevice* device, VkSemaphore semaphore, bool owns_semaphore);
    ~VulkanTimeline() override;

    [[nodiscard]] uint64_t value() const override;
    base::Status signal_cpu(uint64_t value) override;
    base::Status wait_cpu(uint64_t value, uint64_t timeout_ns) override;
    base::Status export_external(uint32_t handle_type,
                                 rhi_external_timeline_desc_t* out) override;
    [[nodiscard]] VkSemaphore vk_semaphore() const { return semaphore_; }

private:
    VulkanDevice* device_;
    VkSemaphore semaphore_;
    bool owns_semaphore_;
};

class VulkanCommandList;

class VulkanQueue final : public BackendQueue {
public:
    VulkanQueue(VulkanDevice* device, VkQueue queue, uint32_t family_index);
    ~VulkanQueue() override;

    base::Status submit(const std::vector<BackendCommandList*>& cmds, BackendTimeline* timeline,
                        uint64_t signal_value) override;
    [[nodiscard]] bool is_idle() const override;
    void wait_idle() override;
    void poll_completed() override;
    [[nodiscard]] uint32_t family_index() const override { return family_index_; }
    [[nodiscard]] VkQueue vk_queue() const { return queue_; }

private:
    struct Submission {
        VkFence fence{VK_NULL_HANDLE};
    };

    VulkanDevice* device_;
    VkQueue queue_;
    uint32_t family_index_;
    mutable std::mutex mutex_;
    mutable std::vector<Submission> submissions_;
};

class VulkanQueryPool final : public BackendQueryPool {
public:
    VulkanQueryPool(VulkanDevice* device, uint32_t capacity);
    ~VulkanQueryPool() override;

    void reset_segment(uint32_t base, uint32_t count) override;
    BackendTimestampResult resolve(uint32_t start, uint32_t count) override;
    [[nodiscard]] VkQueryPool vk_pool() const { return pool_; }

private:
    VulkanDevice* device_;
    VkQueryPool pool_{VK_NULL_HANDLE};
    uint32_t capacity_{0};
};

class VulkanCommandList final : public BackendCommandList {
public:
    VulkanCommandList(VulkanDevice* device, uint32_t queue_type, uint32_t family_index);
    ~VulkanCommandList() override;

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

    [[nodiscard]] VkCommandBuffer vk_cmd() const { return cmd_; }
    struct TimelineWait {
        VulkanTimeline* timeline;
        uint64_t value;
    };
    struct TimelineSignal {
        VulkanTimeline* timeline;
        uint64_t value;
    };
    std::vector<TimelineWait> waits_{};
    std::vector<TimelineSignal> signals_{};

private:
    void clear_binding_state();
    void reset_descriptor_pools();
    base::Status materialize_descriptor_set(VulkanPipeline* pipeline,
                                            VkDescriptorSet* out_set);
    base::Status materialize_bindless_index_set(VkDescriptorSet* out_set);
    base::Status bind_bindless_sets(VkPipelineBindPoint bind_point);

    VulkanDevice* device_;
    uint32_t queue_type_;
    uint32_t family_index_;
    VkCommandPool pool_{VK_NULL_HANDLE};
    VulkanResource* bindless_index_buffer_{nullptr};
    uint64_t bindless_index_offset_{0};
    uint32_t bindless_root_constant_offset_{RHI_BINDLESS_NO_ROOT_CONSTANT};
    VkCommandBuffer cmd_{VK_NULL_HANDLE};
    bool recording_{false};
    bool in_render_{false};
    VulkanPipeline* current_pipeline_{nullptr};
    std::array<VulkanResource*, RHI_BINDING_UBO_BASE + RHI_BINDING_SLOTS_PER_CLASS> bound_buffers_{};
    std::array<VulkanResource*, 64> bound_textures_{};
    std::array<VulkanResource*, 32> bound_samplers_{};
    std::vector<VkDescriptorPool> descriptor_pools_;
};

class VulkanDevice final : public BackendDevice {
public:
    VulkanDevice() = default;
    ~VulkanDevice() override;

    base::Status init(const rhi_device_desc_t& desc);

    [[nodiscard]] const std::string& name() const override { return name_; }
    [[nodiscard]] uint32_t backend() const override { return RHI_BACKEND_VULKAN; }
    [[nodiscard]] const BackendCaps& caps() const override { return caps_; }
    [[nodiscard]] BackendDeviceInfo info() const override { return device_info_; }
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

    [[nodiscard]] VkDevice vk_device() const { return device_; }
    [[nodiscard]] VkPhysicalDevice physical_device() const { return physical_; }
    [[nodiscard]] VkInstance instance() const { return instance_; }
    [[nodiscard]] const VkPhysicalDeviceMemoryProperties& memory_properties() const {
        return memory_properties_;
    }
    [[nodiscard]] uint32_t api_version() const { return api_version_; }
    [[nodiscard]] bool debug_utils() const { return debug_utils_enabled_; }
    [[nodiscard]] bool host_query_reset() const { return host_query_reset_enabled_; }
    [[nodiscard]] bool dynamic_rendering() const { return dynamic_rendering_enabled_; }
    [[nodiscard]] bool draw_indirect_count() const { return draw_indirect_count_enabled_; }
    [[nodiscard]] bool external_memory_fd() const { return external_memory_fd_; }
    [[nodiscard]] bool external_semaphore_fd() const { return external_semaphore_fd_; }
    [[nodiscard]] bool external_semaphore_export() const { return external_semaphore_export_; }
    [[nodiscard]] PFN_vkCmdBeginDebugUtilsLabelEXT cmd_begin_label() const {
        return cmd_begin_label_;
    }
    [[nodiscard]] PFN_vkCmdEndDebugUtilsLabelEXT cmd_end_label() const { return cmd_end_label_; }
    [[nodiscard]] PFN_vkCmdInsertDebugUtilsLabelEXT cmd_insert_label() const {
        return cmd_insert_label_;
    }
    [[nodiscard]] PFN_vkGetMemoryFdKHR get_memory_fd() const { return get_memory_fd_; }
    [[nodiscard]] PFN_vkGetSemaphoreFdKHR get_semaphore_fd() const { return get_semaphore_fd_; }
    [[nodiscard]] PFN_vkImportSemaphoreFdKHR import_semaphore_fd() const {
        return import_semaphore_fd_;
    }

    [[nodiscard]] bool bindless_available() const {
        return bindless_descriptor_set_ != VK_NULL_HANDLE;
    }
    [[nodiscard]] VkDescriptorSet bindless_descriptor_set() const {
        return bindless_descriptor_set_;
    }
    [[nodiscard]] VkDescriptorSetLayout bindless_descriptor_set_layout() const {
        return bindless_descriptor_set_layout_;
    }
    [[nodiscard]] VkDescriptorSetLayout index_descriptor_set_layout() const {
        return index_descriptor_set_layout_;
    }
    [[nodiscard]] VkDescriptorSetLayout empty_descriptor_set_layout() const {
        return empty_descriptor_set_layout_;
    }
    [[nodiscard]] uint32_t bindless_limit() const { return bindless_limit_; }
    base::Status write_bindless_descriptor(uint32_t slot, uint32_t kind,
                                           VulkanResource* resource);

    [[nodiscard]] uint32_t find_memory_type(uint32_t type_bits, uint32_t rhi_memory_type,
                                            uint32_t flags) const;
    base::Result<VulkanMemoryAllocation> allocate_memory(VkMemoryRequirements requirements,
                                                        uint32_t rhi_memory_type,
                                                        uint32_t flags);
    [[nodiscard]] uint32_t graphics_family() const { return graphics_family_; }
    [[nodiscard]] uint32_t compute_family() const { return compute_family_; }
    [[nodiscard]] uint32_t transfer_family() const { return transfer_family_; }
    [[nodiscard]] bool has_dedicated_compute() const { return has_dedicated_compute_; }
    [[nodiscard]] bool has_dedicated_transfer() const { return has_dedicated_transfer_; }

private:
    void destroy_partial();
    void probe_capabilities(const rhi_device_desc_t& desc);
    base::Status create_bindless_resources();
    void destroy_bindless_resources();

    VkInstance instance_{VK_NULL_HANDLE};
    VkPhysicalDevice physical_{VK_NULL_HANDLE};
    VkDevice device_{VK_NULL_HANDLE};
    VkQueue graphics_queue_{VK_NULL_HANDLE};
    VkQueue compute_queue_{VK_NULL_HANDLE};
    VkQueue transfer_queue_{VK_NULL_HANDLE};
    uint32_t graphics_family_{0};
    uint32_t compute_family_{0};
    uint32_t transfer_family_{0};
    bool has_dedicated_compute_{false};
    bool has_dedicated_transfer_{false};
    bool debug_utils_enabled_{false};
    bool external_memory_fd_{false};
    bool external_semaphore_fd_{false};
    bool external_semaphore_export_{false};
    bool draw_indirect_count_enabled_{false};
    bool host_query_reset_enabled_{false};
    bool dynamic_rendering_enabled_{false};
    bool bindless_eligible_{false};
    bool bindless_update_after_bind_{false};
    bool bindless_runtime_array_{false};
    uint32_t bindless_limit_{0};
    VkDescriptorSetLayout empty_descriptor_set_layout_{VK_NULL_HANDLE};
    VkDescriptorSetLayout bindless_descriptor_set_layout_{VK_NULL_HANDLE};
    VkDescriptorSetLayout index_descriptor_set_layout_{VK_NULL_HANDLE};
    VkDescriptorPool bindless_descriptor_pool_{VK_NULL_HANDLE};
    VkDescriptorSet bindless_descriptor_set_{VK_NULL_HANDLE};
    uint32_t api_version_{0};
    BackendDeviceInfo device_info_;
    std::string name_;
    BackendCaps caps_{};
    VkPhysicalDeviceMemoryProperties memory_properties_{};
    PFN_vkCmdBeginDebugUtilsLabelEXT cmd_begin_label_{nullptr};
    PFN_vkCmdEndDebugUtilsLabelEXT cmd_end_label_{nullptr};
    PFN_vkCmdInsertDebugUtilsLabelEXT cmd_insert_label_{nullptr};
    PFN_vkGetMemoryFdKHR get_memory_fd_{nullptr};
    PFN_vkGetSemaphoreFdKHR get_semaphore_fd_{nullptr};
    PFN_vkImportSemaphoreFdKHR import_semaphore_fd_{nullptr};
};

}  // namespace rookie::rhi::vk
