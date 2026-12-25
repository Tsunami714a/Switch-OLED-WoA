RWStructuredBuffer<uint> outbuf : register(u0);
[numthreads(1, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x == 0) outbuf[0] = 0x12345678u;
}
