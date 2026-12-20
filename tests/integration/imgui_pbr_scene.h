#ifndef RHI_TEST_IMGUI_PBR_SCENE_H
#define RHI_TEST_IMGUI_PBR_SCENE_H

#include <cstdint>
#include <string>
#include <vector>

#include "rhi_c.h"

namespace rookie::rhi::test {

inline constexpr uint8_t kPbrSceneBackground[4] = {16, 20, 28, 255};

struct PbrMaterial {
    float base_color[3] = {0.95F, 0.64F, 0.54F};
    float metallic = 1.0F;
    float roughness = 0.30F;
};

struct PbrSceneConfig {
    int width = 320;
    int height = 240;
    PbrMaterial material;
    // Single HLSL source path; RHI itself compiles VSMain/PSMain at runtime and caches
    // them using driver/API/compiler metadata plus the shader content hash.
    const char* shader_path = "tests/shaders/pbr.hlsl";
    uint32_t backend = RHI_BACKEND_VULKAN;
};

struct PbrSceneFrame {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgba;
    int vertex_count = 0;
    int index_count = 0;
    int triangle_count = 0;
    bool rendered_with_rhi = false;
    uint32_t backend = 0;
    uint32_t draw_calls = 0;
    std::string error;
};

// Builds one headless Dear ImGui frame whose background draw list contains a
// UV sphere, then renders that geometry through the RHI Vulkan backend using a
// Cook-Torrance graphics pipeline and reads the offscreen color target back.
PbrSceneFrame RenderPbrScene(const PbrSceneConfig& config);

// Writes an RGB PPM image (useful for inspecting the rendered test scene).
bool WritePpm(const char* path, const PbrSceneFrame& frame);

}  // namespace rookie::rhi::test

#endif  // RHI_TEST_IMGUI_PBR_SCENE_H
