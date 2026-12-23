#pragma once

#include "Common/VideoRaster.h"
#include "DisplayMenu.h"

namespace R2BOY::Window
{
    class PPUGPU
    {
    public:
        PPUGPU() = default;
        ~PPUGPU();
        PPUGPU(const PPUGPU &) = delete;
        PPUGPU &operator=(const PPUGPU &) = delete;

        bool initialize(SDL_Renderer *renderer);
        SDL_Texture *present(const Common::VideoRaster &raster, const DisplaySettings &display,
                             const PalettePreset &preset, bool dmg);

    private:
        SDL_GPUDevice *device_ = nullptr;
        SDL_GPUComputePipeline *pipeline_ = nullptr;
        SDL_GPUBuffer *input_ = nullptr;
        SDL_GPUTransferBuffer *upload_ = nullptr;
        SDL_GPUTexture *output_ = nullptr;
        SDL_Texture *view_ = nullptr;
    };
}