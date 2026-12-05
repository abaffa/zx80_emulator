# zx80_emulator
This is a Z80 Emulator from scratch applied to a ZX80 rom. It runs as a Sinclair ZX80 or ZX81
(with the ZX81 SLOW mode), and loads and saves programs as .p / .o files or .wav audio.

First alpha release for windows at releases/win_zx80_emul_alpha.zip

Project may be compiled using GCC/Mingw, Microsoft Visual C++ and GCC on Linux

. MSVC Project at /zx80_vc/ folder

![Listing Program](imgs/example_code.jpg?raw=true "Listing Program")

![Running Program](imgs/example_run.jpg?raw=true "Running Program")

## Building

| System | Command |
| --- | --- |
| Windows, MinGW | `make` (or `make -f Makefile_win`) |
| Windows, Visual C++ | `zx80_vc/zx80_emul/zx80_emul.sln` |
| Linux / macOS | `make -f Makefile_linux` (needs SDL2: `apt install libsdl2-dev`) |
| Any, CMake | `cmake -S . -B build && cmake --build build` |

## Running

```
main [rom.bin] [options]
  --model zx80|zx81        machine (default zx80; an 8K ROM without --model means zx81)
  --rom file               ROM (default zx80rom.bin / zx81rom.bin)
  --hz 50|60               video frequency (bit 6 of port FE)
  --tape file              tape for LOAD "" (.p, .o or .wav)
  --tape-dir dir           where LOAD "NAME" looks and SAVE writes (default: current dir)
  --save-format p|wav|both what SAVE writes (default p; .o on the ZX80)
  --tape-mode fast|real    fast: instant; real: audio signal through the port
  --autorun                types LOAD "" after reset
  --speed N                speed in % (default 100)
  --debug / --no-debug     console debugger (on by default on Windows)
```

Examples:

```
main --model zx81                               ZX81, SLOW mode as on the real machine
main --model zx81 --tape games/3dmonster.p --autorun
main --model zx81 --tape-dir tapes --save-format both
main zx81rom.bin --model zx80                   ZX80 with the 8K ROM upgrade (FAST only)
```

Keyboard: the ZX keys are the PC keys with the same name; Enter is NEWLINE, left Shift is SHIFT,
Backspace is RUBOUT (SHIFT+0) and the arrows are SHIFT+5/6/7/8. On the ZX80 the keyword of each
key is the ZX80 one (PRINT is O, LOAD is W, SAVE is E, RUN is R).

Console debugger keys: `s` step mode on/off, `n` next instruction, `r` run, `b` breakpoint,
`1`..`6` move the memory view, `9` follow PC, `7` faster, `8` slower, `0` stops the CPU.

## Tape

The ROM still does SAVE and LOAD (name, FAST/SLOW, errors, auto-run); the emulator only replaces
the cassette.

- `SAVE "NAME"` on the ZX81 writes `NAME.p` (and/or `NAME.wav`) in `--tape-dir`; an existing file
  is overwritten. The ZX80 has no file names: `SAVE` writes `zx80_YYYYMMDD_HHMMSS.o`.
- `LOAD "NAME"` looks for `NAME.p`, `NAME.81` or `NAME.wav` in `--tape-dir`; `LOAD ""` (and `LOAD` on
  the ZX80) uses `--tape`, or the last file saved in the session. If nothing is found the ROM keeps
  waiting for the tape, as the real machine does: BREAK (Space) cancels.
- `--tape-mode fast` (default): the data block is copied between memory and the file at the start
  of the transfer. A .wav is decoded first (4 pulses = 0, 9 pulses = 1).
- `--tape-mode real`: SAVE records the MIC signal (the video sync) into a .wav; LOAD plays the
  .wav (or a .p/.o turned into sound) into bit 7 of port FE, read by the ROM's own routines. It
  also works with custom loaders. The emulator runs without speed limit while the tape runs.

File formats: `.p`/`.81` = ZX81 bytes from 4009h to E_LINE-1; `.o`/`.80` = ZX80 bytes from 4000h to
E_LINE-1; `.wav` = 8 or 16-bit PCM, any rate (written as 44.1 kHz, 8 bits, mono).

## Machine

- Memory: 64K. ROM at 0000h (4K ZX80, 8K ZX81, read only), RAM everywhere else. The ROMs set RAMTOP
  at 8000h, so BASIC uses 4000h..7FFFh; 2000h..3FFFh (ZX81) or 1000h..3FFFh (ZX80) and 8000h..FFFFh
  are free RAM. As on a real RAM pack, instructions fetched from 8000h..FFFFh come from the lower
  32K (that is how the display file is "executed"), so machine code must run below 8000h.
- Video: the display file (D_FILE) is drawn with the character patterns at I*256, like the hardware.
- Timing: 3.25 MHz, counted in T-states; one frame is 310 lines (50 Hz) or 262 lines (60 Hz) of
  207 T-states.
- Interrupts: INT when bit 6 of R goes to 0 (A6 of the refresh address), as wired in the ZX80/ZX81.
  ZX81 only: NMI generator (OUT FE on, OUT FD off), one NMI per line, which gives the SLOW mode.
- VSYNC: IN from a port with A0 = 0 starts it (ZX81: only with the NMI generator off), any OUT
  ends it.

## Tests

```
make -f Makefile_linux zx_headless cpm_test
sh tests/run_tests.sh [zexdoc.com]
```

`tests/zx_headless.cpp` boots a ROM without a window, types keys and prints the screen as text;
`tests/cpm_test.cpp` runs the CP/M CPU exercisers ZEXDOC/ZEXALL on the Z80 core.
