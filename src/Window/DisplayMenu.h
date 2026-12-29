#pragma once
#include "Window.h"
#include "FullscreenController.h"
#include "Common/Constants.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

namespace R2BOY::Window
{
    inline constexpr std::size_t PaletteCount = 12;
    struct PalettePreset
    {
        const char *name;
        std::array<std::uint32_t, 4> colors;
        const std::array<std::array<std::uint32_t, 4>, 4> *pixelColors = nullptr;
    };
    enum class DisplayMode
    {
        Windowed,
        FullscreenStretched,
        Fullscreen
    };
    enum class ShaderType
    {
        None,
        Gauss,
        HQ2,
        CRT,
        CRT3D,
        ScaleFX
    };
    struct RenderBackend
    {
        const char *label;
        const char *driver;
    };
    inline constexpr std::array renderBackends{
        RenderBackend{"Software", "software"}, RenderBackend{"DirectX", "direct3d11"},
        RenderBackend{"OpenGL", "opengl"}, RenderBackend{"Vulkan", "vulkan"}};

    struct VideoOptions
    {
        int scale = 4;
        bool integerScaling = false;
        SDL_ScaleMode filter = SDL_SCALEMODE_PIXELART;
        bool scanlines = false;
        int scanlinesLevel = 5;
        std::size_t palettePreset = 2;
        DisplayMode mode = DisplayMode::Windowed;
        ShaderType shader = ShaderType::None;
    };

    struct DisplaySettings : VideoOptions
    {
        FullscreenController resolution;
        std::string renderer;
        std::string pendingRenderer;
        bool rendererFailed = false;
        std::string cpuRenderer = "software";
        bool gpuAvailable = false, gpuEnabled = false, gpuFailed = false;
        bool pending = true;
        int imageWidth = Common::Constants::ScreenWidth * 4;
        int imageHeight = Common::Constants::ScreenHeight * 4;
    };
    struct DisplayMenuContext
    {
        SDL_Window *nativeWindow;
        DisplaySettings &display;
        bool &renderTiles, &renderSprites, &renderWindow;
        const Window::RenderLayersCallback &renderLayersCallback;
        bool vsyncEnabled;
        const std::function<void()> &toggleVSync;
        const PalettePreset *palettes;
        std::size_t paletteCount;
    };
    void drawDisplayMenu(DisplayMenuContext context);
}