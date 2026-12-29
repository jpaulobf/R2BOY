#pragma once

#include "Core/StateArchive.h"
#include <algorithm>
#include <chrono>

namespace R2BOY::Core::Cartridge
{
    // Protocolo do microcontrolador HuC-3 descrito em Pan Docs.
    class HuC3Clock
    {
        static constexpr unsigned period = 4096 * 1440;
        std::array<std::uint8_t, 256> cells_{};
        std::uint8_t cursor_ = 0, command_ = 0, result_ = 0;

        static std::uint64_t now()
        {
            using namespace std::chrono;
            return duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
        }
        // Início do minuto atual, inclusive ao salvar entre dois minutos.
        std::uint64_t epoch_ = now();

        unsigned word(unsigned index) const
        {
            return cells_[index] | (cells_[index + 1] << 4) | (cells_[index + 2] << 8);
        }
        void setWord(unsigned index, unsigned value)
        {
            for (unsigned i = 0; i < 3; ++i)
                cells_[index + i] = (value >> (4 * i)) & 15;
        }
        unsigned minutes(unsigned index) const
        {
            return (word(index) + word(index + 3) * 1440) % period;
        }
        void setMinutes(unsigned index, unsigned value)
        {
            setWord(index, value % 1440);
            setWord(index + 3, (value / 1440) % 4096);
        }
        void sync()
        {
            const auto time = now();
            if (time < epoch_)
                epoch_ = time;
            const auto elapsed = (time - epoch_) / 60;
            if (elapsed)
            {
                setMinutes(0x10, minutes(0x10) + elapsed % period);
                epoch_ += elapsed * 60;
            }
        }

    public:
        static constexpr std::size_t footerSize = 128 + 8;
        void resetPort() { cursor_ = command_ = result_ = 0; }

        std::uint8_t read(unsigned mode) const
        {
            switch (mode)
            {
            case 0xC:
                return 0x80 | (command_ & 0x70) | result_;
            case 0xD:
                return 0x81; // comandos síncronos
            case 0xE:
                return 0xC0; // sem sinal infravermelho
            default:
                return 0xFF;
            }
        }

        // Só a escrita no semáforo executa o comando pendente.
        bool write(unsigned mode, std::uint8_t value)
        {
            if (mode == 0xB)
                command_ = value & 0x7F;
            if (mode != 0xD || (value & 1))
                return false;
            sync();
            const auto arg = command_ & 15;
            switch (command_ >> 4)
            {
            case 1:
                result_ = cells_[cursor_++];
                break;
            case 3:
                cells_[cursor_++] = arg;
                return true;
            case 4:
                cursor_ = (cursor_ & 0xF0) | arg;
                break;
            case 5:
                cursor_ = (cursor_ & 15) | (arg << 4);
                break;
            case 6:
                if (arg == 0)
                    std::copy_n(cells_.begin() + 0x10, 7, cells_.begin());
                else if (arg == 1)
                {
                    const auto remaining = minutes(0x58) + period - minutes(0x10);
                    std::copy_n(cells_.begin(), 7, cells_.begin() + 0x10);
                    setMinutes(0x58, minutes(0x10) + remaining);
                    epoch_ = now();
                    return true;
                }
                else if (arg == 2)
                    result_ = 1;
                break;
            }
            return false;
        }

        void appendBattery(std::vector<std::uint8_t> &data) const
        {
            for (unsigned i = 0; i < 256; i += 2)
                data.push_back(cells_[i] | (cells_[i + 1] << 4));
            auto time = epoch_;
            StateArchive out(data);
            out(time);
        }
        void restoreBattery(const std::uint8_t *data)
        {
            for (unsigned i = 0; i < 256; ++i)
                cells_[i] = (data[i / 2] >> (4 * (i % 2))) & 15;
            epoch_ = 0;
            for (unsigned i = 0; i < 8; ++i)
                epoch_ |= std::uint64_t{data[128 + i]} << (8 * i);
            resetPort();
            sync();
        }
        void state(StateArchive &archive)
        {
            std::uint8_t seconds = 0;
            if (!archive.reading())
            {
                sync();
                seconds = (now() - epoch_) % 60;
            }
            archive(cells_, cursor_, command_, result_, seconds);
            if (archive.reading())
            {
                if (seconds >= 60 || result_ > 15 || command_ > 127 ||
                    std::any_of(cells_.begin(), cells_.end(), [](auto n)
                                { return n > 15; }))
                    throw std::runtime_error("Invalid HuC3 clock state.");
                epoch_ = now() - seconds;
            }
        }
    };
}