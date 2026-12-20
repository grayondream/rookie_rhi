#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <string>
#include <vector>

#include "imgui_pbr_scene.h"

#include "rhi_c.h"

namespace rookie::rhi::test {
namespace {

struct ImageStats {
    int foreground_pixels = 0;
    int bright_pixels = 0;
    float mean_luma = 0.0F;
    float max_luma = 0.0F;
    float luma_variance = 0.0F;
};

float pixel_luma(const std::vector<uint8_t>& rgba, int width, int x, int y) {
    const size_t offset = (static_cast<size_t>(y) * static_cast<size_t>(width) +
                           static_cast<size_t>(x)) * 4U;
    return 0.2126F * static_cast<float>(rgba[offset + 0U]) +
           0.7152F * static_cast<float>(rgba[offset + 1U]) +
           0.0722F * static_cast<float>(rgba[offset + 2U]);
}

ImageStats compute_stats(const PbrSceneFrame& frame, const uint8_t background[4]) {
    ImageStats stats;
    const size_t pixel_count = static_cast<size_t>(frame.width) * static_cast<size_t>(frame.height);
    double luma_sum = 0.0;
    double luma_sq_sum = 0.0;

    for (int y = 0; y < frame.height; ++y) {
        for (int x = 0; x < frame.width; ++x) {
            const size_t offset = (static_cast<size_t>(y) * static_cast<size_t>(frame.width) +
                                   static_cast<size_t>(x)) * 4U;
            const int diff = std::abs(static_cast<int>(frame.rgba[offset + 0U]) - background[0]) +
                             std::abs(static_cast<int>(frame.rgba[offset + 1U]) - background[1]) +
                             std::abs(static_cast<int>(frame.rgba[offset + 2U]) - background[2]);
            if (diff > 12) {
                ++stats.foreground_pixels;
            }
            const float luma = pixel_luma(frame.rgba, frame.width, x, y);
            if (luma > 180.0F) {
                ++stats.bright_pixels;
            }
            stats.max_luma = std::max(stats.max_luma, luma);
            luma_sum += luma;
            luma_sq_sum += static_cast<double>(luma) * static_cast<double>(luma);
        }
    }

    const double inv = 1.0 / static_cast<double>(pixel_count);
    const double mean = luma_sum * inv;
    const double variance = std::max(0.0, luma_sq_sum * inv - mean * mean);
    stats.mean_luma = static_cast<float>(mean);
    stats.luma_variance = static_cast<float>(variance);
    return stats;
}

float mean_abs_difference(const PbrSceneFrame& a, const PbrSceneFrame& b) {
    if (a.rgba.size() != b.rgba.size() || a.rgba.empty()) {
        return 0.0F;
    }
    uint64_t sum = 0;
    for (size_t i = 0; i < a.rgba.size(); i += 4U) {
        sum += static_cast<uint64_t>(std::abs(static_cast<int>(a.rgba[i + 0U]) -
                                              static_cast<int>(b.rgba[i + 0U])));
        sum += static_cast<uint64_t>(std::abs(static_cast<int>(a.rgba[i + 1U]) -
                                              static_cast<int>(b.rgba[i + 1U])));
        sum += static_cast<uint64_t>(std::abs(static_cast<int>(a.rgba[i + 2U]) -
                                              static_cast<int>(b.rgba[i + 2U])));
    }
    const double denom = static_cast<double>(a.rgba.size() / 4U) * 3.0;
    return static_cast<float>(static_cast<double>(sum) / denom);
}

TEST(ImGuiPbrScene, DrawsShadedSphereThroughImGuiAndRhi) {
    PbrSceneConfig config;
    config.width = 320;
    config.height = 240;
    config.material.base_color[0] = 0.95F;
    config.material.base_color[1] = 0.64F;
    config.material.base_color[2] = 0.54F;
    config.material.metallic = 1.0F;
    config.material.roughness = 0.30F;

    const PbrSceneFrame frame = RenderPbrScene(config);
    EXPECT_TRUE(frame.rendered_with_rhi) << frame.error;
    EXPECT_TRUE(frame.error.empty()) << frame.error;
    EXPECT_EQ(frame.backend, RHI_BACKEND_VULKAN);
    EXPECT_EQ(frame.draw_calls, 1u);
    ASSERT_EQ(frame.width, config.width);
    ASSERT_EQ(frame.height, config.height);
    ASSERT_EQ(frame.rgba.size(),
              static_cast<size_t>(frame.width) * static_cast<size_t>(frame.height) * 4U);

    EXPECT_GT(frame.vertex_count, 1000);
    EXPECT_GT(frame.index_count, 3000);
    EXPECT_EQ(frame.index_count % 3, 0);
    EXPECT_GT(frame.triangle_count, 1000);

    const uint8_t background[4] = {kPbrSceneBackground[0], kPbrSceneBackground[1],
                                   kPbrSceneBackground[2], kPbrSceneBackground[3]};
    const ImageStats stats = compute_stats(frame, background);
    EXPECT_GT(stats.foreground_pixels, config.width * config.height / 8);
    EXPECT_LT(stats.foreground_pixels, config.width * config.height * 4 / 5);
    EXPECT_GT(stats.max_luma, 200.0F);
    EXPECT_GT(stats.luma_variance, 250.0F);

    // Corners stay background; the center of the projected sphere is shaded.
    const size_t top_left = 0U;
    EXPECT_EQ(frame.rgba[top_left + 0U], background[0]);
    EXPECT_EQ(frame.rgba[top_left + 1U], background[1]);
    EXPECT_EQ(frame.rgba[top_left + 2U], background[2]);

    const size_t center = (static_cast<size_t>(frame.height / 2) *
                               static_cast<size_t>(frame.width) +
                           static_cast<size_t>(frame.width / 2)) * 4U;
    const int center_diff = std::abs(static_cast<int>(frame.rgba[center + 0U]) - background[0]) +
                            std::abs(static_cast<int>(frame.rgba[center + 1U]) - background[1]) +
                            std::abs(static_cast<int>(frame.rgba[center + 2U]) - background[2]);
    EXPECT_GT(center_diff, 30);

    const char* output = std::getenv("RHI_IMGUI_PBR_OUTPUT");
    if (output != nullptr && output[0] != '\0') {
        EXPECT_TRUE(WritePpm(output, frame)) << "output=" << output;
    }
}

TEST(ImGuiPbrScene, DrawsShadedSphereThroughOpenGlBackend) {
    PbrSceneConfig config;
    config.width = 320;
    config.height = 240;
    config.backend = RHI_BACKEND_GL;
    config.material.base_color[0] = 0.95F;
    config.material.base_color[1] = 0.64F;
    config.material.base_color[2] = 0.54F;
    config.material.metallic = 1.0F;
    config.material.roughness = 0.30F;

    const PbrSceneFrame frame = RenderPbrScene(config);
    EXPECT_TRUE(frame.rendered_with_rhi) << frame.error;
    EXPECT_TRUE(frame.error.empty()) << frame.error;
    EXPECT_EQ(frame.backend, RHI_BACKEND_GL);
    EXPECT_EQ(frame.draw_calls, 1u);
    ASSERT_EQ(frame.width, config.width);
    ASSERT_EQ(frame.height, config.height);
    ASSERT_EQ(frame.rgba.size(),
              static_cast<size_t>(frame.width) * static_cast<size_t>(frame.height) * 4U);

    const uint8_t background[4] = {kPbrSceneBackground[0], kPbrSceneBackground[1],
                                   kPbrSceneBackground[2], kPbrSceneBackground[3]};
    const ImageStats stats = compute_stats(frame, background);
    EXPECT_GT(stats.foreground_pixels, config.width * config.height / 8);
    EXPECT_LT(stats.foreground_pixels, config.width * config.height * 4 / 5);
    EXPECT_GT(stats.max_luma, 200.0F);
    EXPECT_GT(stats.luma_variance, 250.0F);

    EXPECT_EQ(frame.rgba[0], background[0]);
    EXPECT_EQ(frame.rgba[1], background[1]);
    EXPECT_EQ(frame.rgba[2], background[2]);

    const size_t center = (static_cast<size_t>(frame.height / 2) *
                               static_cast<size_t>(frame.width) +
                           static_cast<size_t>(frame.width / 2)) * 4U;
    const int center_diff = std::abs(static_cast<int>(frame.rgba[center + 0U]) - background[0]) +
                            std::abs(static_cast<int>(frame.rgba[center + 1U]) - background[1]) +
                            std::abs(static_cast<int>(frame.rgba[center + 2U]) - background[2]);
    EXPECT_GT(center_diff, 30);

    const char* output = std::getenv("RHI_IMGUI_PBR_OUTPUT");
    if (output != nullptr && output[0] != '\0') {
        EXPECT_TRUE(WritePpm(output, frame)) << "output=" << output;
    }
}

TEST(ImGuiPbrScene, MetallicAndRoughnessChangePbrResponse) {
    PbrSceneConfig smooth_metal;
    smooth_metal.width = 224;
    smooth_metal.height = 168;
    smooth_metal.material.base_color[0] = 0.90F;
    smooth_metal.material.base_color[1] = 0.90F;
    smooth_metal.material.base_color[2] = 0.90F;
    smooth_metal.material.metallic = 1.0F;
    smooth_metal.material.roughness = 0.12F;

    PbrSceneConfig rough_dielectric = smooth_metal;
    rough_dielectric.material.metallic = 0.0F;
    rough_dielectric.material.roughness = 0.88F;

    const PbrSceneFrame metal_frame = RenderPbrScene(smooth_metal);
    const PbrSceneFrame dielectric_frame = RenderPbrScene(rough_dielectric);
    EXPECT_TRUE(metal_frame.rendered_with_rhi) << metal_frame.error;
    EXPECT_TRUE(dielectric_frame.rendered_with_rhi) << dielectric_frame.error;
    EXPECT_EQ(metal_frame.draw_calls, 1u);
    EXPECT_EQ(dielectric_frame.draw_calls, 1u);

    const uint8_t background[4] = {kPbrSceneBackground[0], kPbrSceneBackground[1],
                                   kPbrSceneBackground[2], kPbrSceneBackground[3]};
    const ImageStats metal_stats = compute_stats(metal_frame, background);
    const ImageStats dielectric_stats = compute_stats(dielectric_frame, background);

    EXPECT_GT(mean_abs_difference(metal_frame, dielectric_frame), 8.0F);
    EXPECT_GT(metal_stats.max_luma, dielectric_stats.max_luma * 0.9F);
    EXPECT_NE(metal_stats.bright_pixels, dielectric_stats.bright_pixels);
    EXPECT_GT(metal_stats.luma_variance, 100.0F);
    EXPECT_GT(dielectric_stats.luma_variance, 100.0F);
}

}  // namespace
}  // namespace rookie::rhi::test
