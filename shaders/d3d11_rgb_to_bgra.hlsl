// Packed R8 indices plus RGBA palette, with the legacy RGB24 fallback.
ByteAddressBuffer inputRGB : register(t0);
RWTexture2D<unorm float4> outputBGRA : register(u0);
cbuffer Constants : register(b0)
{
    uint width;
    uint height;
    uint indexedInput;
    uint padding;
};

uint loadByte(uint offset)
{
    return (inputRGB.Load(offset & ~3u) >> ((offset & 3u) * 8u)) & 255u;
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= width || id.y >= height) return;
    uint pixel = id.y * width + id.x;
    uint3 rgb;
    if (indexedInput != 0u)
    {
        uint paletteOffset = (width * height + 3u) & ~3u;
        uint color = inputRGB.Load(paletteOffset + loadByte(pixel) * 4u);
        rgb = uint3(color & 255u, (color >> 8) & 255u, (color >> 16) & 255u);
    }
    else
    {
        uint offset = pixel * 3u;
        rgb = uint3(loadByte(offset), loadByte(offset + 1u), loadByte(offset + 2u));
    }
    // Typed BGRA UAV writes use logical RGBA channel order.
    outputBGRA[id.xy] = float4(float3(rgb) / 255.0, 1.0);
}
