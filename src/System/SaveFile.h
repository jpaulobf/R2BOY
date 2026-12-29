#pragma once

#include "Core/Cartridge/Cartridge.h"
#include <filesystem>

namespace R2BOY::System
{
    /**
     * Persiste RAM e RTC de cartuchos com bateria. O MBC3 com relógio acrescenta
     * 48 bytes ao save e também aceita rodapé de 44 bytes ou RAM pura.
     * HuC3 guarda 128 bytes de registradores compactados e 8 bytes de tempo Unix.
     * Cada ROM usa <SHA-256>.sav na pasta configurada; ROM simples e ZIP compartilham
     * o save dos mesmos bytes. MBC2 usa 512 bytes, um por célula de quatro bits.
     * Erros de I/O ou tamanho incompatível lançam exceção, preservando a RAM atual.
     */
    class SaveFile
    {
    public:
        // Define o diretório dos saves; a pasta só é criada quando há algo para gravar.
        explicit SaveFile(std::filesystem::path directory);

        // Deriva o nome pelo SHA-256 da ROM; lança exceção se o cartucho estiver vazio.
        std::filesystem::path pathFor(const Core::Cartridge::Cartridge &cartridge) const;

        // Retorna false se não houver bateria, dados persistentes ou arquivo de save.
        bool load(Core::Cartridge::Cartridge &cartridge) const;

        // Só grava dados modificados com bateria. Usa arquivo temporário e substituição
        // no mesmo diretório; só limpa ramDirty após confirmar a gravação.
        bool save(Core::Cartridge::Cartridge &cartridge) const;

    private:
        std::filesystem::path directory;
    };
}