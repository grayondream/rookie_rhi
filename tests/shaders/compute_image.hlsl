struct ImageParams {
    float4 color;
};

[[vk::push_constant]] ConstantBuffer<ImageParams> pc;

RWTexture2D<float4> output_image : register(u0);

[numthreads(8, 8, 1)]
void CSMain(uint3 id : SV_DispatchThreadID) {
    output_image[id.xy] = pc.color;
}
