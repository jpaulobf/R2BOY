# R2BOY offline ROM tester

Build the tester from the project root after [configuring CMake](../README.md#building).

```powershell
cmake --build build --config Release --target R2BOY-Tester
.\bin\R2BOY-Tester.exe --console gb
.\bin\R2BOY-Tester.exe --console gbc
```

Choose one console per run. With a multi-configuration generator, look in `bin/Release`. On Linux, run `./bin/R2BOY-Tester` with `--rom-dir` pointing to your collection.

| Required option | Hardware | ROM directory | Extension |
| --- | --- | --- | --- |
| `--console gb` | Game Boy (DMG) | `E:\Entretenimento\Emuladores\Roms\GB` | `.gb` |
| `--console gbc` | Game Boy Color (CGB) | `E:\Entretenimento\Emuladores\Roms\GameBoyColor` | `.gbc` |

The tester scans the chosen directory without entering subfolders. In each ZIP it loads the first entry matching the selected extension. An invalid archive or one without a match appears under **Falhas**. A Game Boy Color may run a game in DMG mode, as indicated in the report.

## Try a short run

```powershell
.\bin\R2BOY-Tester.exe --console gb --limit 10 --seconds 30
.\bin\R2BOY-Tester.exe --console gbc --filter "Tetris" --strategy observe
```

| Option | Effect |
| --- | --- |
| `--rom-dir PATH` | Use another ROM directory. |
| `--output PATH` | Change the report folder. Defaults to `output` inside the ROM directory. |
| `--filter TEXT` | Match part of the filename, ignoring ASCII case. |
| `--limit N` | Test the first N matches in filename order. |
| `--seconds N` | Run for 1–600 emulated seconds per game. Default is 90. |
| `--jobs N` | Run 1–16 games at once. Default is 3. |
| `--strategy MODE` | Use `auto`, `start`, `a`, `b` or `observe`. |

The default `auto` strategy tries Start, A and B, then adds movement to the right after 30 seconds. The single-button strategies repeat only that button. Choose `observe` to watch a demo without input.

## Review the report

Open the dated HTML file in `output` and refresh during the run to see completed games. Keep the `images` subfolder with the report. PNG captures use the native 160 × 144 resolution at 3, 10, 20, 30, 45, 60 and 90 seconds within the time budget, plus the final second. Timing follows the base clock even in CGB double speed.

Search by filename, filter by status and click a screenshot to enlarge it. Use the arrow keys to browse and Esc to close.

- **Falhas** lists games that could not be loaded, executed or captured.
- **Revisar** flags possible stalls, black or static screens, missing audio and inconclusive control probes. Menus and quiet scenes can trigger warnings.
- **Sem alertas** means no warning was triggered. Check the screenshots to see how far the game progressed.

A control probe compares one second with and without input from the same emulated state. A menu change also counts as a response. The tester runs without a window or audible playback and keeps temporary states in memory. It leaves your game saves untouched. The process returns success after completing a batch even if individual games failed.
