# Stella 7.0c-nb5 (Newbroo Games build): what is different

This file lists how this build differs from the Stella Team's own code. Stella's
own history is in [Changes.txt](Changes.txt).

| | Compared here |
|---|---|
| This build | `7.0c-nb5`, branch `newbroo-7.0c` |
| It is based on | Stella 7.0c, released 2025-01-02 |
| Stella's `master` | [`765124251`](https://github.com/stella-emu/stella/commit/7651242512ed0f859fd61c702c803b537a8c43d4), 2026-12-29: Stella 8.0, not released yet |

Stella's `master` is not 7.0c. It is the next version, 8.0, with two years of
the Stella Team's work that this build doesn't have. So there are two lists:

1. [What this build adds to 7.0c](#1-what-this-build-adds-to-70c), and which of
   it `master` has too.
2. [What `master` has that this build doesn't](#2-what-master-has-that-this-build-doesnt).

## At a glance

| Change | Since | In Stella's `master`? |
|---|---|---|
| [3PO bank switch scheme, up to 16MB ROM and 8MB RAM](#3po-a-new-bank-switch-scheme) | nb1 (more than 32K of RAM: nb5) | No. Proposed: [#1201](https://github.com/stella-emu/stella/pull/1201), open |
| [3E+ up to 512K ROM and 256K RAM](#3e-up-to-512k-rom-and-256k-ram) | nb4 | No (64K ROM, 32K RAM) |
| [ROM files up to 16MB, any type](#rom-files-up-to-16mb) | nb1 | No (512K) |
| [ELF: two-core mode](#elf-two-core-mode) | nb2 | No |
| [ELF: ARM code run by Unicorn, `-elf.jit`](#elf-arm-code-run-by-unicorn) | nb2 | No |
| [`-inputscript`](#-inputscript) | nb1 | No |
| [Bad command lines shown in the launcher](#bad-command-lines-are-shown) | nb1 | No ([#193](https://github.com/stella-emu/stella/issues/193) is open) |
| [`-rawstream`](#-rawstream) | nb1 | Yes, to a file only |
| [3EX RAM fix](#fixes) | nb1 | Yes ([#1189](https://github.com/stella-emu/stella/pull/1189)) |
| [CDF fast fetch fix](#fixes) | nb3 | Yes ([#1190](https://github.com/stella-emu/stella/issues/1190)) |
| [DPC+ fast fetch fix](#fixes) | nb5 | Yes ([`e3557798a`](https://github.com/stella-emu/stella/commit/e3557798a51db207601f2e29a0df5b7642748d20)) |
| [Debugger crash with 3E+ RAM banks](#fixes) | nb1 | Yes, fixed its own way |
| [3E+ debugger page fixes](#fixes) | nb4 | Yes, fixed its own way |

## 1. What this build adds to 7.0c

### 3PO, a new bank switch scheme

3PO is 3E+ with two outer bank registers, for games with up to 16MB of ROM and 8MB of RAM.

- A write to `$2F` stores the outer bank (0 to 255). It switches nothing by itself.
- Every later write to `$3F` selects ROM bank `outer * 64 + D5-D0`, in the slot given
  by D7-D6. That reaches 16,384 banks of 1K. A bank past the end wraps.
- `$2E` does the same for RAM. Every later write to `$3E` selects RAM bank
  `RAM outer * 64 + D5-D0`, in banks of 512 bytes. A bank past the end wraps.
- A game has 32K of RAM, as in 3E+, unless it asks for more. It asks in its first 1K:
  `C3PO`, `NB`, 6 bytes that Stella skips, `RM`, then the number of 512-byte banks, low
  byte first. Stella rounds that up to a power of two, up to 16,384 banks (8MB).
- Neither register changes the other's banks. Both are 0 after a reset, so a 3E+ game
  runs unchanged as 3PO.
- Only a write to exactly `$002E`, `$002F`, `$003E` or `$003F` counts. A read never does.
- Stella recognises it by the text `C3PO` in the ROM, by the extension `.3po`, or with
  `-bs 3PO`.
- It has its own page in the debugger, which shows both registers.

This works the same as the 3PO proposed to Stella in #1201. The registers of 3E+ below
use the same addresses, but a game is one or the other: `C3PO` in the ROM means 3PO, and
`TJ3E` means 3E+.

Source: `Cart3PO.*`, `Cart3POWidget.*`, `CartDetector.*`, `CartCreator.cxx`,
`Bankswitch.*`

### 3E+ up to 512K ROM and 256K RAM

A 3E+ game larger than 64K gets two more registers:

- `$2F` holds the upper 3 bits of the ROM bank number, for later writes to `$3F`.
- `$2E` holds the upper 3 bits of the RAM bank number, for later writes to `$3E`.
- Both are 0 after a reset, and are saved with the state.
- Only a write to the exact address switches, and a read never does.
- The debugger's 3E+ page shows both registers.

A 3E+ game over 64K always has 256K of RAM. It doesn't have to ask for it.

Games up to 64K have no such registers and run as they do in 7.0c, with 32K of RAM and
the same save states.

Source: `Cart3EPlus.*`, `Cart3EPlusWidget.*`

### ROM files up to 16MB

Stella 7.0c refuses a file over 512K. This build opens a file of any type up to 16MB.
An ELF file can be that big too, but what it loads still has 7.0c's limits: 1MB of
code, 512K of read-only data and 512K of data.

Source: `Cart.hxx`

### ELF: two-core mode

For carts where one core feeds the 6507 while the other runs the game. An ELF asks for
it by defining:

```c
const uint32_t newbroo_elf_cores = 2;
```

- The ARM may queue up to 64,512 bus transactions ahead, more than a frame (7.0c: 10).
  The game can do its work while the picture is being drawn.
- When Stella's own interpreter runs the ARM, its clock still runs at real time. Time
  spent waiting on a full queue or on a read is lost, as on the cart.
- If the 6507 needs a byte that isn't queued yet, Stella logs "the queue ran dry". With
  the developer settings it also stops there, unless `dev.thumb.trapfatal` is off.

Other ELF games are not affected by this mode.

Source: `CartELF.*`, `elf/ElfEnvironment.hxx`, `elf/VcsLib.*`

### ELF: ARM code run by Unicorn

New option: `-elf.jit <1|0>`, on by default, and remembered.

- With the player settings, an ELF game's ARM code runs under
  [Unicorn](https://github.com/unicorn-engine/unicorn), about six times as fast as
  Stella's interpreter.
- There is no ARM speed limit in this mode, and every ELF game may queue a frame ahead.
- The developer settings always use the interpreter and `dev.arm.mips`, so use those to
  check a game's timing.
- Stella loads the library when it needs it: `unicorn.dll` on Windows,
  `libunicorn.so.2` on Linux. Without it, the interpreter runs as before.
- ARM code that runs for 50 ms without calling the library is paused for a frame, so an
  endless loop can't freeze Stella.
- Use Unicorn 2.1 or newer. Version 2.0.1, the one in Ubuntu 24.04, draws wrong pictures.

Source: `elf/ElfJit.*`, `CartELF.*`, `CortexM0.*`. Unicorn's headers and their license
are in `src/emucore/elf/unicorn`.

### `-inputscript`

`-inputscript <file>` presses and releases the joysticks and console switches at the
frames given in a text file:

```
# frame  action   inputs
60       press    reset
65       release  reset
120      press    p0right p0fire
180      release  p0right p0fire
200      set      bw p0a
```

- `press` and `release`: `p0up p0down p0left p0right p0fire`, the same for `p1`, `reset`
  and `select`.
- `set`: `color bw p0a p0b p1a p1b`.
- An input changes on the same emulated cycle in every run, however fast Stella runs.
- If the script has a mistake, the game doesn't start and Stella says which line is wrong.

Source: `InputScript.*`

### `-rawstream`

`-rawstream <file|->` writes every frame, every audio sample and the console's RAM,
untouched, for outside tools. The format is in [docs/rawstream.md](docs/rawstream.md).

`master` has this option too, but it writes to a file only. This build can also write to
stdout (`-`) or to a pipe.

Source: `RawStream.*`

### Bad command lines are shown

An unknown option, an option with its value missing, or a ROM file that doesn't exist or
can't be opened now opens the launcher with a message that lists the problems. In 7.0c an
unknown option was ignored without a word, a missing value was mentioned only on the
console, and a ROM that couldn't be opened just closed Stella.

Source: `main.cxx`, `Settings.*`, `OSystem.*`, `LauncherDialog.cxx`, `MessageBox.cxx`

### Fixes

- **3EX RAM:** RAM banks at 64K and above no longer land on lower banks
  ([#1177](https://github.com/stella-emu/stella/issues/1177)).
- **CDF, CDFJ and CDFJ+ fast fetch:** the cart now replaces an `LDA #` (`LDX #`, `LDY #`)
  operand only on the bus cycle right after the `$A9` (`$A2`, `$A0`), as the real cart
  does. Before, an operand byte with one of those values could turn the next opcode into
  a data stream byte. Reported and solved by Andrew Davie.
- **DPC+ fast fetch:** the same fault, and the same rule now: only the byte after an `$A9`,
  on the very next bus cycle. This is the fix Stella 8.0 has
  ([#745](https://github.com/stella-emu/stella/issues/745)).
- **Debugger crash with RAM banks:** the debugger read past the end of a table for 3E+
  RAM banks 32 and up, which could crash it with a large game.
- **3E+ debugger page:** the RAM offsets, the bank numbers and the address of a ROM bank's
  upper half are now right.

Source: `CartEnhanced.hxx`, `CartCDF.*`, `CartDPCPlus.*`, `Cart.cxx`, `Cart3EPlusWidget.cxx`

### Version and building

- The build reports itself as `7.0c-nb5`, so it can't be mistaken for Stella's own 7.0c.
- The README says what the build adds, and how to build it on Linux.
- `build-deb.sh` makes a package for Ubuntu 24.04 and newer that installs beside the
  distribution's own Stella (added after the `v7.0c-nb4` tag).
- The Visual Studio project and the Linux makefiles list the new files. The Xcode project
  doesn't, and the libretro makefile has only `ElfJit.cxx`, so those two need the rest
  added before they build.

## 2. What `master` has that this build doesn't

`master` has 1,148 commits that this build doesn't. These are the main changes;
[Stella's own list](https://github.com/stella-emu/stella/blob/master/Changes.txt), under
"7.0 to 8.0", has them all.

**Platform and user interface**

- SDL3 in place of SDL2
- A reworked user interface: windows that resize, a setting for each font, better HiDPI
- A check for new Stella releases, cropped snapshots (`sscrop`), a folder of your choice
  for save states (`statedir`, `statewithrom`)

**Carts and devices**

- New schemes: EFF (Grizzards) and DEVC (DevCard). More UA carts from Brazil
- AtariVox speech without the device, and full KidVid audio
- Supercharger loads from MP3 and WAV, and CompuMate cassette load and save
- Many fixes for controllers, their mapping and changing them during a game

**Emulation**

- Closer to the hardware: RESMPx, late RESPx, PA7, collisions during HMOVE blanks, VSYNC
  length, TV jitter
- Several reads of `SWCHA` in one frame now work (California Games)
- Better PAL-60 detection and PAL greys, and the "Josho" palette
- An `audio.low_pass` filter, and a separate TIA volume

**Debugger**

- The Memory View window and coloured disassembly
- `saveDis` for more schemes, and many fixes in commands, scripts and breakpoints

**Fixes in `master` to know about if you write games**

- ELF: a loss of sync after a WSYNC halt (Broomball), the TV format from the file name or
  autodetection being ignored, and the new library call `vcsWrite4()`. **An ELF that calls
  `vcsWrite4()` needs `master`.**
- 3E+: RAM banks and PlusROM together
- 3EX: the RAM is no longer allocated at twice its size (harmless, but this build still
  does it)
- 3E, 3EX and 3E+: writes to `$F000-$F03F` no longer reach the TIA or switch banks. In this
  build that is so for 3PO and for 3E+ games over 64K; the others work as in 7.0c, where a
  write to `$F03F` switches.

7.0c itself also has four commits by the Stella Team that aren't in `master`'s history. They
are about packaging for Windows only.

## Save states between versions

- **This build and 8.0:** save states can't be shared.
- **This build and Stella's own 7.0c:** save states can't be shared for CDF, CDFJ and
  CDFJ+ games. The fast fetch fix saves one more value, and Stella doesn't notice the
  difference, so an old state may load wrong. Start those games fresh.
- **nb4 and nb5:** save states can be shared, except for 3PO games that ask for more than
  32K of RAM. Those didn't work in nb4.

## History of this build

The builds to download are on the
[releases page](https://github.com/Newbroo-Games/stella/releases), from nb4 on.

| Version | Date | What was added |
|---|---|---|
| `7.0c-nb1` | 2026-11-03 | 3PO, 16MB files, `-rawstream`, `-inputscript`, the command line messages, the 3EX fix, the debugger crash fix |
| `7.0c-nb2` | 2026-11-05 | ELF: two-core mode, and Unicorn (`-elf.jit`) |
| `7.0c-nb3` | 2026-12-02 | The CDF fast fetch fix. In 3PO, a read no longer switches |
| `7.0c-nb4` | 2026-12-29 | 3E+ up to 512K ROM and 256K RAM, the 3E+ debugger page fixes |
| `7.0c-nb5` | 2026-12-30 | 3PO's RAM register (`$2E`), for up to 8MB of RAM. The DPC+ fast fetch fix |

In all, 73 files differ from 7.0c, not counting this one: 8,863 lines added and 80
removed. Of the added lines, 5,988 are Unicorn's headers and license.
