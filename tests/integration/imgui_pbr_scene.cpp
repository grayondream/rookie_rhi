#include "imgui_pbr_scene.h"

#include "imgui.h"
#include "rhi_c.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

namespace rookie::rhi::test {
namespace {

constexpr float kPi = 3.14159265358979323846F;
constexpr float kEpsilon = 1.0e-6F;

struct Vec3 {
    float x = 0.0F;
    float y = 0.0F;
    float z = 0.0F;
};

Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 operator*(const Vec3& a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

Vec3 normalize(const Vec3& v) {
    const float len = std::sqrt(dot(v, v));
    if (len <= kEpsilon) {
        return {0.0F, 0.0F, 0.0F};
    }
    const float inv = 1.0F / len;
    return {v.x * inv, v.y * inv, v.z * inv};
}

struct MeshTriangle {
    ImVec2 p[3];
    Vec3 normal[3];
    float depth = 0.0F;
};

void build_pbr_sphere(ImDrawList* draw_list, const PbrSceneConfig& config) {
    constexpr int kStacks = 40;
    constexpr int kSlices = 80;
    const int width = std::max(config.width, 1);
    const int height = std::max(config.height, 1);

    const Vec3 eye = {0.0F, 0.10F, 4.35F};
    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    const float tan_half_fov = std::tan(32.0F * 0.5F * kPi / 180.0F);

    auto project = [&](const Vec3& p, ImVec2* out_screen, float* out_depth) {
        const float depth = eye.z - p.z;
        const float x_ndc = (p.x / (depth * tan_half_fov * aspect));
        const float y_ndc = (p.y / (depth * tan_half_fov));
        out_screen->x = (x_ndc * 0.5F + 0.5F) * static_cast<float>(width);
        out_screen->y = (1.0F - (y_ndc * 0.5F + 0.5F)) * static_cast<float>(height);
        *out_depth = depth;
    };

    std::vector<MeshTriangle> triangles;
    triangles.reserve(static_cast<size_t>(kStacks) * static_cast<size_t>(kSlices) * 2U);

    for (int stack = 0; stack < kStacks; ++stack) {
        const float theta0 = kPi * static_cast<float>(stack) / static_cast<float>(kStacks);
        const float theta1 = kPi * static_cast<float>(stack + 1) / static_cast<float>(kStacks);
        for (int slice = 0; slice < kSlices; ++slice) {
            const float phi0 = 2.0F * kPi * static_cast<float>(slice) /
                               static_cast<float>(kSlices);
            const float phi1 = 2.0F * kPi * static_cast<float>(slice + 1) /
                               static_cast<float>(kSlices);

            auto make_point = [&](float theta, float phi) {
                const float y = std::cos(theta);
                const float r = std::sin(theta);
                return Vec3{r * std::cos(phi), y, r * std::sin(phi)};
            };

            const Vec3 positions[4] = {
                make_point(theta0, phi0),
                make_point(theta1, phi0),
                make_point(theta1, phi1),
                make_point(theta0, phi1),
            };
            const int tri_indices[2][3] = {{0, 1, 2}, {0, 2, 3}};
            for (const auto& tri : tri_indices) {
                const Vec3& p0 = positions[tri[0]];
                const Vec3& p1 = positions[tri[1]];
                const Vec3& p2 = positions[tri[2]];
                const Vec3 avg_normal = normalize(p0 + p1 + p2);
                const Vec3 center = (p0 + p1 + p2) * (1.0F / 3.0F);
                const Vec3 view_dir = normalize(eye - center);
                if (dot(avg_normal, view_dir) <= 0.0F) {
                    continue;
                }

                MeshTriangle out;
                const Vec3* points[3] = {&p0, &p1, &p2};
                float avg_depth = 0.0F;
                for (int v = 0; v < 3; ++v) {
                    float depth = 0.0F;
                    project(*points[v], &out.p[v], &depth);
                    avg_depth += depth;
                    out.normal[v] = normalize(*points[v]);
                }
                out.depth = avg_depth / 3.0F;
                triangles.push_back(out);
            }
        }
    }

    std::sort(triangles.begin(), triangles.end(),
              [](const MeshTriangle& a, const MeshTriangle& b) {
                  return a.depth > b.depth;
              });
    if (triangles.empty()) {
        return;
    }

    const int index_count = static_cast<int>(triangles.size()) * 3;
    const int vertex_count = index_count;
    const ImDrawIdx base = static_cast<ImDrawIdx>(draw_list->VtxBuffer.Size);
    draw_list->PrimReserve(index_count, vertex_count);
    for (const MeshTriangle& tri : triangles) {
        for (int v = 0; v < 3; ++v) {
            // ImDrawVert.uv carries the object-space normal xy; the fragment shader reconstructs
            // normal.z for the unit sphere and evaluates Cook-Torrance PBR on the GPU.
            draw_list->PrimWriteVtx(tri.p[v], ImVec2(tri.normal[v].x, tri.normal[v].y),
                                    IM_COL32(255, 255, 255, 255));
        }
    }
    for (int i = 0; i < index_count; ++i) {
        draw_list->PrimWriteIdx(
            static_cast<ImDrawIdx>(base + static_cast<ImDrawIdx>(i)));
    }
}

void flatten_draw_data(ImDrawData* draw_data, std::vector<ImDrawVert>* vertices,
                       std::vector<uint32_t>* indices) {
    for (int list_index = 0; list_index < draw_data->CmdLists.Size; ++list_index) {
        const ImDrawList* list = draw_data->CmdLists[list_index];
        for (int cmd_index = 0; cmd_index < list->CmdBuffer.Size; ++cmd_index) {
            const ImDrawCmd& cmd = list->CmdBuffer[cmd_index];
            if (cmd.UserCallback != nullptr || cmd.ElemCount < 3) {
                continue;
            }
            const uint32_t base_vertex = static_cast<uint32_t>(vertices->size());
            for (int v = static_cast<int>(cmd.VtxOffset); v < list->VtxBuffer.Size; ++v) {
                vertices->push_back(list->VtxBuffer[v]);
            }
            for (unsigned int i = 0; i < cmd.ElemCount; ++i) {
                indices->push_back(base_vertex +
                                   static_cast<uint32_t>(list->IdxBuffer[cmd.IdxOffset + i]));
            }
        }
    }
}

struct PushConstants {
    float viewport[4];
    float base_metallic[4];
    float material[4];
};
static_assert(sizeof(PushConstants) == 48);

std::string last_rhi_error() {
    char buf[512] = {};
    rhi_get_last_error(buf, sizeof(buf));
    return std::string(buf);
}

struct SceneRhi {
    rhi_device_t device = nullptr;
    rhi_queue_t queue = nullptr;
    rhi_cmd_t cmd = nullptr;
    rhi_timeline_t timeline = nullptr;
    rhi_pipeline_t pipeline = nullptr;
    rhi_resource_t color = nullptr;
    rhi_resource_t vertex_buffer = nullptr;
    rhi_resource_t index_buffer = nullptr;
    rhi_resource_t readback = nullptr;

    ~SceneRhi() {
        if (cmd != nullptr) {
            rhi_cmd_destroy(cmd);
        }
        if (queue != nullptr) {
            rhi_queue_destroy(queue);
        }
        if (timeline != nullptr) {
            rhi_timeline_destroy(timeline);
        }
        if (pipeline != nullptr) {
            rhi_pipeline_destroy(pipeline);
        }
        if (color != nullptr) {
            rhi_resource_destroy(color);
        }
        if (vertex_buffer != nullptr) {
            rhi_resource_destroy(vertex_buffer);
        }
        if (index_buffer != nullptr) {
            rhi_resource_destroy(index_buffer);
        }
        if (readback != nullptr) {
            rhi_resource_destroy(readback);
        }
        if (device != nullptr) {
            rhi_device_destroy(device);
        }
    }
};

rhi_resource_t create_host_buffer(rhi_device_t device, uint32_t usage, uint64_t size,
                                  const void* data) {
    rhi_buffer_desc_t desc{};
    desc.struct_size = sizeof(desc);
    desc.size = size;
    desc.usage = usage | RHI_USAGE_HOST_MAPPED;
    desc.memory_type = RHI_MEMORY_HOST_VISIBLE;
    rhi_resource_t buffer = rhi_buffer_create(device, &desc);
    if (buffer == nullptr) {
        return nullptr;
    }
    void* mapped = nullptr;
    if (rhi_buffer_map(buffer, 0, size, &mapped) != RHI_OK) {
        rhi_resource_destroy(buffer);
        return nullptr;
    }
    std::memcpy(mapped, data, static_cast<size_t>(size));
    rhi_buffer_unmap(buffer);
    return buffer;
}

rhi_resource_t create_host_readback_buffer(rhi_device_t device, uint64_t size) {
    rhi_buffer_desc_t desc{};
    desc.struct_size = sizeof(desc);
    desc.size = size;
    desc.usage = RHI_USAGE_TRANSFER_DST | RHI_USAGE_HOST_MAPPED;
    desc.memory_type = RHI_MEMORY_HOST_VISIBLE;
    return rhi_buffer_create(device, &desc);
}

}  // namespace

PbrSceneFrame RenderPbrScene(const PbrSceneConfig& config) {
    PbrSceneFrame frame;
    frame.width = std::max(config.width, 1);
    frame.height = std::max(config.height, 1);
    frame.rgba.assign(static_cast<size_t>(frame.width) * static_cast<size_t>(frame.height) * 4U,
                      0);

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(static_cast<float>(frame.width), static_cast<float>(frame.height));
    io.DisplayFramebufferScale = ImVec2(1.0F, 1.0F);
    io.DeltaTime = 1.0F / 60.0F;
    io.IniFilename = nullptr;
    unsigned char* font_pixels = nullptr;
    int font_width = 0;
    int font_height = 0;
    io.Fonts->GetTexDataAsRGBA32(&font_pixels, &font_width, &font_height);

    ImGui::NewFrame();
    ImDrawList* draw_list = ImGui::GetBackgroundDrawList();
    build_pbr_sphere(draw_list, config);
    ImGui::Render();

    std::vector<ImDrawVert> vertices;
    std::vector<uint32_t> indices;
    ImDrawData* draw_data = ImGui::GetDrawData();
    if (draw_data != nullptr) {
        frame.vertex_count = draw_data->TotalVtxCount;
        frame.index_count = draw_data->TotalIdxCount;
        frame.triangle_count = frame.index_count / 3;
        flatten_draw_data(draw_data, &vertices, &indices);
    }
    ImGui::DestroyContext();

    if (vertices.empty() || indices.empty()) {
        frame.error = "ImGui produced no PBR geometry";
        return frame;
    }
    if (indices.size() > std::numeric_limits<uint32_t>::max() ||
        vertices.size() > std::numeric_limits<uint32_t>::max()) {
        frame.error = "PBR geometry exceeds uint32 index range";
        return frame;
    }

    SceneRhi rhi;
    rhi_device_desc_t device_desc{};
    device_desc.struct_size = sizeof(device_desc);
    device_desc.backend = RHI_BACKEND_VULKAN;
    device_desc.flags = RHI_DEVICE_VALIDATION;
    device_desc.adapter_index = 0;
    device_desc.app_name = "rookie_rhi_imgui_pbr_scene";
    rhi.device = rhi_device_create(&device_desc);
    if (rhi.device == nullptr) {
        frame.error = "rhi_device_create failed: " + last_rhi_error();
        return frame;
    }
    frame.backend = rhi_device_get_backend(rhi.device);

    rhi.queue = rhi_queue_create(rhi.device, RHI_QUEUE_GRAPHICS);
    rhi.cmd = rhi_cmd_create(rhi.device, RHI_QUEUE_GRAPHICS);
    rhi.timeline = rhi_timeline_create(rhi.device, 0);
    if (rhi.queue == nullptr || rhi.cmd == nullptr || rhi.timeline == nullptr) {
        frame.error = "RHI render objects creation failed: " + last_rhi_error();
        return frame;
    }

    rhi_texture_desc_t color_desc{};
    color_desc.struct_size = sizeof(color_desc);
    color_desc.width = static_cast<uint32_t>(frame.width);
    color_desc.height = static_cast<uint32_t>(frame.height);
    color_desc.depth = 1;
    color_desc.mip_levels = 1;
    color_desc.array_layers = 1;
    color_desc.sample_count = 1;
    color_desc.format = RHI_FORMAT_RGBA8_UNORM;
    color_desc.usage = RHI_USAGE_COLOR_ATTACHMENT | RHI_USAGE_TRANSFER_SRC;
    rhi.color = rhi_texture_create(rhi.device, &color_desc);
    if (rhi.color == nullptr) {
        frame.error = "rhi_texture_create(color target) failed: " + last_rhi_error();
        return frame;
    }

    const uint64_t vertex_bytes = static_cast<uint64_t>(vertices.size()) * sizeof(ImDrawVert);
    const uint64_t index_bytes = static_cast<uint64_t>(indices.size()) * sizeof(uint32_t);
    const uint64_t readback_bytes =
        static_cast<uint64_t>(frame.width) * static_cast<uint64_t>(frame.height) * 4U;
    rhi.vertex_buffer =
        create_host_buffer(rhi.device, RHI_USAGE_VERTEX, vertex_bytes, vertices.data());
    if (rhi.vertex_buffer == nullptr) {
        frame.error = "vertex buffer upload failed: " + last_rhi_error();
        return frame;
    }
    rhi.index_buffer =
        create_host_buffer(rhi.device, RHI_USAGE_INDEX, index_bytes, indices.data());
    if (rhi.index_buffer == nullptr) {
        frame.error = "index buffer upload failed: " + last_rhi_error();
        return frame;
    }
    rhi.readback = create_host_readback_buffer(rhi.device, readback_bytes);
    if (rhi.readback == nullptr) {
        frame.error = "readback buffer creation failed: " + last_rhi_error();
        return frame;
    }

    const rhi_vertex_attribute_desc_t attributes[] = {
        {0, RHI_VERTEX_FORMAT_FLOAT2,
         static_cast<uint32_t>(offsetof(ImDrawVert, pos))},
        {1, RHI_VERTEX_FORMAT_FLOAT2,
         static_cast<uint32_t>(offsetof(ImDrawVert, uv))},
    };
    rhi_pipeline_desc_t pipeline_desc{};
    pipeline_desc.struct_size = sizeof(pipeline_desc);
    // HLSL runtime compilation and disk caching are built into RHI; callers only
    // provide the shader path(s) and omit entry points to use VSMain/PSMain defaults.
    pipeline_desc.vertex_shader_path = config.shader_path;
    pipeline_desc.fragment_shader_path = config.shader_path;
    pipeline_desc.vertex_stride = static_cast<uint32_t>(sizeof(ImDrawVert));
    pipeline_desc.vertex_attributes = attributes;
    pipeline_desc.vertex_attribute_count = 2;
    pipeline_desc.color_format = RHI_FORMAT_RGBA8_UNORM;
    pipeline_desc.push_constant_size = static_cast<uint32_t>(sizeof(PushConstants));
    pipeline_desc.push_constant_stages = RHI_SHADER_STAGE_VERTEX | RHI_SHADER_STAGE_FRAGMENT;
    pipeline_desc.cull_mode = RHI_CULL_NONE;
    rhi.pipeline = rhi_pipeline_create(rhi.device, &pipeline_desc);
    if (rhi.pipeline == nullptr) {
        frame.error = "rhi_pipeline_create failed: " + last_rhi_error();
        return frame;
    }

    if (rhi_cmd_begin(rhi.cmd) != RHI_OK) {
        frame.error = "rhi_cmd_begin failed: " + last_rhi_error();
        return frame;
    }

    rhi_barrier_desc_t to_color{};
    to_color.struct_size = sizeof(to_color);
    to_color.before_stage_mask = RHI_STAGE_TOP_OF_PIPE;
    to_color.after_stage_mask = RHI_STAGE_COLOR_ATTACHMENT;
    to_color.after_access_mask = RHI_ACCESS_COLOR_ATTACHMENT_WRITE;
    to_color.layout = RHI_LAYOUT_COLOR_ATTACHMENT;
    to_color.resource = rhi.color;
    rhi_cmd_barrier_enhanced(rhi.cmd, &to_color, 1);

    rhi_render_target_desc_t target{};
    target.struct_size = sizeof(target);
    target.color_texture = rhi.color;
    target.load_op = RHI_LOAD_OP_CLEAR;
    target.clear_color[0] = static_cast<float>(kPbrSceneBackground[0]) / 255.0F;
    target.clear_color[1] = static_cast<float>(kPbrSceneBackground[1]) / 255.0F;
    target.clear_color[2] = static_cast<float>(kPbrSceneBackground[2]) / 255.0F;
    target.clear_color[3] = static_cast<float>(kPbrSceneBackground[3]) / 255.0F;
    rhi_cmd_begin_render(rhi.cmd, &target);
    rhi_cmd_bind_pipeline(rhi.cmd, rhi.pipeline);
    rhi_cmd_bind_vertex_buffer(rhi.cmd, rhi.vertex_buffer, 0);
    rhi_cmd_bind_index_buffer(rhi.cmd, rhi.index_buffer, 0, RHI_INDEX_TYPE_UINT32);

    PushConstants constants{};
    constants.viewport[0] = static_cast<float>(frame.width);
    constants.viewport[1] = static_cast<float>(frame.height);
    constants.base_metallic[0] = config.material.base_color[0];
    constants.base_metallic[1] = config.material.base_color[1];
    constants.base_metallic[2] = config.material.base_color[2];
    constants.base_metallic[3] = config.material.metallic;
    constants.material[0] = config.material.roughness;
    rhi_cmd_push_constants(rhi.cmd, RHI_SHADER_STAGE_VERTEX | RHI_SHADER_STAGE_FRAGMENT, 0,
                           static_cast<uint32_t>(sizeof(constants)), &constants);
    rhi_cmd_draw_indexed(rhi.cmd, static_cast<uint32_t>(indices.size()), 1, 0, 0, 0);
    rhi_cmd_end_render(rhi.cmd);

    rhi_barrier_desc_t to_transfer{};
    to_transfer.struct_size = sizeof(to_transfer);
    to_transfer.before_stage_mask = RHI_STAGE_COLOR_ATTACHMENT;
    to_transfer.before_access_mask = RHI_ACCESS_COLOR_ATTACHMENT_WRITE;
    to_transfer.after_stage_mask = RHI_STAGE_TRANSFER;
    to_transfer.after_access_mask = RHI_ACCESS_TRANSFER_READ;
    to_transfer.layout = RHI_LAYOUT_TRANSFER_SRC;
    to_transfer.resource = rhi.color;
    rhi_cmd_barrier_enhanced(rhi.cmd, &to_transfer, 1);
    rhi_cmd_copy_texture_to_buffer(rhi.cmd, rhi.color, rhi.readback, 0);

    const rhi_status_t end_status = rhi_cmd_end(rhi.cmd);
    if (end_status != RHI_OK) {
        frame.error = "rhi_cmd_end failed: " + last_rhi_error();
        return frame;
    }
    const rhi_status_t submit_status = rhi_queue_submit(rhi.queue, rhi.cmd, rhi.timeline, 1);
    if (submit_status != RHI_OK) {
        frame.error = "rhi_queue_submit failed: " + last_rhi_error();
        return frame;
    }
    const rhi_status_t wait_status = rhi_timeline_wait_timeout(
        rhi.timeline, 1, std::numeric_limits<uint64_t>::max());
    if (wait_status != RHI_OK) {
        frame.error = "rhi_timeline_wait_timeout failed: " + last_rhi_error();
        return frame;
    }

    void* mapped = nullptr;
    if (rhi_buffer_map(rhi.readback, 0, readback_bytes, &mapped) != RHI_OK) {
        frame.error = "readback map failed: " + last_rhi_error();
        return frame;
    }
    std::memcpy(frame.rgba.data(), mapped, static_cast<size_t>(readback_bytes));
    rhi_buffer_unmap(rhi.readback);

    const uint32_t frame_index = rhi_queue_get_last_submitted_frame_index(rhi.queue);
    rhi_frame_stats_t stats{};
    stats.struct_size = sizeof(stats);
    rhi_queue_get_frame_stats(rhi.queue, frame_index, &stats);
    frame.draw_calls = stats.draw_calls;
    frame.rendered_with_rhi = true;
    return frame;
}

bool WritePpm(const char* path, const PbrSceneFrame& frame) {
    if (path == nullptr || path[0] == '\0' || frame.width <= 0 || frame.height <= 0 ||
        frame.rgba.size() <
            static_cast<size_t>(frame.width) * static_cast<size_t>(frame.height) * 4U) {
        return false;
    }
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) {
        return false;
    }
    file << "P6\n" << frame.width << " " << frame.height << "\n255\n";
    for (size_t i = 0; i + 3U < frame.rgba.size(); i += 4U) {
        const char rgb[3] = {static_cast<char>(frame.rgba[i + 0U]),
                             static_cast<char>(frame.rgba[i + 1U]),
                             static_cast<char>(frame.rgba[i + 2U])};
        file.write(rgb, 3);
    }
    return static_cast<bool>(file);
}

}  // namespace rookie::rhi::test
