# R2BOY · Desempenho por quadro

Em **Adventure Island (USA).gb** (CRC32 `64F4FA44`), a APU consumiu cerca de 37% do tempo de emulação e a PPU, 23%. Ativar **Render with GPU** não trouxe ganho consistente nesta cena.

## Comparação

Windows x64, Intel Core Ultra 7 270K Plus, Radeon RX 6600M, MinGW GCC 15.2 Release. O modo padrão compõe os pixels na CPU e usa Direct3D 11 para apresentação. O modo GPU usa SDL GPU com Direct3D 12 para compor as camadas. Ambos usam janela 4×, Integer Scale, Pixel Art e paleta Pocket, com VSync e limitador desligados.

| Série e modo | Média (ms/quadro) | FPS | p50 (ms) | p95 (ms) | p99 (ms) | Quadros > 10 ms |
|---|---:|---:|---:|---:|---:|---:|
| 1 · padrão | 1,862 | 537,06 | 1,789 | 1,942 | 3,669 | 13 |
| 1 · GPU | 1,861 | 537,34 | 1,786 | 2,014 | 3,809 | 10 |
| 2 · padrão | 1,970 | 507,55 | 1,776 | 1,911 | 2,580 | 23 |
| 2 · GPU | 2,015 | 496,34 | 1,782 | 1,923 | 3,366 | 30 |

Cada série teve sete pares de rodadas, sempre padrão seguido de GPU, com 600 quadros por rodada. A tabela mostra a mediana das sete médias e a mediana de cada percentil. FPS = 1.000 / média em ms. A última coluna soma as ocorrências nos 4.200 quadros de cada linha. Pausas raras elevaram a média acima do p95 na segunda série. A causa dessas pausas permanece em aberto.

Na série 1 houve empate prático. Na série 2 a GPU levou 2,26% mais tempo por quadro em média, com apenas 0,006 ms de diferença no p50. A variação entre séries supera a diferença entre modos. Estes FPS medem a capacidade de processamento sem limite de velocidade.

## Etapas da série 2

| Intervalo em ms por quadro | Padrão | GPU |
|---|---:|---:|
| Eventos e interface até solicitar o vídeo | 0,0197 | 0,0209 |
| Preparação do vídeo e finalização da interface | 0,0822 | 0,0778 |
| Apresentação, incluindo despacho da emulação | 0,3202 | 0,3144 |
| Emulação do quadro seguinte | 1,5446 | 1,5523 |
| Retirada de áudio e saída serial | 0,0008 | 0,0007 |

A apresentação e a emulação ocorrem em paralelo. **Não some as linhas.** O total inclui espera e sincronização entre threads. O intervalo de apresentação mede tempo na thread principal e não isola a execução do shader na placa.

## Componentes da emulação na série 2

| Componente | Padrão | ms estimados | GPU | ms estimados |
|---|---:|---:|---:|---:|
| APU · áudio | 36,99% | 0,5713 | 37,45% | 0,5813 |
| PPU · vídeo | 23,28% | 0,3596 | 23,46% | 0,3642 |
| Board · coordenação dos ciclos | 11,37% | 0,1757 | 11,23% | 0,1743 |
| CPU emulada | 7,93% | 0,1224 | 7,49% | 0,1162 |
| Funções matemáticas | 4,23% | 0,0654 | 4,09% | 0,0635 |
| Memória | 3,51% | 0,0542 | 3,80% | 0,0591 |
| Outros | 2,81% | 0,0434 | 3,23% | 0,0501 |
| Cartucho | 2,27% | 0,0351 | 2,14% | 0,0332 |
| VRAM DMA | 2,08% | 0,0322 | 2,12% | 0,0329 |
| Timer | 1,69% | 0,0261 | 1,93% | 0,0300 |
| DMA | 1,53% | 0,0236 | 1,23% | 0,0192 |
| Barramento | 1,28% | 0,0198 | 0,86% | 0,0134 |
| Serial | 1,03% | 0,0159 | 0,97% | 0,0150 |

Os percentuais vêm de uma execução separada sem apresentação, com dez repetições por modo. Foram coletadas 4.845 e 4.863 amostras da thread de emulação na CPU, respectivamente. Multiplicamos cada fração pelo tempo de emulação medido com janela. Código embutido pelo compilador fica atribuído à função que o contém. As funções matemáticas são contabilizadas separadamente, sem inferir quem as chamou.

A PPU continua simulando os ciclos e buscando os pixels nos dois modos. Com GPU, ela captura as camadas para composição posterior. A primeira investigação recomendada é [APU::tick](src/Core/APU/APU.cpp#L396), com 36,22% e 36,93% das amostras. Vale testar o pré-cálculo do coeficiente de `std::pow` usado a cada amostra de áudio, recalculando quando a taxa mudar. Comparar também as amostras de áudio antes e depois.

## Cena e validação

O teste usa CGB em modo DMG, áudio emulado a 48 kHz sem reprodução, sem perfis, rewind ou shaders adicionais. Aciona Start por seis quadros a partir dos quadros 120, 420 e 540. Após 600 quadros de aquecimento, restaura o mesmo estado em memória para cada rodada. Mantém direita e pulsa A por 19 de cada 64 quadros. Cada quadro corresponde a 70.224 ciclos base. Antes da medição, aquece a janela por 30 apresentações sem avançar o jogo.

Na verificação separada, os 600 quadros nativos de 160 × 144 coincidiram pixel a pixel entre os modos, com 577 mudanças de imagem e 547 de rolagem horizontal. A leitura da textura ficou fora da cronometragem. Os 14 estados finais da série 2 coincidiram byte a byte (CRC32 `5238524A`).

## Reprodução

Usar PowerShell na raiz do R2BOY com MinGW x64, Ninja, CMake, Python 3 e GNU `nm` e `objdump` no PATH. Ajustar o caminho da ROM. O alvo é opcional e separado do executável normal.

```powershell
$rom = 'C:\Roms\GB\Adventure Island (USA).gb'
cmake -S . -B build-perf -G Ninja -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++ '-DCMAKE_CXX_FLAGS_RELEASE=-O3 -DNDEBUG -g' -DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON
cmake --build build-perf --target frame_benchmark
Push-Location build-perf
.\frame_benchmark.exe $rom verify 1
.\frame_benchmark.exe $rom bench 7
.\frame_benchmark.exe $rom sample 10
python ../tools/frame_report.py
Pop-Location
```

Nesta máquina acrescentamos `10 12` ao final de cada comando do executável para fixar a thread principal e a de emulação em dois núcleos de desempenho distintos. Sem esses argumentos, o Windows escolhe os núcleos. Preserve `frames.csv`, `cpu.pc`, `gpu.pc` e o mesmo `frame_benchmark.exe` juntos antes de repetir ou recompilar. As amostras dependem dos endereços do binário usado.
