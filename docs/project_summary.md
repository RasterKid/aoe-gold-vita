# Age of Empires - Gold Edition on PS Vita

This tree is the **Age of Empires - Gold Edition** port on the D2Vita Win32/x86
runtime. It launches the Rise of Rome `EMPIRESX.EXE` through the existing PE loader,
import bridge, dynarec and Win32 shims.

## Factory defaults

| Item | Value |
|---|---|
| Guest executable | `ux0:data/AOERO/EMPIRESX.EXE` |
| Data / save / log root | `ux0:data/AOERO/` (old `ux0:data/AOE/` files are untouched) |
| VPK | `build-vita/aoe.ror.vpk` |
| Version / build ID prefix | `1.0.0` (`1.0.0+<12 hex>`; app version `01.00`) |
| Title ID | `RISE00001` |
| App name | `Age of Empires - Gold Edition` |
| LiveArea assets | `sce_sys/icon0.png`, `sce_sys/livearea/contents/bg.png`, `startup.png` |

`D2_RUNEXE` still overrides the executable. `D2_*` flag names are legacy and stay
compatible with `env.txt`.

## Expected `ux0:data/AOERO/` layout

The game data is not in the repository. Use files from a legitimate Rise of Rome
install; the runtime resolves names case-insensitively.

```
ux0:data/AOERO/
  EMPIRESX.EXE
  EMPIRES.EXE     base executable (startup checks that it exists)
  language.dll    base game strings/resources
  languagex.dll   expansion strings/resources (loaded at startup)
  DATA/        base archives: sounds.drs, graphics.drs, Terrain.drs,
               Border.drs, Interfac.drs
  DATA2/       expansion archives/data: sounds.drs, graphics.drs,
               Interfac.drs, empires.dat, list.cr, BLKEDGE.DAT, TILEEDGE.DAT
  SYSTEM/FONTS/
  sound/       xmusic<N>.mid (expansion), music<N>.mid (base), optional SF2
  avi/
  env.txt, controls.txt, keys.txt, save*/
```

`languagex.dll` is required: `FUN_00500b30` loads it with `LoadLibraryA`
before opening any archive. If it is absent, the game sets startup error 1,
shows an empty stop dialog (the dialog strings 2001/2002/1003 also come from
that DLL), and exits at once. The port reads its `RT_STRING` resources through
`LoadStringA`. `language.dll` and `EMPIRES.EXE` sit in the same Gold Edition
install folder and must be copied to the root of `ux0:data/AOERO/` as well.

The archive prefixes (`data\` and `data2\`) and expansion filenames come from
`EMPIRESX.EXE` static analysis (`FUN_00500b30`, `FUN_0046c190` and string
references). Verify the exact file set against the user's own install.

## Rise of Rome specific changes

- `.text` RVA `0x1000` size `0x13b000`, `.data` RVA `0x157000` size `0x283000`,
  image base `0x00400000`. `EMPIRESX.EXE` is relocation-stripped
  (`IMAGE_FILE_RELOCS_STRIPPED`), so it loads at its ImageBase `0x00400000` and
  guest addresses equal the Ghidra VAs (runtime code uses `g_d2base + RVA`).
- The loaded EXE image overlaps the compact heap span (`0x00020000..0x03900000`),
  so `rt_boot.cpp` reserves every overlapping loaded module out of the guest heap
  before any allocation can reach it.
- RoR app global `DAT_00585e88` → guest `0x00585e88` (`g_d2base + 0x185e88`).
- RoR cursor restore request `DAT_00585e70` → guest `0x00585e70`; diagnostics
  `DAT_00585e8c` / `DAT_00585e90` → guest `0x00585e8c` / `0x00585e90`.
- Screen-cursor layout offsets were checked against `FUN_0044aef0` and
  `FUN_0044a540`; the restore request is consumed by `FUN_0041ae90`.
- Edge-scroll routine `FUN_0051b1d0` → guest `0x0051b1d0..0x0051b4c9`.
- Added `IMM32.dll!ImmNotifyIME` stub (new RoR import).
- RoR registry key `Software\Microsoft\Microsoft Games\Age of Empires
  Expansion\1.0` is accepted with `C:\AOERO\` install defaults and persistent
  values in `ux0:data/AOERO/registry.txt`.
- MCI CD fallback looks for `C:\AOERO\sound\xmusic<N>.mid`, then `music<N>.mid`.
- Old AoE-only heap-scan diagnostics are disabled; old tooltip/minimap global
  diagnostics that pointed at `EMPIRES.EXE` addresses were removed.
- Guest module paths and crash/presentation/log paths now use `C:\AOERO\` and
  `ux0:data/AOERO/`. Crash title id is `RISE00001`.

## Verification status

- Build: `TARGET=vita bash third_party/winx86/build.sh` then
  `bash tools/build_rt_boot_vpk.sh` (use `D2VPK_REBUILD=1` after changing only
  `sce_sys/` images).
- Hardware boot, data layout, registry behaviour, cursor and scroll on a real
  Vita have **not** been verified here; only the user runs the VPK. Static
  Ghidra findings and build checks are kept separate from hardware logs.
