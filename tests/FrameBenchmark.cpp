// Benchmark isolado. Executar em diretório de trabalho vazio, sem perfis ou saves.
#define NOMINMAX
#include "Common/RomFile.h"
#include "Core/Board.h"
#include "Core/IO/GameBoyButtons.h"
#include "System/EmulationWorker.h"
#include "Window/Window.h"
#include "Window/VideoPresenter.h"
#include "Window/VideoEffects.h"
#include <imgui_internal.h>
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <thread>

namespace
{
    using namespace R2BOY;
    using Clock = std::chrono::steady_clock;
    constexpr int warmup = 600, frames = 600;
    using State = std::vector<std::uint8_t>;

    bool idle = false;
    DWORD_PTR workerMask = 0;
    void bindThread(DWORD_PTR mask)
    {
        if (mask && !SetThreadAffinityMask(GetCurrentThread(), mask))
            throw std::runtime_error("invalid affinity");
    }

    void require(bool ok, const char *why)
    {
        if (!ok)
            throw std::runtime_error(why);
    }

    double ms(Clock::time_point start, Clock::time_point end)
    {
        return std::chrono::duration<double, std::milli>(end - start).count();
    }

    void advance(Core::Board &board, int frame)
    {
        using namespace Core::IO;
        const auto buttons = (frame >= 120 && frame < 126) || (frame >= 420 && frame < 426) || (frame >= 540 && frame < 546) ? BUTTON_START : frame >= 600 ? BUTTON_RIGHT | (frame % 64 < 19 ? BUTTON_A : 0)
                                                                                                                                                           : 0;
        board.setButtons(idle ? 0 : buttons);
        const auto target = (frame + 1ull) * 70224;
        while (board.baseClockCycles() < target)
        {
            board.step();
            if (board.cpu().locked() || board.cpu().stopped())
                throw std::runtime_error("CPU locked or stopped");
        }
    }

    void drain(Core::Board &board)
    {
        board.takeAudioSamples();
        board.takeSerialOutput();
    }

    void restore(Core::Board &board, const State &state, bool gpu)
    {
        board.loadState(state);
        board.videoFrame(gpu);
    }

    // Amostra apenas a própria thread de emulação, em uma execução separada.
    // Nenhuma alocação ou saída de arquivo enquanto a thread estiver suspensa.
    void sample(Core::Board &board, const State &state, bool gpu, int runs)
    {
        std::vector<std::uintptr_t> addresses;
        std::atomic<bool> stop{false}, active{false};
        HANDLE thread = nullptr;
        require(DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &thread,
                                THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, 0),
                "thread handle");
        const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
        // Salva RVAs. O analisador soma a base do arquivo PE, anterior ao ASLR.
        timeBeginPeriod(1);
        std::thread sampler([&]
                            {
            while (!stop)
            {
                Sleep(1);
                if (!active)
                    continue;
                CONTEXT ctx{};
                ctx.ContextFlags = CONTEXT_CONTROL;
                if (SuspendThread(thread) == DWORD(-1))
                    continue;
                const bool valid = GetThreadContext(thread, &ctx);
                ResumeThread(thread);
                if (valid)
                    addresses.push_back(ctx.Rip - base);
            } });
        std::exception_ptr failure;
        try
        {
            for (int i = 0; i < runs; ++i)
            {
                restore(board, state, gpu);
                for (int f = warmup; f < warmup + frames; ++f)
                {
                    active = true;
                    advance(board, f);
                    active = false;
                    drain(board);
                }
            }
        }
        catch (...)
        {
            failure = std::current_exception();
        }
        stop = true;
        sampler.join();
        timeEndPeriod(1);
        CloseHandle(thread);
        if (failure)
            std::rethrow_exception(failure);
        std::ofstream out(gpu ? "gpu.pc" : "cpu.pc");
        for (auto pc : addresses)
            out << std::hex << pc << '\n';
        require(out.good() && !addresses.empty(), "sampling failed");
        std::cout << (gpu ? "GPU" : "CPU") << " samples=" << addresses.size() << std::endl;
    }

    SDL_Renderer *setup(Window::Window &window, Core::Board &board, const State &state, bool gpu)
    {
        bool running = true;
        const auto draw = [&]
        {
            window.pollEvents(running);
            require(running && window.renderFrame(running, true, [&](bool layers)
                                                  { return board.videoFrame(layers); },
                                                  board.executionMode() == Core::ExecutionMode::DMG, {}),
                    "warmup");
        };
        restore(board, state, false);
        draw();
        draw();
        if (gpu)
        {
            auto *main = ImGui::FindWindowByID(ImHashStr(Window::MainWindowId));
            ImGui::ActivateItemByID(ImHashStr("Options", 0, main->GetID("##MenuBar")));
            draw();
            draw();
            auto *options = ImGui::FindWindowByName("Options###Menu_00");
            require(options && options->Active, "Options");
            ImGui::ActivateItemByID(options->GetID("Display"));
            draw();
            draw();
            auto *menu = ImGui::FindWindowByName("Display###Menu_01");
            require(menu && menu->Active, "Display");
            ImGui::ActivateItemByID(menu->GetID("Render with GPU"));
            draw();
            draw();
        }
        require(window.setVSyncSuppressed(true), "disable VSync");
        for (int i = 0; i < 30; ++i)
            draw();
        auto *native = SDL_GetWindowFromID(static_cast<SDL_WindowID>(reinterpret_cast<intptr_t>(ImGui::GetMainViewport()->PlatformHandle)));
        auto *renderer = SDL_GetRenderer(native);
        const auto *driver = SDL_GetRendererName(renderer);
        require(driver && (std::string(driver) == SDL_GPU_RENDERER) == gpu, "wrong backend");
        return renderer;
    }

    void benchmark(Core::Board &board, const State &state, bool gpu, int run, State &reference, std::ofstream &out)
    {
        Window::Window window;
        require(window.open(), "window");
        bool running = true;
        auto *renderer = setup(window, board, state, gpu);
        const std::string driver = SDL_GetRendererName(renderer);
        System::EmulationWorker worker;
        if (workerMask)
            worker.duringPresentation([]
                                      { bindThread(workerMask); }, [](auto start)
                                      { start(); });
        struct Row
        {
            double total, core, ui, prepare, present, drain;
        };
        std::vector<Row> rows;
        rows.reserve(frames);
        restore(board, state, gpu);
        const auto first = Clock::now();
        for (int f = warmup; f < warmup + frames; ++f)
        {
            const auto begin = Clock::now();
            window.pollEvents(running);
            Clock::time_point source, submit, presented, started, finished;
            const bool advanced = worker.duringPresentation([&]
                                                            {
                started = Clock::now();
                advance(board, f);
                finished = Clock::now(); }, [&](auto start)
                                                            {
                const auto provide = [&](bool layers)
                {
                    require(layers == gpu, "GPU fallback");
                    source = Clock::now();
                    return board.videoFrame(layers);
                };
                require(running && window.renderFrame(running, true, provide, true, [&]
                {
                    submit = Clock::now();
                    start();
                }), "render failed");
                presented = Clock::now(); });
            require(advanced, "interrupted");
            const auto joined = Clock::now();
            drain(board);
            const auto end = Clock::now();
            rows.push_back({ms(begin, end), ms(started, finished), ms(begin, source), ms(source, submit),
                            ms(submit, presented), ms(joined, end)});
        }
        const double elapsed = ms(first, Clock::now());
        auto result = board.saveState();
        if (reference.empty())
            reference = result;
        require(reference == result, "different final machine state");
        std::cout << run << " " << driver << " " << elapsed / frames << " ms/frame " << frames * 1000 / elapsed
                  << " fps state=" << Common::RomFile::hash(result) << std::endl;
        for (const auto &row : rows)
            out << run << ',' << driver << ',' << row.total << ',' << row.core << ',' << row.ui << ',' << row.prepare
                << ',' << row.present << ',' << row.drain << '\n';
        out.flush();
    }
}

int main(int argc, char **argv)
{
    try
    {
        if (argc > 4 && std::string(argv[argc - 1]) == "--idle")
        {
            idle = true;
            --argc;
        }
        require(argc == 4 || argc == 6, "frame_benchmark ROM bench|sample|verify runs [mainCPU workerCPU] [--idle]");
        if (argc == 6)
        {
            const unsigned mainCPU = std::stoul(argv[4]), workerCPU = std::stoul(argv[5]);
            require(mainCPU < 64 && workerCPU < 64 && mainCPU != workerCPU, "invalid processor pair");
            workerMask = DWORD_PTR(1) << workerCPU;
            bindThread(std::string(argv[2]) == "sample" ? workerMask : DWORD_PTR(1) << mainCPU);
        }
        const int runs = std::stoi(argv[3]);
        require(runs > 0, "positive runs required");
        auto rom = Common::RomFile::read(std::filesystem::u8path(argv[1]));
        std::cout << "CRC32=" << Common::RomFile::hash(rom) << std::endl;
        auto board = std::make_unique<Core::Board>(Core::Model::CGB);
        board->loadCartridge(std::move(rom), "benchmark");
        require(board->executionMode() == Core::ExecutionMode::DMG, "DMG ROM required");
        board->setAudioSampleRate(48000);
        for (int f = 0; f < warmup; ++f)
        {
            advance(*board, f);
            drain(*board);
        }
        const auto state = board->saveState();
        if (std::string(argv[2]) == "sample")
        {
            for (bool gpu : {false, true})
                sample(*board, state, gpu, runs);
            return 0;
        }
        if (std::string(argv[2]) == "verify")
        {
            auto second = std::make_unique<Core::Board>(Core::Model::CGB);
            second->loadCartridge(Common::RomFile::read(std::filesystem::u8path(argv[1])), "benchmark");
            second->setAudioSampleRate(48000);
            Window::Window window;
            require(window.open(), "verification window");
            auto *renderer = setup(window, *second, state, true);
            auto *device = SDL_GetGPURendererDevice(renderer);
            std::cout << SDL_GetStringProperty(SDL_GetGPUDeviceProperties(device), SDL_PROP_GPU_DEVICE_NAME_STRING, "GPU") << std::endl;
            std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)> target(
                SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, 160, 144), SDL_DestroyTexture);
            require(target != nullptr, "verification target");
            auto actual = std::make_unique<Common::Framebuffer>();
            auto filtered = std::make_unique<Common::Framebuffer>();
            const Window::PalettePreset pocket{"Pocket", {0xFFE0E8D8, 0xFFA8B8A0, 0xFF607058, 0xFF202820}};
            const Window::DisplaySettings display;
            bool running = true;
            restore(*second, state, true);
            int changed = 0, scroll = 0;
            for (int f = warmup; f < warmup + frames; ++f)
            {
                const auto previous = board->framebuffer();
                const auto x = board->read(0xff43);
                advance(*board, f);
                advance(*second, f);
                drain(*board);
                drain(*second);
                window.pollEvents(running);
                require(running && window.renderFrame(running, true, [&](bool layers)
                                                      {
                    require(layers, "GPU fallback");
                    return second->videoFrame(true); }, true, {}),
                        "GPU frame");
                const auto *main = ImGui::FindWindowByID(ImHashStr(Window::MainWindowId));
                SDL_Texture *texture = nullptr;
                for (const auto &command : main->DrawList->CmdBuffer)
                    if (command.UserCallback == Window::VideoDraw::render)
                        texture = static_cast<Window::VideoDraw *>(command.UserCallbackData)->texture;
                require(texture && SDL_SetRenderTarget(renderer, target.get()) && SDL_SetRenderScale(renderer, 1, 1) &&
                            SDL_RenderTexture(renderer, texture, nullptr, nullptr),
                        "GPU target");
                std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> surface(
                    SDL_RenderReadPixels(renderer, nullptr), SDL_DestroySurface);
                require(surface && surface->w == 160 && surface->h == 144 &&
                            SDL_ConvertPixels(160, 144, surface->format, surface->pixels, surface->pitch,
                                              SDL_PIXELFORMAT_ARGB8888, actual->data(), 640),
                        "readback");
                require(SDL_SetRenderTarget(renderer, nullptr), "reset target");
                const auto &expected = Window::prepareVideoFrame(board->framebuffer(), true, true, display, pocket, *filtered);
                require(*actual == expected, "GPU pixel mismatch");
                require(board->framebuffer() == second->framebuffer(), "layer mismatch");
                changed += previous != board->framebuffer();
                scroll += x != board->read(0xff43);
            }
            std::cout << "Matched " << frames << " frames. Image changes=" << changed << " SCX changes=" << scroll
                      << " state=" << Common::RomFile::hash(board->saveState()) << std::endl;
            return 0;
        }
        require(std::string(argv[2]) == "bench", "invalid command");
        std::ofstream out("frames.csv");
        out << "run,driver,total,core,ui,prepare,present,drain\n";
        State reference;
        for (int i = 0; i < runs; ++i)
            for (bool gpu : {false, true})
                benchmark(*board, state, gpu, i + 1, reference, out);
        require(out.good(), "write frames.csv");
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}