#include "DisplayMenu.h"
#include "FullscreenMenu.h"
#include <imgui.h>
#include <utility>

namespace R2BOY::Window
{
    void drawDisplayMenu(DisplayMenuContext context)
    {
        if (ImGui::BeginMenu("Display"))
        {
            if (ImGui::MenuItem("VSync", nullptr, context.vsyncEnabled))
                context.toggleVSync();
            if (ImGui::BeginMenu("Render", !context.display.gpuEnabled))
            {
                auto &display = context.display;
                for (const auto &backend : renderBackends)
                {
                    bool available = false;
                    for (int i = 0; i < SDL_GetNumRenderDrivers(); ++i)
                        if (SDL_strcmp(SDL_GetRenderDriver(i), backend.driver) == 0)
                            available = true;
                    if (ImGui::MenuItem(backend.label, nullptr, !display.gpuEnabled && display.renderer == backend.driver, available))
                        display.pendingRenderer = backend.driver;
                }
                if (display.rendererFailed)
                    ImGui::TextDisabled("Renderer unavailable. Using %s.", display.renderer.c_str());
                ImGui::EndMenu();
            }
            auto &video = context.display;
            if (ImGui::MenuItem("Render with GPU", nullptr, video.gpuEnabled, video.gpuAvailable))
                video.pendingRenderer = video.gpuEnabled ? video.cpuRenderer : SDL_GPU_RENDERER;
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("Requires Windows and Direct3D 12. Shaders use CPU composition.");
            if (video.gpuFailed)
                ImGui::TextDisabled("GPU unavailable. Using CPU.");
            ImGui::Separator();
            ImGui::MenuItem("Integer Scaling", nullptr, &context.display.integerScaling);
            ImGui::Separator();
            for (int scale = 1; scale <= 5; ++scale)
            {
                char label[8];
                char shortcut[16];
                SDL_snprintf(label, sizeof(label), "%dX", scale);
                SDL_snprintf(shortcut, sizeof(shortcut), "Ctrl+%d", scale);
                if (ImGui::MenuItem(label, shortcut, context.display.scale == scale && context.display.mode == DisplayMode::Windowed))
                {
                    context.display.scale = scale;
                    context.display.mode = DisplayMode::Windowed;
                    context.display.pending = true;
                }
            }
            ImGui::Separator();
            R2Window::drawFullscreenResolutionMenu(context.display.resolution, context.nativeWindow, "Fullscreen Resolution");
            const auto fullscreenItem = [&context](const char *label, DisplayMode mode)
            {
                if (ImGui::MenuItem(label, mode == DisplayMode::Fullscreen ? "Ctrl+F ou Alt+Enter" : nullptr, context.display.mode == mode))
                {
                    context.display.mode = context.display.mode == mode ? DisplayMode::Windowed : mode;
                    context.display.pending = true;
                }
            };
            fullscreenItem("Fullscreen Stretched", DisplayMode::FullscreenStretched);
            fullscreenItem("Fullscreen", DisplayMode::Fullscreen);
            ImGui::Separator();
            auto &filter = context.display.filter;
            if (ImGui::MenuItem("Bilinear Filter", nullptr, filter == SDL_SCALEMODE_LINEAR))
                filter = filter == SDL_SCALEMODE_LINEAR ? SDL_SCALEMODE_NEAREST : SDL_SCALEMODE_LINEAR;
            if (ImGui::MenuItem("Pixel Art", nullptr, filter == SDL_SCALEMODE_PIXELART))
                filter = filter == SDL_SCALEMODE_PIXELART ? SDL_SCALEMODE_NEAREST : SDL_SCALEMODE_PIXELART;
            ImGui::Separator();
            ImGui::MenuItem("Scanlines", nullptr, &context.display.scanlines);
            if (ImGui::BeginMenu("Scanlines Level", context.display.scanlines))
            {
                for (int level = 5; level <= 25; level += 5)
                {
                    char label[8];
                    SDL_snprintf(label, sizeof(label), "%d%%", level);
                    if (ImGui::MenuItem(label, nullptr, context.display.scanlinesLevel == level))
                        context.display.scanlinesLevel = level;
                }
                ImGui::EndMenu();
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Render Tiles", nullptr, &context.renderTiles) && context.renderLayersCallback)
                context.renderLayersCallback(context.renderTiles, context.renderSprites, context.renderWindow);
            if (ImGui::MenuItem("Render Sprites", nullptr, &context.renderSprites) && context.renderLayersCallback)
                context.renderLayersCallback(context.renderTiles, context.renderSprites, context.renderWindow);
            if (ImGui::MenuItem("Render Window", nullptr, &context.renderWindow) && context.renderLayersCallback)
                context.renderLayersCallback(context.renderTiles, context.renderSprites, context.renderWindow);
            ImGui::Separator();
            if (ImGui::BeginMenu("Palette Preset"))
            {
                for (std::size_t preset = 0; preset < context.paletteCount; ++preset)
                    if (ImGui::MenuItem(context.palettes[preset].name, nullptr, context.display.palettePreset == preset))
                        context.display.palettePreset = preset;
                ImGui::EndMenu();
            }
            ImGui::Separator();
            if (ImGui::BeginMenu("Shaders"))
            {
                const std::pair<ShaderType, const char *> presets[] = {
                    {ShaderType::None, "None"}, {ShaderType::Gauss, "Gauss Scanlines"}, {ShaderType::HQ2, "HQ2"}, {ShaderType::CRT, "CRT"}, {ShaderType::CRT3D, "CRT 3D"}, {ShaderType::ScaleFX, "ScaleFX"}};
                for (const auto &[type, label] : presets)
                    if (ImGui::MenuItem(label, nullptr, context.display.shader == type))
                        context.display.shader = type;
                ImGui::EndMenu();
            }
            ImGui::EndMenu();
        }
    }
}