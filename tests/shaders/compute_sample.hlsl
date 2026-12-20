Texture2D<float4> source_image : register(t0);
SamplerState source_sampler : register(s0);
RWTexture2D<float4> dest_image : register(u0);

[numthreads(8, 8, 1)]
void CSMain(uint3 id : SV_DispatchThreadID) {
    dest_image[id.xy] = source_image.SampleLevel(source_sampler, float2(0.5, 0.5), 0.0);
}
