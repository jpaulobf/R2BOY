#include "Cartridge.h"
#include "Common/RomFile.h"

#include <stdexcept>
#include <string_view>
#include <utility>
#include <algorithm>

namespace R2BOY::Core::Cartridge
{
    namespace
    {
        // Donkey Kong 5 [C][b1] (CRC32 E097CE67). Seletores observados nas
        // chamadas via $2137, antes de espelhar os 16 bancos físicos do dump.
        constexpr std::uint8_t donkeyKong5Bank(std::uint8_t value)
        {
            switch (value & 0x1F)
            {
            case 0x02:
                return 1; // áudio
            case 0x04:
                return 2;
            case 0x06:
                return 3;
            case 0x14:
                return 4; // cenários
            case 0x12:
                return 5;
            case 0x05:
                return 6; // título e mapa
            case 0x0C:
                return 10;
            case 0x0E:
                return 11; // introdução
            default:
                return value;
            }
        }

        bool isWisdomTree(const std::vector<std::uint8_t> &rom)
        {
            // O cabeçalho vazio indica ROM simples de 32 KiB mesmo nos cartuchos maiores.
            if (rom.size() <= 32768 || rom.size() % 32768 || rom[0x14d] != 0xe7 ||
                !std::all_of(rom.begin() + 0x134, rom.begin() + 0x14d, [](auto byte)
                             { return byte == 0; }))
                return false;

            // Spiritual Warfare separa as palavras com NUL em vez de espaço.
            constexpr std::string_view signatures[] = {"WISDOM TREE", {"WISDOM\0TREE", 11}};
            for (auto signature : signatures)
                if (std::search(rom.begin() + 0x150, rom.end(), signature.begin(), signature.end()) != rom.end())
                    return true;
            return false;
        }
    }

    void Cartridge::load(std::vector<std::uint8_t> rom, std::string source)
    {
        Header header = Header::parse(rom);

        if (rom.size() < 32768)
            throw std::runtime_error("ROM is smaller than the minimum 32 KiB cartridge.");

        if (header.romSize != 0 && rom.size() < header.romSize)
            throw std::runtime_error("ROM is truncated: smaller than the size declared in its header.");

        const bool wisdomTree = isWisdomTree(rom);
        auto identity = Common::RomFile::identity(rom);
        // Pokémon Red (Hong Kong, CRC32 CEE9C818) declara MBC1, mas seleciona os bancos
        // $20/$21 diretamente em $2000 e troca a RAM separadamente. Preserve o header original.
        const bool hongKongRed = identity == "E6B6444657E52CB2D162D5E7E0F1683F592905A28876EC90E9E8C73E204354D4";
        // Fix & Foxi [t1] (603A8BB8): o trainer usa os 2 KiB declarados em
        // $0149 para a tabela de pontos, embora $0147 indique MBC5 sem RAM.
        const bool fixFoxiTrainer = identity == "E96B9A232A6E43F66FD9F2D4C5CF4EA6BF5AF73404AAD66A8D01DA28A6DBB6E9";
        // Estes trainers instalam código em $A100 sem habilitar RAM. Os
        // originais declaram MBC5 sem RAM e mantêm o comportamento padrão.
        const bool trainerRam =
            identity == "F3148C6C14506347C5ED1CF3B7FBDE3B69BC2A21F75F1EB1D5B48C0ADB6BF413" || // Joust & Defender
            identity == "8E84F899BB5265B1DDFB1CCFB5B020A251FFCAB9E455AF670536664A4F2DD2BC" || // Flintstones: Burgertime in Bedrock
            identity == "570DF13F5D5E7572C0476872104623DC3660C6CBEE025FA3DB4FF8778A0E579B";   // Gex: Enter the Gecko
        auto type = header.cartridgeType;
        if (hongKongRed)
            type = 0x13;
        else if (fixFoxiTrainer || trainerRam)
            type = 0x1A;
        auto controller = wisdomTree ? MBC::MBC::wisdomTree() : MBC::MBC(type, header.romSize, header.ramSize);
        using Kind = MBC::MBC::Kind;
        if (header.romSizeCode > 8)
            throw std::runtime_error("Unsupported ROM size code for bank mapping.");

        // Compilações MBC1M usam outra ligação dos bancos. Reconhece o logo de
        // um segundo jogo no banco 0x10 para evitar tratá-las como MBC1 padrão.
        constexpr std::size_t secondLogo = 16 * 16384 + 0x104;

        if (controller.kind() == Kind::MBC1 && header.logoValid && rom.size() >= secondLogo + 48 &&
            std::equal(rom.begin() + 0x104, rom.begin() + 0x134, rom.begin() + secondLogo))
            throw std::runtime_error("MBC1M multicart wiring is not supported yet.");

        if (controller.hasRam() && header.ramSizeCode > 5 && controller.kind() != Kind::MBC2)
            throw std::runtime_error("Unsupported RAM size code.");

        const auto ramSize = trainerRam ? 8192u : (controller.hasRam() ? header.ramSize : 0);
        std::size_t maxRom = 2 * 1024 * 1024, maxRam = 32768;
        if (controller.kind() == Kind::ROMOnly)
        {
            maxRom = 32768;
            maxRam = 8192;
        }

        if (controller.kind() == Kind::MBC2)
        {
            maxRom = 256 * 1024;
            maxRam = 512;
        }

        if (controller.kind() == Kind::MBC30)
        {
            maxRom = 4 * 1024 * 1024;
            maxRam = 64 * 1024;
        }

        if (controller.kind() == Kind::HuC1)
        {
            maxRom = 1024 * 1024;
            maxRam = 64 * 1024;
        }

        if (controller.kind() == Kind::MBC5)
        {
            maxRom = 8 * 1024 * 1024;
            maxRam = header.cartridgeType >= 0x1C ? 65536 : 131072;
        }

        if ((wisdomTree ? rom.size() : header.romSize) > maxRom || ramSize > maxRam ||
            (controller.kind() == Kind::MBC1 && header.romSize > 512 * 1024 && ramSize > 8192))
            throw std::runtime_error("ROM/RAM sizes exceed this controller's supported wiring.");
        std::vector<std::uint8_t> ram(ramSize, controller.kind() == Kind::MBC2 ? 0x0F : 0xFF);

        // Só substitui o estado após validar a imagem, preservando a ROM anterior em caso de erro.
        header_ = std::move(header);
        rom_ = std::move(rom);
        donkeyKong5_ = identity == "6CF9877D1900434D3CD8B76C2D8EFE84191110F3BEE468A83955C77223E11C06";
        fixFoxiTrainer_ = fixFoxiTrainer;
        hero_ = identity == "BFF3978E65F55DD402BB5AD88A7AE14B6A47D8CA8B49C84D1D63F9BB23F425E5";
        identity_ = std::move(identity);
        source_ = std::move(source);
        mbc_ = controller;
        trainerRamAlwaysOn_ = trainerRam;
        resetBanks();
        ram_ = std::move(ram);
        clock_ = MBC3Clock{};
        huC3_ = HuC3Clock{};
        ramDirty_ = mbc_.hasRTC();
    }

    std::uint8_t Cartridge::read(std::uint16_t address) const
    {
        if (!loaded())
            return 0xFF;

        if (address < 0x8000)
        {
            // A Wisdom Tree usa a capacidade física. Os demais seguem o tamanho declarado.
            const auto banks = (mbc_.kind() == MBC::MBC::Kind::WisdomTree ? rom_.size() : header_.romSize) / 16384;
            return rom_[(mbc_.romBank(address) % banks) * 16384 + (address & 0x3FFF)];
        }

        if (address < 0xA000 || address >= 0xC000)
            return 0xFF;
        // Legend of Heroes (Waixing): respostas inferidas dos saltos de
        // inicialização. A porta fica disponível mesmo com a SRAM desligada.
        // O comando $81 fornece o módulo do timer (TMA), conferido no banco 9.
        if (hero_ && address == 0xA000 && heroPort_ == 0xBE)
            return heroPort_;
        if (hero_ && address == 0xA800 && heroPort_ != 0 && heroPort_ != 0xBE)
            return heroPort_;
        if (auto reg = mbc_.rtcRegister())
            return clock_.read(*reg);
        if (mbc_.kind() == MBC::MBC::Kind::HuC3 && !mbc_.ramBank())
            return huC3_.read(mbc_.huC3Mode());
        if (mbc_.infraredSelected())
            return 0xC0; // Receptor sem sinal. Não há conexão com outro aparelho.
        if (ram_.empty())
            return 0xFF;

        const auto bank = mbc_.ramBank();
        if (!bank)
            return 0xFF;

        // A janela A000–BFFF também espelha RAMs menores que 8 KiB, como a do MBC2.
        const auto value = ram_[(*bank * 8192 + (address - 0xA000)) % ram_.size()];

        return mbc_.kind() == MBC::MBC::Kind::MBC2 ? value | 0xF0 : value;
    }

    void Cartridge::write(std::uint16_t address, std::uint8_t value)
    {
        if (!loaded())
            return;

        if (address < 0x8000)
        {
            // Implementação parcial, limitada aos comandos usados no boot.
            // $7080 encerra a leitura e o comando $79 seleciona o banco
            // que contém a continuação em $60D0.
            if (hero_ && address == 0x7080)
            {
                heroPort_ = value == 0x81 ? 0xBE : 0;
                if (value == 0x79)
                    mbc_.write(0x2000, 6);
                return;
            }
            if (hero_ && address == 0x7480)
            {
                heroPort_ = value == 0xB9 ? 0xC1 : value == 0x83 ? 0xF8
                                                                 : 0;
                return;
            }
            if (hero_ && address == 0x7880)
            {
                heroPort_ = value == 0xBA ? 0x82 : value == 0xA9 ? 0x8F
                                                                 : 0;
                return;
            }
            if (donkeyKong5_ && address >= 0x2000 && address < 0x4000)
                value = donkeyKong5Bank(value);
            // Em $0DCD o trainer seleciona zero antes de saltar para $7500.
            // A rotina está no banco 1. Mantenha o banco 0 real nos demais MBC5.
            if (fixFoxiTrainer_ && address == 0x2000 && value == 0)
                value = 1;
            if (mbc_.hasRTC() && mbc_.kind() != MBC::MBC::Kind::HuC3 && address >= 0x6000)
                clock_.latch(value);
            // O trainer de Gex usa RAM permanente: o jogo escreve zero em
            // $0000 antes de chamar a rotina de VBlank instalada em $A100.
            if (trainerRamAlwaysOn_ && address < 0x2000)
                return;
            mbc_.write(address, value);
            return;
        }

        if (address < 0xA000 || address >= 0xC000)
            return;
        if (auto reg = mbc_.rtcRegister())
        {
            clock_.write(*reg, value);
            ramDirty_ = true;
            return;
        }
        if (mbc_.kind() == MBC::MBC::Kind::HuC3 && mbc_.huC3Mode() != 0xA)
        {
            if (huC3_.write(mbc_.huC3Mode(), value))
                ramDirty_ = true;
            return;
        }
        if (ram_.empty())
            return;

        const auto bank = mbc_.ramBank();
        if (!bank)
            return;

        auto &cell = ram_[(*bank * 8192 + (address - 0xA000)) % ram_.size()];
        if (mbc_.kind() == MBC::MBC::Kind::MBC2)
            value &= 0x0F;

        if (cell != value)
        {
            cell = value;
            ramDirty_ = true;
        }
    }

    std::vector<std::uint8_t> Cartridge::batteryData() const
    {
        auto data = ram_;
        if (mbc_.kind() == MBC::MBC::Kind::HuC3)
            huC3_.appendBattery(data);
        else if (mbc_.hasRTC())
            clock_.appendBattery(data);
        return data;
    }

    bool Cartridge::acceptsBatterySize(std::size_t size) const
    {
        if (size == ram_.size())
            return size != 0;
        if (mbc_.kind() == MBC::MBC::Kind::HuC3)
            return size == ram_.size() + HuC3Clock::footerSize;
        return mbc_.hasRTC() && (size == ram_.size() + 44 || size == ram_.size() + 48);
    }

    void Cartridge::restoreBatteryRam(std::vector<std::uint8_t> data)
    {
        if (!hasBattery() || !acceptsBatterySize(data.size()))
            throw std::runtime_error("Save RAM size does not match the battery-backed cartridge.");

        if (mbc_.kind() == MBC::MBC::Kind::MBC2)
            for (auto &value : data)
                value &= 0x0F;

        const bool rawRam = data.size() == ram_.size();
        if (!rawRam)
        {
            if (mbc_.kind() == MBC::MBC::Kind::HuC3)
                huC3_.restoreBattery(data.data() + ram_.size());
            else
                clock_.restoreBattery(data.data() + ram_.size(), data.size() - ram_.size());
            data.resize(ram_.size());
        }
        ram_ = std::move(data);
        ramDirty_ = rawRam && mbc_.hasRTC();
    }
}