[numthreads(1, 1, 1)]
void CSMain(uint3 id : SV_DispatchThreadID) {
    // No resources: used to exercise indirect dispatch plumbing.
    uint unused = id.x;
}
