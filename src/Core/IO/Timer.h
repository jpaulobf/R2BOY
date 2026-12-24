#pragma once

#include "Core/StateArchive.h"
#include "Interrupts.h"
#include <cstdint>

namespace R2BOY::Core::IO
{
    /**
     * Divisor de 16 bits e timer TIMA/TMA/TAC, avançados por T-cycle.
     * TIMA conta bordas de descida do bit selecionado do divisor (9, 3, 5 ou 7).
     * Overflow mantém TIMA em zero por 4 T-cycles antes de recarregar TMA e pedir IRQ.
     * Regras: Pan Docs, Timer and Divider Registers / Timer Obscure Behaviour.
     */
    class Timer
    {
    public:
        // O modelo físico determina o comportamento de TAC, mesmo em compatibilidade DMG.
        // O contador inicial permite perfis pós-boot sem acoplar o timer ao cartucho.
        void reset(bool cgbHardware = false, std::uint16_t divider = 0);

        // Um único T-cycle. A Board suspende estas chamadas durante STOP.
        void tick(Interrupts &interrupts)
        {
            if (reloadDelay_ || reloadWindow_)
                tickReload(interrupts);
            ++divider_;
            // O menor período de TIMA é 16 T-cycles. A borda de descida
            // ocorre quando o bit selecionado e todos os inferiores zeram.
            if ((divider_ & 15) == 0 && (tac_ & 4) && (divider_ & (period() - 1)) == 0)
                increment();
        }

        // Avança um M-cycle apenas se nenhum evento de TIMA puder ocorrer.
        bool tryAdvanceDivider()
        {
            if (reloadDelay_ || reloadWindow_ || ((tac_ & 4) && (divider_ & 15) >= 12))
                return false;
            divider_ += 4;
            return true;
        }

        // Registradores FF04–FF07. Endereços externos retornam 0xFF/ignoram escritas.
        std::uint8_t read(std::uint16_t address) const;

        // Contador comum aos divisores de TIMA e do clock serial, inclusive escritas em DIV.
        std::uint16_t systemCounter() const { return divider_; }

        // DIV/TAC podem gerar bordas; TIMA durante atraso cancela o reload.
        // Durante o M-cycle de reload, TIMA ignora escritas e TMA atualiza os dois.
        void write(std::uint16_t address, std::uint8_t value);

    private:
        friend class R2BOY::Core::StateArchive;
        void state(StateArchive &archive)
        {
            const bool expectedHardware = cgbHardware_;
            archive(divider_, tima_, tma_, tac_, reloadDelay_, reloadWindow_, cgbHardware_);
            if (archive.reading() && (cgbHardware_ != expectedHardware || tac_ > 7 ||
                                      reloadDelay_ > 4 || reloadWindow_ > 4 || (reloadDelay_ && reloadWindow_)))
                throw std::runtime_error("Invalid timer save state.");
        }
        void tickReload(Interrupts &interrupts);
        unsigned period() const
        {
            constexpr unsigned periods[] = {1024, 16, 64, 256};
            return periods[tac_ & 3];
        }
        // Nível do bit do divisor selecionado por TAC, condicionado à habilitação.
        bool signal() const;
        // Incrementa TIMA fora das janelas de recarga e agenda o atraso de overflow.
        void increment();
        std::uint16_t divider_ = 0;
        std::uint8_t tima_ = 0;
        std::uint8_t tma_ = 0;
        std::uint8_t tac_ = 0;
        unsigned reloadDelay_ = 0;
        unsigned reloadWindow_ = 0;
        bool cgbHardware_ = false;
    };
}