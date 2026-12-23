#include "Window/Window.h"
#include "System/EmulationWorker.h"
#include "System/StateFile.h"
#include "Core/Board.h"
#include "Window/VideoLayout.h"
#include "Window/VideoPresenter.h"
#include "Window/VideoEffects.h"
#include "Window/PPUGPU.h"
#include "Window/ProfileStore.h"
#include "Common/RomFile.h"
#include "Window/ConfigManager.h"
#include "Window/KeyboardDialog.h"
#include "Window/TileViewer.h"
#include <algorithm>
#include <chrono>
#include <imgui.h>
#include <imgui_internal.h>
#include <SDL3/SDL.h>
#include <cmath>
#include <iostream>
#include <fstream>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace
{
    ImGuiWindow *mainWindowGui()
    {
        return ImGui::FindWindowByID(ImHashStr(R2BOY::Window::MainWindowId));
    }

    void check(bool condition, const char *message)
    {
        if (!condition)
            throw std::runtime_error(message);
    }

    // Confirma que captura, falha, nova tentativa, Cancel e Default respeitam o rascunho.
    void keyboardDialogEditsTransactionally()
    {
        R2BOY::Window::Window window;
        check(window.open(), "keyboard test window must open");
        R2BOY::Common::Framebuffer framebuffer{};
        bool running = true;
        check(window.renderFrame(running, false, framebuffer), "initial frame must render");
        R2BOY::Window::KeyboardDialog dialog;
        bool allowSave = false;
        int attempts = 0;
        auto applied = R2BOY::System::defaultKeyboardMapping();
        const auto frame = [&]()
        {
            ImGui::NewFrame();
            ImGui::Begin("Keyboard test");
            dialog.draw([&](const auto &mapping)
                        {
                ++attempts;
                if (!allowSave) return false;
                applied = mapping;
                return true; });
            ImGui::End();
            ImGui::Render();
        };
        dialog.open();
        frame();
        ImGuiWindow *child = nullptr;
        for (auto *candidate : ImGui::GetCurrentContext()->Windows)
            if (std::strstr(candidate->Name, "Configure Keyboard/bindings"))
                child = candidate;
        check(child != nullptr, "keyboard binding list must be visible");
        ImGui::ActivateItemByID(ImHashStr("###key", 0, child->GetID(0)));
        frame();
        SDL_Event event{};
        event.type = SDL_EVENT_KEY_DOWN;
        event.key.windowID = 123;
        event.key.key = SDLK_Q;
        check(dialog.processEvent(event, 123), "mapping must capture key");
        frame();
        auto *popup = ImGui::FindWindowByName("Configure Keyboard");
        check(popup != nullptr, "keyboard dialog must exist");
        ImGui::ActivateItemByID(popup->GetID("Save"));
        frame();
        check(dialog.active() && attempts == 1 && applied[0] == SDLK_W, "failed save must keep draft open and not apply it");
        allowSave = true;
        ImGui::ActivateItemByID(popup->GetID("Save"));
        frame();
        check(!dialog.active() && attempts == 2 && applied[0] == SDLK_Q, "successful retry must apply captured key");
        dialog.open();
        frame();
        popup = ImGui::FindWindowByName("Configure Keyboard");
        ImGui::ActivateItemByID(popup->GetID("Default"));
        frame();
        ImGui::ActivateItemByID(popup->GetID("Cancel"));
        frame();
        check(!dialog.active() && applied[0] == SDLK_Q, "cancel must discard the default draft");
        dialog.open();
        frame();
        popup = ImGui::FindWindowByName("Configure Keyboard");
        ImGui::ActivateItemByID(popup->GetID("Default"));
        frame();
        ImGui::ActivateItemByID(popup->GetID("Save"));
        frame();
        check(applied == R2BOY::System::defaultKeyboardMapping(), "default must restore factory bindings");
    }

    void recentFilesUseRomLoadingFlow()
    {
        const auto configPath = std::filesystem::temp_directory_path() /
                                ("r2boy-recent-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".ini");
        {
            R2BOY::Window::Window window;
            check(window.open(), "recent files test window must open");
            R2BOY::Common::Framebuffer framebuffer{};
            bool running = true;
            check(window.renderFrame(running, false, framebuffer), "initial frame must render");
            R2BOY::Window::ConfigManager config(configPath);
            R2BOY::Window::FileManager files(config);
            int loads = 0;
            files.setRomOpenHandler([&](const auto &path, const auto &entry)
                                    {
                check(path.is_absolute(), "recent loads must use an absolute path");
                check(!entry, "plain ROM must not supply a ZIP entry");
                if (path.filename() == "missing.gb")
                    throw std::runtime_error("Missing ROM");
                ++loads; });
            const auto frame = [&]()
            {
                ImGui::NewFrame();
                ImGui::Begin("Recent test");
                files.draw();
                ImGui::End();
                ImGui::Render();
            };
            const auto first = std::filesystem::absolute("first.gb").lexically_normal();
            files.requestOpen(first);
            frame();
            frame();
            check(loads == 1 && config.getRecentRoms().front() == first.u8string(),
                  "successful recent load must update history");
            check(config.getLastRomPath() == first.parent_path().u8string(),
                  "successful recent load must remember its directory");
            files.requestOpen(std::filesystem::absolute("second.gbc"));
            frame();
            frame();
            files.requestOpen(first);
            frame();
            frame();
            check(loads == 3 && config.getRecentRoms().size() == 2 && config.getRecentRoms().front() == first.u8string(),
                  "reopening a recent must reorder without duplicating");
            files.requestOpen(std::filesystem::absolute("missing.gb"));
            frame();
            frame();
            check(loads == 3 && config.getRecentRoms().size() == 2,
                  "failed recent load must preserve history");
            check(ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup), "failed recent load must display selector with its error");
        }
        std::filesystem::remove(configPath);
    }

    void unsupportedNativeFileNames()
    {
#ifdef _WIN32
        const auto directory = std::filesystem::temp_directory_path() /
                               ("r2boy-filename-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(directory);
        const auto invalid = std::filesystem::path(std::wstring(1, wchar_t(0xD800)));
        const auto invalidRom = directory / std::filesystem::path(invalid.native() + L".gb");
        const auto invalidExtension = directory / std::filesystem::path(L"file." + invalid.native());
        const auto invalidDirectory = directory / invalid;
        const auto valid = directory / "valid.gb";
        std::filesystem::create_directory(invalidDirectory);
        for (const auto &path : {invalidRom, invalidExtension, valid})
        {
            std::ofstream out(path);
            out << "test";
            check(bool(out), "native filename fixture must be created");
        }
        {
            R2BOY::Window::Window window;
            check(window.open(), "filename test window must open");
            R2BOY::Common::Framebuffer framebuffer{};
            bool running = true;
            check(window.renderFrame(running, false, framebuffer), "filename test frame must render");
            R2BOY::Window::ConfigManager config(directory / "config.ini");
            config.setLastRomPath(directory.u8string());
            R2BOY::Window::FileManager files(config);
            unsigned loads = 0;
            files.setRomOpenHandler([&](const auto &path, const auto &)
                                    {
                check(path == valid, "valid filename must retain its native path");
                ++loads; });
            const auto frame = [&]()
            {
                ImGui::NewFrame();
                ImGui::Begin("Filename test");
                files.draw();
                ImGui::End();
                ImGui::Render();
            };
            files.requestOpen();
            frame();
            frame();
            check(loads == 0, "listing unsupported names must not load a ROM");
            files.requestOpen(valid);
            frame();
            frame();
            check(loads == 1 && config.getRecentRoms().front() == valid.u8string(),
                  "valid ROMs must remain accessible alongside unsupported native names");
        }
        check(std::filesystem::equivalent(directory.parent_path(), std::filesystem::temp_directory_path()),
              "filename fixture cleanup must stay in the temporary directory");
        std::filesystem::remove_all(directory);
#endif
    }

    void tileViewerPaletteBounds()
    {
        R2BOY::Common::TileSnapshot snapshot;
        snapshot.loaded = snapshot.color = true;
        const R2BOY::Window::TileViewer::Pixels empty{};
        const auto maximum = std::numeric_limits<unsigned>::max();
        const std::array<std::array<unsigned, 3>, 6> invalidSelections{{{2, 0, 0}, {maximum, 0, 0}, {0, 2, 0}, {0, maximum, 0}, {0, 0, 8}, {0, 0, maximum}}};
        for (const auto &selection : invalidSelections)
            check(R2BOY::Window::TileViewer::decode(snapshot, selection[0], selection[1], selection[2]) == empty,
                  "invalid bank/type/palette must return an empty image without reading outside the snapshot");

        R2BOY::Window::Window window;
        check(window.open(), "palette test window must open");
        R2BOY::Window::TileViewer viewer;
        check(viewer.open(), "palette test viewer must open");
        auto *mainContext = ImGui::GetCurrentContext();
        ImGuiContext *viewerContext = nullptr;
        bool activateInput = false;
        const auto frame = [&]()
        {
            check(viewer.render([&]()
                                {
                viewerContext = ImGui::GetCurrentContext();
                if (activateInput)
                {
                    // Same text-edit path as Ctrl+Click or keyboard activation.
                    viewerContext->NavActivateId = ImGui::GetID("Palette");
                    viewerContext->NavActivateFlags = ImGuiActivateFlags_PreferInput;
                }
                return snapshot; }),
                  "palette test viewer must render");
            check(ImGui::GetCurrentContext() == mainContext, "viewer must restore the main context after palette input");
        };
        const auto key = [&](ImGuiKey code, bool down)
        {
            ImGui::SetCurrentContext(viewerContext);
            ImGui::GetIO().AddKeyEvent(code, down);
            ImGui::SetCurrentContext(mainContext);
            frame();
        };
        frame();
        for (const char *input : {"-1", "999999", "-2147483648", "2147483647", "3"})
        {
            activateInput = true;
            frame();
            activateInput = false;
            ImGui::SetCurrentContext(viewerContext);
            ImGui::GetIO().AddInputCharactersUTF8(input);
            ImGui::SetCurrentContext(mainContext);
            frame();
            key(ImGuiKey_Enter, true);
            key(ImGuiKey_Enter, false);
            activateInput = true;
            frame();
            activateInput = false;
            int confirmed = -1;
            std::memcpy(&confirmed, viewerContext->ActiveIdValueOnActivation.Data, sizeof(confirmed));
            const int expected = input[0] == '-' ? 0 : std::string(input) == "3" ? 3
                                                                                 : 7;
            check(confirmed == expected, "typed palette must clamp to the CGB range and preserve valid values");
            key(ImGuiKey_Escape, true);
            key(ImGuiKey_Escape, false);
        }
        // Changing to a DMG snapshot must also reduce the existing CGB selection.
        snapshot.color = false;
        frame();
    }

    void tileViewerLifecycle()
    {
        R2BOY::Common::TileSnapshot sample;
        sample.banks[1][0] = 0xA0;
        sample.banks[1][1] = 0x60;
        sample.banks[1][16 * 383 + 14] = 0x01;
        sample.palettes[1][3] = {0xFF000000, 0xFF111111, 0xFF222222, 0xFF333333};
        const auto pixels = R2BOY::Window::TileViewer::decode(sample, 1, 1, 3);
        check(pixels[0] == 0xFF111111 && pixels[1] == 0xFF222222 && pixels[2] == 0xFF333333 &&
                  pixels[3] == 0xFF000000 && pixels.back() == 0xFF111111,
              "tiles must decode both bit planes, bank, palette and final tile in grid order");
        R2BOY::Window::Window window;
        check(window.open(), "tile viewer test window must open");
        R2BOY::Common::Framebuffer framebuffer{};
        bool running = true;
        unsigned snapshots = 0;
        window.setTileSnapshotProvider([&]()
                                       {
            ++snapshots;
            R2BOY::Common::TileSnapshot data;
            data.loaded = true;
            data.banks[0][0] = 0x80;
            data.palettes[0][0] = {0xFFFFFFFF, 0xFFAAAAAA, 0xFF555555, 0xFF000000};
            return data; });
        const auto frame = [&]()
        {
            window.pollEvents(running);
            check(window.renderFrame(running, true, framebuffer), "tile viewer frame must render");
        };
        const auto findViewer = []() -> SDL_Window *
        {
            int count = 0;
            SDL_Window **windows = SDL_GetWindows(&count);
            SDL_Window *found = nullptr;
            for (int i = 0; i < count; ++i)
                if (std::string(SDL_GetWindowTitle(windows[i])) == "Tile Viewer")
                    found = windows[i];
            SDL_free(windows);
            return found;
        };
        const auto toggle = [&]()
        {
            auto *main = mainWindowGui();
            check(main != nullptr, "main window must exist");
            ImGui::ActivateItemByID(ImHashStr("Debug", 0, main->GetID("##MenuBar")));
            frame();
            frame();
            auto *menu = ImGui::FindWindowByName("Debug###Menu_00");
            check(menu && menu->Active, "Debug menu must open");
            ImGui::ActivateItemByID(menu->GetID("Tile Viewer"));
            frame();
            frame();
        };
        frame();
        frame();
        check(!findViewer() && snapshots == 0, "viewer starts closed without requesting snapshots");
        toggle();
        check(findViewer() && snapshots > 0, "menu must open an updating native viewer");
        int count = 0;
        SDL_Window **windows = SDL_GetWindows(&count);
        SDL_Window *mainWindow = nullptr;
        for (int i = 0; i < count; ++i)
            if (windows[i] != findViewer())
                mainWindow = windows[i];
        SDL_free(windows);
        check(mainWindow != nullptr, "main SDL window must exist");
        const auto checkSnap = [&]()
        {
            int mainX = 0, mainY = 0, mainWidth = 0, viewerX = 0, viewerY = 0;
            int mainTop = 0, mainRight = 0, viewerTop = 0, viewerLeft = 0;
            check(SDL_GetWindowPosition(mainWindow, &mainX, &mainY) && SDL_GetWindowSize(mainWindow, &mainWidth, nullptr) &&
                      SDL_GetWindowPosition(findViewer(), &viewerX, &viewerY),
                  "window positions must be readable");
            SDL_GetWindowBordersSize(mainWindow, &mainTop, nullptr, nullptr, &mainRight);
            SDL_GetWindowBordersSize(findViewer(), &viewerTop, &viewerLeft, nullptr, nullptr);
            check(viewerX - viewerLeft == mainX + mainWidth + mainRight + 1 &&
                      viewerY - viewerTop == mainY - mainTop,
                  "viewer must align outer top edges with one pixel after main window");
        };
        checkSnap();
        int mainX = 0, mainY = 0;
        check(SDL_GetWindowPosition(mainWindow, &mainX, &mainY), "main position must be readable");
        check(SDL_SetWindowPosition(mainWindow, mainX + 37, mainY + 29) && SDL_SyncWindow(mainWindow),
              "main window must move");
        frame();
        frame();
        checkSnap();
        check(SDL_SetWindowSize(mainWindow, 800, 730) && SDL_SyncWindow(mainWindow), "main window must resize");
        frame();
        frame();
        checkSnap();
        SDL_Event key{};
        key.type = SDL_EVENT_KEY_DOWN;
        key.key.windowID = SDL_GetWindowID(findViewer());
        key.key.key = SDLK_F5;
        check(SDL_PushEvent(&key), "viewer key event must enter queue");
        frame();
        check(window.takeRomAction() == R2BOY::Window::Window::RomAction::None,
              "viewer keyboard input must not trigger emulator shortcuts");
        toggle();
        check(!findViewer(), "selecting the checked menu item must close viewer");
        const auto closedCount = snapshots;
        frame();
        check(snapshots == closedCount, "closed viewer must stop requesting snapshots");
        toggle();
        auto *viewer = findViewer();
        check(viewer != nullptr, "viewer must reopen after menu close");
        SDL_Event close{};
        close.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
        close.window.windowID = SDL_GetWindowID(viewer);
        check(SDL_PushEvent(&close), "viewer close event must enter queue");
        frame();
        check(running && !findViewer(), "viewer close must not exit the emulator");
        toggle();
        check(findViewer(), "closing with X must uncheck menu so next click reopens viewer");
    }

    void capturesKeyboardOnlyForInterface()
    {
        R2BOY::Window::Window window;
        check(window.open(), "headless window must open");
        R2BOY::Common::Framebuffer framebuffer{};
        bool running = true;
        const auto frame = [&]()
        {
            check(window.renderFrame(running, false, framebuffer),
                  "headless frame must render");
        };
        auto &io = ImGui::GetIO();
        io.AddFocusEvent(true);
        frame();
        frame();
        frame();
        check(!io.WantCaptureKeyboard,
              "main game window must not capture keyboard merely because it is focused");
        check(!window.isMenuOpen(), "idle game window must not request menu pause");

        SDL_Event event{};
        event.type = SDL_EVENT_KEY_DOWN;
        event.key.key = SDLK_O;
        event.key.scancode = SDL_SCANCODE_O;
        event.key.mod = SDL_KMOD_CTRL;
        check(SDL_PushEvent(&event), "Ctrl+O event must enter queue");
        window.pollEvents(running);
        frame();
        frame();
        check(io.WantCaptureKeyboard, "ROM selector must still capture keyboard");
        check(window.isMenuOpen(), "ROM selector must request temporary emulation pause");

        // Fecha o modal e verifica que o foco devolvido à janela libera o teclado.
        ImGui::NewFrame();
        ImGui::Begin(R2BOY::Window::MainWindowId, nullptr, ImGuiWindowFlags_NoNavInputs);
        check(ImGui::BeginPopupModal("Open ROM"), "ROM selector must be open");
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        ImGui::End();
        ImGui::Render();
        frame();
        frame();
        check(!io.WantCaptureKeyboard, "closing the selector returns keyboard to the game");
        check(!window.isMenuOpen(), "closing the ROM selector must release its pause request");
    }

    void menusRequestTemporaryPause()
    {
        R2BOY::Window::Window window;
        check(window.open(), "menu pause test window must open");
        R2BOY::Common::Framebuffer framebuffer{};
        bool running = true;
        const auto frame = [&]()
        {
            window.pollEvents(running);
            check(window.renderFrame(running, true, framebuffer), "menu pause frame must render");
        };
        frame();
        frame();
        check(!window.isMenuOpen(), "visible menu bar alone must not pause emulation");
        const auto escape = [&]()
        {
            ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
            frame();
            ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
            frame();
        };
        for (const auto *label : {"File", "Display", "Audio", "Input", "Hacks", "Profiles", "Debug"})
        {
            auto *main = mainWindowGui();
            ImGui::ActivateItemByID(ImHashStr(label, 0, main->GetID("##MenuBar")));
            frame();
            frame();
            if (!window.isMenuOpen())
                throw std::runtime_error(std::string(label) + " menu must request emulation pause");
            check(!window.acceptsGameInput(), "open menu must suppress game input");
            if (std::string(label) == "Display")
            {
                auto *menu = ImGui::FindWindowByName("Display###Menu_00");
                check(menu && menu->Active, "Display must open for submenu pause test");
                ImGui::ActivateItemByID(menu->GetID("Palette Preset"));
                frame();
                frame();
                auto *submenu = ImGui::FindWindowByName("Palette Preset###Menu_01");
                check(submenu && submenu->Active && window.isMenuOpen(), "submenu must keep emulation paused");
                escape();
                check(window.isMenuOpen(), "closing a submenu must retain the parent menu pause");
                ImGui::ActivateItemByID(menu->GetID("Bilinear Filter"));
                frame();
                frame();
                check(!window.isMenuOpen(), "selecting a menu item must release menu pause when it closes");
            }
            else
            {
                escape();
                check(!window.isMenuOpen(), "Escape must release menu pause when the last menu closes");
            }
        }
    }

    void rewindMenuControlsHistory()
    {
        R2BOY::Window::Window window;
        check(window.open(), "rewind menu window must open");
        R2BOY::Common::Framebuffer framebuffer{};
        bool running = true;
        const auto frame = [&]()
        {
            window.pollEvents(running);
            check(window.renderFrame(running, false, framebuffer), "rewind menu renders without a ROM");
        };
        frame();
        frame();
        check(!window.isRewindEnabled() && window.rewindFrameInterval() == 5,
              "rewind defaults to disabled with Normal granularity");
        const auto openHacks = [&]()
        {
            auto *main = mainWindowGui();
            check(main != nullptr, "main window exists");
            ImGui::ActivateItemByID(ImHashStr("Hacks", 0, main->GetID("##MenuBar")));
            frame();
            frame();
            auto *menu = ImGui::FindWindowByName("Hacks###Menu_00");
            check(menu && menu->Active, "Hacks menu opens");
            return menu;
        };
        const auto closeMenus = [&]()
        {
            ImGui::ClosePopupsOverWindow(mainWindowGui(), false);
            frame();
        };
        auto *menu = openHacks();
        ImGui::ActivateItemByID(menu->GetID("Rewind Level"));
        frame();
        auto *levels = ImGui::FindWindowByName("Rewind Level###Menu_01");
        check(!levels || !levels->Active, "Rewind Level is disabled until rewind is enabled");
        closeMenus();
        menu = openHacks();
        ImGui::ActivateItemByID(menu->GetID("Enable Rewind"));
        frame();
        check(window.isRewindEnabled(), "Enable Rewind toggles on");
        closeMenus();
        const char *labels[] = {"Light", "Normal", "Precise"};
        const unsigned intervals[] = {10, 5, 1};
        for (unsigned i = 0; i < 3; ++i)
        {
            menu = openHacks();
            ImGui::ActivateItemByID(menu->GetID("Rewind Level"));
            frame();
            frame();
            levels = ImGui::FindWindowByName("Rewind Level###Menu_01");
            check(levels && levels->Active, "Rewind Level opens when enabled");
            ImGui::ActivateItemByID(levels->GetID(labels[i]));
            frame();
            check(window.rewindFrameInterval() == intervals[i], "level selects its frame interval");
            closeMenus();
        }
        menu = openHacks();
        ImGui::ActivateItemByID(menu->GetID("Enable Rewind"));
        frame();
        check(!window.isRewindEnabled() && window.rewindFrameInterval() == 1,
              "disabling rewind preserves the selected level");
        closeMenus();
    }

    void displayMenuControlsRenderLayers()
    {
        R2BOY::Window::Window window;
        check(window.open(), "render layers window must open");
        R2BOY::Common::Framebuffer framebuffer{};
        bool running = true, tiles = true, sprites = true, windowLayer = true;
        unsigned changes = 0;
        window.setRenderLayersCallback([&](bool renderTiles, bool renderSprites, bool renderWindow)
                                       {
            tiles = renderTiles;
            sprites = renderSprites;
            windowLayer = renderWindow;
            ++changes; });
        const auto frame = [&]()
        {
            window.pollEvents(running);
            check(window.renderFrame(running, false, framebuffer), "render layers menu works without ROM");
        };
        frame();
        frame();
        check(window.isRenderTilesEnabled() && window.isRenderSpritesEnabled() && window.isRenderWindowEnabled(),
              "all three layers must start enabled");
        const auto select = [&](const char *label)
        {
            auto *main = mainWindowGui();
            ImGui::ActivateItemByID(ImHashStr("Display", 0, main->GetID("##MenuBar")));
            frame();
            frame();
            auto *menu = ImGui::FindWindowByName("Display###Menu_00");
            check(menu && menu->Active, "Display menu must open");
            ImGui::ActivateItemByID(menu->GetID(label));
            frame();
            ImGui::ClosePopupsOverWindow(main, false);
            frame();
            check(window.isRenderTilesEnabled() == tiles && window.isRenderSpritesEnabled() == sprites &&
                      window.isRenderWindowEnabled() == windowLayer,
                  "layer checkmarks must match callback values");
        };
        select("Render Tiles");
        check(!tiles && sprites && changes == 1, "Render Tiles must toggle independently");
        select("Render Sprites");
        check(!tiles && !sprites && changes == 2, "both layers can be disabled");
        select("Render Tiles");
        select("Render Sprites");
        check(tiles && sprites && changes == 4, "both layers can be reenabled");
        select("Render Window");
        check(tiles && sprites && !windowLayer && changes == 5, "window must toggle independently");
        select("Render Window");
        check(tiles && sprites && windowLayer && changes == 6, "window can be reenabled");
    }

    void soundMenuControlsOutput()
    {
        R2BOY::Window::Window window;
        check(window.open(), "sound menu test window must open");
        R2BOY::Common::Framebuffer framebuffer{};
        bool running = true;
        bool master = true;
        std::uint8_t channels = 15;
        unsigned changes = 0;
        window.setSoundCallback([&](bool enabled, std::uint8_t mask)
                                { master = enabled; channels = mask; ++changes; });
        const auto frame = [&]()
        {
            window.pollEvents(running);
            check(window.renderFrame(running, false, framebuffer), "sound menu works without a ROM");
        };
        frame();
        frame();
        check(window.isMasterSoundEnabled() && window.soundChannels() == 15, "sound starts fully enabled");
        const auto select = [&](const char *label)
        {
            auto *main = mainWindowGui();
            ImGui::ActivateItemByID(ImHashStr("Audio", 0, main->GetID("##MenuBar")));
            frame();
            frame();
            auto *menu = ImGui::FindWindowByName("Audio###Menu_00");
            check(menu && menu->Active, "Audio menu must open");
            ImGui::ActivateItemByID(menu->GetID(label));
            frame();
            ImGui::ClosePopupsOverWindow(main, false);
            frame();
            check(window.isMasterSoundEnabled() == master && window.soundChannels() == channels,
                  "sound checkmarks match the notified settings");
        };
        select("Master Sound");
        check(!master && channels == 15, "master mute preserves individual selections");
        unsigned index = 0;
        for (const auto *label : {"Pulse 1", "Pulse 2", "Wave", "Noise"})
        {
            select(label);
            check(!master && channels == (15u & ~((1u << ++index) - 1)), "channels can be toggled independently while master is off");
        }
        select("Master Sound");
        check(master && channels == 0, "enabling master preserves muted channels");
        for (const auto *label : {"Pulse 1", "Pulse 2", "Wave", "Noise"})
            select(label);
        check(master && channels == 15 && changes == 10, "all sound options toggle back on");
    }

    void fileMenuRequestsRomActions()
    {
        using RomAction = R2BOY::Window::Window::RomAction;
        R2BOY::Window::Window window;
        check(window.open(), "file menu test window must open");
        R2BOY::Common::Framebuffer framebuffer{};
        bool running = true;
        bool gameLoaded = false;
        const auto frame = [&]()
        {
            window.pollEvents(running);
            check(window.renderFrame(running, gameLoaded, framebuffer), "file menu frame must render");
        };
        frame();
        frame();
        const auto select = [&](const char *label)
        {
            auto *main = mainWindowGui();
            ImGui::ActivateItemByID(ImHashStr("File", 0, main->GetID("##MenuBar")));
            frame();
            frame();
            auto *menu = ImGui::FindWindowByName("File###Menu_00");
            check(menu && menu->Active, "File menu must open");
            ImGui::ActivateItemByID(menu->GetID(label));
            frame();
            ImGui::ClosePopupsOverWindow(main, false);
            frame();
        };
        select("Unload");
        check(window.takeRomAction() == RomAction::None, "Unload must be disabled without a game");
        select("Reset");
        check(window.takeRomAction() == RomAction::None, "Reset must be disabled without a game");
        select("Save State");
        check(window.takeRomAction() == RomAction::None, "Save must be disabled without a game");
        select("Load State");
        check(window.takeRomAction() == RomAction::None, "Load must be disabled without a game");
        select("Save State Slot");
        auto *disabledSlots = ImGui::FindWindowByName("Save State Slot###Menu_01");
        check(!disabledSlots || !disabledSlots->Active, "Slot submenu must be disabled without a game");
        const auto key = [&](SDL_Keycode code, bool repeat = false)
        {
            SDL_Event event{};
            event.type = SDL_EVENT_KEY_DOWN;
            event.key.key = code;
            event.key.repeat = repeat;
            check(SDL_PushEvent(&event), "shortcut must enter SDL queue");
            frame();
        };
        key(SDLK_F5);
        key(SDLK_F6);
        check(window.takeRomAction() == RomAction::None, "State shortcuts require a ROM");
        check(window.stateSlot() == 1, "Slot 1 must be selected initially");
        gameLoaded = true;
        select("Save State");
        check(window.takeRomAction() == RomAction::SaveState, "Save menu must request save");
        select("Load State");
        check(window.takeRomAction() == RomAction::LoadState, "Load menu must request load");
        key(SDLK_F5);
        check(window.takeRomAction() == RomAction::SaveState, "F5 must request save");
        key(SDLK_F6);
        check(window.takeRomAction() == RomAction::LoadState, "F6 must request load");
        key(SDLK_F5, true);
        key(SDLK_F6, true);
        check(window.takeRomAction() == RomAction::None, "Repeated shortcut keys must be ignored");
        // Seleciona cada slot pelo submenu real do ImGui.
        for (int slot : {2, 3, 1})
        {
            auto *main = mainWindowGui();
            ImGui::ActivateItemByID(ImHashStr("File", 0, main->GetID("##MenuBar")));
            frame();
            frame();
            auto *menu = ImGui::FindWindowByName("File###Menu_00");
            check(menu && menu->Active, "File menu must open for slots");
            ImGui::ActivateItemByID(menu->GetID("Save State Slot"));
            frame();
            frame();
            auto *submenu = ImGui::FindWindowByName("Save State Slot###Menu_01");
            check(submenu && submenu->Active, "Slot submenu must open");
            const auto label = "Slot " + std::to_string(slot);
            ImGui::ActivateItemByID(submenu->GetID(label.c_str()));
            frame();
            check(window.stateSlot() == slot, "Slot submenu must update selected slot");
            check(window.takeRomAction() == RomAction::None, "Selecting a slot must not save or load");
            ImGui::ClosePopupsOverWindow(main, false);
            frame();
        }
        select("Reset");
        check(window.takeRomAction() == RomAction::Reset, "Reset must request a game reset");
        check(window.takeRomAction() == RomAction::None, "menu actions must be consumed only once");
        select("Unload");
        check(window.takeRomAction() == RomAction::Unload, "Unload must request cartridge removal");
        check(running, "ROM actions must not close the application");
        gameLoaded = false;
        select("Exit");
        check(!running, "Exit must still close the application without a game");
    }

    void windowSizeShortcuts()
    {
        R2BOY::Window::Window window;
        check(window.open(), "resize shortcut window must open");
        auto *native = SDL_GetWindowFromID(static_cast<SDL_WindowID>(
            reinterpret_cast<intptr_t>(ImGui::GetMainViewport()->PlatformHandle)));
        check(native != nullptr, "resize shortcut SDL window must be available");
        R2BOY::Common::Framebuffer framebuffer{};
        bool running = true;
        const auto frame = [&]()
        {
            window.pollEvents(running);
            check(window.renderFrame(running, false, framebuffer), "resize shortcut frame must render");
        };
        frame();
        frame();
        const auto select = [&](const char *label)
        {
            auto *main = mainWindowGui();
            ImGui::ActivateItemByID(ImHashStr("Display", 0, main->GetID("##MenuBar")));
            frame();
            frame();
            auto *menu = ImGui::FindWindowByName("Display###Menu_00");
            check(menu && menu->Active, "Display menu must open for shortcut test");
            ImGui::ActivateItemByID(menu->GetID(label));
            frame();
            frame();
            frame();
            check((SDL_GetWindowFlags(native) & SDL_WINDOW_FULLSCREEN) != 0,
                  "shortcut test must enter fullscreen");
        };
        const auto checkScale = [&](int scale)
        {
            int width = 0, height = 0;
            check(SDL_GetWindowSize(native, &width, &height), "shortcut window size must be available");
            auto *main = mainWindowGui();
            check(width == 160 * scale && height == 144 * scale + static_cast<int>(main->MenuBarHeight),
                  "Ctrl+1 through Ctrl+5 must size the game area, excluding the menu");
            check((SDL_GetWindowFlags(native) & SDL_WINDOW_FULLSCREEN) == 0 && main->MenuBarHeight > 0,
                  "resize shortcut must return to windowed mode with the menu");
        };
        const auto resizeShortcut = [&](SDL_Keycode key, SDL_Keymod modifiers, bool repeat = false)
        {
            SDL_Event event{};
            event.type = SDL_EVENT_KEY_DOWN;
            event.key.windowID = SDL_GetWindowID(native);
            event.key.key = key;
            event.key.scancode = SDL_GetScancodeFromKey(key, nullptr);
            event.key.mod = modifiers;
            event.key.down = true;
            event.key.repeat = repeat;
            check(SDL_PushEvent(&event), "resize shortcut must enter queue");
            frame();
            event.type = SDL_EVENT_KEY_UP;
            event.key.down = false;
            event.key.repeat = false;
            event.key.mod = SDL_KMOD_NONE;
            check(SDL_PushEvent(&event), "resize shortcut release must enter queue");
            frame();
            frame();
        };
        for (int scale = 1; scale <= 5; ++scale)
        {
            resizeShortcut(SDLK_1 + scale - 1, scale % 2 ? SDL_KMOD_LCTRL : SDL_KMOD_RCTRL);
            checkScale(scale);
        }
        resizeShortcut(SDLK_1, SDL_KMOD_NONE);
        checkScale(5);
        resizeShortcut(SDLK_2, SDL_KMOD_CTRL | SDL_KMOD_ALT);
        checkScale(5);
        resizeShortcut(SDLK_3, SDL_KMOD_CTRL, true);
        checkScale(5);
        resizeShortcut(SDLK_6, SDL_KMOD_CTRL);
        checkScale(5);
        select("Fullscreen");
        resizeShortcut(SDLK_2, SDL_KMOD_CTRL);
        checkScale(2);
        select("Fullscreen Stretched");
        resizeShortcut(SDLK_1, SDL_KMOD_CTRL);
        checkScale(1);
    }

#ifdef _WIN32
    void shadersRenderThroughMenu()
    {
        R2BOY::Window::Window window;
        check(window.open(), "shader menu window must open");
        auto *native = SDL_GetWindowFromID(static_cast<SDL_WindowID>(
            reinterpret_cast<intptr_t>(ImGui::GetMainViewport()->PlatformHandle)));
        check(native != nullptr, "shader window must exist");
        R2BOY::Common::Framebuffer framebuffer{};
        for (int y = 0; y < 144; ++y)
            for (int x = 0; x < 160; ++x)
                framebuffer[y * 160 + x] = (x > y && x < y + 30) ? 0xffdd5511u : 0xff2277ccu;
        const auto original = framebuffer;
        bool running = true;
        bool dmgMode = false;
        const auto frame = [&]()
        {
            window.pollEvents(running);
            check(window.renderFrame(running, true, framebuffer, dmgMode), "shader frame must render");
        };
        frame();
        frame();
        const auto hash = [&]()
        {
            std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> surface(
                SDL_RenderReadPixels(SDL_GetRenderer(native), nullptr), SDL_DestroySurface);
            check(surface != nullptr, "shader output must be readable");
            Uint64 result = 1469598103934665603ULL;
            for (int y = 40; y < surface->h; y += 7)
                for (int x = 10; x < surface->w; x += 7)
                {
                    Uint8 r, g, b, a;
                    check(SDL_ReadSurfacePixel(surface.get(), x, y, &r, &g, &b, &a), "shader pixel must be readable");
                    result = (result ^ r) * 1099511628211ULL;
                    result = (result ^ g) * 1099511628211ULL;
                    result = (result ^ b) * 1099511628211ULL;
                }
            return result;
        };
        const auto select = [&](const char *label)
        {
            auto *main = mainWindowGui();
            check(main != nullptr, "main ImGui window must exist");
            ImGui::ActivateItemByID(ImHashStr("Display", 0, main->GetID("##MenuBar")));
            frame();
            frame();
            auto *menu = ImGui::FindWindowByName("Display###Menu_00");
            check(menu && menu->Active, "Display menu must open");
            ImGui::ActivateItemByID(menu->GetID("Shaders"));
            frame();
            frame();
            auto *submenu = ImGui::FindWindowByName("Shaders###Menu_01");
            check(submenu && submenu->Active, "Shaders submenu must open");
            ImGui::ActivateItemByID(submenu->GetID(label));
            frame();
            frame();
            frame();
        };
        const Uint64 baseline = hash();
        for (const char *label : {"Gauss Scanlines", "HQ2", "CRT", "CRT 3D", "ScaleFX"})
        {
            select(label);
            check(hash() != baseline, "selected shader must change the rendered image");
            check(framebuffer == original, "shader must preserve the Core framebuffer");
            if (std::string(label) == "ScaleFX")
            {
                // Simula uma composição que usa o alfa da textura do jogo.
                SDL_Texture *gameTexture = nullptr;
                ImDrawData *drawData = ImGui::GetDrawData();
                for (int i = 0; i < drawData->CmdListsCount; ++i)
                    for (const ImDrawCmd &cmd : drawData->CmdLists[i]->CmdBuffer)
                    {
                        if (cmd.UserCallback || cmd.ElemCount == 0 || !cmd.GetTexID())
                            continue;
                        auto *texture = reinterpret_cast<SDL_Texture *>(static_cast<intptr_t>(cmd.GetTexID()));
                        float width = 0, height = 0;
                        if (SDL_GetTextureSize(texture, &width, &height) && width >= 160 && height >= 144 &&
                            std::abs(width * 144 - height * 160) < 160)
                            gameTexture = texture;
                    }
                check(gameTexture != nullptr, "ScaleFX game texture must be present");
                check(SDL_SetTextureBlendMode(gameTexture, SDL_BLENDMODE_BLEND), "game texture blending must be configurable");
                frame();
                const auto checkVisible = [&]()
                {
                    std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> surface(
                        SDL_RenderReadPixels(SDL_GetRenderer(native), nullptr), SDL_DestroySurface);
                    check(surface != nullptr, "ScaleFX output must be readable");
                    Uint8 r, g, b, a;
                    check(SDL_ReadSurfacePixel(surface.get(), surface->w / 2, surface->h / 2, &r, &g, &b, &a),
                          "ScaleFX center pixel must be readable");
                    check(std::max({r, g, b}) > 50, "ScaleFX must display the game instead of a black screen");
                    check(a == 255, "ScaleFX game image must be opaque");
                };
                checkVisible(); // CGB
                framebuffer.fill(0xffffffffu);
                dmgMode = true;
                frame();
                frame();
                checkVisible(); // DMG, após aplicação da paleta selecionada.
                framebuffer = original;
                dmgMode = false;
                frame();
                frame();
            }
            if (std::string(label) == "HQ2")
            {
                int width = 0, height = 0;
                check(SDL_GetWindowSize(native, &width, &height), "original shader window size must be readable");
                check(SDL_SetWindowSize(native, width + 80, height + 72), "shader window resize must succeed");
                frame();
                frame();
                frame();
                check(SDL_SetWindowSize(native, width, height), "shader window size must be restorable");
                frame();
                frame();
                frame();
                check(framebuffer == original, "resizing must preserve the Core framebuffer");
            }
        }
        select("None");
        check(hash() == baseline, "None must restore the unfiltered image");
    }
#endif

    const R2BOY::Window::VideoDraw &videoDraw()
    {
        for (const auto &command : mainWindowGui()->DrawList->CmdBuffer)
            if (command.UserCallback == R2BOY::Window::VideoDraw::render)
                return *static_cast<const R2BOY::Window::VideoDraw *>(command.UserCallbackData);
        throw std::runtime_error("missing SDL game image");
    }

    void verifyGPU(SDL_Renderer *renderer)
    {
        using namespace R2BOY;
        Window::PPUGPU gpu;
        check(gpu.initialize(renderer), "GPU compute pipeline initialization");
        auto raster = std::make_unique<Common::VideoRaster>();
        auto cpu = std::make_unique<Common::Framebuffer>();
        auto filtered = std::make_unique<Common::Framebuffer>();
        auto readback = std::make_unique<Common::Framebuffer>();
        Window::DisplaySettings display;
        std::array<std::array<std::uint32_t, 4>, 4> colors{};
        for (unsigned i = 0; i < 16; ++i)
            colors[i / 4][i % 4] = 0xff012345u + i * 0x0b0803;
        const Window::PalettePreset preset{"test", colors[0], &colors};
        std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)> target(
            SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, 160, 144), SDL_DestroyTexture);
        check(target != nullptr, "GPU verification target");
        for (bool dmg : {false, true})
        {
            for (unsigned i = 0; i < raster->size(); ++i)
            {
                using Dot = Common::VideoDot;
                auto &dot = (*raster)[i];
                dot.background = ((i * 331) & 0x7fffu) | (dmg ? 0u : Dot::Color) |
                                 ((i & 1) ? Dot::Master : 0u) | ((i & 2) ? Dot::Visible : 0u) |
                                 ((i & 4) ? Dot::NonZero : 0u) | ((i & 8) ? Dot::Priority : 0u);
                dot.object = ((i * 47) & 0x7fffu) | ((i & 16) ? Dot::Visible : 0u) | ((i & 32) ? Dot::Priority : 0u);
                if (i % 11 == 0)
                    dot = {0xffffffffu - (i % 4) * 0x555555u, Dot::Resolved};
                (*cpu)[i] = dot.resolve();
            }
            for (int level : {0, 5, 25})
            {
                display.scanlines = level != 0;
                display.scanlinesLevel = level;
                auto *texture = gpu.present(*raster, display, preset, dmg);
                check(texture && SDL_SetRenderTarget(renderer, target.get()) && SDL_SetRenderScale(renderer, 1, 1) &&
                          SDL_RenderTexture(renderer, texture, nullptr, nullptr),
                      "GPU composition must render");
                std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> surface(
                    SDL_RenderReadPixels(renderer, nullptr), SDL_DestroySurface);
                check(surface && surface->w == 160 && surface->h == 144 &&
                          SDL_ConvertPixels(160, 144, surface->format, surface->pixels, surface->pitch,
                                            SDL_PIXELFORMAT_ARGB8888, readback->data(), 640),
                      "GPU readback");
                check(SDL_SetRenderTarget(renderer, nullptr), "restore window target");
                const auto &expected = Window::prepareVideoFrame(*cpu, true, dmg, display, preset, *filtered);
                check(*readback == expected, "GPU pixels must match CPU composition and filters");
            }
        }
        std::cout << "DMG and CGB: 6 GPU frames matched CPU pixel for pixel.\n";
    }

    void rendererAndWorker(bool testGPU)
    {
        using namespace R2BOY;
        Window::Window window;
        check(window.open(), "renderer test window must open");
        System::EmulationWorker worker;
        const auto mainThread = std::this_thread::get_id();
        std::thread::id emulationThread;
        auto board = std::make_unique<Core::Board>(Core::Model::CGB);
        std::vector<std::uint8_t> rom(0x8000, 0);
        rom[0x100] = 0x18;
        rom[0x101] = 0xfe; // JR -2
        board->loadCartridge(std::move(rom), "renderer test");
        bool running = true;
        unsigned completed = 0;
        const auto frame = [&]()
        {
            window.pollEvents(running);
            const auto before = completed;
            const bool advanced = worker.duringPresentation([&]
                                                            {
                check(std::this_thread::get_id() != mainThread, "emulation must run on a worker");
                if (completed == 0)
                    emulationThread = std::this_thread::get_id();
                check(emulationThread == std::this_thread::get_id(), "worker must be reused");
                const auto target = board->baseClockCycles() + 70224;
                while (board->baseClockCycles() < target)
                    board->step();
                ++completed; }, [&](auto start)
                                                            { check(window.renderFrame(running, true, [&](bool layers)
                                                                                       { return board->videoFrame(layers); }, true, start),
                                                                    "presentation failed"); });
            check(running && completed == before + unsigned(advanced), "must join each submitted frame");
            check(board->baseClockCycles() == 70224ull * completed, "switching must preserve emulated time");
            check(!window.isMenuOpen() || !advanced, "menus must pause emulation");
        };
        frame();
        frame();
        check(completed == 2, "normal presentation must advance the worker");
        const auto driver = []()
        {
            return std::string(SDL_GetRendererName(SDL_GetRendererFromTexture(videoDraw().texture)));
        };
        const bool dummy = SDL_strcmp(SDL_GetCurrentVideoDriver(), "dummy") == 0;
        if (testGPU || dummy)
        {
            const auto previous = driver();
            for (bool enable : {true, false})
            {
                ImGui::ActivateItemByID(ImHashStr("Display", 0, mainWindowGui()->GetID("##MenuBar")));
                frame();
                frame();
                auto *menu = ImGui::FindWindowByName("Display###Menu_00");
                check(menu && menu->Active, "GPU menu");
                ImGui::ActivateItemByID(menu->GetID("Render with GPU"));
                frame();
                frame();
                frame();
                if (dummy)
                {
                    check(driver() == previous && videoDraw().success, "GPU failure must preserve CPU presentation");
                    break;
                }
                check(driver() == (enable ? SDL_GPU_RENDERER : previous), "GPU switch and restore");
                ImGui::ActivateItemByID(ImHashStr("Display", 0, mainWindowGui()->GetID("##MenuBar")));
                frame();
                frame();
                ImGui::ActivateItemByID(menu->GetID("Render"));
                frame();
                frame();
                auto *render = ImGui::FindWindowByName("Render###Menu_01");
                check(bool(render && render->Active) == !enable, "Render must open only outside GPU mode");
                ImGui::ClosePopupToLevel(0, true);
                frame();
                if (enable)
                {
                    auto *renderer = SDL_GetRendererFromTexture(videoDraw().texture);
                    const auto measure = [&](bool fast)
                    {
                        const bool preference = window.isVSyncEnabled();
                        check(window.setVSyncSuppressed(fast), "GPU fast-forward transition");
                        int vsync = -1;
                        check(SDL_GetRenderVSync(renderer, &vsync) && vsync == int(preference && !fast),
                              "GPU must respect VSync suppression");
                        check(window.isVSyncEnabled() == preference, "TAB must preserve the VSync preference");
                        frame();
                        const auto start = SDL_GetTicksNS();
                        for (int i = 0; i < 60; ++i)
                            frame();
                        std::cout << "GPU VSync=" << preference << " TAB=" << fast << ": "
                                  << 60e9 / (SDL_GetTicksNS() - start) << " fps\n";
                        check(driver() == SDL_GPU_RENDERER, "fast-forward must keep GPU composition active");
                    };
                    measure(false);
                    measure(true);
                    measure(false);
                    window.toggleVSync();
                    measure(true);
                    measure(false);
                    window.toggleVSync();
                    verifyGPU(renderer);
                }
            }
            if (testGPU)
            {
                check(!dummy, "GPU verification requires a real display");
                return;
            }
        }
        const auto select = [&](const Window::RenderBackend &backend)
        {
            const auto previous = driver();
            ImGui::ActivateItemByID(ImHashStr("Display", 0, mainWindowGui()->GetID("##MenuBar")));
            frame();
            frame();
            auto *menu = ImGui::FindWindowByName("Display###Menu_00");
            check(menu && menu->Active, "Display menu must open");
            ImGui::ActivateItemByID(menu->GetID("Render"));
            frame();
            frame();
            auto *render = ImGui::FindWindowByName("Render###Menu_01");
            check(render && render->Active, "Render submenu must open");
            ImGui::ActivateItemByID(render->GetID(backend.label));
            frame();
            frame();
            frame();
            const auto active = driver();
            std::cout << backend.label << " -> " << active << std::endl;
            check(active == backend.driver || active == previous, "failed switch must retain renderer");
            if (std::string(backend.driver) == "software")
                check(active == "software", "Software must be selectable");
            check(videoDraw().success, "image must remain drawable after switching");
        };
        for (const auto &backend : Window::renderBackends)
        {
            bool available = false;
            for (int i = 0; i < SDL_GetNumRenderDrivers(); ++i)
                available |= SDL_strcmp(SDL_GetRenderDriver(i), backend.driver) == 0;
            if (available)
                select(backend);
        }
        select(Window::renderBackends.front());
        const auto before = completed;
        try
        {
            worker.duringPresentation([&]
                                      { ++completed; }, [](auto start)
                                      {
                start();
                throw std::runtime_error("present failure"); });
        }
        catch (const std::runtime_error &)
        {
            check(completed == before + 1, "failed presentation must wait for emulation");
            return;
        }
        throw std::runtime_error("presentation error must propagate");
    }

    void autoLoadStates()
    {
        using namespace R2BOY;
        constexpr auto game = Window::ProfileScope::Game;
        constexpr auto global = Window::ProfileScope::Emulator;
        const auto dir = std::filesystem::temp_directory_path() /
                         ("r2boy-resume-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        Window::Window window;
        check(window.open(), "auto-load window");
        window.initializeProfiles(dir);
        auto board = std::make_unique<Core::Board>(Core::Model::CGB);
        System::StateFile states(dir);
        int attempts = 0, volumeAtLoad = 0;
        window.setAutoLoadLastStateCallback([&]()
                                            {
            ++attempts;
            volumeAtLoad = window.soundVolume();
            return states.loadLatest(*board); });
        bool running = true;
        const auto frame = [&]()
        {
            window.pollEvents(running);
            check(window.renderFrame(running, board->cartridge().loaded(), board->framebuffer()), "auto-load frame");
        };
        const auto toggle = [&](bool all)
        {
            ImGui::ActivateItemByID(ImHashStr("File", 0, mainWindowGui()->GetID("##MenuBar")));
            frame();
            frame();
            auto *menu = ImGui::FindWindowByName("File###Menu_00");
            check(menu && menu->Active, "File menu for auto-load");
            ImGui::ActivateItemByID(menu->GetID(all ? "Auto-load Last Save-State (Global)" : "Auto-load Last Save-State (Current Game)"));
            frame();
            frame();
            ImGui::ClosePopupsOverWindow(mainWindowGui(), false);
            frame();
        };
        const auto open = [&](int id)
        {
            std::vector<std::uint8_t> rom(0x8000, 0);
            rom[0x100] = static_cast<std::uint8_t>(id);
            board->loadCartridge(std::move(rom), "test.gb");
            window.setRomFileName("test.gb", board->cartridge().identity());
            frame();
            frame();
        };
        frame();
        frame();
        toggle(false);
        check(!std::filesystem::exists(dir / "autoload"), "no per-game setting before a ROM loads");
        open(1);
        const auto first = board->cartridge().identity();
        board->write(0xc000, 42);
        states.save(*board, 3);
        const auto saved = states.pathFor(*board, 3);
        open(1);
        check(attempts == 0, "auto-load starts off");
        toggle(false);
        Window::ProfileStore store(dir);
        store.selectGame(first);
        check(store.autoLoad(game) && !store.autoLoad(global) && attempts == 0, "persist choice without loading now");
        open(2);
        check(attempts == 0, "other ROM must not inherit choice");
        open(1);
        check(attempts == 1 && board->read(0xc000) == 42 && window.stateSlot() == 3, "resume and select slot");
        board->reset();
        frame();
        check(attempts == 1, "reset does not resume");
        toggle(true);
        toggle(false);
        Window::ProfileStore persisted(dir);
        persisted.selectGame(first);
        check(persisted.autoLoad(global) && persisted.autoLoad(game), "global masks and preserves game choice");
        open(2);
        check(attempts == 2 && window.stateSlot() == 3, "missing state leaves selection alone");
        toggle(true);
        open(2);
        check(attempts == 2, "global disabled");
        open(1);
        check(attempts == 3 && board->read(0xc000) == 42, "original game choice restored");
        auto profile = Window::Profile{};
        profile.soundVolume = 37;
        store.save(profile, game);
        store.setAutomatic(true, game);
        window.initializeProfiles(dir);
        open(1);
        check(attempts == 4 && volumeAtLoad == 37, "game profile applies before state");
        store.erase(game);
        std::ofstream(saved, std::ios::binary | std::ios::trunc) << "broken";
        open(1);
        check(attempts == 5 && board->read(0xc000) != 42 && window.stateSlot() == 3,
              "damaged state leaves a fresh game after profile deletion");
        window.setRomFileName({});
        board->unloadCartridge();
        frame();
        check(attempts == 5, "unloading must not resume");
        std::filesystem::remove(saved);
        std::filesystem::remove(dir / "autoload" / (first + ".ini"));
        std::filesystem::remove(dir / "autoload");
        std::filesystem::remove(dir / "games");
        std::filesystem::remove(dir / "preferences.ini");
        std::filesystem::remove(dir);
    }

    void emulatorProfiles()
    {
        using namespace R2BOY;
        const auto dir = std::filesystem::temp_directory_path() /
                         ("r2boy-profile-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        constexpr auto game = Window::ProfileScope::Game;
        Window::ProfileStore store(dir);
        check(!store.automatic() && !store.automatic(game) && !store.exists(), "profiles start empty");
        std::filesystem::create_directories(dir);
        const std::string legacy = "version=1\nautoRestoreEmulator=1\n";
        std::ofstream(dir / "preferences.ini", std::ios::binary)
            << legacy << "checksum=" << Common::RomFile::hash({legacy.begin(), legacy.end()}) << "\n";
        Window::ProfileStore old(dir);
        check(old.automatic() && !old.automatic(game), "v1 preferences preserve emulator auto-restore");
        old.setAutomatic(false);
        std::vector<std::uint8_t> rom(0x8000, 0);
        const auto first = Common::RomFile::identity(rom);
        rom[0x100] = 1;
        const auto second = Common::RomFile::identity(rom);
        store.selectGame("../emulator");
        check(!store.hasGame(), "invalid game identity must not select a profile");
        const auto session = [&](bool restart)
        {
            Window::Window window;
            check(window.open(), "profile window");
            bool sound = true, invert = false, overclock = false;
            System::KeyboardMapping mapping{};
            window.setSoundCallback([&](bool enabled, std::uint8_t)
                                    { sound = enabled; });
            window.setInvertBAYBCallback([&](bool enabled)
                                         { invert = enabled; });
            window.setKeyboardMappingCallback([&](const auto &keys)
                                              { mapping = keys; });
            window.setCPUOverclockCallback([&](bool enabled)
                                           { overclock = enabled; });
            window.initializeProfiles(dir);
            Common::Framebuffer pixels{};
            bool running = true;
            const auto frame = [&]()
            {
                window.pollEvents(running);
                check(window.renderFrame(running, true, pixels), "profile frame");
            };
            frame();
            frame();
            const auto select = [&](const char *name, bool perGame = false)
            {
                ImGui::ActivateItemByID(ImHashStr("Profiles", 0, mainWindowGui()->GetID("##MenuBar")));
                frame();
                frame();
                auto *menu = ImGui::FindWindowByName("Profiles###Menu_00");
                check(menu && menu->Active, "Profiles menu");
                ImGui::ActivateItemByID(menu->GetID(perGame ? "Game Profile" : "Emulator Profile"));
                frame();
                frame();
                auto *sub = ImGui::FindWindowByName(perGame ? "Game Profile###Menu_01" : "Emulator Profile###Menu_01");
                check(sub && sub->Active, "Profile submenu");
                ImGui::ActivateItemByID(sub->GetID(name));
                frame();
                frame();
                frame();
            };
            const auto checkCustom = [&]()
            {
                check(!sound && !window.isMasterSoundEnabled() && window.soundVolume() == 41 &&
                          window.soundChannelVolume(1) == 29 && invert && mapping[0] == SDLK_Z &&
                          overclock && window.cpuOverclockPercent() == 132 && window.isRewindEnabled() &&
                          !window.isRenderSpritesEnabled() && !window.isVSyncEnabled(),
                      "restored settings and callbacks");
                SDL_ScaleMode filter{};
                check(SDL_GetTextureScaleMode(videoDraw().texture, &filter) && filter == SDL_SCALEMODE_LINEAR,
                      "restored filter");
            };
            if (restart)
            {
                checkCustom();
                check(mainWindowGui()->MenuBarHeight == 0, "auto-restore fullscreen");
                SDL_Event escape{};
                escape.type = SDL_EVENT_KEY_DOWN;
                escape.key.windowID = static_cast<SDL_WindowID>(reinterpret_cast<intptr_t>(ImGui::GetMainViewport()->PlatformHandle));
                escape.key.key = SDLK_ESCAPE;
                escape.key.down = true;
                check(SDL_PushEvent(&escape), "leave restored fullscreen");
                frame();
                frame();
                check(mainWindowGui()->MenuBarHeight > 0, "restored window can leave fullscreen");
                select("Delete Profile");
                checkCustom();
                Window::ProfileStore remaining(dir);
                remaining.selectGame(first);
                check(!store.exists() && !remaining.automatic() && remaining.automatic(game) && remaining.exists(game),
                      "global deletion must preserve game profiles and their auto-restore");
                window.setRomFileName("other-name.gb", first);
                frame();
                frame();
                check(mainWindowGui()->MenuBarHeight == 0, "persisted game auto-restore applies in fullscreen");
                remaining.erase(game);
                return;
            }

            select("Save Profile");
            auto profile = store.restore();
            check(profile.masterSound && profile.video.filter == SDL_SCALEMODE_PIXELART && !profile.gpu,
                  "first save uses current settings");
            profile.masterSound = false;
            profile.soundVolume = 41;
            profile.channelVolumes[1] = 29;
            profile.invertBAYB = true;
            profile.keys[0] = SDLK_Z;
            profile.cpuOverclockEnabled = true;
            profile.cpuOverclockPercent = 132;
            profile.rewindEnabled = true;
            profile.renderSprites = false;
            profile.vsyncEnabled = false;
            profile.video.filter = SDL_SCALEMODE_LINEAR;
            profile.video.scale = 5;
            store.save(profile);
            select("Restore Profile");
            checkCustom();
            select("Restore Factory Defaults");
            check(sound && !overclock && !invert && mapping == System::defaultKeyboardMapping() &&
                      window.isRenderSpritesEnabled() && store.restore().soundVolume == 41,
                  "factory defaults keep snapshot");
            std::ofstream(dir / "emulator.ini", std::ios::app) << "extra";
            select("Restore Profile");
            check(sound && !overclock && window.soundVolume() == 100, "corrupt file must not partially apply");
            store.save(profile);
            select("Restore Profile");
            checkCustom();
            window.setRomFileName("game.gb", first);
            store.selectGame(first);
            select("Save Game Profile", true);
            check(store.restore(game).soundVolume == 41, "save active game");
            select("Restore Factory Defaults");
            window.setRomFileName("game.gb", second);
            store.selectGame(second);
            check(!store.exists(game), "same filename must not share different ROM profiles");
            select("Save Game Profile", true);
            check(store.restore(game).soundVolume == 100, "second ROM has independent settings");
            window.setRomFileName("renamed.gb", first);
            frame();
            check(window.soundVolume() == 100, "game auto-restore starts off");
            select("Restore Game Profile", true);
            checkCustom();
            window.setRomFileName({});
            select("Auto-Restore Game Profile", true);
            window.setRomFileName("game.gb", second);
            frame();
            frame();
            check(sound && window.soundVolume() == 100, "second game auto-restores");
            window.setRomFileName("renamed.gb", first);
            frame();
            frame();
            checkCustom();
            std::ofstream(dir / "games" / (second + ".ini"), std::ios::app) << "extra";
            window.setRomFileName("game.gb", second);
            frame();
            checkCustom();
            select("Delete Game Profile", true);
            checkCustom();
            check(!store.exists(game) && store.exists() && Window::ProfileStore(dir).automatic(game),
                  "game deletion leaves global profile and auto-restore intact");
            window.setRomFileName("game.gb", second);
            frame();
            checkCustom();
            window.setRomFileName("game.gb", first);
            store.selectGame(first);
            frame();
            frame();
            select("Auto-Restore Emulator Profile");
            check(Window::ProfileStore(dir).automatic(), "auto-restore persists");

            SDL_Event event{};
            event.type = SDL_EVENT_KEY_DOWN;
            event.key.windowID = static_cast<SDL_WindowID>(reinterpret_cast<intptr_t>(ImGui::GetMainViewport()->PlatformHandle));
            event.key.key = SDLK_F;
            event.key.mod = SDL_KMOD_CTRL;
            event.key.down = true;
            check(SDL_PushEvent(&event), "fullscreen shortcut");
            frame();
            frame();
            event.key.key = SDLK_E;
            event.key.mod = SDL_KMOD_CTRL | SDL_KMOD_SHIFT;
            check(SDL_PushEvent(&event), "profile shortcut");
            frame();
            check(store.restore(game).video.mode == Window::DisplayMode::Windowed, "global shortcut keeps game snapshot");
            event.key.key = SDLK_G;
            check(SDL_PushEvent(&event), "game shortcut");
            frame();
            check(store.restore(game).video.mode == Window::DisplayMode::Fullscreen, "fullscreen game shortcut");
            window.setRomFileName({});
            check(SDL_PushEvent(&event), "unloaded game shortcut");
            frame();
            check(!std::filesystem::exists(dir / "games" / ".ini"), "shortcut requires a loaded game");
            auto saved = store.restore();
            check(saved.video.mode == Window::DisplayMode::Fullscreen && saved.keys == profile.keys &&
                      saved.channelVolumes == profile.channelVolumes && saved.cpuOverclockPercent == 132,
                  "fullscreen shortcut saves the current profile");
            saved.video.scanlinesLevel = 13;
            try
            {
                store.save(saved);
                throw std::logic_error("invalid level accepted");
            }
            catch (const std::runtime_error &)
            {
                check(store.restore().video.scanlinesLevel == 5, "invalid save preserves previous profile");
            }
        };
        session(false);
        session(true);
        std::filesystem::remove(dir / "games");
        std::filesystem::remove(dir / "preferences.ini");
        std::filesystem::remove(dir);
    }

    void displayMenuControlsWindow()
    {
        R2BOY::Window::Window window;
        check(window.open(), "display test window must open");
        auto *native = SDL_GetWindowFromID(static_cast<SDL_WindowID>(
            reinterpret_cast<intptr_t>(ImGui::GetMainViewport()->PlatformHandle)));
        check(native != nullptr, "SDL window must be available");
        R2BOY::Common::Framebuffer framebuffer{};
        framebuffer.fill(0xFFFFFFFFu);
        bool running = true;
        bool dmgMode = true;
        const auto frame = [&]()
        {
            window.pollEvents(running);
            check(window.renderFrame(running, true, framebuffer, dmgMode), "display frame must render");
        };
        frame();
        frame();
        const auto checkScale = [&](int scale)
        {
            int width = 0;
            int height = 0;
            check(SDL_GetWindowSize(native, &width, &height), "window size must be available");
            auto *main = mainWindowGui();
            check(main->MenuBarHeight > 0, "windowed mode must show the menu again");
            check(width == 160 * scale && height == 144 * scale + static_cast<int>(main->MenuBarHeight),
                  "scale must size the game area, excluding the menu");
            check((SDL_GetWindowFlags(native) & SDL_WINDOW_FULLSCREEN) == 0,
                  "selecting a scale must return to windowed mode");
        };
        const auto select = [&](const char *label)
        {
            auto *main = mainWindowGui();
            ImGui::ActivateItemByID(ImHashStr("Display", 0, main->GetID("##MenuBar")));
            frame();
            frame();
            auto *menu = ImGui::FindWindowByName("Display###Menu_00");
            check(menu && menu->Active, "Display menu must open");
            ImGui::ActivateItemByID(menu->GetID(label));
            frame();
            frame();
            frame();
        };
        const auto escape = [&]()
        {
            SDL_Event event{};
            event.type = SDL_EVENT_KEY_DOWN;
            event.key.windowID = SDL_GetWindowID(native);
            event.key.key = SDLK_ESCAPE;
            event.key.scancode = SDL_SCANCODE_ESCAPE;
            event.key.down = true;
            check(SDL_PushEvent(&event), "Escape key must enter queue");
            frame();
            event.type = SDL_EVENT_KEY_UP;
            event.key.down = false;
            check(SDL_PushEvent(&event), "Escape release must enter queue");
            frame();
            frame();
            check(running, "Escape must never close the emulator");
        };
        const auto checkFilter = [](SDL_ScaleMode expected)
        {
            SDL_ScaleMode mode{};
            check(SDL_GetTextureScaleMode(videoDraw().texture, &mode) && mode == expected,
                  "SDL game texture must use the selected scaling filter");
        };
        checkFilter(SDL_SCALEMODE_PIXELART);
        select("Bilinear Filter");
        checkFilter(SDL_SCALEMODE_LINEAR);
        select("Pixel Art");
        checkFilter(SDL_SCALEMODE_PIXELART);
        select("Pixel Art");
        checkFilter(SDL_SCALEMODE_NEAREST);
        select("Pixel Art");
        checkFilter(SDL_SCALEMODE_PIXELART);

        const auto checkFullscreen = [&](bool stretched)
        {
            check((SDL_GetWindowFlags(native) & SDL_WINDOW_FULLSCREEN) != 0,
                  "fullscreen menu must enable fullscreen");
            check(SDL_GetWindowFullscreenMode(native) == nullptr,
                  "fullscreen must use the desktop without an exclusive display mode");
            auto *main = mainWindowGui();
            check(main->MenuBarHeight == 0, "fullscreen must not draw or reserve space for the menu");
            const auto &rect = videoDraw().destination;
            const float width = rect.w, height = rect.h;
            if (stretched)
                check(std::abs(width - main->Size.x) < 1 &&
                          std::abs(height - main->Size.y) < 1 &&
                          std::abs(rect.x) < 1 &&
                          std::abs(rect.y) < 1,
                      "stretched image must fill the entire fullscreen window");
            else
                check(std::abs(width * 144 - height * 160) < 1,
                      "proportional fullscreen must preserve the Game Boy aspect ratio");
        };

        const auto checkScanlines = [&](Uint8 brightness)
        {
            auto *main = mainWindowGui();
            ImGui::ClosePopupsOverWindow(main, false);
            frame();
            frame();
            std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> pixels(
                SDL_RenderReadPixels(SDL_GetRenderer(native), nullptr), SDL_DestroySurface);
            check(pixels != nullptr, "renderer pixels must be readable");
            const int top = static_cast<int>(main->MenuBarHeight);
            Uint8 r, g, b, alpha;
            check(SDL_ReadSurfacePixel(pixels.get(), 80, top + 10, &r, &g, &b, &alpha),
                  "unfiltered line must be readable");
            check(r == 255 && g == 255 && b == 255, "even rows must retain their original color");
            check(SDL_ReadSurfacePixel(pixels.get(), 80, top + 14, &r, &g, &b, &alpha),
                  "scanline must be readable");
            check(r == brightness && g == brightness && b == brightness,
                  "scanline brightness must match the selected level");
            check(framebuffer[160 * 3 + 20] == 0xFFFFFFFFu, "scanlines must preserve the Core framebuffer");
        };
        int vsyncChanges = 0;
        bool engineVSync = window.isVSyncEnabled();
        window.setVSyncCallback([&](bool enabled)
                                {
            ++vsyncChanges;
            engineVSync = enabled; });
        check(window.isVSyncEnabled(), "VSync must be enabled by default");
        check(vsyncChanges == 0, "registering the callback must not toggle VSync");
        int renderVSync = 0;
        check(SDL_GetRenderVSync(SDL_GetRenderer(native), &renderVSync), "renderer VSync must be readable");
        check(renderVSync == 1, "SDL synchronization must be enabled at startup");
        select("VSync");
        check(SDL_GetRenderVSync(SDL_GetRenderer(native), &renderVSync), "disabled VSync must be readable");
        check(!window.isVSyncEnabled() && !engineVSync && renderVSync == 0 && vsyncChanges == 1,
              "Display VSync must disable SDL synchronization and notify the Engine once");
        select("VSync");
        check(SDL_GetRenderVSync(SDL_GetRenderer(native), &renderVSync), "renderer VSync must be readable");
        check(window.isVSyncEnabled() && engineVSync && renderVSync == 1 && vsyncChanges == 2,
              "Display VSync must enable SDL synchronization and notify the Engine once");
        const auto checkRendererVSync = [&](int expected)
        {
            int actual = -1;
            check(SDL_GetRenderVSync(SDL_GetRenderer(native), &actual), "VSync must be readable");
            check(actual == expected, "renderer must respect suppression and the menu preference");
        };
        check(window.setVSyncSuppressed(true), "fast-forward must suspend VSync");
        check(window.isVSyncEnabled() && vsyncChanges == 2,
              "suppression must preserve the menu preference without notifying a preference change");
        checkRendererVSync(0);
        select("VSync");
        check(!window.isVSyncEnabled(), "VSync preference can be disabled during fast-forward");
        checkRendererVSync(0);
        select("VSync");
        check(window.isVSyncEnabled(), "VSync preference can be enabled during fast-forward");
        checkRendererVSync(0);
        check(window.setVSyncSuppressed(false), "releasing TAB must restore VSync");
        checkRendererVSync(1);
        select("VSync");
        check(window.setVSyncSuppressed(true) && window.setVSyncSuppressed(false),
              "fast-forward must also work with VSync disabled");
        checkRendererVSync(0);
        select("VSync");

        int fastForwardChanges = 0;
        bool fastForwardEnabled = window.isFastForwardEnabled();
        check(fastForwardEnabled, "fast-forward must be enabled by default");
        window.setFastForwardCallback([&](bool enabled)
                                      {
            fastForwardEnabled = enabled;
            ++fastForwardChanges; });
        const auto selectHack = [&](const char *label)
        {
            auto *main = mainWindowGui();
            ImGui::ClosePopupsOverWindow(main, false);
            frame();
            ImGui::ActivateItemByID(ImHashStr("Hacks", 0, main->GetID("##MenuBar")));
            frame();
            frame();
            auto *menu = ImGui::FindWindowByName("Hacks###Menu_00");
            check(menu && menu->Active, "Hacks menu must open");
            ImGui::ActivateItemByID(menu->GetID(label));
            frame();
            ImGui::ClosePopupsOverWindow(main, false);
            frame();
        };
        selectHack("Enable Fast Forward");
        check(!window.isFastForwardEnabled() && !fastForwardEnabled && fastForwardChanges == 1,
              "Hacks must disable fast-forward and notify the Engine");
        selectHack("Enable Fast Forward");
        check(window.isFastForwardEnabled() && fastForwardEnabled && fastForwardChanges == 2,
              "Hacks must reenable fast-forward and notify the Engine");
        bool unlimitedSprites = window.isUnlimitedSpritesEnabled();
        int unlimitedChanges = 0;
        check(unlimitedSprites, "unlimited sprites must be enabled by default");
        window.setUnlimitedSpritesCallback([&](bool enabled)
                                           {
            unlimitedSprites = enabled;
            ++unlimitedChanges; });
        selectHack("Enable Unlimited Sprites");
        check(!window.isUnlimitedSpritesEnabled() && !unlimitedSprites && unlimitedChanges == 1,
              "Hacks must disable unlimited sprites and notify the Engine once");
        selectHack("Enable Unlimited Sprites");
        check(window.isUnlimitedSpritesEnabled() && unlimitedSprites && unlimitedChanges == 2,
              "Hacks must reenable unlimited sprites and notify the Engine once");
        int overclockChanges = 0;
        bool overclockEnabled = window.isCPUOverclockEnabled();
        check(!overclockEnabled, "CPU overclock must be disabled by default");
        window.setCPUOverclockCallback([&](bool enabled)
                                       {
            overclockEnabled = enabled;
            ++overclockChanges; });
        const std::string warning = " | CPU OVERCLOCK ENABLED! GAMES CAN CRASH!";
        const auto checkTitle = [&](bool enabled)
        {
            const std::string title = SDL_GetWindowTitle(native);
            const auto position = title.find(warning);
            check(enabled ? position != std::string::npos && position + warning.size() == title.size()
                          : position == std::string::npos,
                  "title must immediately append or remove the complete overclock warning");
            if (enabled)
                check(title.find(" | FPS: ") < position,
                      "overclock warning must appear after the FPS value");
        };
        checkTitle(false);
        selectHack("Enable CPU Overclock");
        check(window.isCPUOverclockEnabled() && overclockEnabled && overclockChanges == 1,
              "Hacks must enable CPU overclock and notify the Engine once");
        checkTitle(true);
        check(window.cpuOverclockPercent() == 200, "overclock slider must default to 2x");
        int multiplierChanges = 0;
        int selectedPercent = 200;
        window.setCPUOverclockPercentCallback([&](int percent)
                                              {
            selectedPercent = percent;
            ++multiplierChanges; });
        const auto clickMultiplier = [&](float fraction)
        {
            auto *main = mainWindowGui();
            ImGui::ClosePopupsOverWindow(main, false);
            frame();
            ImGui::ActivateItemByID(ImHashStr("Hacks", 0, main->GetID("##MenuBar")));
            frame();
            frame();
            auto *menu = ImGui::FindWindowByName("Hacks###Menu_00");
            check(menu && menu->Active, "Hacks menu must open for multiplier selection");
            auto &io = ImGui::GetIO();
            const auto &style = ImGui::GetStyle();
            const float rowHeight = ImGui::GetFontSize() + style.ItemSpacing.y;
            io.AddMousePosEvent(menu->DC.CursorStartPos.x + 1.0f + 148.0f * fraction,
                                menu->DC.CursorStartPos.y + 5 * rowHeight +
                                    2 * (style.SeparatorSize + style.ItemSpacing.y) + ImGui::GetFrameHeight() / 2);
            frame();
            io.AddMouseButtonEvent(0, true);
            frame();
            io.AddMouseButtonEvent(0, false);
            frame();
            ImGui::ClosePopupsOverWindow(main, false);
            io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
            frame();
        };
        clickMultiplier(0.5f);
        check(window.cpuOverclockPercent() == 150 && selectedPercent == 150 && multiplierChanges == 1,
              "slider must select 1.5x and notify the Engine once");
        clickMultiplier(0.0f);
        check(window.cpuOverclockPercent() == 100 && selectedPercent == 100,
              "slider lower endpoint must select native CPU speed");
        clickMultiplier(1.0f);
        check(window.cpuOverclockPercent() == 200 && selectedPercent == 200,
              "slider upper endpoint must select the existing 2x overclock");
        clickMultiplier(0.5f);
        // Verifica que a próxima amostra de FPS preserva o aviso completo.
        SDL_Delay(1010);
        frame();
        checkTitle(true);
        check(window.renderFrame(running, false, framebuffer), "unloaded frame must render");
        checkTitle(true);
        selectHack("Enable CPU Overclock");
        check(!window.isCPUOverclockEnabled() && !overclockEnabled && overclockChanges == 2,
              "Hacks must disable CPU overclock and notify the Engine once");
        checkTitle(false);
        const int changesBeforeDisabled = multiplierChanges;
        clickMultiplier(1.0f);
        check(window.cpuOverclockPercent() == 150 && multiplierChanges == changesBeforeDisabled,
              "disabled slider must retain its selection and ignore clicks");
        // Cada faixa contém um tom já resolvido por BGP/OBP; o quadro não avança.
        const std::array<std::uint32_t, 4> grayscale{0xFFFFFFFF, 0xFFAAAAAA, 0xFF555555, 0xFF000000};
        for (int y = 0; y < 144; ++y)
            for (int x = 0; x < 160; ++x)
                framebuffer[y * 160 + x] = grayscale[x / 40];
        const auto originalFrame = framebuffer;
        const auto checkPalette = [&](const std::array<std::uint32_t, 4> &expected, unsigned brightness = 100)
        {
            auto *main = mainWindowGui();
            ImGui::ClosePopupsOverWindow(main, false);
            frame();
            frame();
            std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> pixels(
                SDL_RenderReadPixels(SDL_GetRenderer(native), nullptr), SDL_DestroySurface);
            check(pixels != nullptr, "palette pixels must be readable");
            const int top = static_cast<int>(main->MenuBarHeight);
            for (int shade = 0; shade < 4; ++shade)
                for (int row = 0; row < 2; ++row)
                {
                    Uint8 r, g, b, alpha;
                    check(SDL_ReadSurfacePixel(pixels.get(), (shade * 40 + 20) * 4, top + 10 + row * 4,
                                               &r, &g, &b, &alpha),
                          "palette color must be readable");
                    const unsigned intensity = row == 0 ? 100 : brightness;
                    const auto channel = [&](unsigned shift)
                    { return ((((expected[shade] >> shift) & 255) * intensity) + 50) / 100; };
                    check(r == channel(16) && g == channel(8) && b == channel(0) && alpha == 255,
                          "preset must map all four tones and compose with scanlines in the correct order");
                }
            check(framebuffer == originalFrame, "palette selection must preserve the paused Core framebuffer");
        };
        const auto selectPalette = [&](const char *label)
        {
            select("Palette Preset");
            auto *submenu = ImGui::FindWindowByName("Palette Preset###Menu_01");
            check(submenu && submenu->Active, "Palette Preset submenu must open");
            ImGui::ActivateItemByID(submenu->GetID(label));
            frame();
        };
        selectPalette("Default");
        checkPalette(grayscale);
        selectPalette("Classic Green");
        checkPalette({0xFF9BBC0F, 0xFF8BAC0F, 0xFF306230, 0xFF0F380F});
        selectPalette("Pocket");
        checkPalette({0xFFE0E8D8, 0xFFA8B8A0, 0xFF607058, 0xFF202820});
        selectPalette("Amber");
        checkPalette({0xFFFFF1C1, 0xFFE8B45B, 0xFF99602F, 0xFF382414});
        selectPalette("Neon");
        checkPalette({0xFFF4D6FF, 0xFFFF45D8, 0xFF852BFF, 0xFF10004D});
        selectPalette("Blue Neon");
        checkPalette({0xFFE0F8FF, 0xFF42DFFF, 0xFF245BFF, 0xFF020B33});
        selectPalette("Green Neon");
        checkPalette({0xFFDCFFE9, 0xFF4DFF88, 0xFF16A34A, 0xFF032A18});
        selectPalette("Ocean");
        const std::array<std::uint32_t, 4> ocean{0xFFE0F4FF, 0xFF8CB8D8, 0xFF406888, 0xFF142838};
        checkPalette(ocean);
        dmgMode = false;
        checkPalette(grayscale); // Até pixels cinza de um jogo CGB devem permanecer intactos.
        dmgMode = true;
        checkPalette(ocean); // Preferência preservada ao voltar a um jogo DMG.
        select("Scanlines");
        checkPalette(ocean, 95);
        selectPalette("Default");
        checkPalette(grayscale, 95);
        select("Scanlines");
        framebuffer.fill(0xFFFFFFFFu);
        checkScanlines(255);
        select("Scanlines");
        checkScanlines(242); // O efeito inicia com intensidade de 5%.
        const char *levels[] = {"5%", "10%", "15%", "20%", "25%"};
        const Uint8 brightness[] = {242, 230, 217, 204, 191};
        for (int level = 0; level < 5; ++level)
        {
            select("Scanlines Level");
            auto *submenu = ImGui::FindWindowByName("Scanlines Level###Menu_01");
            check(submenu && submenu->Active, "scanlines level submenu must open");
            ImGui::ActivateItemByID(submenu->GetID(levels[level]));
            frame();
            checkScanlines(brightness[level]);
        }
        select("Scanlines");
        checkScanlines(255);

        checkScale(4);
        escape();
        checkScale(4);
        select("Fullscreen");
        checkFullscreen(false);
        escape();
        checkScale(4);
        for (int scale = 1; scale <= 4; ++scale)
        {
            const char *labels[] = {"1X", "2X", "3X", "4X"};
            select(labels[scale - 1]);
            checkScale(scale);
        }
        const auto small = R2Window::videoLayout(80, 90, 160, 144, false, true);
        check(small.width == 80 && small.height == 72 && small.x == 0 && small.y == 9,
              "below 1X the full image must remain visible");
        const auto odd = R2Window::videoLayout(801, 719, 160, 144, false, true);
        check(odd.width == 640 && odd.height == 576 && odd.x == 80 && odd.y == 71,
              "odd margins must keep the centered image on whole pixels");
        check(SDL_SetWindowSize(native, 720, 600), "manual resize must succeed");
        frame();
        frame();
        const auto checkImage = [](int width, int height, int left, int top)
        {
            auto *main = mainWindowGui();
            const auto &rect = videoDraw().destination;
            check(rect.x == left && rect.y == main->MenuBarHeight + top && rect.w == width && rect.h == height,
                  "Integer Scaling must toggle between centered 4X and proportional 4.5X");
        };
        checkImage(640, 576, 40, 36);
        select("Integer Scaling");
        checkImage(720, 648, 0, 0);
        select("Integer Scaling");
        checkImage(640, 576, 40, 36);
        select("Fullscreen Stretched");
        checkFullscreen(true);
        escape();
        checkScale(4);
        select("Fullscreen");
        checkFullscreen(false);
        escape();
        checkScale(4);
        select("2X");
        select("Fullscreen Stretched");
        checkFullscreen(true);
        escape();
        checkScale(2);
        select("Fullscreen");
        escape();
        select("1X");
        checkScale(1);
    }
}

int main(int argc, char **argv)
{
    try
    {
#ifdef _WIN32
        if (argc == 2 && std::string(argv[1]) == "--shaders")
        {
            shadersRenderThroughMenu();
            std::cout << "Shader menu tests passed.\n";
            return 0;
        }
#endif
        if (argc == 2 && (std::string(argv[1]) == "--renderers" || std::string(argv[1]) == "--gpu"))
        {
            rendererAndWorker(std::string(argv[1]) == "--gpu");
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--profiles")
        {
            emulatorProfiles();
            autoLoadStates();
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--rewind")
        {
            rewindMenuControlsHistory();
            std::cout << "Rewind menu tests passed.\n";
            return 0;
        }
        keyboardDialogEditsTransactionally();
        recentFilesUseRomLoadingFlow();
        unsupportedNativeFileNames();
        tileViewerPaletteBounds();
        tileViewerLifecycle();
        capturesKeyboardOnlyForInterface();
        menusRequestTemporaryPause();
        soundMenuControlsOutput();
        displayMenuControlsRenderLayers();
        fileMenuRequestsRomActions();
        windowSizeShortcuts();
        displayMenuControlsWindow();
        std::cout << "Window input and display tests passed.\n";
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}