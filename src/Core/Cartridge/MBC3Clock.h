#pragma once

#include "Core/StateArchive.h"
#include <chrono>

namespace R2BOY::Core::Cartridge
{
    // O oscilador do cartucho continua funcionando mesmo com o console desligado.
    class MBC3Clock
    {
        using Registers = std::array<std::uint8_t, 5>;
        static constexpr Registers masks{63, 63, 31, 255, 0xC1};
        static std::uint64_t now()
        {
            using namespace std::chrono;
            return duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
        }

        Registers live_{}, latched_{};
        std::uint64_t timestamp_ = now();
        bool armed_ = false;

        void sync(std::uint64_t time = now())
        {
            const auto elapsed = time > timestamp_ ? time - timestamp_ : 0;
            timestamp_ = time;
            if (!elapsed || (live_[4] & 0x40))
                return;

            auto seconds = elapsed + live_[0];
            auto minutes = seconds / 60 + live_[1];
            auto hours = minutes / 60 + live_[2];
            auto days = hours / 24 + live_[3] + ((live_[4] & 1u) << 8);
            live_[0] = seconds % 60;
            live_[1] = minutes % 60;
            live_[2] = hours % 24;
            live_[3] = days & 255;
            // O carry permanece ativo até ser limpo pelo jogo.
            live_[4] = (live_[4] & 0x80) | (days >= 512 ? 0x80 : 0) | ((days >> 8) & 1);
        }

    public:
        void resetLatch() { armed_ = false; }
        void latch(std::uint8_t value)
        {
            if (armed_ && value == 1)
            {
                sync();
                latched_ = live_;
            }
            armed_ = value == 0;
        }

        std::uint8_t read(unsigned reg) const { return latched_[reg]; }
        void write(unsigned reg, std::uint8_t value)
        {
            sync();
            live_[reg] = value & masks[reg];
        }

        // Formato BGB: dez registradores de 32 bits e timestamp Unix little-endian.
        void appendBattery(std::vector<std::uint8_t> &data) const
        {
            auto copy = *this;
            copy.sync();
            StateArchive out(data);
            for (const auto &value : {copy.live_, copy.latched_})
                for (std::uint32_t reg : value)
                    out(reg);
            out(copy.timestamp_);
        }

        void restoreBattery(const std::uint8_t *data, std::size_t size)
        {
            if (size != 44 && size != 48)
                throw std::runtime_error("Invalid RTC save size.");
            for (unsigned i = 0; i < 5; ++i)
            {
                live_[i] = data[4 * i] & masks[i];
                latched_[i] = data[20 + 4 * i] & masks[i];
            }
            timestamp_ = 0;
            for (std::size_t i = 40; i < size; ++i)
                timestamp_ |= std::uint64_t{data[i]} << (8 * (i - 40));
            sync();
            resetLatch();
        }

        void state(StateArchive &archive)
        {
            // Rewind restaura o instante capturado, sem somar o tempo da sessão.
            if (!archive.reading())
                sync();
            archive(live_, latched_, armed_);
            if (archive.reading())
                timestamp_ = now();
        }
    };
}