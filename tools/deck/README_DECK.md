# RC Cars (rebuilt) on the Steam Deck / Linux

This folder holds the Linux build of the rebuilt RC Cars engine and its launcher. It contains **no game data**: you
need your own copy of RC Cars (the Steam version, or the DVD version's folder).

| file | what |
|---|---|
| `RcCarsRe` | the game (x86_64 Linux, Vulkan 1.3, SDL3) |
| `rccarsre.sh` | the launcher: finds the game data, writes Deck defaults on the first start, starts `RcCarsRe` |
| `README_DECK.md` | this text |

## Needs

- RC Cars installed (Steam: `steamapps/common/RCCars`), or its folder copied anywhere.
- A Vulkan 1.3 driver (the Steam Deck has one: RADV).
- SDL 3 (`libSDL3.so.0`): SteamOS / the Steam Linux Runtime 3.0 "sniper" provide it; or put a `libSDL3.so.0` next to
  `RcCarsRe` (the launcher then uses that one).

## Install (desktop mode)

1. Copy this folder anywhere in your home, e.g. `~/Games/RcCarsRe/` (keep it out of the Steam game folder).
2. Make the two files executable (a copy from Windows loses the flag; the `.tar.gz` keeps it):
   `chmod +x ~/Games/RcCarsRe/RcCarsRe ~/Games/RcCarsRe/rccarsre.sh`
3. Try it from a terminal: `~/Games/RcCarsRe/rccarsre.sh`
   - it prints the game data folder it found; if none, start it as
     `RCCARS_DATA=/path/to/RCCars ~/Games/RcCarsRe/rccarsre.sh`
   - add `-novid` to skip the intro video.

## As a non-Steam game (game mode)

1. Steam (desktop mode) -> Games -> "Add a Non-Steam Game to My Library..." -> Browse -> pick `rccarsre.sh`
   (choose "All files" if it is not listed).
2. In the shortcut's Properties: Target `"/home/deck/Games/RcCarsRe/rccarsre.sh"`, Start in
   `"/home/deck/Games/RcCarsRe/"`. Optional launch options: `-novid`.
3. If the game reports that SDL3 is missing: Properties -> Compatibility -> "Force the use of a specific Steam Play
   compatibility tool" -> "Steam Linux Runtime 3.0 (sniper)".

## As the launch option of the Steam RC Cars entry (alternative)

RC Cars' own Steam entry starts the Windows game through Proton. To start the rebuilt Linux engine from that entry
instead, put this into its Properties -> Launch Options (one line; the `#` stops Steam's own command, the Windows
exe, from being run):

`/home/deck/Games/RcCarsRe/rccarsre.sh "/home/deck/.local/share/Steam/steamapps/common/RCCars" #%command%`

(adjust the second path if the game is on the SD card). Untested; the non-Steam shortcut above is the safer way.

## Where things are written

Only next to `RcCarsRe`: `RcCarsRe.ini` (settings; the launcher writes Deck defaults on the first start: Vulkan,
borderless 1280 x 800, pads on, VSync on, UiScale auto, FXAA, no SSAO / point lights, the original's shadows and
reflections), `game_dbg.log` (the log), `rccarsre_stderr.log`, `Saves/`. The game folder is only read. Delete (or
rename) `RcCarsRe.ini` to get the Deck defaults again; an `RcCarsRe.ini` copied from Windows is kept as it is (the log
then has a `hint:` line).

## When something goes wrong (please send these files)

- `game_dbg.log` (next to `RcCarsRe`): every line is written at once. Its second line, `Build date: ... (id ...)`,
  names the build. A crash appends a block `=== CRASH (Linux): signal ...` with a backtrace; a hang of more than 5 s
  appends `watchdog: no main loop progress ...` with the main thread's backtrace (the game keeps running; end it with
  Steam's "Exit game" or `kill`).
- `rccarsre_stderr.log` (next to `RcCarsRe`, written when started through `rccarsre.sh`): the libraries' messages
  (Mesa / RADV, SDL) and a copy of the crash block. The run before it is kept as `rccarsre_stderr.old.log`.
- Start the game only once: a second start while it runs now ends at once (it used to overwrite the first one's
  log). In desktop mode a double click in single-click mode starts a program twice.

## Known limits of this build

- First tested on a Steam Deck on 2026-11-17 (menus ran; a crash at the race start was fixed after that run).
- No VR; no Direct3D (Vulkan only); PadSpeaker / PadHaptics are Windows only; the Discord join launch command is not
  registered; mod sounds in WMA / AAC and mod images in TIFF / ICO are not read; HdFont needs the font as a file
  (fontconfig's `fc-match`, or `fonts/<name>.ttf` next to `RcCarsRe`).
