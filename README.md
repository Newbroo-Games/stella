# Stella 7.0c, Newbroo Games build

This branch (`newbroo-7.0c`) is Stella 7.0c with additions by Newbroo Games;
it reports its version as `7.0c-nb4`. It is not an official Stella release, and the Stella Team does not support
it. Please report problems with this build at
[Newbroo-Games/stella](https://github.com/Newbroo-Games/stella/issues), not on
the Stella issue tracker.

Added to 7.0c:

| Addition | What it is | Spec |
|---|---|---|
| 3PO | 3E+ with an outer bank register: up to 16MB of ROM, every 3E+ game runs unchanged | coming |
| 3E+ to 512K | 3E+ games over 64K: `$2F` and `$2E` hold the upper bits of the ROM and RAM bank, for up to 512K of ROM and 256K of RAM; games up to 64K run as before | `src/emucore/Cart3EPlus.hxx` |
| Bigger files | a ROM file of any type may be up to 16MB (7.0c: 512K) | |
| `-rawstream <file\|->` | every frame, audio sample and the console RAM, raw, for outside tools | [docs/rawstream.md](docs/rawstream.md) |
| `-inputscript <file>` | joystick and console switch input at given frames, the same in every run | `src/emucore/InputScript.hxx` |
| 3EX fix | 3EX RAM banks at 64K and above no longer land on lower banks (stella-emu/stella#1177) | |
| CDF fast fetch fix | CDF, CDFJ and CDFJ+ override an `LDA #` (`LDX #`, `LDY #`) operand only when it is read on the bus cycle right after the `$A9` (`$A2`, `$A0`), as the cart does; an operand byte of `$A9` followed by a zero-page access no longer turns the next opcode into a stream byte (reported by Andrew Davie, 2026-10) | `src/emucore/CartCDF.cxx` |
| ELF two-core mode | an ELF that defines `const uint32_t newbroo_elf_cores = 2;` may queue a whole frame ahead and think while the picture streams (a cart whose second core feeds the bus); developer settings report a queue that runs dry | `src/emucore/CartELF.hxx` |
| `-elf.jit <1\|0>` | in player settings (on by default), an ELF's ARM code runs under [Unicorn](https://github.com/unicorn-engine/unicorn) (GPL-2.0) when `unicorn.dll` is beside Stella: about six times as fast as the interpreter, with no ARM speed limit; developer settings keep the interpreter and `dev.arm.mips` for timing | `src/emucore/elf/ElfJit.hxx` |

Everything else is Stella 7.0c as released. The Stella Team's own text
follows.

---

Stella is a multi-platform Atari 2600 VCS emulator which allows you to
play all of your favourite Atari 2600 games on your PC.  You'll find the
Stella Users Manual in the docs subdirectory.  If you'd like to verify
that you have the latest release of Stella, visit the Stella Website at:

  [stella-emu.github.io](https://stella-emu.github.io)

Enjoy,

The Stella Team

# Reporting issues

Please check the list of known issues first (see below) before reporting new ones.
If you encounter any issues, please open a new issue on the project
[issue tracker](https://github.com/stella-emu/stella/issues).

Note: Please do **not** report issues regarding platforms other than PC and RetroN 77 
(e.g. Libretro) here. The Stella Team is not responsible for these forks and cannot 
help with them.

# Known issues

Please check out the [issue tracker](https://github.com/stella-emu/stella/issues) for
a list of all currently known issues.
