#pragma once

#include <memory>
#include <filesystem>
#include <cstdint>
#include <functional>
#include <string>
#include "FileManager.h"
#include "System/KeyboardMapping.h"
#include "Common/VideoRaster.h"
#include "Common/TileSnapshot.h"

union SDL_Event;

namespace R2BOY::Window
{
    inline constexpr char MainWindowId[] = "##R2BOYMain";

    /**
     * Gerencia a janela SDL, os eventos e a interface Dear ImGui.
     * Apresenta o framebuffer e o seletor de ROMs, delegando o carregamento ao callback
     * configurado pela Engine. Os recursos nativos ficam ocultos em Impl e são
     * liberados automaticamente na destruição. A instância não pode ser copiada.
     */
    class Window
    {
    public:
        // Constrói a fachada sem criar recursos SDL; open() inicia a sessão.
        Window();

        // Libera ImGui, textura, renderer e janela antes de encerrar SDL.
        ~Window();

        // A sessão SDL/ImGui e seus recursos têm posse exclusiva.
        Window(const Window &) = delete;

        // Impede compartilhar ou substituir os recursos nativos por cópia.
        Window &operator=(const Window &) = delete;

        // Inicializa SDL/ImGui; retorna false em falha e true se já estiver aberta.
        // Os demais métodos públicos exigem que open() tenha retornado true.
        bool open();

        // Chamar após conectar os callbacks para aplicar a restauração automática.
        void initializeProfiles(std::filesystem::path directory = {});
        // Após o perfil da ROM, carrega o estado e informa o slot (zero se não houver).
        void setAutoLoadLastStateCallback(std::function<int()> callback);

        // Encaminha eventos ao ImGui e pode definir running como false ao solicitar saída.
        using InputHandler = std::function<void(const SDL_Event &, bool)>;

        // Drena a fila SDL; o callback recebe cada evento e a permissão atual de entrada.
        void pollEvents(bool &running, const InputHandler &inputHandler = {});

        // Exige foco da janela e ausência de captura de teclado pelo ImGui.
        bool acceptsGameInput() const;

        // Menu, submenu ou seletor modal aberto solicita pausa temporária da emulação.
        bool isMenuOpen() const;

        // Indica se a janela está minimizada, permitindo suspender a renderização.
        bool isMinimized() const;

        bool takeDisplayTransition();

        // Callback síncrono: recebe o caminho e, para ZIP, o membro selecionado.
        // Exceções std::exception são capturadas pelo seletor e exibidas ao usuário.
        using RomOpenHandler = FileManager::RomOpenHandler;

        // Substitui o callback; configure antes de oferecer a abertura de ROMs.
        void setRomOpenHandler(RomOpenHandler handler);

        // Fornece instantâneos somente enquanto o Tile Viewer estiver aberto.
        using TileSnapshotProvider = std::function<Common::TileSnapshot()>;

        // Atualiza o provedor do Tile Snapshot
        void setTileSnapshotProvider(TileSnapshotProvider provider);

        // Atualiza a janela de diagnóstico mesmo com a janela principal minimizada.
        void renderTileViewer();

        // Publica nome e identidade do cartucho validado. Sem ROM, limpa o perfil ativo.
        void setRomFileName(std::string name, const std::string &identity = {});

        // Ação solicitada pelo menu File; deve ser consumida pela Engine.
        enum class RomAction
        {
            None,
            Unload,
            Reset,
            SaveState,
            LoadState
        };

        // Consome a ação do menu File para a Engine aplicá-la após renderFrame().
        RomAction takeRomAction();

        // Slot selecionado no submenu File (1 a 3).
        int stateSlot() const;

        // Notifica a Engine quando o usuário altera o layout no menu Input.
        using InvertBAYBCallback = std::function<void(bool)>;

        // Substitui o callback do menu; não aplica o layout imediatamente.
        void setInvertBAYBCallback(InvertBAYBCallback callback);

        // Entrega à Engine o mapeamento carregado e as alterações confirmadas.
        using KeyboardMappingCallback = std::function<void(const System::KeyboardMapping &)>;
        void setKeyboardMappingCallback(KeyboardMappingCallback callback);

        // Callback para notificar mudanças no estado do VSync.
        using VSyncCallback = std::function<void(bool)>;

        // Notifica a Engine somente após aplicar a mudança no renderer SDL.
        void setVSyncCallback(VSyncCallback callback);

        // Alterna o VSync; em falha SDL, preserva o estado anterior.
        void toggleVSync();

        // Retorna se o VSync está habilitado.
        bool isVSyncEnabled() const;

        // Preferências de saída da sessão, independentes dos registradores da APU.
        using SoundCallback = std::function<void(bool master, std::uint8_t channels)>;

        // Substitui o callback do menu; não aplica as preferências de som imediatamente.
        void setSoundCallback(SoundCallback callback);

        // Retorna se o som mestre está habilitado.
        bool isMasterSoundEnabled() const;

        // Retorna os canais de som habilitados.
        std::uint8_t soundChannels() const;

        // Volume da saída de áudio da sessão (0 a 100), independente de Master Sound.
        using VolumeCallback = std::function<void(int)>;

        // Seta o Volume Callback
        void setVolumeCallback(VolumeCallback callback);

        // Retorna o volume do som
        int soundVolume() const;

        using ChannelVolumeCallback = std::function<void(unsigned channel, int percent)>;
        void setChannelVolumeCallback(ChannelVolumeCallback callback);
        int soundChannelVolume(unsigned channel) const;

        // Suspende a sincronização durante fast-forward, preservando a opção Display.
        // Retorna false em falha SDL, mantendo o estado anterior.
        bool setVSyncSuppressed(bool suppressed);

        // Retorna se o VSync está temporariamente suprimido durante fast-forward.
        using FastForwardCallback = std::function<void(bool)>;

        // Substitui o callback do menu; não aplica o fast-forward imediatamente.
        void setFastForwardCallback(FastForwardCallback callback);

        // Retorna se o fast-forward está habilitado.
        bool isFastForwardEnabled() const;

        // Callback para notificar mudanças no estado do overclock da CPU.
        using CPUOverclockCallback = std::function<void(bool)>;

        // Substitui o callback do menu; não aplica o overclock imediatamente.
        void setCPUOverclockCallback(CPUOverclockCallback callback);

        // Retorna se o overclock da CPU está habilitado.
        bool isCPUOverclockEnabled() const;

        // Callback para o CPU Overclock Percent
        using CPUOverclockPercentCallback = std::function<void(int)>;

        // Atualiza o callback do CPU Overclock Percent
        void setCPUOverclockPercentCallback(CPUOverclockPercentCallback callback);

        // Retorna o percentual de overclock utilizado pela cpu
        int cpuOverclockPercent() const;

        // Callback para notificar mudanças no estado do hack de sprites ilimitadas.
        using UnlimitedSpritesCallback = std::function<void(bool)>;

        // Substitui o callback do menu; não aplica o hack imediatamente.
        void setUnlimitedSpritesCallback(UnlimitedSpritesCallback callback);

        // Retorna se o hack de sprites ilimitadas está habilitado.
        bool isUnlimitedSpritesEnabled() const;

        // Controla fundo, sprites e window de forma independente, habilitados por padrão.
        using RenderLayersCallback = std::function<void(bool tiles, bool sprites, bool window)>;
        void setRenderLayersCallback(RenderLayersCallback callback);
        bool isRenderTilesEnabled() const;
        bool isRenderSpritesEnabled() const;
        bool isRenderWindowEnabled() const;

        // Permite imprimir os bytes da porta serial no console; desativado por padrão.
        bool isSerialOutputEnabled() const;

        // Preferências do rewind da sessão; desligado por padrão, nível Normal.
        bool isRewindEnabled() const;
        unsigned rewindFrameInterval() const;

        // Desenha e apresenta um frame; pode solicitar saída via running e retorna false em falha SDL.
        // gameLoaded controla a exibição do jogo e a medição de FPS, sem consultar o Core.
        // O framebuffer é usado por referência apenas durante esta chamada.
        // dmgMode aplica Palette Preset apenas a jogos monocromáticos, inclusive no CGB.
        // Após copiar o vídeo e os tiles, permite avançar o Core em paralelo com a apresentação.
        bool renderFrame(bool &running, bool gameLoaded, const Common::Framebuffer &framebuffer, bool dmgMode = true,
                         const std::function<void()> &startEmulation = {});

        using FrameProvider = std::function<Common::VideoFrame(bool layers)>;
        bool renderFrame(bool &running, bool gameLoaded, const FrameProvider &source, bool dmgMode,
                         const std::function<void()> &startEmulation);

    private:
        // Mantém tipos SDL/ImGui e sua ordem de destruição fora da interface pública.
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };
}