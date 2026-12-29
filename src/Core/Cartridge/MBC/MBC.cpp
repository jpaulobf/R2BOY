#include "MBC.h"

#include <stdexcept>

namespace R2BOY::Core::Cartridge::MBC
{
    MBC::MBC(std::uint8_t type, std::size_t romSize, std::size_t ramSize)
    {
        switch (type)
        {
        case 0x00:
        case 0x08:
        case 0x09:
            kind_ = Kind::ROMOnly;
            hasRam_ = type != 0;
            battery_ = type == 0x09;
            break;
        case 0x01:
        case 0x02:
        case 0x03:
            kind_ = Kind::MBC1;
            hasRam_ = type != 0x01;
            battery_ = type == 0x03;
            break;
        case 0x05:
        case 0x06:
            kind_ = Kind::MBC2;
            hasRam_ = true;
            battery_ = type == 0x06;
            break;
        case 0xFE:
            kind_ = Kind::HuC3;
            hasRam_ = battery_ = true;
            break;
        case 0xFF:
            kind_ = Kind::HuC1;
            hasRam_ = battery_ = true;
            break;
        case 0x0F:
        case 0x10:
        case 0x11:
        case 0x12:
        case 0x13:
            rtc_ = type == 0x0F || type == 0x10;
            hasRam_ = type == 0x10 || type == 0x12 || type == 0x13;
            battery_ = rtc_ || type == 0x13;
            // O MBC30 compartilha os códigos de tipo do MBC3. As capacidades
            // declaradas indicam se há linhas adicionais para ROM ou RAM.
            kind_ = romSize > 2 * 1024 * 1024 || (hasRam_ && ramSize > 32768)
                        ? Kind::MBC30
                        : Kind::MBC3;
            break;
        case 0x19:
        case 0x1A:
        case 0x1B:
        case 0x1C:
        case 0x1D:
        case 0x1E:
            kind_ = Kind::MBC5;
            hasRam_ = type != 0x19 && type != 0x1C;
            battery_ = type == 0x1B || type == 0x1E;
            rumble_ = type >= 0x1C;
            break;
        default:
            throw std::runtime_error("Unsupported cartridge controller.");
        }
        reset();
    }

    MBC MBC::wisdomTree()
    {
        MBC controller;
        controller.kind_ = Kind::WisdomTree;
        controller.reset();
        return controller;
    }

    void MBC::reset()
    {
        ramEnabled_ = kind_ == Kind::ROMOnly || kind_ == Kind::HuC1;
        romBank_ = kind_ == Kind::WisdomTree ? 0 : 1;
        secondaryBank_ = 0;
        huC3Mode_ = 0;
        advancedMode_ = false;
        rumbleActive_ = false;
    }

    void MBC::write(std::uint16_t address, std::uint8_t value)
    {
        if (address >= 0x8000 || kind_ == Kind::ROMOnly)
            return;
        // Wisdom Tree: o endereço escrito seleciona a janela inteira de 32 KiB.
        if (kind_ == Kind::WisdomTree)
        {
            if (address < 0x4000)
                romBank_ = address;
            return;
        }
        // O HuC1 seleciona ROM e RAM independentemente, inclusive o banco zero.
        if (kind_ == Kind::HuC1)
        {
            if (address < 0x2000)
                ramEnabled_ = (value & 0x0F) != 0x0E;
            else if (address < 0x4000)
                romBank_ = value & 0x3F;
            else if (address < 0x6000)
                secondaryBank_ = value & 7;
            return;
        }
        if (kind_ == Kind::HuC3)
        {
            if (address < 0x2000)
                huC3Mode_ = value & 15;
            else if (address < 0x4000)
                romBank_ = value & 0x7F;
            else if (address < 0x6000)
                secondaryBank_ = value & 3;
            return;
        }
        // No MBC2, A8 distingue habilitação de RAM da seleção de ROM em toda a faixa.
        if (kind_ == Kind::MBC2)
        {
            if (address >= 0x4000)
                return;

            if ((address & 0x0100) == 0)
                ramEnabled_ = (value & 0x0F) == 0x0A;
            else
                romBank_ = (value & 0x0F) == 0 ? 1 : value & 0x0F;
            return;
        }
        if (address < 0x2000)
            ramEnabled_ = (value & 0x0F) == 0x0A;
        else if (address < 0x4000)
        {
            if (kind_ == Kind::MBC5)
            {
                if (address < 0x3000)
                    romBank_ = (romBank_ & 0x100) | value;
                else
                    romBank_ = (romBank_ & 0xFF) | ((value & 1) << 8);
            }
            else
            {
                const auto mask = kind_ == Kind::MBC1 ? 0x1F : (kind_ == Kind::MBC30 ? 0xFF : 0x7F);
                romBank_ = value & mask;
                // Corrige 0 -> 1 antes de ignorar linhas de endereço ausentes.
                if (romBank_ == 0)
                    romBank_ = 1;
            }
        }
        else if (address < 0x6000)
        {
            if (kind_ == Kind::MBC1)
                secondaryBank_ = value & 3;
            else if (kind_ == Kind::MBC3 || kind_ == Kind::MBC30)
                secondaryBank_ = value;
            else
            {
                secondaryBank_ = value & (rumble_ ? 7 : 15);
                rumbleActive_ = rumble_ && (value & 8) != 0;
            }
        }
        else if (kind_ == Kind::MBC1)
            advancedMode_ = (value & 1) != 0;
    }

    std::size_t MBC::romBank(std::uint16_t address) const
    {
        if (kind_ == Kind::WisdomTree)
            return 2u * romBank_ + (address >> 14);
        if (kind_ == Kind::ROMOnly)
            return address < 0x4000 ? 0 : 1;

        if (kind_ == Kind::MBC1)
        {
            const auto upper = static_cast<std::size_t>(secondaryBank_) << 5;
            return address < 0x4000 ? (advancedMode_ ? upper : 0) : upper | romBank_;
        }

        return address < 0x4000 ? 0 : romBank_;
    }

    std::optional<std::size_t> MBC::ramBank() const
    {
        if (kind_ == Kind::HuC3)
        {
            if (huC3Mode_ == 0 || huC3Mode_ == 0xA)
                return secondaryBank_;
            return std::nullopt;
        }
        if (!hasRam_ || !ramEnabled_)
            return std::nullopt;

        // Seleções de RTC não expõem RAM.
        if ((kind_ == Kind::MBC3 && secondaryBank_ > 3) || (kind_ == Kind::MBC30 && secondaryBank_ > 7))
            return std::nullopt;

        if (kind_ == Kind::ROMOnly || kind_ == Kind::MBC2)
            return 0;

        if (kind_ == Kind::MBC1 && !advancedMode_)
            return 0;

        return secondaryBank_;
    }
}