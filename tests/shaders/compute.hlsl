struct ComputeParams {
    uint count;
    float scale;
    float bias;
    uint reserved;
};

[[vk::push_constant]] ConstantBuffer<ComputeParams> pc;

StructuredBuffer<float> input_data : register(t0);
RWStructuredBuffer<float> output_data : register(u0);

[numthreads(64, 1, 1)]
void CSMain(uint3 id : SV_DispatchThreadID) {
    if (id.x < pc.count) {
        output_data[id.x] = input_data[id.x] * pc.scale + pc.bias;
    }
}
