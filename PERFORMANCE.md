# R2BOY · Desempenho por quadro

Na medição inicial de **Adventure Island (USA).gb** (CRC32 `64F4FA44`), a APU consumiu cerca de 37% do tempo de emulação e a PPU, 23%. Ativar **Render with GPU** não trouxe ganho consistente nesta cena.

## Segunda rodada da PPU

Comparamos a versão com a Board otimizada e a versão com a nova PPU. Para cada cena, executamos sete pares de rodadas de 600 quadros por modo, invertendo a ordem dos executáveis a cada par. A versão nova reduziu o tempo de emulação e o tempo total nos 28 pares. Os FPS abaixo incluem as pausas de apresentação.

| Cena e modo | Núcleo antes → depois (ms) | Redução | Quadro p50 antes → depois (ms) | FPS antes → depois |
|---|---:|---:|---:|---:|
| Abertura · padrão | 0,679 → 0,577 | 15,0% | 0,913 → 0,813 | 875,54 → 961,48 |
| Abertura · GPU | 0,707 → 0,583 | 17,6% | 0,934 → 0,807 | 847,17 → 940,34 |
| Jogo · padrão | 0,768 → 0,653 | 14,9% | 0,991 → 0,879 | 825,35 → 923,20 |
| Jogo · GPU | 0,796 → 0,656 | 17,7% | 0,995 → 0,843 | 803,27 → 907,56 |

**Variação da apresentação.** Na primeira série, com todas as rodadas da versão anterior seguidas pelas da nova, o núcleo ficou mais rápido nas quatro condições, mas o jogo caiu de 1.003 para 934 FPS no padrão e de 983 para 905 FPS com GPU. Os quadros acima de 10 ms passaram de 2 para 22 e de 3 para 28. Por isso repetimos a comparação intercalando as versões. Na repetição, esses quadros passaram de 27 para 25 e de 29 para 28. Nos 53 casos da nova versão durante o jogo, a etapa de apresentação ultrapassou 10 ms. A causa permanece em aberto.

**Implementação.** Quando a Board garante quatro ciclos sem DMA e sem acessos intermediários, a PPU agrupa o processamento dentro do mesmo modo. Com quatro pixels disponíveis e sem entrada de sprite ou janela, pode completar as duas fases de cada leitura do fundo juntas. O endereço usa a posição do primeiro dot. As transições de linha, os pulsos de STAT e a partida do LCD continuam avançando dot a dot. A seleção de sprites acessa a OAM diretamente e o fundo DMG sem sprite usa a paleta vigente na saída da fila.

**Verificação.** O teste `fourDotParity` compara a execução em grupos com a execução por dot em DMG, CGB compatível e CGB nativo, tanto com pixels prontos quanto com camadas. Confere a temporização e os pedidos de interrupção a cada grupo e compara o estado serializado ao final. Nas duas cenas de Adventure Island, os quadros, as camadas, o áudio a 48 kHz e 15 estados intermediários por modo coincidiram byte a byte com a versão anterior. A textura da Radeon coincidiu com a composição da CPU em todos os 1.200 quadros verificados.

**Perfil do jogo.** Em 20 repetições, foram coletadas 3.998 amostras no padrão e 3.933 com GPU. A PPU ficou com 26,44% e 27,00% do tempo do núcleo, a APU com 24,01% e 24,38%, a CPU emulada com 17,71% e 17,90% e a Board com 16,96% e 14,77%. O tempo estimado da PPU por quadro passou de 0,236 para 0,173 ms no padrão e de 0,268 para 0,177 ms com GPU. A atribuição depende das funções incorporadas pelo compilador. A ROM usa o modo DMG. O desempenho de jogos CGB ainda não foi medido.

## Resultado após otimizar a Board

Comparamos a versão com APU e PPU já otimizadas e a nova versão da Board. Cada executável passou primeiro pela abertura sem comandos e depois pela cena de jogo. Cada cena teve sete pares de rodadas, com 4.200 quadros por modo. A tabela usa a mediana das médias por rodada para o núcleo e a mediana dos percentis 50 para o tempo típico do quadro inteiro.

| Cena e modo | Núcleo antes → depois (ms) | Redução | Quadro p50 antes → depois (ms) | FPS antes → depois |
|---|---:|---:|---:|---:|
| Abertura · padrão | 0,945 → 0,678 | 28,2% | 1,178 → 0,907 | 722,25 → 862,41 |
| Abertura · GPU | 0,970 → 0,707 | 27,1% | 1,214 → 0,928 | 682,43 → 846,69 |
| Jogo · padrão | 1,040 → 0,768 | 26,2% | 1,267 → 0,988 | 687,66 → 839,37 |
| Jogo · GPU | 1,068 → 0,795 | 25,5% | 1,282 → 1,011 | 651,25 → 791,16 |

O p50 da abertura ficou abaixo de 1 ms. Os FPS consideram também as pausas. Na abertura, o tempo médio total foi de 1,160 ms no padrão e 1,181 ms com GPU. Houve 22 e 28 quadros acima de 10 ms, respectivamente. Na cena de jogo, o p95 caiu de 1,397 para 1,123 ms e de 1,412 para 1,141 ms. As pausas acima de 10 ms passaram de 23 para 22 no padrão e permaneceram em 28 com GPU.

### Sincronização e validação

- Na velocidade normal, a Board avança o divisor em blocos de quatro T-cycles quando não há eventos intermediários relevantes. Vídeo e áudio continuam avançando a cada dot. A execução detalhada preserva a ordem dos acessos de vídeo, DMA, bordas do sequenciador, recargas do timer, observadores e alterações de velocidade.
- O teste `machineCycleParity` compara a execução normal com a observação por T-cycle em DMG, CGB em compatibilidade e CGB nativo. Verifica registradores a cada M-cycle, áudio e estado final, incluindo o divisor desalinhado, a reinicialização de DIV e a volta do contador de 16 bits a zero.
- Nas duas cenas, os 600 quadros, as camadas da GPU, o áudio a 48 kHz e 15 estados intermediários por modo coincidiram byte a byte com a versão anterior. CRC32 final de `3B0D17CC` na abertura e `5238524A` no jogo. A conferência da textura da Radeon com a composição da CPU no jogo passou nos 600 quadros. Todos os 30 testes Release passaram.

Na cena de jogo, 20 repetições separadas para amostragem produziram 4.743 amostras no padrão e 4.873 com GPU. A PPU concentrou 30,72% e 33,68%, a APU 21,04% e 19,76%, a Board 18,24% e 17,09% e a CPU emulada 16,38% e 15,47%. Dentro da PPU, `transfer` foi a função mais frequente, com 11,87% e 12,33% do total. Os percentuais incluem código incorporado pelo compilador.

## Resultado após otimizar a PPU e o DMA de vídeo

Comparamos a versão já otimizada da APU com a nova versão da PPU na mesma cena de Adventure Island. Na repetição, rodamos primeiro o executável anterior e em seguida o novo, cada um com sete pares de rodadas. Os tempos estão em ms por quadro.

| Modo | Emulação antes → depois | Redução | Quadro p50 antes → depois | Quadro p95 antes → depois | FPS antes → depois |
|---|---:|---:|---:|---:|---:|
| Padrão | 1,369 → 1,041 | 23,9% | 1,609 → 1,268 | 1,751 → 1,396 | 612,55 → 680,22 |
| GPU | 1,371 → 1,067 | 22,2% | 1,594 → 1,277 | 1,733 → 1,407 | 620,86 → 656,88 |

Na primeira série com a nova versão, a emulação levou 1,039 ms no padrão e 1,067 ms com GPU, com 695,69 e 653,75 FPS respectivamente. Os ganhos incluem a comunicação entre a PPU, a memória e o DMA de vídeo. A ROM usa o modo DMG. Os testes sintéticos cobrem o CGB, mas o ganho de desempenho em jogos CGB ainda não foi medido.

Na repetição, o tempo médio total caiu de 1,633 para 1,470 ms no padrão e de 1,611 para 1,522 ms com GPU. Em 4.200 quadros por modo, a quantidade acima de 10 ms passou de 7 para 17 no padrão e de 3 para 24 com GPU. Em 37 dos 41 casos da nova versão, o intervalo de apresentação ultrapassou 10 ms. A emulação ficou abaixo de 10 ms em todos os 41. Essa medição sem limitador inclui despacho e apresentação via SDL e não identifica a causa das pausas.

A amostragem após as mudanças atribuiu cerca de 29% a Board, 21–22% à PPU e 18% à APU. Foram 1.540 amostras no padrão e 532 com GPU. Parte das rotinas de vídeo agora pode ser incorporada pelo compilador em `Board::tickMachineCycle`. Use o tempo do núcleo acima para comparar as versões.

### Mudanças e validação

- A fila de sprites passou a ser circular. Os estados salvos continuam armazenando os pixels em ordem de saída. O teste `objectQueueState` restaura um sprite parcialmente consumido.
- A PPU evita buscas de sprites extras em linhas sem excedentes, calcula os atributos do fundo por tile e simplifica a prioridade quando o sprite é transparente. Em HBlank e VBlank, mantém o avanço por dot e processa as transições de LCD, LY e STAT.
- O DMA usa o banco efetivo de VRAM diretamente e evita processar transferências inativas. A observação da borda de HBlank é mantida.
- Corrigimos um caso de janela DMG em que o comparador WX inseria um pixel ao retomar o fundo e a busca avançava do estágio 3 para o inválido 4. O teste `disabledWindowAtBackgroundRestart` verifica a retomada até o último pixel da linha.
- Na comparação com a versão anterior, os 600 quadros nativos, as 600 imagens de camadas da GPU e 15 estados intermediários por modo coincidiram byte a byte. A leitura da textura na Radeon também coincidiu pixel a pixel com a composição pela CPU nos 600 quadros. O estado final manteve o CRC32 `5238524A`. Passaram os 30 testes Release.

## Resultado após otimizar a APU

Repetimos os sete pares de rodadas com a mesma cena, taxas e afinidade. A referência é a série 2, descrita abaixo.

| Modo | Emulação antes → depois (ms) | Redução | Quadro p50 antes → depois (ms) | FPS antes → depois |
|---|---:|---:|---:|---:|
| Padrão | 1,545 → 1,369 | 11,3% | 1,776 → 1,607 | 507,55 → 610,59 |
| GPU | 1,552 → 1,373 | 11,5% | 1,782 → 1,597 | 496,34 → 619,10 |

O tempo médio por quadro caiu para 1,638 ms e 1,615 ms. Houve apenas 1 e 10 quadros acima de 10 ms, contra 23 e 30 antes. Essa diferença também afeta os FPS. A redução do tempo de emulação é a medida mais direta do ganho. A nova amostragem apontou a PPU como maior componente, com cerca de 29–30%, e a APU com 12–14%. As estimativas têm menor precisão nesta série, com 1.622 amostras no padrão e 532 na GPU.

A APU reutiliza o coeficiente do filtro e os níveis dos DACs entre mudanças. A acumulação continua a cada ciclo. Também corrigimos a perda de amostras ao desligar a APU via NR52, preservando a fase do relógio de saída e a soma parcial. O teste `outputClockAcrossPowerChanges` cobre esse caso.

Na cena medida, a saída estéreo em ponto flutuante coincidiu byte a byte com a versão anterior a 44,1, 48 e 96 kHz. Os 600 quadros coincidiram pixel a pixel entre os modos, o estado final manteve o CRC32 `5238524A` e os 30 testes Release passaram.

## Comparação inicial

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

A PPU continua simulando os ciclos e buscando os pixels nos dois modos. Com GPU, ela captura as camadas para composição posterior. A primeira investigação foi [APU::tick](src/Core/APU/APU.cpp#L396), com 36,22% e 36,93% das amostras. O coeficiente de `std::pow` era calculado a cada amostra de áudio.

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

Para medir a abertura, acrescente `--idle` ao final dos comandos do executável, após a afinidade opcional. Por exemplo, `./frame_benchmark.exe $rom bench 7 10 12 --idle` mantém os botões soltos desde o primeiro quadro. Guarde os resultados de cada cena antes de executar a próxima, pois os arquivos têm os mesmos nomes. Para repetir a amostragem da Board, use `sample 20`.

Nesta máquina acrescentamos `10 12` ao final de cada comando do executável para fixar a thread principal e a de emulação em dois núcleos de desempenho distintos. Sem esses argumentos, o Windows escolhe os núcleos. Preserve `frames.csv`, `cpu.pc`, `gpu.pc` e o mesmo `frame_benchmark.exe` juntos antes de repetir ou recompilar. As amostras dependem dos endereços do binário usado.
