#pragma once

#include "Framebuffer.h"

namespace R2BOY::Common
{
    // Duas amostras por dot. Os bits altos guardam os sinais de prioridade
    // presentes quando o pixel sai dos FIFOs. Ver também shaders/gb.hlsl.
    struct VideoDot
    {
        static constexpr unsigned Visible = 1u << 16, Priority = 1u << 17;
        static constexpr unsigned Color = 1u << 18, NonZero = 1u << 19, Master = 1u << 20;
        static constexpr unsigned Resolved = 1u << 31;
        std::uint32_t background, object;

        std::uint32_t resolve() const
        {
            if (object & Resolved)
                return background;
            const bool blocked = (background & NonZero) && (background & Master) &&
                                 ((background | object) & Priority);
            const auto sample = (object & Visible) && !blocked ? object : background;
            if (!(sample & Visible))
                return 0xffffffff;
            if (!(background & Color))
                return 0xff000000u | ((3 - (sample & 3)) * 0x555555u);
            const auto expand = [](unsigned n)
            { return ((n & 31) << 3) | ((n & 31) >> 2); };
            return 0xff000000u | (expand(sample) << 16) | (expand(sample >> 5) << 8) | expand(sample >> 10);
        }
    };
    using VideoRaster = std::array<VideoDot, Constants::ScreenWidth * Constants::ScreenHeight>;

    struct VideoFrame
    {
        const Framebuffer *pixels;
        const VideoRaster *raster;
    };
}