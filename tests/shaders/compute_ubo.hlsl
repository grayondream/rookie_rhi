cbuffer Params : register(b0) {
    float scale;
    float bias;
    float2 pad;
};

RWStructuredBuffer<float> output : register(u0);

[numthreads(64, 1, 1)]
void CSMain(uint3 id : SV_DispatchThreadID) {
    output[id.x] = float(id.x) * scale + bias + pad.x;
}
