#include "Window.h"
#include "FullscreenController.h"
#include "DisplayMenu.h"
#include "ProfileMenu.h"
#include "VideoLayout.h"
#include "VideoPresenter.h"
#include "PPUGPU.h"
#include "ConfigManager.h"
#include "KeyboardDialog.h"
#include "KeyboardConfig.h"
#include "TileViewer.h"
#include "NtscShaderPipeline.h"
#include "Common/Constants.h"
#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlrenderer3.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <memory>
#include <utility>

namespace R2BOY::Window
{
    namespace
    {
        constexpr int screenWidth = Common::Constants::ScreenWidth;
        constexpr int screenHeight = Common::Constants::ScreenHeight;
        const char *emuTitle = "R2BOY v" R2_APP_VERSION;

        // Cada linha corresponde a uma posição do bloco, do tom claro ao escuro.
        // Creme, areia e rosa queimado convergem para sombras marrons e bordô.
        constexpr std::array<std::array<std::uint32_t, 4>, 4> terracottaPaletteColors{{
            {0xFFF5E6D3, 0xFFD0A080, 0xFF87513E, 0xFF321D19},
            {0xFFF1DCD0, 0xFFCA9284, 0xFF8C443F, 0xFF381B20},
            {0xFFEEDDD5, 0xFFC49A8C, 0xFF7D4B46, 0xFF301D20},
            {0xFFF3E2C8, 0xFFC7A17A, 0xFF80573D, 0xFF342419},
        }};

        // Petróleo Azul: luzes aquáticas, meios-tons de verde petróleo e sombras azuis.
        constexpr std::array<std::array<std::uint32_t, 4>, 4> petroleumBluePaletteColors{{
            {0xFFDAEEE5, 0xFF82B7A8, 0xFF326E6A, 0xFF102F3B},
            {0xFFD9EDF0, 0xFF7EB5C3, 0xFF326781, 0xFF142B45},
            {0xFFE0ECEC, 0xFF8CAEBE, 0xFF426580, 0xFF1B2943},
            {0xFFD5EBE8, 0xFF76B5B6, 0xFF296D7C, 0xFF102E40},
        }};

        constexpr std::array<PalettePreset, PaletteCount> palettePresets{{
            {"Default", {0xFFFFFFFF, 0xFFAAAAAA, 0xFF555555, 0xFF000000}},
            {"Classic Green", {0xFF9BBC0F, 0xFF8BAC0F, 0xFF306230, 0xFF0F380F}},
            {"Pocket", {0xFFE0E8D8, 0xFFA8B8A0, 0xFF607058, 0xFF202820}},
            {"Amber", {0xFFFFF1C1, 0xFFE8B45B, 0xFF99602F, 0xFF382414}},
            {"Ocean", {0xFFE0F4FF, 0xFF8CB8D8, 0xFF406888, 0xFF142838}},
            {"Neon", {0xFFF4D6FF, 0xFFFF45D8, 0xFF852BFF, 0xFF10004D}},
            {"Blue Neon", {0xFFE0F8FF, 0xFF42DFFF, 0xFF245BFF, 0xFF020B33}},
            {"Green Neon", {0xFFDCFFE9, 0xFF4DFF88, 0xFF16A34A, 0xFF032A18}},
            {"Yellow Neon", {0xFFFFFFCC, 0xFFFFF000, 0xFF9C8500, 0xFF000000}},
            {"Terracotta", terracottaPaletteColors[0], &terracottaPaletteColors},
            {"Petroleum Blue", petroleumBluePaletteColors[0], &petroleumBluePaletteColors},
            {"Sameboy", {0xFFCBE59A, 0xFF7C9D3B, 0xFF3E5D1E, 0xFF0D200D}},
        }};

        bool applyVSync(SDL_Renderer *renderer, SDL_Window *window, bool gpu, bool enabled, bool fastForward)
        {
            if (!SDL_SetRenderVSync(renderer, enabled && !fastForward ? 1 : 0))
                return false;
            if (!gpu || (enabled && !fastForward))
                return true;

            // No DXGI, o MAILBOX escolhido pela SDL com VSync desligado ainda pode
            // bloquear no Present. Só TAB usa IMMEDIATE, que permite tearing.
            // Ao soltar TAB sem VSync, a SDL já considera MAILBOX ativo e não
            // refaz a troca sozinha. Restaura explicitamente nesse caso.
            auto *device = SDL_GetGPURendererDevice(renderer);
            const auto mode = fastForward ? SDL_GPU_PRESENTMODE_IMMEDIATE : SDL_GPU_PRESENTMODE_MAILBOX;
            if (device && SDL_WindowSupportsGPUPresentMode(device, window, mode) &&
                !SDL_SetGPUSwapchainParameters(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, mode))
                SDL_Log("PPUGPU: %s", SDL_GetError());
            return true;
        }

        struct SDLSession
        {
            ~SDLSession() { SDL_Quit(); }
        };

        struct ImGuiSession
        {
            bool platformReady = false;
            bool rendererReady = false;
            // Cada backend só é encerrado se sua inicialização tiver sido concluída.
            bool attach(SDL_Window *window, SDL_Renderer *renderer)
            {
                platformReady = ImGui_ImplSDL3_InitForSDLRenderer(window, renderer);
                rendererReady = platformReady && ImGui_ImplSDLRenderer3_Init(renderer);
                return rendererReady;
            }

            void detach()
            {
                if (rendererReady)
                    ImGui_ImplSDLRenderer3_Shutdown();
                if (platformReady)
                    ImGui_ImplSDL3_Shutdown();
                platformReady = rendererReady = false;
            }

            ~ImGuiSession()
            {
                detach();
                ImGui::DestroyContext();
            }
        };

        void drawInterface(SDL_Window *nativeWindow, bool &running, bool gameLoaded, FileManager &fileManager,
                           SDL_Texture *texture, bool shaderActive, VideoDraw &videoDraw, bool &invertBAYB,
                           const Window::InvertBAYBCallback &invertBAYBCallback, DisplaySettings &display,
                           Window::RomAction &romAction, int &stateSlot,
                           bool vsyncEnabled, const std::function<void()> &toggleVSync,
                           bool &fastForwardEnabled, const Window::FastForwardCallback &fastForwardCallback,
                           bool &cpuOverclockEnabled, const Window::CPUOverclockCallback &cpuOverclockCallback,
                           int &cpuOverclockPercent, const Window::CPUOverclockPercentCallback &cpuOverclockPercentCallback,
                           bool &unlimitedSpritesEnabled, const Window::UnlimitedSpritesCallback &unlimitedSpritesCallback,
                           bool &masterSound, std::uint8_t &soundChannels, const Window::SoundCallback &soundCallback,
                           int &soundVolume, const Window::VolumeCallback &volumeCallback,
                           std::array<int, 4> &channelVolumes, const Window::ChannelVolumeCallback &channelVolumeCallback,
                           bool &serialOutputEnabled, bool &rewindEnabled, int &rewindLevel,
                           bool &renderTiles, bool &renderSprites, bool &renderWindow, const Window::RenderLayersCallback &renderLayersCallback,
                           bool &tileViewerOpen, ProfileMenu &profiles, KeyboardDialog &keyboardDialog, const KeyboardDialog::Saver &saveKeyboard)
        {
            const ImGuiViewport *viewport = ImGui::GetMainViewport();
            bool openAbout = false;
            ImGui::SetNextWindowPos(viewport->WorkPos);
            ImGui::SetNextWindowSize(viewport->WorkSize);
            const bool showMenu = display.mode == DisplayMode::Windowed;
            ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration |
                                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                     ImGuiWindowFlags_NoNavInputs;
            if (showMenu)
                flags |= ImGuiWindowFlags_MenuBar;
            // O foco da área do jogo não deve ativar NavActive/WantCaptureKeyboard.
            // Menus e o seletor modal continuam recebendo a navegação do ImGui.
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
            ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(0, 0, 0, 255));
            const bool visible = ImGui::Begin(MainWindowId, nullptr, flags);
            ImGui::PopStyleColor();
            ImGui::PopStyleVar(2);
            if (visible)
            {
                if (showMenu && ImGui::BeginMenuBar())
                {
                    if (ImGui::BeginMenu("File"))
                    {
                        if (ImGui::MenuItem("Open ROM...", "Ctrl+O"))
                            fileManager.requestOpen();
                        if (ImGui::MenuItem("Reset", "F12", false, gameLoaded))
                            romAction = Window::RomAction::Reset;
                        if (ImGui::MenuItem("Unload", nullptr, false, gameLoaded))
                            romAction = Window::RomAction::Unload;

                        ImGui::Separator();
                        if (ImGui::MenuItem("Save State", "F5", false, gameLoaded))
                            romAction = Window::RomAction::SaveState;
                        if (ImGui::MenuItem("Load State", "F6", false, gameLoaded))
                            romAction = Window::RomAction::LoadState;
                        if (ImGui::BeginMenu("Save State Slot", gameLoaded))
                        {
                            for (int slot = 1; slot <= 3; ++slot)
                            {
                                char label[16];
                                SDL_snprintf(label, sizeof(label), "Slot %d", slot);
                                if (ImGui::MenuItem(label, nullptr, stateSlot == slot))
                                    stateSlot = slot;
                            }
                            ImGui::EndMenu();
                        }
                        ImGui::Separator();
                        profiles.drawAutoLoad(gameLoaded);
                        ImGui::Separator();
                        fileManager.drawRecentMenu();
                        ImGui::Separator();
                        if (ImGui::MenuItem("Exit"))
                            running = false;
                        ImGui::EndMenu();
                    }
                    if (ImGui::BeginMenu("Options"))
                    {
                        drawDisplayMenu({nativeWindow, display, renderTiles, renderSprites, renderWindow,
                                         renderLayersCallback, vsyncEnabled, toggleVSync, palettePresets.data(), palettePresets.size()});
                        ImGui::Separator();
                        if (ImGui::BeginMenu("Audio"))
                        {
                            if (ImGui::MenuItem("Master Sound", nullptr, &masterSound) && soundCallback)
                                soundCallback(masterSound, soundChannels);
                            ImGui::SetNextItemWidth(160.0f);
                            if (ImGui::SliderInt("Volume", &soundVolume, 0, 100, "%d%%", ImGuiSliderFlags_AlwaysClamp) && volumeCallback)
                                volumeCallback(soundVolume);
                            ImGui::Separator();
                            constexpr const char *labels[] = {"Pulse 1", "Pulse 2", "Wave", "Noise"};
                            for (unsigned i = 0; i < 4; ++i)
                            {
                                if (i > 0)
                                    ImGui::Separator();
                                if (ImGui::MenuItem(labels[i], nullptr, (soundChannels & (1 << i)) != 0))
                                {
                                    soundChannels ^= 1 << i;
                                    if (soundCallback)
                                        soundCallback(masterSound, soundChannels);
                                }
                                ImGui::PushID(static_cast<int>(i));
                                ImGui::SetNextItemWidth(160.0f);
                                if (ImGui::SliderInt("Volume", &channelVolumes[i], 0, 100, "%d%%", ImGuiSliderFlags_AlwaysClamp) && channelVolumeCallback)
                                    channelVolumeCallback(i, channelVolumes[i]);
                                ImGui::PopID();
                            }
                            ImGui::EndMenu();
                        }
                        ImGui::Separator();
                        if (ImGui::BeginMenu("Input"))
                        {
                            if (ImGui::MenuItem("Invert BA/YB Buttons", nullptr, &invertBAYB) && invertBAYBCallback)
                                invertBAYBCallback(invertBAYB);
                            ImGui::Separator();
                            if (ImGui::MenuItem("Configure Keyboard..."))
                            {
                                keyboardDialog.setInverted(invertBAYB);
                                keyboardDialog.open();
                            }
                            ImGui::EndMenu();
                        }
                        ImGui::Separator();
                        if (ImGui::BeginMenu("Hacks"))
                        {
                            if (ImGui::MenuItem("Enable Fast Forward", "Tab / R2 (hold)", &fastForwardEnabled) && fastForwardCallback)
                                fastForwardCallback(fastForwardEnabled);
                            ImGui::MenuItem("Enable Rewind", "Caps Lock / L2 (hold)", &rewindEnabled);
                            if (ImGui::BeginMenu("Rewind Level", rewindEnabled))
                            {
                                constexpr const char *levels[] = {"Light", "Normal", "Precise"};
                                for (int level = 0; level < 3; ++level)
                                    if (ImGui::MenuItem(levels[level], nullptr, rewindLevel == level))
                                        rewindLevel = level;
                                ImGui::EndMenu();
                            }
                            ImGui::Separator();
                            if (ImGui::MenuItem("Enable Unlimited Sprites", nullptr, &unlimitedSpritesEnabled) && unlimitedSpritesCallback)
                                unlimitedSpritesCallback(unlimitedSpritesEnabled);
                            ImGui::Separator();
                            if (ImGui::MenuItem("Enable CPU Overclock", nullptr, &cpuOverclockEnabled) && cpuOverclockCallback)
                                cpuOverclockCallback(cpuOverclockEnabled);
                            ImGui::BeginDisabled(!cpuOverclockEnabled);
                            ImGui::SetNextItemWidth(150.0f);
                            float multiplier = cpuOverclockPercent / 100.0f;
                            if (ImGui::SliderFloat("CPU Multiplier", &multiplier, 1.0f, 2.0f, "%.2fx", ImGuiSliderFlags_AlwaysClamp))
                            {
                                const int percent = static_cast<int>(multiplier * 100.0f + 0.5f);
                                if (percent != cpuOverclockPercent)
                                {
                                    cpuOverclockPercent = percent;
                                    if (cpuOverclockPercentCallback)
                                        cpuOverclockPercentCallback(percent);
                                }
                            }
                            ImGui::EndDisabled();
                            ImGui::Separator();
                            ImGui::MenuItem("Enable Serial Output", nullptr, &serialOutputEnabled);
                            ImGui::EndMenu();
                        }
                        ImGui::EndMenu();
                    }
                    profiles.draw();
                    if (ImGui::BeginMenu("Debug"))
                    {
                        ImGui::MenuItem("Disassembler + CPU");
                        ImGui::MenuItem("PPU / I/O Viewer");
                        ImGui::Separator();
                        ImGui::MenuItem("Tile Viewer", nullptr, &tileViewerOpen);
                        ImGui::MenuItem("Tile Map Viewer");
                        ImGui::Separator();
                        ImGui::MenuItem("Memory Viewer");
                        ImGui::Separator();
                        ImGui::MenuItem("Palette Viewer");
                        ImGui::MenuItem("OAM Viewer");
                        ImGui::EndMenu();
                    }
                    if (ImGui::BeginMenu("About"))
                    {
                        openAbout = ImGui::MenuItem("About R2BOY");
                        ImGui::EndMenu();
                    }
                    ImGui::EndMenuBar();
                }
                if (openAbout)
                    ImGui::OpenPopup("About R2BOY");
                ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
                bool aboutVisible = true;
                if (ImGui::BeginPopupModal("About R2BOY", &aboutVisible, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings))
                {
                    ImGui::TextUnformatted("Software livre e aberto para a comunidade.");
                    ImGui::TextUnformatted("Ver licen\xC3\xA7"
                                           "a de uso.");
                    ImGui::Spacing();
                    ImGui::TextUnformatted("Vers\xC3\xA3"
                                           "o: " R2_APP_VERSION " - Data: 13/11/2026");
                    ImGui::EndPopup();
                }
                fileManager.draw();
                keyboardDialog.draw(saveKeyboard);

                // Frame completo, centralizado e com proporção nativa.
                const ImVec2 available = ImGui::GetContentRegionAvail();
                const auto density = ImGui::GetIO().DisplayFramebufferScale;
                const bool stretched = display.mode == DisplayMode::FullscreenStretched;
                const bool integerScaling = display.integerScaling && !stretched;
                // Alinha a imagem aos pixels físicos antes de voltar às coordenadas do ImGui.
                const auto pixels = [integerScaling](float value)
                {
                    return integerScaling ? std::round(value) : value;
                };
                const auto layout = R2Window::videoLayout(pixels(available.x * density.x), pixels(available.y * density.y),
                                                          screenWidth, screenHeight, stretched, integerScaling);
                if (layout.width > 0.0f && layout.height > 0.0f)
                {
                    const ImVec2 size(layout.width / density.x, layout.height / density.y);
                    display.imageWidth = std::max(1, static_cast<int>(std::lround(layout.width)));
                    display.imageHeight = std::max(1, static_cast<int>(std::lround(layout.height)));
                    const ImVec2 cursor = ImGui::GetCursorScreenPos();
                    const ImVec2 topLeft((pixels(cursor.x * density.x) + layout.x) / density.x,
                                         (pixels(cursor.y * density.y) + layout.y) / density.y);
                    if (gameLoaded && !shaderActive)
                    {
                        videoDraw = {texture, {topLeft.x - viewport->Pos.x, topLeft.y - viewport->Pos.y, size.x, size.y}, display.filter, false};
                        ImGui::GetWindowDrawList()->AddCallback(VideoDraw::render, &videoDraw);
                    }
                    else if (gameLoaded)
                    {
                        ImDrawList *drawList = ImGui::GetWindowDrawList();
                        const ImGuiPlatformIO &platform = ImGui::GetPlatformIO();
                        drawList->AddCallback(platform.DrawCallback_SetSamplerNearest);
                        drawList->AddImage(ImTextureRef(reinterpret_cast<ImTextureID>(texture)),
                                           topLeft, ImVec2(topLeft.x + size.x, topLeft.y + size.y));
                        drawList->AddCallback(platform.DrawCallback_SetSamplerLinear);
                    }
                    else
                        ImGui::GetWindowDrawList()->AddRectFilled(
                            topLeft, ImVec2(topLeft.x + size.x, topLeft.y + size.y), IM_COL32(0, 0, 0, 255));
                    ImGui::Dummy(available);
                }
            }
            ImGui::End();
        }
    }

    struct Window::Impl : SessionSettings
    {
        // Os membros são destruídos em ordem inversa: a sessão SDL permanece ativa
        // até a liberação do ImGui, do renderer e da janela nativa.
        SDLSession session;
        std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window{nullptr, SDL_DestroyWindow};
        std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)> renderer{nullptr, SDL_DestroyRenderer};
        std::unique_ptr<VideoPresenter> video;
        std::unique_ptr<PPUGPU> gpu;
        ImGuiSession gui;
        TileViewer tileViewer;
        TileSnapshotProvider tileSnapshotProvider;
        bool tileViewerOpen = false;
        ProfileMenu profiles;
        std::function<int()> autoLoadLastState;
        bool pendingAutoLoad = false;
        ConfigManager configManager;
        FileManager fileManager{configManager};
        KeyboardConfig keyboardConfig{configManager};
        KeyboardDialog keyboardDialog;
        KeyboardMappingCallback keyboardMappingCallback;
        RomAction romAction = RomAction::None;
        int stateSlot = 1;
        VideoDraw videoDraw{};
        InvertBAYBCallback invertBAYBCallback;
        VSyncCallback vsyncCallback;
        SoundCallback soundCallback;
        VolumeCallback volumeCallback;
        ChannelVolumeCallback channelVolumeCallback;
        bool vsyncSuppressed = false;
        FastForwardCallback fastForwardCallback;
        CPUOverclockPercentCallback cpuOverclockPercentCallback;
        CPUOverclockCallback cpuOverclockCallback;
        UnlimitedSpritesCallback unlimitedSpritesCallback;
        RenderLayersCallback renderLayersCallback;
        double currentFPS = 0;
        Uint64 fpsSampleStart = 0;
        unsigned presentedFrames = 0;
        bool gameWasLoaded = false;
        std::string romFileName;
        int displayWidth = 0;
        int displayHeight = 0;
        DisplaySettings display;
        DisplayMode appliedMode = DisplayMode::Windowed;
        bool displayTransition = false;

        // Cada driver pode exigir flags incompatíveis na janela (OpenGL, Vulkan).
        // Prepara os novos recursos antes de desligar os backends da sessão atual.
        bool createRenderer(const char *driver)
        {
            int width = screenWidth * display.scale, height = screenHeight * display.scale;
            int x = SDL_WINDOWPOS_CENTERED, y = SDL_WINDOWPOS_CENTERED;
            const bool maximized = window && (SDL_GetWindowFlags(window.get()) & SDL_WINDOW_MAXIMIZED);
            if (window)
            {
                SDL_GetWindowSize(window.get(), &width, &height);
                SDL_GetWindowPosition(window.get(), &x, &y);
            }
            decltype(window) candidate(SDL_CreateWindow(emuTitle, width, height,
                                                        SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN),
                                       SDL_DestroyWindow);
            if (!candidate)
                return false;
            SDL_SetWindowPosition(candidate.get(), x, y);
            decltype(renderer) next(nullptr, SDL_DestroyRenderer);
            std::unique_ptr<PPUGPU> compute;
            if (driver && SDL_strcmp(driver, SDL_GPU_RENDERER) == 0)
            {
                const auto props = SDL_CreateProperties();
                if (!props)
                    return false;
                if (SDL_SetPointerProperty(props, SDL_PROP_RENDERER_CREATE_WINDOW_POINTER, candidate.get()) &&
                    SDL_SetStringProperty(props, SDL_PROP_RENDERER_CREATE_NAME_STRING, SDL_GPU_RENDERER) &&
                    SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "direct3d12"))
                    next.reset(SDL_CreateRendererWithProperties(props));
                SDL_DestroyProperties(props);
                compute = std::make_unique<PPUGPU>();
                if (!next || !compute->initialize(next.get()))
                    return false;
            }
            else
                next.reset(SDL_CreateRenderer(candidate.get(), driver));
            auto presenter = std::make_unique<VideoPresenter>();
            if (!next || !presenter->initialize(next.get()))
                return false;
            const bool requestVSync = !window || vsyncEnabled;
            const bool synced = applyVSync(next.get(), candidate.get(), compute != nullptr, requestVSync, vsyncSuppressed);
            gui.detach();
            if (!gui.attach(candidate.get(), next.get()) || !SDL_ShowWindow(candidate.get()))
            {
                gui.detach();
                if (window)
                    gui.attach(window.get(), renderer.get());
                return false;
            }
            gpu = std::move(compute);
            video = std::move(presenter);
            renderer = std::move(next);
            window = std::move(candidate);
            if (maximized)
                SDL_MaximizeWindow(window.get());
            display.renderer = SDL_GetRendererName(renderer.get());
            display.gpuEnabled = gpu != nullptr;
            if (!gpu && display.renderer != SDL_GPU_RENDERER)
                display.cpuRenderer = display.renderer;
            vsyncEnabled = requestVSync && synced;
            if (vsyncCallback && requestVSync != vsyncEnabled)
                vsyncCallback(vsyncEnabled);
            updateTitle();
            if (tileViewer.isOpen())
                tileViewer.snapTo(window.get());
            return true;
        }

        bool applyRenderer()
        {
            const auto driver = std::exchange(display.pendingRenderer, {});
            if (driver.empty())
                return true;
            display.rendererFailed = false;
            const bool requestGPU = driver == SDL_GPU_RENDERER;
            if (requestGPU)
                display.gpuFailed = false;
            if (display.renderer != driver || display.gpuEnabled != requestGPU)
            {
                displayTransition = true;
                if (!createRenderer(driver.c_str()))
                {
                    std::cerr << "Renderer " << driver << ": " << SDL_GetError() << '\n';
                    display.gpuFailed = requestGPU;
                    display.rendererFailed = !requestGPU;
                    return gui.rendererReady;
                }
            }
            if (!requestGPU)
                configManager.setValue("renderer", display.renderer);
            return true;
        }

        Profile captureProfile() const
        {
            Profile profile;
            static_cast<SessionSettings &>(profile) = *this;
            profile.video = display;
            profile.resolution = display.resolution.selected();
            profile.keys = keyboardDialog.mapping();
            profile.gpu = display.gpuEnabled;
            for (std::size_t i = 0; i < renderBackends.size(); ++i)
                if (display.cpuRenderer == renderBackends[i].driver)
                    profile.renderer = static_cast<int>(i);
            return profile;
        }

        void applyProfile(const Profile &profile)
        {
            // Os perfis alteram apenas a sessão, sem gravar os padrões do config.ini.
            const char *cpu = profile.renderer < 0 ? nullptr : renderBackends[profile.renderer].driver;
            display.pendingRenderer.clear();
            display.rendererFailed = display.gpuFailed = false;
            if (profile.gpu && display.gpuAvailable && !gpu)
                display.gpuFailed = !createRenderer(SDL_GPU_RENDERER);
            if (profile.gpu && gpu)
            {
                if (cpu)
                    display.cpuRenderer = cpu;
            }
            else
            {
                display.gpuFailed = profile.gpu;
                if ((!cpu || display.renderer != cpu) && !createRenderer(cpu))
                {
                    display.rendererFailed = true;
                    if (display.renderer != "software")
                        createRenderer("software");
                }
            }
            if (!gui.rendererReady)
                throw std::runtime_error("Renderer initialization failed");

            static_cast<VideoOptions &>(display) = profile.video;
            if (profile.resolution < 0)
                display.resolution.selectDesktop();
            else
                display.resolution.select(window.get(), profile.resolution);
            display.pending = true;
            displayTransition = true;
            const bool previousVSync = vsyncEnabled;
            static_cast<SessionSettings &>(*this) = profile;
            if (!applyVSync(renderer.get(), window.get(), gpu != nullptr, vsyncEnabled, vsyncSuppressed))
                vsyncEnabled = previousVSync;
            if (vsyncCallback && vsyncEnabled != previousVSync)
                vsyncCallback(vsyncEnabled);
            keyboardDialog.setMapping(profile.keys);
            keyboardDialog.setInverted(invertBAYB);
            if (keyboardMappingCallback)
                keyboardMappingCallback(profile.keys);
            if (invertBAYBCallback)
                invertBAYBCallback(invertBAYB);
            if (soundCallback)
                soundCallback(masterSound, soundChannels);
            if (volumeCallback)
                volumeCallback(soundVolume);
            if (channelVolumeCallback)
                for (unsigned i = 0; i < channelVolumes.size(); ++i)
                    channelVolumeCallback(i, channelVolumes[i]);
            if (fastForwardCallback)
                fastForwardCallback(fastForwardEnabled);
            if (cpuOverclockPercentCallback)
                cpuOverclockPercentCallback(cpuOverclockPercent);
            if (cpuOverclockCallback)
                cpuOverclockCallback(cpuOverclockEnabled);
            if (unlimitedSpritesCallback)
                unlimitedSpritesCallback(unlimitedSpritesEnabled);
            if (renderLayersCallback)
                renderLayersCallback(renderTiles, renderSprites, renderWindow);
            updateTitle();
        }

        void performProfile(ProfileCommand command)
        {
            const auto [action, scope] = command;
            try
            {
                if (action == ProfileAction::Defaults)
                    applyProfile(Profile{});
                else if (profiles.store)
                {
                    auto &store = *profiles.store;
                    if (action == ProfileAction::Save)
                        store.save(captureProfile(), scope);
                    else if (action == ProfileAction::Restore)
                        applyProfile(store.restore(scope));
                    else if (action == ProfileAction::ToggleAuto)
                        store.setAutomatic(!store.automatic(scope), scope);
                    else if (action == ProfileAction::Delete)
                        store.erase(scope);
                }
            }
            catch (const std::exception &error)
            {
                std::cerr << "Profiles: " << error.what() << '\n';
            }
        }

        void applyPendingProfile()
        {
            if (profiles.pending.action != ProfileAction::None)
                performProfile(std::exchange(profiles.pending, {}));
            if (std::exchange(pendingAutoLoad, false) && autoLoadLastState)
            {
                try
                {
                    const int slot = autoLoadLastState();
                    if (slot >= 1 && slot <= 3)
                        stateSlot = slot;
                }
                catch (const std::exception &error)
                {
                    std::cerr << "Auto-load Last Save-State: " << error.what() << '\n';
                }
            }
        }

        void updateTitle()
        {
            if (!gameWasLoaded && romFileName.empty() && !cpuOverclockEnabled)
            {
                SDL_SetWindowTitle(window.get(), emuTitle);
                return;
            }
            char title[128];
            SDL_snprintf(title, sizeof(title), "%s | FPS: %.2f", emuTitle, currentFPS);
            std::string caption = title;
            if (!romFileName.empty())
                caption += " | " + romFileName;
            if (cpuOverclockEnabled)
                caption += " | CPU OVERCLOCK ENABLED! GAMES CAN CRASH!";
            SDL_SetWindowTitle(window.get(), caption.c_str());
        }

        bool updateDisplay(int menuHeight)
        {
            SDL_Window *nativeWindow = window.get();
            if (display.pending)
            {
                const bool fullscreen = display.mode != DisplayMode::Windowed;
                // Dois perfis em tela cheia podem usar resoluções ou janelas SDL diferentes.
                const bool wasFullscreen = (SDL_GetWindowFlags(nativeWindow) & SDL_WINDOW_FULLSCREEN) != 0;
                if (fullscreen || wasFullscreen)
                {
                    if (fullscreen ? !display.resolution.enter(nativeWindow)
                                   : !display.resolution.leave(nativeWindow))
                        return false;
                    displayTransition = true;
                }
                if (!fullscreen)
                {
                    if ((SDL_GetWindowFlags(nativeWindow) & SDL_WINDOW_MAXIMIZED) != 0 &&
                        (!SDL_RestoreWindow(nativeWindow) || !SDL_SyncWindow(nativeWindow)))
                        return false;
                    if (!SDL_SetWindowSize(nativeWindow, screenWidth * display.scale,
                                           screenHeight * display.scale + menuHeight) ||
                        !SDL_SyncWindow(nativeWindow))
                        return false;
                    const int centered = SDL_WINDOWPOS_CENTERED_DISPLAY(SDL_GetDisplayForWindow(nativeWindow));
                    if (!SDL_SetWindowPosition(nativeWindow, centered, centered))
                        std::cerr << "Unable to center window: " << SDL_GetError() << '\n';
                    // Não confunde a restauração de nX com um redimensionamento manual.
                    displayWidth = 0;
                    displayHeight = 0;
                }
                appliedMode = display.mode;
                display.pending = false;
            }
            if (appliedMode != DisplayMode::Windowed)
                return true;

            // Em janela, mantém a proporção abaixo do menu ao redimensionar à mão.
            int width = 0;
            int height = 0;
            if (!SDL_GetWindowSize(nativeWindow, &width, &height))
                return false;
            int targetWidth = width;
            int targetHeight = height;
            if (displayWidth != 0 && width == displayWidth && height != displayHeight)
                targetWidth = std::max(1, static_cast<int>(std::lround(
                                              std::max(1, height - menuHeight) * static_cast<double>(screenWidth) / screenHeight)));
            else
                targetHeight = menuHeight + static_cast<int>(std::lround(
                                                width * static_cast<double>(screenHeight) / screenWidth));
            if ((targetWidth != width || targetHeight != height) &&
                !SDL_SetWindowSize(nativeWindow, targetWidth, targetHeight))
                return false;
            displayWidth = targetWidth;
            displayHeight = targetHeight;
            return true;
        }
    };

    Window::Window() = default;
    Window::~Window() = default;

    bool Window::open()
    {
        if (impl_)
            return true;
        if (!SDL_Init(SDL_INIT_VIDEO))
        {
            std::cerr << "Failed to initialize SDL: " << SDL_GetError() << '\n';
            SDL_Quit();
            return false;
        }

        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        auto state = std::make_unique<Impl>();
        state->display.integerScaling = state->configManager.getValue("integer_scaling") == "1";
        ImGuiIO &io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        io.IniFilename = nullptr;
        ImGui::StyleColorsDark();
#ifdef _WIN32
        for (int i = 0; i < SDL_GetNumRenderDrivers(); ++i)
            if (SDL_strcmp(SDL_GetRenderDriver(i), SDL_GPU_RENDERER) == 0)
                state->display.gpuAvailable = true;
#endif
        const auto saved = state->configManager.getValue("renderer");
        const auto *hint = SDL_GetHint(SDL_HINT_RENDER_DRIVER);
        const char *driver = nullptr;
        if (!hint || !*hint)
            for (const auto &backend : renderBackends)
                if (saved == backend.driver)
                    driver = backend.driver;
        if (!state->createRenderer(driver))
        {
            std::cerr << "Renderer unavailable: " << SDL_GetError() << '\n';
            if (!state->createRenderer("software"))
                return false;
            state->display.rendererFailed = true;
            state->configManager.setValue("renderer", state->display.renderer);
        }

        // Publica a sessão apenas quando todos os recursos estiverem prontos;
        // os retornos anteriores liberam automaticamente o estado parcial.
        impl_ = std::move(state);
        impl_->fpsSampleStart = SDL_GetTicksNS();
        return true;
    }

    void Window::initializeProfiles(std::filesystem::path directory)
    {
        if (directory.empty())
        {
            std::unique_ptr<char, decltype(&SDL_free)> path(SDL_GetPrefPath("R2BOY", "R2BOY"), SDL_free);
            if (!path)
            {
                std::cerr << "Profiles: " << SDL_GetError() << '\n';
                return;
            }
            directory = std::filesystem::u8path(path.get()) / "profiles";
        }
        impl_->profiles.store.emplace(directory);
        if (impl_->profiles.store->automatic() && impl_->profiles.store->exists())
            impl_->performProfile({ProfileAction::Restore});
    }

    bool Window::acceptsGameInput() const
    {
        return (SDL_GetWindowFlags(impl_->window.get()) & SDL_WINDOW_INPUT_FOCUS) != 0 &&
               !ImGui::GetIO().WantCaptureKeyboard && !isMenuOpen();
    }

    bool Window::isMenuOpen() const
    {
        return impl_->keyboardDialog.active() || ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup);
    }

    void Window::pollEvents(bool &running, const InputHandler &inputHandler)
    {
        // Aplica o perfil entre frames, antes da leitura dos controles do novo jogo.
        impl_->applyPendingProfile();
        SDL_Event event;
        while (SDL_PollEvent(&event))
        {
            if (impl_->tileViewer.processEvent(event))
            {
                impl_->tileViewerOpen = impl_->tileViewer.isOpen();
                continue;
            }
            if ((event.type == SDL_EVENT_WINDOW_MOVED || event.type == SDL_EVENT_WINDOW_RESIZED ||
                 event.type == SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED) &&
                event.window.windowID == SDL_GetWindowID(impl_->window.get()))
                impl_->tileViewer.snapTo(impl_->window.get());
            // A captura do diálogo tem prioridade sobre os atalhos e a entrada de jogo.
            if (impl_->keyboardDialog.processEvent(event, SDL_GetWindowID(impl_->window.get())))
                continue;
            ImGui_ImplSDL3_ProcessEvent(&event);
            if (inputHandler)
                inputHandler(event, acceptsGameInput());
            if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && impl_->gameWasLoaded &&
                (event.key.key == SDLK_F5 || event.key.key == SDLK_F6))
                impl_->romAction = event.key.key == SDLK_F5 ? RomAction::SaveState : RomAction::LoadState;
            if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_F12 &&
                !event.key.repeat && impl_->gameWasLoaded)
                impl_->romAction = RomAction::Reset;
            if (event.type == SDL_EVENT_KEY_DOWN && event.key.windowID == SDL_GetWindowID(impl_->window.get()) &&
                !event.key.repeat && !isMenuOpen() &&
                ((event.key.key == SDLK_F && (event.key.mod & SDL_KMOD_CTRL) && !(event.key.mod & (SDL_KMOD_ALT | SDL_KMOD_SHIFT | SDL_KMOD_GUI))) ||
                 (event.key.key == SDLK_RETURN && (event.key.mod & SDL_KMOD_ALT) && !(event.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_SHIFT | SDL_KMOD_GUI)))))
            {
                impl_->display.mode = impl_->display.mode == DisplayMode::Windowed ? DisplayMode::Fullscreen : DisplayMode::Windowed;
                impl_->display.pending = true;
                continue;
            }
            if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE &&
                !event.key.repeat && impl_->display.mode != DisplayMode::Windowed)
            {
                impl_->display.mode = DisplayMode::Windowed;
                impl_->display.pending = true;
            }
            if (event.type == SDL_EVENT_KEY_DOWN && event.key.windowID == SDL_GetWindowID(impl_->window.get()) &&
                (event.key.key == SDLK_E || event.key.key == SDLK_G) && !event.key.repeat && !isMenuOpen() &&
                (event.key.mod & SDL_KMOD_CTRL) && (event.key.mod & SDL_KMOD_SHIFT) &&
                !(event.key.mod & (SDL_KMOD_ALT | SDL_KMOD_GUI)))
            {
                const bool game = event.key.key == SDLK_G;
                if (!game || (impl_->profiles.store && impl_->profiles.store->hasGame()))
                    impl_->performProfile({ProfileAction::Save, game ? ProfileScope::Game : ProfileScope::Emulator});
                continue;
            }
            if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_O &&
                (event.key.mod & SDL_KMOD_CTRL) != 0 && !event.key.repeat)
                impl_->fileManager.requestOpen();
            if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat &&
                event.key.key >= SDLK_1 && event.key.key <= SDLK_5 &&
                (event.key.mod & SDL_KMOD_CTRL) != 0 &&
                (event.key.mod & (SDL_KMOD_SHIFT | SDL_KMOD_ALT | SDL_KMOD_GUI)) == 0)
            {
                impl_->display.scale = static_cast<int>(event.key.key - SDLK_1) + 1;
                impl_->display.mode = DisplayMode::Windowed;
                impl_->display.pending = true;
            }
            if (event.type == SDL_EVENT_QUIT ||
                (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED &&
                 event.window.windowID == SDL_GetWindowID(impl_->window.get())))
                running = false;
        }
    }

    bool Window::takeDisplayTransition()
    {
        return std::exchange(impl_->displayTransition, false);
    }

    bool Window::isMinimized() const
    {
        return (SDL_GetWindowFlags(impl_->window.get()) & SDL_WINDOW_MINIMIZED) != 0;
    }

    void Window::setRomOpenHandler(RomOpenHandler handler)
    {
        impl_->fileManager.setRomOpenHandler(std::move(handler));
    }

    void Window::setTileSnapshotProvider(TileSnapshotProvider provider)
    {
        impl_->tileSnapshotProvider = std::move(provider);
    }

    void Window::renderTileViewer()
    {
        bool justOpened = false;
        if (impl_->tileViewerOpen && !impl_->tileViewer.isOpen())
        {
            impl_->tileViewerOpen = impl_->tileViewer.open();
            justOpened = impl_->tileViewerOpen;
            if (justOpened)
                impl_->tileViewer.snapTo(impl_->window.get());
        }
        else if (!impl_->tileViewerOpen && impl_->tileViewer.isOpen())
            impl_->tileViewer.close();
        if (impl_->tileViewerOpen && !impl_->tileViewer.render(impl_->tileSnapshotProvider))
        {
            std::cerr << "Tile Viewer: Failed to render: " << SDL_GetError() << '\n';
            impl_->tileViewer.close();
            impl_->tileViewerOpen = false;
        }
        else if (justOpened)
            // Repete após a primeira apresentação, quando o sistema já pode informar as bordas.
            impl_->tileViewer.snapTo(impl_->window.get());
    }

    void Window::setAutoLoadLastStateCallback(std::function<int()> callback)
    {
        impl_->autoLoadLastState = std::move(callback);
    }

    void Window::setRomFileName(std::string name, const std::string &identity)
    {
        auto &profiles = impl_->profiles;
        if (profiles.pending.scope == ProfileScope::Game)
            profiles.pending = {};
        if (profiles.store)
        {
            auto &store = *profiles.store;
            store.selectGame(identity);
            impl_->pendingAutoLoad = store.shouldAutoLoad();
            // O seletor pode chamar este método durante o desenho do ImGui.
            if (store.automatic(ProfileScope::Game) && store.exists(ProfileScope::Game))
                profiles.pending = {ProfileAction::Restore, ProfileScope::Game};
        }
        impl_->romFileName = std::move(name);
        impl_->updateTitle();
    }

    void Window::setKeyboardMappingCallback(KeyboardMappingCallback callback)
    {
        impl_->keyboardMappingCallback = std::move(callback);
        const auto mapping = impl_->keyboardConfig.load();
        impl_->keyboardDialog.setMapping(mapping);
        if (impl_->keyboardMappingCallback)
            impl_->keyboardMappingCallback(mapping);
    }

    void Window::setInvertBAYBCallback(InvertBAYBCallback callback)
    {
        impl_->invertBAYBCallback = std::move(callback);
    }

    void Window::setSoundCallback(SoundCallback callback)
    {
        impl_->soundCallback = std::move(callback);
    }

    bool Window::isMasterSoundEnabled() const { return impl_->masterSound; }
    std::uint8_t Window::soundChannels() const { return impl_->soundChannels; }

    void Window::setVolumeCallback(VolumeCallback callback)
    {
        impl_->volumeCallback = std::move(callback);
    }

    int Window::soundVolume() const { return impl_->soundVolume; }

    void Window::setChannelVolumeCallback(ChannelVolumeCallback callback)
    {
        impl_->channelVolumeCallback = std::move(callback);
    }

    int Window::soundChannelVolume(unsigned channel) const
    {
        return channel < impl_->channelVolumes.size() ? impl_->channelVolumes[channel] : 0;
    }

    void Window::setVSyncCallback(VSyncCallback callback)
    {
        impl_->vsyncCallback = std::move(callback);
    }

    void Window::toggleVSync()
    {
        const bool enabled = !impl_->vsyncEnabled;
        if (!applyVSync(impl_->renderer.get(), impl_->window.get(), impl_->gpu != nullptr, enabled, impl_->vsyncSuppressed))
        {
            std::cerr << "Unable to change VSync: " << SDL_GetError() << '\n';
            return;
        }
        impl_->vsyncEnabled = enabled;
        if (impl_->vsyncCallback)
            impl_->vsyncCallback(enabled);
    }

    bool Window::isVSyncEnabled() const
    {
        return impl_->vsyncEnabled;
    }

    bool Window::setVSyncSuppressed(bool suppressed)
    {
        if (impl_->vsyncSuppressed == suppressed)
            return true;
        if (!applyVSync(impl_->renderer.get(), impl_->window.get(), impl_->gpu != nullptr, impl_->vsyncEnabled, suppressed))
        {
            std::cerr << "Unable to suppress/restore VSync: " << SDL_GetError() << '\n';
            return false;
        }
        impl_->vsyncSuppressed = suppressed;
        return true;
    }

    void Window::setFastForwardCallback(FastForwardCallback callback)
    {
        impl_->fastForwardCallback = std::move(callback);
    }

    bool Window::isFastForwardEnabled() const
    {
        return impl_->fastForwardEnabled;
    }

    void Window::setCPUOverclockCallback(CPUOverclockCallback callback)
    {
        impl_->cpuOverclockCallback = std::move(callback);
    }

    bool Window::isCPUOverclockEnabled() const
    {
        return impl_->cpuOverclockEnabled;
    }

    void Window::setCPUOverclockPercentCallback(CPUOverclockPercentCallback callback)
    {
        impl_->cpuOverclockPercentCallback = std::move(callback);
    }

    int Window::cpuOverclockPercent() const
    {
        return impl_->cpuOverclockPercent;
    }

    void Window::setUnlimitedSpritesCallback(UnlimitedSpritesCallback callback)
    {
        impl_->unlimitedSpritesCallback = std::move(callback);
    }

    bool Window::isUnlimitedSpritesEnabled() const
    {
        return impl_->unlimitedSpritesEnabled;
    }

    void Window::setRenderLayersCallback(RenderLayersCallback callback)
    {
        impl_->renderLayersCallback = std::move(callback);
    }

    bool Window::isRenderTilesEnabled() const
    {
        return impl_->renderTiles;
    }

    bool Window::isRenderSpritesEnabled() const
    {
        return impl_->renderSprites;
    }

    bool Window::isRenderWindowEnabled() const
    {
        return impl_->renderWindow;
    }

    bool Window::isSerialOutputEnabled() const
    {
        return impl_->serialOutputEnabled;
    }

    bool Window::isRewindEnabled() const { return impl_->rewindEnabled; }

    unsigned Window::rewindFrameInterval() const
    {
        constexpr unsigned intervals[] = {10, 5, 1};
        return intervals[impl_->rewindLevel];
    }

    Window::RomAction Window::takeRomAction()
    {
        return std::exchange(impl_->romAction, RomAction::None);
    }

    int Window::stateSlot() const
    {
        return impl_->stateSlot;
    }

    bool Window::renderFrame(bool &running, bool gameLoaded, const Common::Framebuffer &framebuffer, bool dmgMode,
                             const std::function<void()> &startEmulation)
    {
        return renderFrame(running, gameLoaded, [&](bool)
                           { return Common::VideoFrame{&framebuffer, nullptr}; }, dmgMode, startEmulation);
    }

    bool Window::renderFrame(bool &running, bool gameLoaded, const FrameProvider &source, bool dmgMode,
                             const std::function<void()> &startEmulation)
    {
        // Trocar o renderer exige que o frame anterior do ImGui já tenha terminado.
        impl_->applyPendingProfile();
        if (!impl_->gui.rendererReady || !impl_->applyRenderer())
            return false;
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        int width = 0;
        int height = 0;
        if (!SDL_GetWindowSize(impl_->window.get(), &width, &height))
            return false;
        const float windowScale = height / ImGui::GetIO().DisplaySize.y;
        const int menuHeight = static_cast<int>(std::lround(ImGui::GetFrameHeight() * windowScale));
        if (!impl_->updateDisplay(menuHeight))
        {
            std::cerr << "Failed to update display mode: " << SDL_GetError() << '\n';
            return false;
        }
        const bool shaderActive = impl_->video->prepare(impl_->window.get(), impl_->renderer.get(), impl_->display, gameLoaded);
        bool titleChanged = impl_->gameWasLoaded != gameLoaded;
        const bool wasIntegerScaling = impl_->display.integerScaling;
        const bool wasOverclockEnabled = impl_->cpuOverclockEnabled;
        impl_->videoDraw.success = true;
        drawInterface(impl_->window.get(), running, gameLoaded, impl_->fileManager, impl_->video->texture(shaderActive), shaderActive, impl_->videoDraw, impl_->invertBAYB, impl_->invertBAYBCallback, impl_->display, impl_->romAction, impl_->stateSlot, impl_->vsyncEnabled, [this]()
                      { toggleVSync(); }, impl_->fastForwardEnabled, impl_->fastForwardCallback, impl_->cpuOverclockEnabled, impl_->cpuOverclockCallback, impl_->cpuOverclockPercent, impl_->cpuOverclockPercentCallback, impl_->unlimitedSpritesEnabled, impl_->unlimitedSpritesCallback, impl_->masterSound, impl_->soundChannels, impl_->soundCallback, impl_->soundVolume, impl_->volumeCallback, impl_->channelVolumes, impl_->channelVolumeCallback, impl_->serialOutputEnabled, impl_->rewindEnabled, impl_->rewindLevel, impl_->renderTiles, impl_->renderSprites, impl_->renderWindow, impl_->renderLayersCallback, impl_->tileViewerOpen, impl_->profiles, impl_->keyboardDialog, [this](const System::KeyboardMapping &mapping)
                      {
                          if (!impl_->keyboardConfig.save(mapping)) return false;
                          if (impl_->keyboardMappingCallback) impl_->keyboardMappingCallback(mapping);
                          return true; });
        if (wasIntegerScaling != impl_->display.integerScaling)
            impl_->configManager.setValue("integer_scaling", impl_->display.integerScaling ? "1" : "0");
        titleChanged |= wasOverclockEnabled != impl_->cpuOverclockEnabled;
        auto &display = impl_->display;
        const auto &preset = palettePresets[display.palettePreset];
        auto frame = source(impl_->gpu && gameLoaded && !shaderActive);
        if (impl_->gpu && frame.raster)
        {
            if (auto *texture = impl_->gpu->present(*frame.raster, display, preset, dmgMode))
                impl_->videoDraw.texture = texture;
            else
            {
                std::cerr << "PPUGPU: " << SDL_GetError() << '\n';
                impl_->gpu.reset();
                display.gpuEnabled = false;
                display.gpuFailed = true;
                display.pendingRenderer = display.cpuRenderer;
                frame = source(false);
            }
        }
        if (frame.pixels && !impl_->video->upload(impl_->window.get(), display, preset,
                                                  gameLoaded, dmgMode, shaderActive, *frame.pixels))
            return false;
        ImGui::Render();
        renderTileViewer();
        // Nenhuma leitura da Board após este ponto, inclusive pelo Tile Viewer.
        if (startEmulation && running && gameLoaded && !isMenuOpen() && impl_->romAction == RomAction::None &&
            impl_->profiles.pending.action == ProfileAction::None && !impl_->pendingAutoLoad)
            startEmulation();
        const ImGuiIO &io = ImGui::GetIO();
        SDL_Renderer *renderer = impl_->renderer.get();
        // O ImGui trabalha em coordenadas lógicas; o renderer acompanha a densidade
        // de pixels do monitor para manter interface e imagem no tamanho correto.
        if (!SDL_SetRenderScale(renderer, io.DisplayFramebufferScale.x, io.DisplayFramebufferScale.y) ||
            !SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) || !SDL_RenderClear(renderer))
        {
            std::cerr << "Failed to prepare frame: " << SDL_GetError() << '\n';
            return false;
        }
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
        if (!impl_->videoDraw.success)
        {
            std::cerr << "Failed to draw video: " << SDL_GetError() << '\n';
            return false;
        }
        if (!SDL_RenderPresent(renderer))
        {
            std::cerr << "Failed to present frame: " << SDL_GetError() << '\n';
            return false;
        }
        // Mede apresentações reais por segundo; atualiza o título uma vez por segundo.
        const auto now = SDL_GetTicksNS();
        if (!gameLoaded || !impl_->gameWasLoaded)
        {
            impl_->presentedFrames = 0;
            impl_->fpsSampleStart = now;
            impl_->currentFPS = 0;
        }
        impl_->gameWasLoaded = gameLoaded;
        if (!gameLoaded)
        {
            if (titleChanged)
                impl_->updateTitle();
            return true;
        }
        ++impl_->presentedFrames;
        const auto elapsed = now - impl_->fpsSampleStart;
        if (elapsed >= 1000000000ULL)
        {
            impl_->currentFPS = impl_->presentedFrames * 1000000000.0 / elapsed;
            titleChanged = true;
            impl_->presentedFrames = 0;
            impl_->fpsSampleStart = now;
        }
        if (titleChanged)
            impl_->updateTitle();
        return true;
    }
}