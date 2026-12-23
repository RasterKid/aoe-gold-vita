<div align="center">

# Age of Empires - Gold Edition — PS Vita port

**Age of Empires - Gold Edition, running natively on PlayStation Vita.**

[![License: GPL-3.0](https://img.shields.io/badge/license-GPL--3.0-blue.svg)](LICENSE)
![Platform](https://img.shields.io/badge/platform-PS%20Vita-8c52ff)
![Version](https://img.shields.io/badge/version-1.0.0-blue)

[Port summary](docs/project_summary.md) · [Controls reference](controls.reference.txt) · [Settings](env.txt) · [Third-party](THIRD_PARTY.md) · [Building](docs/project_summary.md) · [Support on Ko-fi](https://ko-fi.com/rasterkid) · [Substack](https://rasterkid.substack.com/)

</div>

---

## What this is

Port of **Age of Empires - Gold Edition** (Rise of Rome) to the PlayStation Vita.

- **Target:** 960×544 panel. The game draws at 640×480 or 800×600 and the
  port scales it to the screen (4:3 with side bands, or stretched with
  `D2_ASPECT=etire`).
- **Strategy:** run the genuine Rise of Rome `EMPIRESX.EXE` through a
  Win32/x86 runtime — PE32 loader, import bridge, and an x86→ARMv7 dynarec
  derived from Box86 — and shim only the OS layer: **run the game, don't
  rewrite it**.
- **Origin:** built on the **D2Vita** runtime, written for Diablo II: Lord of
  Destruction. The code still carries both guests; the Age of Empires paths
  are the default in this tree.
- **Status:** playable on real PS Vita hardware (build `1.0.0`). Solo play
  only. Presentation is paced to avoid flicker (`D2_PRESENTPACED=1`), which
  costs some frame rate.

## Features

- MIDI background music and game sound (internal synthesizer). The music
  uses MIDI, so you can improve it with a SoundFont. There are a few to choose
  from here: <https://archive.org/download/free-soundfonts-sf2-2019-04>. The
  `CREATIVE_8MBGM.SF2` bank was used: rename it to `soundfont.sf2` and place
  it at `ux0:data/AOERO/sound/soundfont.sf2` for richer music. The bank is not
  in this repository.
- Intro and logo AVI movies are stubbed out by default to keep load times
  short. The game's AVI files use an old Indeo format that the port cannot
  read, so playing them would need converting them to another format.
  `D2_AVI_PLAY=1` turns the real player back on for converted files.
- Saves in `ux0:data/AOERO/save/`. 
- Pre-game **RasterKid cracktro** with built-in arpeggio music. X or START
  ends it at once; the last page ends by itself.
- Physical controls with a remappable `controls.txt` (seeded on first boot).
- Settings and diagnostics via `ux0:data/AOERO/env.txt`.

## Requirements

- A PS Vita on custom firmware (HENkaku / enso) with **VitaShell** to install
  the VPK.
- A legitimately owned copy of Age of Empires - Gold Edition. **No game file
  is in this repository or in the VPK.**
- Optional: the [kubridge](https://github.com/bythos14/kubridge) kernel plugin
  (`ur0:tai/kubridge.skprx`), which lets the JIT pool grow and gives better
  crash reports. The port runs without it.

## Game files

Copy your own files to `ux0:data/AOERO/` on the Vita. The runtime resolves
names without caring about upper/lower case.

```
ux0:data/AOERO/
  EMPIRESX.EXE       Rise of Rome executable (launched by default)
  EMPIRES.EXE        base executable (the startup check expects it)
  language.dll       base game strings/resources
  languagex.dll      expansion strings/resources (loaded at startup)
  DATA/              sounds.drs, graphics.drs, Terrain.drs, Border.drs, Interfac.drs
  DATA2/             sounds.drs, graphics.drs, Interfac.drs, empires.dat, list.cr,
                     BLKEDGE.DAT, TILEEDGE.DAT
  SYSTEM/FONTS/      game fonts
  sound/             xmusic<N>.mid (expansion), music<N>.mid (base),
                     soundfont.sf2 (optional; SoundFont renamed, not in repo)
  avi/               logo/intro AVI files (stubbed by default; see Settings)
  env.txt            your settings (optional)
  controls.txt       button map (created on first boot from the reference copy)
  registry.txt       game registry values (created by the port)
  save/              game saves
```

`languagex.dll` is required. Without it the game stops on an empty error
dialog at startup. `EMPIRES.EXE` and `language.dll` sit next to it in a Gold
Edition install and must be copied too. See
[`docs/project_summary.md`](docs/project_summary.md) for the full layout.

## Installation

1. Copy `build-vita/aoe.ror.vpk` to the Vita and install it with VitaShell.
   The app is named **Age of Empires - Gold Edition** (title ID
   `RISE00001`).
2. Copy your game files to `ux0:data/AOERO/` as shown above.
3. Launch the app. The cracktro plays first unless `D2_CRACKTRO=0` is in
   `env.txt`. The boot log lands in `ux0:data/AOERO/boot_progress.txt`.

## Controls

The port detects the Age of Empires guest by itself and applies this map
(shown in `boot_progress.txt` as `input: map Age of Empires ...`):

| Vita input | Age of Empires action |
|---|---|
| Left stick | Move the pointer (default) |
| Front touch | Pointer; short tap = left click |
| Cross / Circle | Left click (select, confirm, command) |
| Triangle | Right click |
| Square | Escape (game menu) |
| D-pad | Arrow keys (map scroll and menus) |
| L (held) | Left click |
| R (held) | Right click |
| Select | Show / hide the on-screen log panel |
| Start | Esc (game menu) |
| L + Start | Screenshot (BMP files in the game folder) |
| R + Triangle | Virtual keyboard (opens by itself on text fields) |

Change any binding in `ux0:data/AOERO/controls.txt`. A fully commented
reference is in [`controls.reference.txt`](controls.reference.txt). Useful
lines for this game:

```
stick=scroll      # left stick presses the arrow keys to scroll the map
stick=off         # no stick action
sens=24           # pointer speed
```

## The cracktro

A short full-screen intro by RasterKid plays before the game boots. It shows
the URL [`RasterKid.substack.com`](https://rasterkid.substack.com/) and plays an 8-bar
arpeggio loop.

- **X or START** ends the intro at once.
- The last page ends by itself.
- `D2_CRACKTRO=0` in `env.txt` skips the intro completely.
- `D2_CRACKTRO_MUSIC=0` in `env.txt` keeps the intro but mutes the music.

## Settings (`env.txt`)

`ux0:data/AOERO/env.txt` is read once at boot, one `KEY=VALUE` per line.
Comments go on their own line. The commented file shipped in this repo
(`env.txt`) lists all tags. Common ones:

| Tag | Effect |
|---|---|
| `D2_CRACKTRO=0` | Skip the cracktro. Default `1`. |
| `D2_CRACKTRO_MUSIC=0` | Mute the cracktro music. Default `1`. |
| `D2_AVI_PLAY=1` | Play the AVI intros instead of stubbing them out. Use only with AVI files converted to a format the port can read. Default `0`. |
| `D2_RUNEXE=off` | Turn off the default `EMPIRESX.EXE` override. |
| `D2_MODE640=1` | Offer only 640×480 to the game, so panel and text look bigger. Default `0` (640×480 and 800×600). |
| `D2_ASPECT=etire` | Stretch the picture to the whole 960×544 panel. Remove the line for 4:3 with side bands. |
| `D2_PRESENTPACED=1` | Wait for the start of a display frame, then flip. Less flicker, lower rate. |
| `D2_SHOTBURST=N` | L + Start writes N pictures at once (`0` = trace only). |
| `D2_CAPTURE=N` | Dump the first N presented frames at boot (`0` = off). |

The `boot_progress.txt` log repeats each `env.txt` line it applied
(`env.txt: KEY=VALUE`), so you can see what took effect.

## Saves, logs and crash reports

| Path (under `ux0:data/AOERO/`) | Contents |
|---|---|
| `save/` | Game saves. `D2WRITE=...` in `env.txt` overrides the root. |
| `registry.txt` | Registry values the game writes. |
| `controls.txt` | Button map; delete it to get a fresh copy next boot. |
| `boot_progress.txt` | Log of the current boot. `boot_progress_prev.txt` keeps the previous one. |
| `crash.log` | Crash report from the previous run, if any. |

## Building

The shipping build does **not** go through CMake.

### PS Vita (shipping VPK)

```bash
export VITASDK=/usr/local/vitasdk    # adjust to your install path
export PATH="$VITASDK/bin:$PATH"

TARGET=vita bash third_party/winx86/build.sh   # generic engine (ARM static lib)
bash tools/build_rt_boot_vpk.sh                # -> build-vita/aoe.ror.vpk
```

The build prints a version string `1.0.0+<12 hex>` (the hash names the
build). Add `D2VPK_REBUILD=1` to force a full rebuild after changing only
`sce_sys/` images. See
[`.claude/skills/vitasdk-build/SKILL.md`](.claude/skills/vitasdk-build/SKILL.md)
for title IDs, flags and the LiveArea assets.

### CMake: host-side dev tools only

```bash
cmake -B build
cmake --build build -j$(nproc)
```

This builds the StormLib-based MPQ inspection tools (`mpq_grep`, `mpq_probe`,
`mpq_hex`, `mpq_extract`, `mpq_put`, `mpq_rm`), the controller-logic test
(`pad_core_test`), and whatever `third_party/winx86` exposes for desktop
checks (`pe_analyze`). Requires gcc/clang and cmake ≥ 3.16. There is no
desktop game binary.

### Engine (`third_party/winx86`)

`third_party/winx86` is the generic runtime (PE32 loader, dynarec, Bridge,
schedulers), based on
[`Franckrst/WinVita`](https://github.com/Franckrst/WinVita) and included in
this tree as source, with the Age of Empires changes applied. The `D2Vita`
tree holds the Age of Empires–specific runtime (`tools/rt_boot.cpp`,
`src/runtime`, `src/platform`) and links against it.

## Project docs

| | |
|---|---|
| [`docs/project_summary.md`](docs/project_summary.md) | Data layout, Rise of Rome changes, verification status |
| [`ARCHITECTURE.md`](ARCHITECTURE.md) | Repo layout and the boundary with `third_party/winx86` |
| [`ROADMAP.md`](ROADMAP.md) | What works and what is open |
| [`controls.reference.txt`](controls.reference.txt) | Every `controls.txt` key, with comments |
| [`env.txt`](env.txt) | Every `env.txt` tag the port reads, with comments |
| [`THIRD_PARTY.md`](THIRD_PARTY.md) | Third-party components and their licenses |
| [`CONTRIBUTING.md`](CONTRIBUTING.md) | Workflow and validation levels |
| [`CLAUDE.md`](CLAUDE.md) / [`AGENTS.md`](AGENTS.md) | Non-negotiable rules for contributors and AI agents |
| [D2Vita docs site](https://franckrst.github.io/D2Vita/) | Upstream D2Vita documentation (written for Diablo II; the runtime is shared) |

## Support

You can support me by buying me a coffee on [Ko-fi](https://ko-fi.com/rasterkid).

## License

Code in this tree is GPL-3.0 (see [LICENSE](LICENSE)). Third-party
components keep their own licenses — see
[`THIRD_PARTY.md`](THIRD_PARTY.md) for the inventory. The Indeo 3 decoder
(`src/runtime/indeo3.cpp`, `src/runtime/indeo3_tables.h`) is a port of
FFmpeg's decoder and keeps LGPL-2.1-or-later.

## Legal

This port bundles no Microsoft file and no Age of Empires asset. It runs the
genuine game executable from your own copy. Age of Empires and Age of
Empires: The Rise of Rome are trademarks of Microsoft Corporation. This
project is not affiliated with, endorsed by, or sponsored by Microsoft.

Reference game binaries (`EMPIRESX.EXE`, `EMPIRES.EXE`, `language*.dll`,
DRS/AVI/MIDI data) and saves never enter this repository. `.gitignore`
filters the known extensions (`*.exe`, `*.dll`, `*.bin`, `*.log`, `build-*/`),
but treat that as a first net and check what you commit.
