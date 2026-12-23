// Same bit layout as Common::VideoDot. Palette samples are latched at FIFO output.
ByteAddressBuffer dots : register(t0, space0);
RWTexture2D<float4> image : register(u0, space1);
cbuffer Display : register(b0, space2)
{
    uint4 palette[4];
    uint recolor;
    uint brightness;
};

uint3 unpackRGB(uint c)
{
    return uint3(c >> 16, c >> 8, c) & 255u;
}

[numthreads(16, 16, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint2 pos = id.xy;
    uint2 pair = dots.Load2((pos.y * 160 + pos.x) * 8);
    uint bg = pair.x, obj = pair.y;
    uint3 rgb;
    if (obj & 0x80000000u)
        rgb = unpackRGB(bg);
    else
    {
        bool blocked = (bg & 0x80000u) && (bg & 0x100000u) && ((bg | obj) & 0x20000u);
        uint pixel = (obj & 0x10000u) && !blocked ? obj : bg;
        if (!(pixel & 0x10000u))
            rgb = 255u;
        else if (bg & 0x40000u)
        {
            uint3 channels = uint3(pixel, pixel >> 5, pixel >> 10) & 31u;
            rgb = (channels << 3) | (channels >> 2);
        }
        else
            rgb = (3u - (pixel & 3u)) * 85u;
    }
    if (recolor && rgb.r == rgb.g && rgb.g == rgb.b && (rgb.r % 85u) == 0)
        rgb = unpackRGB(palette[(pos.y & 1u) * 2 + (pos.x & 1u)][3u - rgb.r / 85u]);
    if (pos.y & 1u)
        rgb = (rgb * brightness + 50u) / 100u;
    image[pos] = float4(rgb, 255) / 255.0;
}
