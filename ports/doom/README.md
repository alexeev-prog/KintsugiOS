# Doom on KintsugiOS — port foundation

This directory is the landing pad for a Doom source port (doomgeneric). It
does not ship Doom or a WAD: both are copyrighted and must be supplied by the
user. It provides the KintsugiOS platform hooks, the expected file layout and
the readiness checker used by `kdoom`.

## What is already wired

- `doom_platform.c` — `DG_Init`, `DG_DrawFrame`, `DG_SleepMs`,
  `DG_GetTicksMs`, `DG_GetKey` and `DG_SetWindowTitle` for doomgeneric.
- 640x400 colour buffer presented through `gfx_present()`; the screen is
  centred on larger modes.
- `DG_GetKey` maps arrows, Escape, Enter, Tab, Backspace and printable keys.
- File I/O, `malloc/free` and `fopen` come from `src/user/runtime.c`.
- `kdoom` validates an IWAD/PWAD header and offers a 320x200 colour-bar test
  through the same gfx path as the renderer.

## WAD layout

Copy a legally obtained IWAD to one of:

```
/games/DOOM.WAD
/games/doom.wad
/DOOM.WAD
/doom.wad
/home/user/DOOM.WAD
```

`kdoom` shows the path, size and lump count. Do not commit WADs to the
repository.

## Building the core

1. Get doomgeneric (for example `ozkl/doomgeneric`) next to this tree.
2. Add this directory and the KintsugiOS user headers to the include path.
3. Compile doomgeneric with the freestanding flags from the top-level
   `Makefile` (`-m32 -ffreestanding -nostdinc ...`) and link `doom_platform.c`
   with `src/user/start.o`, `runtime.o` and `gfx.o`:

```sh
i386-elf-gcc -m32 -ffreestanding -nostdinc \
  -I"$PWD/src/user" -I"$PWD/ports/doom" -I"$DOOMGENERIC" \
  -c ports/doom/doom_platform.c -o /tmp/doom_platform.o
# ... compile doomgeneric's .c files the same way, then:
i386-elf-ld -m elf_i386 -T src/user/user.ld \
  src/user/start.o src/user/runtime.o src/user/gfx.o \
  /tmp/doom_platform.o /tmp/doom/*.o -o /tmp/DOOM.ELF
```

4. Install the result as `/bin/DOOM.ELF` (for example with `mcopy` for FAT or
   by rebuilding the KFS3 image with `make kfs3`).
5. Run `kdoom` and press Enter. `kdoom` also runs without the core and reports
   exactly which pieces are missing.

## Known gaps / next steps

- No sound or music backend yet (`DG_*` audio hooks are intentionally absent).
- No mouse look; add `KOS_SYS_MOUSE` to `DG_GetKey`/frame code.
- `DG_GetTicksMs` uses the desktop uptime in seconds × 1000; a millisecond
  syscall would make timing smoother.
- The compositor path is preferred for windowed play; the current shim uses
  the direct gfx presentation and therefore runs full-screen.
- Tested target is doomgeneric; other forks need small `DG_*` adjustments.
