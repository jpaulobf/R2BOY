#include "Core/Board.h"
#include <functional>
#include <initializer_list>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace R2BOY::Test
{
    namespace
    {
        using Processor = Core::CPU::CPU;
        using Type = Processor::CycleType;
        using Cycle = Processor::Cycle;

        void check(bool condition, const char *message)
        {
            if (!condition)
                throw std::runtime_error(message);
        }

        struct Fixture
        {
            Core::Cartridge::Cartridge cartridge;
            Core::Memory::Memory memory;
            Core::IO::Interrupts interrupts;
            Core::IO::Serial serial;
            Core::IO::Timer timer;
            Core::IO::DMA dma;
            Core::PPU::PPU ppu;
            Core::IO::Joypad joypad;
            Core::IO::SpeedSwitch speedSwitch;
            Core::APU::APU apu;
            Core::BUS::BUS bus{cartridge, memory, interrupts, serial, timer, dma, ppu, joypad, speedSwitch, apu};
            Processor cpu{bus, [this](Type type, std::uint16_t address, std::uint8_t value) -> std::uint8_t
                          {
                              for (unsigned t = 0; t < 4; ++t)
                              {
                                  ++elapsed;
                                  const auto previous = timer.systemCounter();
                                  timer.tick(interrupts);
                                  serial.clock(previous, timer.systemCounter(), interrupts);
                              }
                              if (onClock)
                                  onClock(elapsed);
                              if (type == Type::Read)
                                  return bus.read(address);
                              if (type == Type::Write)
                                  bus.write(address, value);
                              return 0;
                          }};
            std::vector<Cycle> trace;
            unsigned elapsed = 0;
            std::function<void(unsigned)> onClock;

            Fixture()
            {
                cpu.setCycleObserver([this](const Cycle &cycle)
                                     { trace.push_back(cycle); });
            }

            void prepare(std::initializer_list<std::uint8_t> program, std::uint8_t flags = 0,
                         std::uint16_t pc = 0xC000, std::uint16_t sp = 0xD000)
            {
                memory.reset();
                interrupts.reset();
                serial.reset();
                timer.reset();
                trace.clear();
                elapsed = 0;
                onClock = {};
                Processor::Registers r;
                r.pc = pc;
                r.sp = sp;
                r.setHL(0xC100);
                r.f = flags;
                cpu.reset(r);
                std::uint16_t address = r.pc;
                for (const auto byte : program)
                    bus.write(address++, byte);
            }
        };

        void expect(const Fixture &f, std::initializer_list<Cycle> expected)
        {
            check(f.trace.size() == expected.size(), "unexpected number of M-cycles");
            unsigned index = 0;
            for (const auto &cycle : expected)
            {
                const auto &actual = f.trace[index++];
                check(actual.type == cycle.type && actual.address == cycle.address &&
                          actual.value == cycle.value && actual.tCycles == cycle.tCycles,
                      "wrong bus access/internal cycle position");
            }
        }

        void memoryAccesses()
        {
            Fixture f;
            f.prepare({0xFA, 0x00, 0xC1}); // LD A,[C100]
            f.bus.write(0xC100, 0x11);
            f.onClock = [&](unsigned time)
            { if (time == 16) f.bus.write(0xC100,0x42); };
            check(f.cpu.step() == 16 && f.cpu.registers().a == 0x42, "peripheral change must be visible inside instruction");
            expect(f, {{Type::Read, 0xC000, 0xFA, 4}, {Type::Read, 0xC001, 0x00, 8}, {Type::Read, 0xC002, 0xC1, 12}, {Type::Read, 0xC100, 0x42, 16}});

            f.prepare({0x34}); // INC [HL]: read-modify-write, sem ciclo interno artificial.
            f.bus.write(0xC100, 0x0F);
            check(f.cpu.step() == 12, "INC [HL] duration");
            expect(f, {{Type::Read, 0xC000, 0x34, 4}, {Type::Read, 0xC100, 0x0F, 8}, {Type::Write, 0xC100, 0x10, 12}});
            f.prepare({0xCB, 0x46});
            f.bus.write(0xC100, 1); // BIT 0,[HL] não escreve.
            check(f.cpu.step() == 12, "BIT [HL] duration");
            expect(f, {{Type::Read, 0xC000, 0xCB, 4}, {Type::Read, 0xC001, 0x46, 8}, {Type::Read, 0xC100, 1, 12}});
            f.prepare({0xCB, 0x06});
            f.bus.write(0xC100, 0x81); // RLC [HL]
            check(f.cpu.step() == 16, "RLC [HL] duration");
            expect(f, {{Type::Read, 0xC000, 0xCB, 4}, {Type::Read, 0xC001, 0x06, 8}, {Type::Read, 0xC100, 0x81, 12}, {Type::Write, 0xC100, 3, 16}});
            f.prepare({0x08, 0xFF, 0xC1}); // LD [C1FF],SP atravessa a página.
            check(f.cpu.step() == 20, "LD [a16],SP duration");
            expect(f, {{Type::Read, 0xC000, 8, 4}, {Type::Read, 0xC001, 0xFF, 8}, {Type::Read, 0xC002, 0xC1, 12}, {Type::Write, 0xC1FF, 0, 16}, {Type::Write, 0xC200, 0xD0, 20}});
        }

        void stackAndBranches()
        {
            Fixture f;
            f.prepare({0xC5}); // PUSH BC=0000: idle ANTES das duas escritas.
            check(f.cpu.step() == 16, "PUSH duration");
            expect(f, {{Type::Read, 0xC000, 0xC5, 4}, {Type::Internal, 0, 0, 8}, {Type::Write, 0xCFFF, 0, 12}, {Type::Write, 0xCFFE, 0, 16}});
            f.prepare({0xCD, 0x34, 0xC1});
            check(f.cpu.step() == 24 && f.cpu.registers().pc == 0xC134, "CALL duration/target");
            expect(f, {{Type::Read, 0xC000, 0xCD, 4}, {Type::Read, 0xC001, 0x34, 8}, {Type::Read, 0xC002, 0xC1, 12}, {Type::Internal, 0, 0, 16}, {Type::Write, 0xCFFF, 0xC0, 20}, {Type::Write, 0xCFFE, 3, 24}});
            f.prepare({0xCF});
            check(f.cpu.step() == 16 && f.cpu.registers().pc == 8, "RST duration/target");
            expect(f, {{Type::Read, 0xC000, 0xCF, 4}, {Type::Internal, 0, 0, 8}, {Type::Write, 0xCFFF, 0xC0, 12}, {Type::Write, 0xCFFE, 1, 16}});
            f.prepare({0xC0}); // RET NZ tomado: idle antes de ler a pilha e após o POP.
            f.bus.write(0xD000, 0x34);
            f.bus.write(0xD001, 0xC1);
            check(f.cpu.step() == 20 && f.cpu.registers().pc == 0xC134, "RET cc duration");
            expect(f, {{Type::Read, 0xC000, 0xC0, 4}, {Type::Internal, 0, 0, 8}, {Type::Read, 0xD000, 0x34, 12}, {Type::Read, 0xD001, 0xC1, 16}, {Type::Internal, 0, 0, 20}});
            f.prepare({0xC0}, Processor::Zero);
            check(f.cpu.step() == 8, "untaken RET cc duration");
            expect(f, {{Type::Read, 0xC000, 0xC0, 4}, {Type::Internal, 0, 0, 8}});
            f.prepare({0xC9});
            f.bus.write(0xD000, 0x34);
            f.bus.write(0xD001, 0xC1);
            check(f.cpu.step() == 16, "RET duration");
            expect(f, {{Type::Read, 0xC000, 0xC9, 4}, {Type::Read, 0xD000, 0x34, 8}, {Type::Read, 0xD001, 0xC1, 12}, {Type::Internal, 0, 0, 16}});
            f.prepare({0x20, 0xFE});
            check(f.cpu.step() == 12 && f.cpu.registers().pc == 0xC000, "taken JR duration");
            expect(f, {{Type::Read, 0xC000, 0x20, 4}, {Type::Read, 0xC001, 0xFE, 8}, {Type::Internal, 0, 0, 12}});
            f.prepare({0x20, 0xFE}, Processor::Zero);
            check(f.cpu.step() == 8, "untaken JR duration");
            expect(f, {{Type::Read, 0xC000, 0x20, 4}, {Type::Read, 0xC001, 0xFE, 8}});
            f.prepare({0xC3, 0x34, 0xC1});
            check(f.cpu.step() == 16, "JP duration");
            expect(f, {{Type::Read, 0xC000, 0xC3, 4}, {Type::Read, 0xC001, 0x34, 8}, {Type::Read, 0xC002, 0xC1, 12}, {Type::Internal, 0, 0, 16}});
            f.prepare({0xE8, 0x01}); // ADD SP,e8 tem dois ciclos internos.
            check(f.cpu.step() == 16, "ADD SP,e8 duration");
            expect(f, {{Type::Read, 0xC000, 0xE8, 4}, {Type::Read, 0xC001, 1, 8}, {Type::Internal, 0, 0, 12}, {Type::Internal, 0, 0, 16}});
        }

        void interruptsAndIdle()
        {
            Fixture f;
            f.prepare({0xFB, 0x00});
            f.cpu.step();
            f.cpu.step();
            f.trace.clear();
            f.interrupts.writeIE(1);
            f.interrupts.request(0);
            check(f.cpu.step() == 20 && f.cpu.registers().pc == 0x40, "ISR duration/vector");
            expect(f, {{Type::Internal, 0, 0, 12}, {Type::Internal, 0, 0, 16}, {Type::Write, 0xCFFF, 0xC0, 20}, {Type::Write, 0xCFFE, 2, 24}, {Type::Internal, 0, 0, 28}});
            f.prepare({0xFB, 0x00, 0x00});
            f.cpu.step();
            f.cpu.step();
            f.interrupts.writeIE(4);
            f.onClock = [&](unsigned time)
            { if (time == 12) f.interrupts.request(2); };
            check(f.cpu.step() == 4 && f.cpu.registers().pc == 0xC003, "IRQ raised during instruction waits for its boundary");
            check(f.cpu.step() == 20 && f.cpu.registers().pc == 0x50, "IRQ generated by clock is serviced next");
            f.prepare({0x76, 0});
            f.cpu.step();
            f.onClock = [&](unsigned time)
            { if (time == 8) { f.interrupts.writeIE(1); f.interrupts.request(0); } };
            check(f.cpu.step() == 4 && f.elapsed == 8, "HALT advances the hardware clock");
            check(f.cpu.step() == 4 && !f.cpu.halted() && f.cpu.registers().pc == 0xC002, "clock IRQ wakes HALT");
            f.prepare({0x10, 0});
            check(f.cpu.step() == 4 && f.cpu.stopped() && f.cpu.registers().pc == 0xC002, "STOP entry");
            expect(f, {{Type::Read, 0xC000, 0x10, 4}});
            check(f.cpu.step() == 4 && f.elapsed == 4 && f.trace.size() == 1, "STOP API wait must not clock hardware");
            f.prepare({0xD3});
            f.cpu.step();
            f.cpu.step();
            expect(f, {{Type::Read, 0xC000, 0xD3, 4}, {Type::Internal, 0, 0, 8}});
            check(f.cpu.locked() && f.elapsed == 8, "invalid CPU opcode does not stop peripheral clocks");
        }

        void interruptDispatchEdges()
        {
            Fixture f;
            const auto arm = [&](std::uint16_t pc, std::uint16_t sp, std::uint8_t mask)
            {
                f.prepare({0xFB, 0}, 0, pc, sp);
                f.cpu.step();
                f.cpu.step();
                f.interrupts.writeIE(mask);
                f.interrupts.writeIF(mask);
                f.trace.clear();
            };
            // Mooneye acceptance/interrupts/ie_push: o byte alto ainda pode
            // cancelar ou redirecionar a IRQ; o byte baixo já não altera IE a tempo.
            arm(0xC000, 0, 4);
            check(f.cpu.step() == 20 && f.cpu.registers().pc == 0 && !f.cpu.ime() &&
                      f.interrupts.readIF() == 0xE4 && f.cpu.registers().sp == 0xFFFE,
                  "high-byte stack write to IE must cancel dispatch without acknowledging IF");
            expect(f, {{Type::Internal, 0, 0, 12}, {Type::Internal, 0, 0, 16}, {Type::Write, 0xFFFF, 0xC0, 20}, {Type::Write, 0xFFFE, 2, 24}, {Type::Internal, 0, 0, 28}});
            f.interrupts.writeIE(0x10);
            f.interrupts.writeIF(0x10);
            // Sem cartucho, $0000 lê FF (RST $38), não um novo atendimento de IRQ.
            check(f.cpu.step() == 16 && f.cpu.registers().pc == 0x38 && !f.cpu.ime() &&
                      f.interrupts.readIF() == 0xF0,
                  "cancelled dispatch must leave IME disabled");

            arm(0xC000, 1, 8);
            check(f.cpu.step() == 20 && f.cpu.registers().pc == 0x58 && f.interrupts.readIE() == 2 &&
                      f.interrupts.readIF() == 0xE0 && f.cpu.registers().sp == 0xFFFF,
                  "low-byte stack write to IE must be too late to cancel the interrupt");

            arm(0xC200, 0, 3);
            check(f.cpu.step() == 20 && f.cpu.registers().pc == 0x48 && f.interrupts.readIF() == 0xE1,
                  "high-byte IE write must retarget dispatch to the remaining enabled source");

            arm(0xC000, 0xD000, 4);
            bool acknowledgedEarly = false;
            f.onClock = [&](unsigned time)
            {
                if (time < 24 && !(f.interrupts.readIF() & 4))
                    acknowledgedEarly = true;
                if (time == 24)
                    f.interrupts.request(0);
            };
            check(f.cpu.step() == 20 && !acknowledgedEarly && f.cpu.registers().pc == 0x50 &&
                      f.interrupts.readIF() == 0xE1,
                  "late IF requests must respect the previously sampled IE mask and remain pending");

            arm(0xC000, 0xD000, 0x1F);
            f.interrupts.writeIF(4);
            f.onClock = [&](unsigned time)
            { if (time == 24) f.interrupts.request(0); };
            check(f.cpu.step() == 20 && f.cpu.registers().pc == 0x40 && f.interrupts.readIF() == 0xE4,
                  "higher-priority IF arriving during the low-byte M-cycle must retarget the interrupt");
            arm(0xC000, 0xD000, 4);
            f.onClock = [&](unsigned time)
            { if (time == 16) f.interrupts.writeIF(0); };
            check(f.cpu.step() == 20 && f.cpu.registers().pc == 0 && f.interrupts.readIF() == 0xE0,
                  "withdrawn IF request must cancel dispatch without an invalid vector");
            arm(0xC000, 0xD000, 8);
            f.onClock = [&](unsigned time)
            { if (time == 24) f.interrupts.writeIE(0); };
            check(f.cpu.step() == 20 && f.cpu.registers().pc == 0x58 && f.interrupts.readIF() == 0xE0,
                  "IE changes after sampling must not cancel the selected interrupt");

            arm(0xC200, 0xFF10, 3);
            check(f.cpu.step() == 20 && f.cpu.registers().pc == 0x48 && f.interrupts.readIF() == 0xE0,
                  "high-byte stack write to IF must affect interrupt selection");
            arm(0xC000, 0xFF11, 1);
            check(f.cpu.step() == 20 && f.cpu.registers().pc == 0x40 && f.interrupts.readIF() == 0xE2,
                  "low-byte stack write to IF must preserve the pre-write source selection");
        }

        void serialInterleaving()
        {
            Fixture f;
            f.prepare({0xF0, 0x02}); // LDH A,[SC], com transferência terminando entre os fetches.
            f.serial.writeSB('A');
            f.serial.writeSC(0x81, f.interrupts);
            for (unsigned t = 0; t < 4088; ++t)
            {
                const auto previous = f.timer.systemCounter();
                f.timer.tick(f.interrupts);
                f.serial.clock(previous, f.timer.systemCounter(), f.interrupts);
            }
            check(f.cpu.step() == 12 && f.cpu.registers().a == 0x7F && f.serial.takeOutput() == "A",
                  "CPU must observe serial completion before instruction ends");

            Core::Board board;
            std::vector<std::uint8_t> image(32768);
            image[0x100] = 0x3E;
            image[0x101] = 0x81; // LD A,81
            image[0x102] = 0xE0;
            image[0x103] = 0x02; // LDH [SC],A
            board.loadCartridge(image, "serial cycle test");
            board.write(0xFF04, 0);
            board.write(0xFF01, 'B');
            board.step();
            board.step();
            check(board.clockCycles() == 20, "Board clock counts each CPU M-cycle exactly once");
            while (board.clockCycles() < 4092)
                board.step();
            check((board.read(0xFF02) & 0x80) != 0 && board.takeSerialOutput().empty(),
                  "serial must remain busy before the eighth falling edge of the shared clock");
            board.step();
            check(board.clockCycles() == 4096 && board.takeSerialOutput() == "B" &&
                      board.clockCycles() == board.cpu().cycles(),
                  "SC write must preserve the shared divider phase without double clocking");
            board.reset();
            check(board.clockCycles() == 0 && board.cpu().cycles() == 0, "reset clears both clock counters");
        }

        void machineCycleParity()
        {
            // O observador força a execução T-cycle a T-cycle como referência.
            for (unsigned profile = 0; profile < 3; ++profile)
            {
                std::vector<std::uint8_t> image(32768);
                image[0x100] = 0x76; // HALT com interrupções desabilitadas.
                image[0x143] = profile == 2 ? 0x80 : 0;
                const auto model = profile == 0 ? Core::Model::DMG : Core::Model::CGB;
                Core::Board normal(model), observed(model);
                observed.setTickObserver([](const Core::Board::Timing &) {});
                for (auto *board : {&normal, &observed})
                {
                    board->loadCartridge(image, "divider parity");
                    board->write(0xFFFF, 0);
                    board->step();
                    board->write(0xFF04, 0);
                    board->write(0xFF05, 0xFF);
                    board->write(0xFF06, 0xFA);
                    board->write(0xFF07, 5);
                    board->write(0xFF01, 'G');
                    board->write(0xFF02, profile == 2 ? 0x83 : 0x81);
                    board->write(0xFF11, 0xBF);
                    board->write(0xFF12, 0xF0);
                    board->write(0xFF14, 0xC0);
                    // Deixa o divisor desalinhado em relação aos M-cycles.
                    board->setCPUOverclockPercent(200);
                    board->setCPUOverclock(true);
                    board->step();
                    board->setCPUOverclock(false);
                }
                for (unsigned i = 0; i < 18000; ++i)
                {
                    if (i == 1200) // Reinicia DIV com o bit do sequenciador alto.
                    {
                        normal.write(0xFF04, 0);
                        observed.write(0xFF04, 0);
                    }
                    normal.step();
                    observed.step();
                    for (const auto reg : {0xFF01, 0xFF02, 0xFF04, 0xFF05, 0xFF0F, 0xFF26})
                        check(normal.read(reg) == observed.read(reg), "divider, timer, IRQ, serial or APU timing changed");
                }
                check(normal.takeAudioSamples() == observed.takeAudioSamples(), "APU samples must match per-tick execution");
                check(normal.saveState() == observed.saveState(), "machine-cycle and per-tick states must match");
            }
        }

        void boardTickObservation()
        {
            for (unsigned profile = 0; profile < 4; ++profile)
            {
                Core::Board board(profile == 0 ? Core::Model::DMG : Core::Model::CGB);
                std::vector<std::uint8_t> image(32768);
                image[0x143] = profile >= 2 ? 0x80 : 0;
                board.loadCartridge(image, "T-cycle observation test");
                board.setUnlimitedSprites(false);
                if (profile == 3)
                {
                    board.write(0xFF80, 0x10); // STOP com KEY1 armado.
                    board.write(0xFF81, 0);
                    auto r = board.cpu().registers();
                    r.pc = 0xFF80;
                    board.cpu().reset(r);
                    board.write(0xFF4D, 1);
                    board.step();
                    while (board.switchingSpeed())
                        board.step();
                }
                board.write(0xFF80, 0x76); // HALT mantém o clock, inclusive durante DMA.
                auto r = board.cpu().registers();
                r.pc = 0xFF80;
                board.cpu().reset(r);
                board.write(0xFFFF, 0);
                board.write(0xFF0F, 0);
                board.step();
                for (const bool overclock : {false, true})
                {
                    board.setCPUOverclock(overclock);
                    for (const bool dma : {false, true})
                    {
                        if (dma)
                            board.write(0xFF46, 0xC0);
                        const auto saved = board.saveState();
                        std::vector<std::uint64_t> first, replay;
                        auto *samples = &first;
                        auto previous = board.timing();
                        board.setTickObserver([&](const Core::Board::Timing &s)
                                              {
                            check(s.cpuCycles == previous.cpuCycles + 1, "observer must run once per CPU T-cycle");
                            check(s.baseCycles >= previous.baseCycles && s.baseCycles <= previous.baseCycles + 1,
                                  "observer must preserve the base-clock domain");
                            check(s.ppu.ly == board.read(0xFF44) && s.ppu.mode == (board.read(0xFF41) & 3),
                                  "PPU timing must describe the post-tick register state");
                            check(s.ppu.vramBlocked == (s.ppu.lcdEnabled && s.ppu.mode == 3) &&
                                      s.ppu.oamBlocked == (s.ppu.lcdEnabled && (s.ppu.mode == 2 || s.ppu.mode == 3)),
                                  "snapshot must expose current access predicates");
                            samples->insert(samples->end(), {s.cpuCycles, s.baseCycles, s.ppu.line, s.ppu.dot,
                                s.ppu.mode, s.ppu.fetchStage, s.ppu.fetchPhase, s.ppu.mapAddress, s.ppu.tileAddress,
                                s.ppu.fifoSize, s.ppu.objectTicks, s.ppu.statLine, s.requestedInterrupts, s.dmaActive});
                            previous = s; });
                        const auto base = board.baseClockCycles();
                        for (unsigned i = 0; i < 200; ++i)
                            board.step();
                        const auto delta = board.baseClockCycles() - base;
                        const auto future = board.saveState();
                        check(first.size() == 800 * 14, "HALT observation must include every CPU tick");
                        if (!dma)
                            check(delta == 800 / (profile == 3 ? 2 : 1) / (overclock ? 2 : 1),
                                  "double speed and overclock must retain skipped-dot ticks");
                        board.loadState(saved);
                        previous = board.timing();
                        samples = &replay;
                        for (unsigned i = 0; i < 200; ++i)
                            board.step();
                        check(first == replay && board.saveState() == future,
                              "tick diagnostics must replay identically after loadState");
                        board.setTickObserver({});
                        board.loadState(saved);
                        for (unsigned i = 0; i < 200; ++i)
                            board.step();
                        check(board.saveState() == future, "observer must not change emulation or serialized state");
                    }
                }
                unsigned ticks = 0;
                board.setTickObserver([&](const Core::Board::Timing &)
                                      { ++ticks; });
                board.reset();
                board.write(0xFF80, 0x10); // STOP sem troca de velocidade.
                board.write(0xFF81, 0);
                r = board.cpu().registers();
                r.pc = 0xFF80;
                board.cpu().reset(r);
                board.step();
                check(ticks == 4 && board.cpu().stopped(), "reset must preserve the observer");
                board.step();
                check(ticks == 4, "STOP API waits must not emit oscillator ticks");
            }
        }
    }

    int runTimingTests()
    {
        try
        {
            memoryAccesses();
            stackAndBranches();
            interruptsAndIdle();
            interruptDispatchEdges();
            serialInterleaving();
            machineCycleParity();
            boardTickObservation();
            std::cout << "M-cycle ordering and peripheral-interleaving tests passed.\n";
            return 0;
        }
        catch (const std::exception &e)
        {
            std::cerr << e.what() << '\n';
            return 1;
        }
    }
}

int main() { return R2BOY::Test::runTimingTests(); }