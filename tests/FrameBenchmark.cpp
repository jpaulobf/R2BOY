// Benchmark isolado. Executar em diretório de trabalho vazio, sem perfis ou saves.
#define NOMINMAX
#include "Common/RomFile.h"
#include "Core/Board.h"
#include "System/EmulationWorker.h"
#include "Window/Window.h"
#include <imgui_internal.h>
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <iostream>
#include <numeric>
#include <stdexcept>
#include <thread>

namespace
{
    using namespace R2BOY;
    using Clock = std::chrono::steady_clock;
    constexpr int warmup = 360, frames = 600;
    using State = std::vector<std::uint8_t>;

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
        const auto buttons = (frame >= 120 && frame < 126) || (frame >= 240 && frame < 246)
                                 ? BUTTON_START
                             : frame >= 300 ? BUTTON_RIGHT | BUTTON_B | (frame % 64 < 19 ? BUTTON_A : 0)
                                            : 0;
        board.setButtons(buttons);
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
        const auto *pe = reinterpret_cast<const IMAGE_NT_HEADERS *>(base + reinterpret_cast<const IMAGE_DOS_HEADER *>(base)->e_lfanew);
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
                    addresses.push_back(ctx.Rip - base + pe->OptionalHeader.ImageBase);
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

    void benchmark(Core::Board &board, const State &state, bool gpu, int run, State &reference, std::ofstream &out)
    {
        Window::Window window;
        require(window.open(), "window");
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
            ImGui::ActivateItemByID(ImHashStr("Display", 0, main->GetID("##MenuBar")));
            draw();
            draw();
            auto *menu = ImGui::FindWindowByName("Display###Menu_00");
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
        System::EmulationWorker worker;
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
        require(argc == 4, "frame_benchmark ROM bench|sample runs");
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