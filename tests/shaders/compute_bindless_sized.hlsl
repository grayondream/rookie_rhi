Texture2D<float4> textures[16] : register(t0, space1);
StructuredBuffer<float4> buffers[16] : register(t1, space1);
SamplerState samplers[16] : register(s0, space1);
RWTexture2D<float4> outputs[16] : register(u0, space1);
StructuredBuffer<uint> bindless_indices : register(t0, space2);

[numthreads(1, 1, 1)]
void CSMain(uint3 id : SV_DispatchThreadID) {
    uint texture_slot = bindless_indices[0];
    uint buffer_slot = bindless_indices[1];
    uint sampler_slot = bindless_indices[2];
    uint output_slot = bindless_indices[3];
    float4 sampled = textures[texture_slot].SampleLevel(samplers[sampler_slot], float2(0.5, 0.5), 0.0);
    outputs[output_slot][id.xy] = sampled + buffers[buffer_slot][id.x];
}
