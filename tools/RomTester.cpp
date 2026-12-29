#include "Core/Board.h"
#include "Core/IO/GameBoyButtons.h"
#include "Common/RomFile.h"
#include "RomReport.h"
#include <miniz.h>
#include <memory>
#include <stdexcept>
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <sstream>
#include <thread>

namespace fs = std::filesystem;
using namespace R2BOY::Core;
namespace Common = R2BOY::Common;
using Common::RomFile;

namespace
{
    struct Console
    {
        const char *key;
        Model model;
        const char *name;
        const char *directory;
    };

    constexpr Console consoles[] = {
        {"gb", Model::DMG, "Game Boy", R"(E:\Entretenimento\Emuladores\Roms\GB)"},
        {"gbc", Model::CGB, "Game Boy Color", R"(E:\Entretenimento\Emuladores\Roms\GameBoyColor)"}};

    struct Options
    {
        const Console *console = nullptr;
        fs::path directory;
        fs::path output;
        std::string filter, strategy = "auto";
        unsigned seconds = 90, limit = 0, jobs = 3;
    };

    std::string lower(std::string s)
    {
        for (char &c : s)
            if (c >= 'A' && c <= 'Z')
                c += 'a' - 'A';
        return s;
    }

    Options parse(int argc, char **argv)
    {
        Options opt;
        for (int i = 1; i < argc; ++i)
        {
            const std::string key = argv[i];
            if (key == "--help")
            {
                std::cout << "R2BOY-Tester --console gb|gbc [--rom-dir pasta] [--output pasta] [--filter texto] [--limit N]\n"
                             "  [--seconds 1..600] [--jobs 1..16] [--strategy auto|start|a|b|observe]\n";
                std::exit(0);
            }
            if (key == "--console")
            {
                if (opt.console)
                    throw std::invalid_argument("Informe apenas um console.");
                if (++i == argc)
                    throw std::invalid_argument("Falta o console: gb ou gbc.");
                const auto name = lower(argv[i]);
                for (const auto &console : consoles)
                    if (name == console.key)
                        opt.console = &console;
                if (!opt.console)
                    throw std::invalid_argument("Console invalido. Use gb ou gbc.");
                continue;
            }
            if (++i == argc)
                throw std::invalid_argument("Falta valor para " + key);
            const std::string value = argv[i];
            auto number = [&](unsigned maximum)
            {
                if (value.empty() || value.size() > 7 || value.find_first_not_of("0123456789") != std::string::npos)
                    throw std::invalid_argument("Valor invalido para " + key);
                const auto n = std::stoul(value);
                if (!n || n > maximum)
                    throw std::invalid_argument("Valor invalido para " + key);
                return unsigned(n);
            };
            if (key == "--rom-dir")
                opt.directory = fs::path(value);
            else if (key == "--output")
                opt.output = fs::path(value);
            else if (key == "--filter")
                opt.filter = lower(value);
            else if (key == "--seconds")
                opt.seconds = number(600);
            else if (key == "--limit")
                opt.limit = number(9999999);
            else if (key == "--jobs")
                opt.jobs = number(16);
            else if (key == "--strategy")
                opt.strategy = lower(value);
            else
                throw std::invalid_argument("Opcao desconhecida: " + key);
        }
        if (!opt.console)
            throw std::invalid_argument("Console obrigatorio. Use R2BOY-Tester --console gb|gbc");
        if (opt.directory.empty())
            opt.directory = opt.console->directory;
        const auto &s = opt.strategy;
        if (s != "auto" && s != "start" && s != "a" && s != "b" && s != "observe")
            throw std::invalid_argument("Estrategia invalida");
        if (opt.output.empty())
            opt.output = opt.directory / "output";
        return opt;
    }

    std::vector<fs::path> scan(const Options &opt)
    {
        std::vector<fs::path> files;
        for (auto &item : fs::directory_iterator(opt.directory))
        {
            const auto &p = item.path();
            const auto ext = lower(p.extension().u8string());
            if ((ext == ".zip" || ext == std::string(".") + opt.console->key) &&
                item.is_regular_file() && lower(p.filename().u8string()).find(opt.filter) != std::string::npos)
                files.push_back(p);
        }
        std::sort(files.begin(), files.end());
        if (opt.limit && files.size() > opt.limit)
            files.resize(opt.limit);
        if (files.empty())
            throw std::runtime_error("Nenhuma ROM encontrada.");
        return files;
    }

    void writePng(const fs::path &path, const Common::Framebuffer &frame)
    {
        using namespace Common::Constants;
        std::vector<std::uint8_t> rgb;
        rgb.reserve(frame.size() * 3);
        for (auto pixel : frame)
            for (unsigned shift : {16u, 8u, 0u})
                rgb.push_back(static_cast<std::uint8_t>(pixel >> shift));
        size_t size = 0;
        std::unique_ptr<void, decltype(&mz_free)> png(
            tdefl_write_image_to_png_file_in_memory(rgb.data(), ScreenWidth, ScreenHeight, 3, &size), mz_free);
        if (!png)
            throw std::runtime_error("Erro ao compactar PNG");
        std::ofstream file;
        file.exceptions(std::ios::badbit | std::ios::failbit);
        file.open(path, std::ios::binary);
        file.write(static_cast<const char *>(png.get()), size);
        file.close();
    }

    struct Result
    {
        std::string name, info, error;
        std::vector<std::string> warnings;
        std::vector<std::pair<unsigned, std::string>> images;
        unsigned pc = 0, seconds = 0, probes = 0, changes = 0;
        bool audio = false, response = false;
        int status() const { return !error.empty() ? 2 : !warnings.empty() ? 1
                                                                           : 0; }
    };

    std::uint8_t buttons(const std::string &strategy, unsigned t, unsigned f)
    {
        using namespace IO;
        if (strategy == "observe" || t < 3)
            return 0;
        if (strategy == "auto" && t >= 30 && t % 10 < 3)
        {
            std::uint8_t pad = BUTTON_RIGHT;
            if (t % 10 == 1)
                pad |= BUTTON_A;
            if (t % 10 == 2)
                pad |= BUTTON_B;
            return pad;
        }
        if (f >= 8 || t % 2)
            return 0;
        if (strategy == "start" || (strategy == "auto" && (t == 4 || t == 8 || t % 12 == 0)))
            return BUTTON_START;
        if (strategy == "b" || (strategy == "auto" && t % 6 == 0))
            return BUTTON_B;
        return BUTTON_A;
    }

    std::string hexPc(unsigned pc)
    {
        std::ostringstream s;
        s << '$' << std::hex << std::uppercase << std::setw(4) << std::setfill('0') << pc;
        return s.str();
    }

    // Usa o mesmo relógio base da Engine, inclusive em double speed e com o LCD desligado.
    void advance(Board &board, std::uint8_t pad, std::uint64_t &elapsed, std::uint64_t target, bool &audio)
    {
        board.setButtons(pad);
        while (elapsed < target)
        {
            const auto before = board.baseClockCycles();
            const auto cycles = board.step();
            if (!cycles || board.cpu().locked())
                throw std::runtime_error("CPU bloqueada em " + hexPc(board.cpu().registers().pc));
            const auto delta = board.baseClockCycles() - before;
            // STOP suspende o relógio do hardware, mas o próximo comando ainda pode acordar a CPU.
            elapsed += delta ? delta : std::max(1u, unsigned(cycles / board.cpuSpeedMultiplier()));
        }
        board.takeSerialOutput();
        const auto samples = board.takeAudioSamples();
        if (!audio)
            audio = std::any_of(samples.begin(), samples.end(), [](float v)
                                { return std::abs(v) > 0.001f; });
    }

    void testRom(const Options &opt, const fs::path &path, const std::string &prefix, Result &r)
    {
        auto board = std::make_unique<Board>(opt.console->model);
        if (RomFile::isZip(path))
        {
            const auto entries = RomFile::entries(path);
            const auto ext = std::string(".") + opt.console->key;
            const auto entry = std::find_if(entries.begin(), entries.end(), [&](const auto &item)
                                            { return lower(fs::u8path(item.name).extension().u8string()) == ext; });
            if (entry == entries.end())
                throw std::runtime_error("ZIP sem ROM " + ext);
            r.info = entry->name + " · ";
            board->loadCartridge(RomFile::read(path, entry->index), entry->name);
        }
        else
            board->loadCartridge(RomFile::read(path), r.name);
        r.info += board->executionMode() == ExecutionMode::CGB ? "CGB" : "DMG";

        constexpr std::uint64_t hz = 4194304, frameCycles = 70224;
        std::uint64_t elapsed = 0;
        Common::Framebuffer previous{};
        unsigned black = 0, still = 0, loop = 0, halted = 0;
        for (unsigned t = 0; t < opt.seconds; ++t)
        {
            std::unique_ptr<Board> neutral;
            if (!r.response && (t == 4 || t == 8 || t == 12 || t == 18 || t == 24 || t == 30 || t == 60) &&
                buttons(opt.strategy, t, 0))
            {
                neutral = std::make_unique<Board>(opt.console->model);
                neutral->loadCartridge(board->cartridge().rom(), board->cartridge().source());
                neutral->loadState(board->saveState());
                ++r.probes;
            }
            auto neutralTime = elapsed;
            bool ignoreAudio = true;
            unsigned minPc = 0xffff, maxPc = 0;
            bool allHalted = true;
            const auto end = (t + 1) * hz;
            for (unsigned f = 0; elapsed < end; ++f)
            {
                const auto target = std::min(end, t * hz + (f + 1) * frameCycles);
                advance(*board, buttons(opt.strategy, t, f), elapsed, target, r.audio);
                r.pc = board->cpu().registers().pc;
                minPc = std::min(minPc, r.pc);
                maxPc = std::max(maxPc, r.pc);
                allHalted &= board->cpu().halted() || board->cpu().stopped();
                if (neutral)
                    advance(*neutral, 0, neutralTime, target, ignoreAudio);
            }
            const auto &pixels = board->framebuffer();
            if (neutral && pixels != neutral->framebuffer())
                r.response = true;
            const bool dark = std::all_of(pixels.begin(), pixels.end(), [](auto v)
                                          { return !(v & 0xffffff); });
            const bool changed = t && pixels != previous;
            if (changed)
                ++r.changes;
            still = t && !changed ? still + 1 : 0;
            black = dark ? black + 1 : 0;
            halted = allHalted ? halted + 1 : 0;
            loop = maxPc - minPc <= 16 ? loop + 1 : 0;
            previous = pixels;
            const unsigned s = r.seconds = t + 1;
            if (s == 3 || s == 10 || s == 20 || s == 30 || s == 45 || s == 60 || s == 90 || s == opt.seconds)
            {
                auto image = "images/" + prefix + "-" + std::to_string(s) + ".png";
                writePng(opt.output / image, pixels);
                r.images.emplace_back(s, image);
            }
        }
        if (black >= 5)
            r.warnings.push_back("Tela preta por " + std::to_string(black) + " s");
        else if (still >= 12)
            r.warnings.push_back("Imagem estática por " + std::to_string(still) + " s");
        // HALT também é usado para aguardar interrupções de vídeo na CPU.
        if (halted >= 5 && still >= 5)
            r.warnings.push_back("CPU em HALT ou STOP nas amostras finais");
        else if (loop >= 5 && still >= 5)
            r.warnings.push_back("Possível loop da CPU");
        if (!r.audio && r.seconds >= 10)
            r.warnings.push_back("Sem áudio detectado");
        if (r.probes >= 2 && !r.response)
            r.warnings.push_back("Sem resposta visual nas sondagens");
    }

    std::string escape(const std::string &text)
    {
        std::string out;
        for (char c : text)
        {
            if (c == '&')
                out += "&amp;";
            else if (c == '<')
                out += "&lt;";
            else if (c == '>')
                out += "&gt;";
            else
                out += c;
        }
        return out;
    }

    const char *labels[] = {"Sem alertas", "Revisar", "Falhas"};

    void report(const fs::path &path, const Options &opt, const std::vector<Result> &results, size_t done)
    {
        unsigned counts[3]{};
        for (const auto &r : results)
            if (!r.name.empty())
                ++counts[r.status()];
        auto tmp = path;
        tmp += ".tmp";
        std::ofstream out;
        out.exceptions(std::ios::badbit | std::ios::failbit);
        out.open(tmp, std::ios::binary);
        out << reportStart << "<b>" << opt.console->name << "</b><small>"
            << done << " / " << results.size() << (results.size() == 1 ? " arquivo · " : " arquivos · ")
            << opt.seconds << " s · Controle: " << opt.strategy << "</small></header>"
                                                                   "<details><summary>Como interpretar os resultados</summary>"
                                                                   "<p>As capturas usam tempo emulado conforme a frequência da placa. Cada sondagem compara um segundo com e sem comandos "
                                                                   "a partir do mesmo estado. Uma diferença visual não confirma que a primeira fase começou. "
                                                                   "Menus, pausas e cenas silenciosas podem gerar alertas. Clique em uma captura e use as setas para navegar.</p></details>"
                                                                   "<nav><input type=search placeholder='Pesquisar jogo…' aria-label='Pesquisar jogo'><button>Todos "
            << done << "</button>";
        for (int i = 0; i < 3; ++i)
            out << "<button>" << labels[i] << " " << counts[i] << "</button>";
        out << "<output></output></nav><main>\n";
        for (auto &r : results)
        {
            if (r.name.empty())
                continue;
            out << "<article data-s=\"" << r.status() << "\"><h2><strong>" << escape(r.name)
                << "</strong><small>" << escape(r.info) << "</small><span>" << labels[r.status()] << "</span></h2>";
            if (!r.error.empty() || !r.warnings.empty())
            {
                out << "<ul>";
                if (!r.error.empty())
                    out << "<li>" << escape(r.error) << "</li>";
                for (auto &w : r.warnings)
                    out << "<li>" << escape(w) << "</li>";
                out << "</ul>";
            }
            if (r.seconds)
            {
                out << "<div class=shots>";
                for (auto &[s, image] : r.images)
                    out << "<a href=\"" << image << "\"><img loading=lazy alt='Captura' src=\"" << image << "\">"
                        << s << " s</a>";
                out << "</div><footer>PC " << hexPc(r.pc) << " · Áudio " << (r.audio ? "detectado" : "não detectado")
                    << " · Mudanças entre amostras: " << r.changes << " · Controle: "
                    << (!r.probes ? "não avaliado" : r.response ? "efeito visual detectado"
                                                                : "sem efeito visual observado")
                    << "</footer>";
            }
            out << "</article>\n";
        }
        out << reportEnd;
        out.close();
        fs::rename(tmp, path);
    }
}

int main(int argc, char **argv)
try
{
    const auto opt = parse(argc, argv);
    const auto files = scan(opt);
    fs::create_directories(opt.output / "images");
    const auto now = std::time(nullptr);
    std::ostringstream stamp;
    stamp << "R2BOY-" << opt.console->key << "-" << std::put_time(std::localtime(&now), "%Y%m%d-%H%M%S");
    auto id = stamp.str();
    for (unsigned n = 1; fs::exists(opt.output / (id + ".html")); ++n)
        id = stamp.str() + "-" + std::to_string(n);
    const auto path = opt.output / (id + ".html");
    std::vector<Result> results(files.size());
    report(path, opt, results, 0);
    std::cout << opt.console->name << " | " << files.size()
              << (files.size() == 1 ? " arquivo | HTML: " : " arquivos | HTML: ") << path.u8string() << std::endl;
    std::atomic<size_t> next{0};
    std::mutex lock;
    size_t done = 0;
    std::exception_ptr failure;
    auto work = [&]
    {
        try
        {
            for (;;)
            {
                const auto i = next.fetch_add(1);
                if (i >= files.size())
                    break;
                Result r;
                r.name = files[i].filename().u8string();
                try
                {
                    testRom(opt, files[i], id + "-" + std::to_string(i + 1), r);
                }
                catch (const std::exception &e)
                {
                    r.error = e.what();
                }
                std::lock_guard<std::mutex> guard(lock);
                results[i] = std::move(r);
                std::cout << "[" << ++done << "/" << files.size() << "] " << labels[results[i].status()]
                          << " - " << results[i].name << std::endl;
                report(path, opt, results, done);
            }
        }
        catch (...)
        {
            std::lock_guard<std::mutex> guard(lock);
            failure = std::current_exception();
            next = files.size();
        }
    };
    std::vector<std::thread> pool;
    pool.reserve(opt.jobs);
    try
    {
        for (unsigned i = 1; i < std::min<size_t>(opt.jobs, files.size()); ++i)
            pool.emplace_back(work);
    }
    catch (const std::system_error &)
    {
        std::cerr << "Usando menos tarefas simultaneas.\n";
    }
    work();
    for (auto &thread : pool)
        thread.join();
    if (failure)
        std::rethrow_exception(failure);
    std::cout << "Relatorio concluido em " << path.u8string() << std::endl;
    return 0;
}
catch (const std::exception &e)
{
    std::cerr << "R2BOY-Tester: " << e.what() << '\n';
    return 1;
}