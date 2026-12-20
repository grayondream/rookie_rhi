struct PbrPush {
    float4 viewport;
    float4 base_metallic;
    float4 material;
};

[[vk::push_constant]] ConstantBuffer<PbrPush> pc;

static const float PI = 3.14159265358979323846;
static const float EPSILON = 1.0e-6;

struct VSOutput {
    float4 position : SV_Position;
    float2 normal_xy : TEXCOORD0;
};

VSOutput VSMain(float2 pos : POSITION0, float2 normal_xy : TEXCOORD0) {
    VSOutput output;
    float2 ndc = pos / pc.viewport.xy * 2.0 - 1.0;
    output.position = float4(ndc, 0.0, 1.0);
    output.normal_xy = normal_xy;
    return output;
}

float distribution_ggx(float no_h, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float denom = no_h * no_h * (a2 - 1.0) + 1.0;
    return a2 / (PI * denom * denom + EPSILON);
}

float geometry_schlick_ggx(float no_v, float roughness) {
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    return no_v / (no_v * (1.0 - k) + k + EPSILON);
}

float3 fresnel_schlick(float cos_theta, float3 f0) {
    float f = pow(clamp(1.0 - cos_theta, 0.0, 1.0), 5.0);
    return f0 + (float3(1.0, 1.0, 1.0) - f0) * f;
}

float3 shade_light(float3 normal, float3 view, float3 light_dir, float3 light_color,
                   float intensity, float3 base_color, float3 f0, float metallic,
                   float roughness) {
    float3 half_vec = normalize(view + light_dir);
    float no_l = max(dot(normal, light_dir), 0.0);
    if (no_l <= 0.0) {
        return float3(0.0, 0.0, 0.0);
    }
    float no_v = max(dot(normal, view), 0.0);
    float no_h = max(dot(normal, half_vec), 0.0);
    float vo_h = max(dot(view, half_vec), 0.0);

    float ndf = distribution_ggx(no_h, roughness);
    float geometry =
        geometry_schlick_ggx(no_v, roughness) * geometry_schlick_ggx(no_l, roughness);
    float3 fresnel = fresnel_schlick(vo_h, f0);
    float3 specular = fresnel * (ndf * geometry / (4.0 * no_v * no_l + EPSILON));
    float3 kd = (float3(1.0, 1.0, 1.0) - fresnel) * (1.0 - metallic);
    float3 diffuse = base_color * (kd * (1.0 / PI));
    return (diffuse + specular) * light_color * (intensity * no_l);
}

float4 PSMain(VSOutput input) : SV_Target {
    float2 nxy = clamp(input.normal_xy, float2(-1.0, -1.0), float2(1.0, 1.0));
    float nz = sqrt(max(0.0, 1.0 - dot(nxy, nxy)));
    float3 normal = normalize(float3(nxy, nz));
    float3 world_pos = normal;
    float3 eye = float3(0.0, 0.10, 4.35);
    float3 view = normalize(eye - world_pos);

    float metallic = clamp(pc.base_metallic.w, 0.0, 1.0);
    float roughness = clamp(pc.material.x, 0.045, 1.0);
    float3 base_color = pc.base_metallic.rgb;
    float3 f0 = lerp(float3(0.04, 0.04, 0.04), base_color, metallic);
    float3 color = base_color * 0.015;

    color += shade_light(normal, view, normalize(float3(-0.60, 0.62, 0.80)),
                         float3(1.00, 0.96, 0.90), 5.0, base_color, f0, metallic, roughness);
    color += shade_light(normal, view, normalize(float3(0.82, 0.28, 0.52)),
                         float3(0.55, 0.68, 1.00), 2.4, base_color, f0, metallic, roughness);
    color += shade_light(normal, view, normalize(float3(0.18, -0.82, 0.45)),
                         float3(1.00, 0.55, 0.32), 1.8, base_color, f0, metallic, roughness);

    float3 mapped = color / (float3(1.0, 1.0, 1.0) + color);
    color = clamp(pow(mapped, float3(1.0 / 2.2, 1.0 / 2.2, 1.0 / 2.2)), 0.0, 1.0);
    return float4(color, 1.0);
}
