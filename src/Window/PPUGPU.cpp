#include "PPUGPU.h"
#include <algorithm>
#include <cstring>
#ifdef _WIN32
#include <windows.h>
#include <d3dcompiler.h>
#endif

namespace R2BOY::Window
{
    constexpr unsigned width = Common::Constants::ScreenWidth, height = Common::Constants::ScreenHeight;
    static_assert(width == 160 && height == 144 && sizeof(Common::VideoDot) == 8);

    PPUGPU::~PPUGPU()
    {
        if (view_)
            SDL_DestroyTexture(view_);
        if (output_)
            SDL_ReleaseGPUTexture(device_, output_);
        if (upload_)
            SDL_ReleaseGPUTransferBuffer(device_, upload_);
        if (input_)
            SDL_ReleaseGPUBuffer(device_, input_);
        if (pipeline_)
            SDL_ReleaseGPUComputePipeline(device_, pipeline_);
    }

    bool PPUGPU::initialize(SDL_Renderer *renderer)
    {
#ifdef _WIN32
        device_ = SDL_GetGPURendererDevice(renderer);
        if (!device_ || SDL_strcmp(SDL_GetGPUDeviceDriver(device_), "direct3d12") != 0)
            return SDL_SetError("PPUGPU requires Direct3D 12");
        static constexpr char shader[] =
#include "GBShader.inc"
            ;
        ID3DBlob *code = nullptr, *errors = nullptr;
        const auto hr = D3DCompile(shader, sizeof(shader) - 1, "gb.hlsl", nullptr, nullptr, "main", "cs_5_1",
                                   D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors);
        if (errors)
        {
            SDL_Log("PPUGPU: %s", static_cast<char *>(errors->GetBufferPointer()));
            errors->Release();
        }
        if (FAILED(hr))
            return SDL_SetError("Unable to compile Game Boy compute shader");
        SDL_GPUComputePipelineCreateInfo info{};
        info.code = static_cast<const Uint8 *>(code->GetBufferPointer());
        info.code_size = code->GetBufferSize();
        info.entrypoint = "main";
        info.format = SDL_GPU_SHADERFORMAT_DXBC;
        info.num_readonly_storage_buffers = info.num_readwrite_storage_textures = info.num_uniform_buffers = 1;
        info.threadcount_x = info.threadcount_y = 16;
        info.threadcount_z = 1;
        pipeline_ = SDL_CreateGPUComputePipeline(device_, &info);
        code->Release();
        if (!pipeline_)
            return false;
        const SDL_GPUBufferCreateInfo in{SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ, sizeof(Common::VideoRaster), 0};
        const SDL_GPUTransferBufferCreateInfo up{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, in.size, 0};
        input_ = SDL_CreateGPUBuffer(device_, &in);
        upload_ = SDL_CreateGPUTransferBuffer(device_, &up);
        SDL_GPUTextureCreateInfo out{};
        out.type = SDL_GPU_TEXTURETYPE_2D;
        out.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        out.usage = SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        out.width = width;
        out.height = height;
        out.layer_count_or_depth = out.num_levels = 1;
        output_ = SDL_CreateGPUTexture(device_, &out);
        if (!output_ || !input_ || !upload_)
            return false;
        const auto props = SDL_CreateProperties();
        if (!props)
            return false;
        if (SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_RGBA32) &&
            SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, width) &&
            SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, height) &&
            SDL_SetPointerProperty(props, SDL_PROP_TEXTURE_CREATE_GPU_TEXTURE_POINTER, output_))
            view_ = SDL_CreateTextureWithProperties(renderer, props);
        SDL_DestroyProperties(props);
        return view_ != nullptr;
#else
        (void)renderer;
        return SDL_SetError("PPUGPU requires Windows and Direct3D 12");
#endif
    }

    SDL_Texture *PPUGPU::present(const Common::VideoRaster &raster, const DisplaySettings &display,
                                 const PalettePreset &preset, bool dmg)
    {
        auto *mapped = SDL_MapGPUTransferBuffer(device_, upload_, true);
        if (!mapped)
            return nullptr;
        std::memcpy(mapped, raster.data(), sizeof(raster));
        SDL_UnmapGPUTransferBuffer(device_, upload_);
        auto *cmd = SDL_AcquireGPUCommandBuffer(device_);
        if (!cmd)
            return nullptr;
        const SDL_GPUTransferBufferLocation src{upload_, 0};
        const SDL_GPUBufferRegion dst{input_, 0, sizeof(raster)};
        auto *copy = SDL_BeginGPUCopyPass(cmd);
        SDL_UploadToGPUBuffer(copy, &src, &dst, true);
        SDL_EndGPUCopyPass(copy);

        SDL_GPUStorageTextureReadWriteBinding binding{};
        binding.texture = output_;
        auto *pass = SDL_BeginGPUComputePass(cmd, &binding, 1, nullptr, 0);
        SDL_BindGPUComputePipeline(pass, pipeline_);
        SDL_BindGPUComputeStorageBuffers(pass, 0, &input_, 1);
        std::array<Uint32, 20> params{};
        for (unsigned i = 0; i < 4; ++i)
        {
            const auto &colors = preset.pixelColors ? (*preset.pixelColors)[i] : preset.colors;
            std::copy(colors.begin(), colors.end(), params.begin() + 4 * i);
        }
        params[16] = dmg && display.palettePreset != 0;
        params[17] = display.scanlines ? 100 - display.scanlinesLevel : 100;
        SDL_PushGPUComputeUniformData(cmd, 0, params.data(), sizeof(params));
        SDL_DispatchGPUCompute(pass, width / 16, height / 16, 1);
        SDL_EndGPUComputePass(pass);
        return SDL_SubmitGPUCommandBuffer(cmd) ? view_ : nullptr;
    }
}