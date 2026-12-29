# RcCarsRe – rebuild and modernisation roadmap

Goal: our own `RcCarsRe.exe`, built from source, that behaves like the original and runs well on today's
machines. Every modern change is switchable, so the original behaviour stays comparable (the bit-exact tests
measure the original behaviour).

## Target platform

- **64-bit (x64)** Windows 10/11 exe (`build_game.bat`).
- The bit-exact tests stay **32-bit** (`build.bat`, `out\difftest.exe`) because they map the original 32-bit
  RCCARS.exe; the 64-bit build is checked against expected values recorded from the original.
- Floating point: the original is x87 code. Reconstructed math states every intermediate precision explicitly
  (`float` / `double`), so x86 and x64 builds compute the same; x87-only instructions (fsin, fcos, fpatan) go into
  an assembler file for x64.
- CRSGame20.dll is 32-bit and cannot be loaded by a 64-bit exe; the parts the game uses are rebuilt in
  `src\crsdll` (startup dialog done).
- Structures with pointers change size in x64: their original 32-bit offsets are documented and checked only in
  the 32-bit build; file formats are read field by field.

## Steps to the main menu

| # | Part | Original addresses | State |
|---|---|---|---|
| 1 | Startup, window, main loop, intro | 0x48a2a0, 0x48b600, 0x4a3120 | done (with interim parts) |
| 2 | gmp message system (addresses, classes, messages, timers, frame); startup driven by the `&STA` address | 0x43e000–0x441400 | done (scripting registry of the GMP_* constants waits for tio) |
| 3 | Configuration variables and crss (RCCars.crs, Set, sliders) | 0x404000–0x405600 | – |
| 4 | tio: files, scripts, `.sb` database | 0x417000–0x422000 | pack files done (Steam `RCCars.pack`); interim `.sb` reader (object tree, keys, GLTX pictures), database and interface textures done |
| 5 | Renderer: a Direct3D 11 backend in place of the original Direct3D 8 calls | 0x45c000–0x472000 | 2D done: device, states, textures, sprites, lines, frame; the engine's model chain (render objects, scene prototypes and instances, camera); the 3D draw path with hardware transform (camera pass 0x457010 / 0x462a20, instances 0x459cd0, object trees and culling 0x459f60, the driver's vertex buffers 0x468050 with the 16 FVFs of 0x467690, the draw 0x463020, blended objects 0x45c130) draws the menu's cars; interim: one buffer per object, one base pass per shader entry; the pass procedures, environment map, scene lights and fog next |
| 6 | Textures (CSI) and fonts | 0x46d000–0x472000 | done (texture manager, fonts, Smash20 / Smash26) |
| 7 | Interface elements (GMR_* desktop, button, edit, ...) | 0x47d000–0x481000, 0x4a9000–0x4be000 | button, header, static, message box button, shot list, car preview (scene instances through the 3D path, upgrades and paint 0x50bcd0), progress bar, enum done; slider, edit, ... next |
| 8 | Menus and dialogs | 0x4c0000–0x4e0000 | dialog procedure with the light beams, the complete main menu (player card, track shots, car preview), keyboard and mouse navigation, the Exit message box, the Options screen and its tabs, the Quick race screen with its Race summary page done; the Options pages, the other Quick race pages and the other screens next |
| 9 | Sound (DirectSound, music) | 0x483000–0x487000 | music done (`GSMP`: DirectShow MP3, TrackMP list from autoexec.gm, menu styles); interface sounds on an interim DirectSound layer (Dialog / Control sounds); the original's mixer, sound table and the race's sounds next |
| 10 | Race start | 0x48c500–0x48d850, 0x4dfc10, 0x4c8aa0 | Quick race screen with its Race summary page, level loading `GLOA` with the loading screen and the level's static environment (CONVERT_ENV 0x437160, PREPARE_ENV), race screen with the scene `&SCN` (0x4804a0 / 0x480830) drawing the views (0x487190) — the track is shown from an interim camera at the player's start; unloading `GUNL` back to the menus; scripts, collision, game objects, racers and their cameras, the race itself next |

### What the main menu needs (mapped 2026-10-28)

- Game event 0x12 (`_GM_INIT_LAST`, intro states 0xe..0x11): `gmrLoadInterface` 0x4dd750 (interface textures of
  table 0x14aa628), then `gmpPushScreen(0x4de310, 0x4c9610, 6)`: the generic dialog procedure 0x4de310 with the
  main menu handler 0x4c9610, which builds a header (0x4de840, strings 0x2716 / 0x2717 / 0x2714), the
  `logoRC_Main` texture and 8 buttons (0x4de9b0, strings 0x2743, 0x271e, 0x2742, 0x2793, 0x2725, 0x273c, 0x2723,
  0x2724). Reachable code: 461 functions / 98 KB by direct calls, 1069 / 222 KB with the widget classes.
- Rendering chain: UI quads `0x471610(rect 0..1, texture, colour, flags, uv)` in a 640 x 480 virtual space scaled
  by the screen size (0x564840) → `rend` state block (0x4570a0, 0x60 bytes) and polygon (0x45bc50, 84-byte
  vertices: x, y, z, rhw, colour, uv0, uv1, ...) → callbacks of the D3D8 driver (installed by 0x461180: state
  0x45c410 / 0x45c980 texture stages, blend 0x45c6e0, polygon 0x461c20 → 0x463a60 `DrawPrimitiveUP` FVF 0x244
  triangle fans). Device and frame through the rhw layer (0x46e330 - 0x472000: driver object, dispatch at +0x128:
  0 select, 1 mode, 3 init, 4 term, 7 present, 8 clear, 9 / 10 begin / end scene), textures through the texture
  manager (0x46d290 - 0x46e330, driver upload proc 0x564534), CSI images (done), fonts (0x46ffa0 - 0x471000:
  CSI glyph grids `albet16`, `Smash20*.csi`).
- Startup pieces around it: `GRND` render-system address (step 47, handler 0x48ef10) whose loading state machine
  0x48f640 sets the texture folders, starts the hardware and preloads textures; `_GM_INIT_REND_SYS` 0x48f350 (system
  font, desktop / message / console / scene addresses); the loading screen of game event 0x13 (`Desktop`,
  `LogoRC`, `Logo1C`, `LogoCR`, `LogoP3I` and a "Loading" text).
- Plan for the renderer: a small "Direct3D 8 device on Direct3D 11" layer (render and texture-stage states,
  textures, pre-transformed `DrawPrimitiveUP`, clear, present) under a reconstruction of the original driver
  logic, so the game's render behaviour stays as it was and the Direct3D 11 code sits in one place.

State 2026-10-28 (later): **the main menu shows and takes input** (header, logo, the eight buttons, Race, Exit on
the `Podl` background; arrows / Tab / Enter / Esc and the mouse move the focus and press the buttons, with the
original's animations; Exit asks "Quit from game?" and Yes quits) on both installs; the other screens are next. Before that:
the startup runs through every step on both installs; the loading screen (Desktop, logos,
"Loading..." in Smash26) is drawn by the rebuilt Direct3D 11 renderer at the monitor's resolution; the database
textures (system font, cockpit digits) and the interface textures of Interface.sb / RaceTextures.sb load. What is
left for the main menu (mapped in NOTES.md, "Database, interface textures and the way to the main menu"): the
dialog procedure 0x4de310 with its background and light beams, the widget classes (`&BTN` with its textures and
splines, `&HDR`, `&STT`), the main menu handler 0x4c9610 (its car preview needs the 3D scene), then input
(the `0x8c` key messages and the mouse) and the menu sounds.

Each step ends with something visible or testable: after gmp the startup runs the original way (`&STA`
address, done), after the renderer the menu background, after the fonts the texts, after the interface the buttons.
Modules whose result is behaviour rather than a value (like gmp) are verified by running the same scenario on
the original and the rebuild, with every message and the state logged and compared (`harness\gmptest.c`).

## Modernisation

| Area | Original | Rebuilt (switchable) |
|---|---|---|
| Architecture | 32-bit | 64-bit |
| Display | not DPI aware, Windows stretches it blurred | DPI aware; window sizes follow the monitor scale (`[Display] DpiScale`) |
| Resolution | chosen in the setup tool, 4:3 | any resolution, widescreen with correct field of view; the 4:3 menus stretch to the full width like the original's at widescreen modes (decided 2026-10-28) |
| Text size | done: `UiScale` (2 by default, asked for on 2026-10-28; 1 = the original) scales the fonts and the message box. Fonts are drawn at their pixel size: the 28-pixel Smash fonts fill 6 % of a 480-line screen but 2 % of a 1440-line one, so text looks tiny at today's resolutions | to examine once the menu shows (user request, 2026-10-28): a text scale by the screen height. The font struct already has a scale factor (+0xc4, 1.0 in the original) that every width, line height and texel step uses. The message box is laid out in pixels too (378 x 146, its frame ends 0.16 of the screen width, which overlap above about 2360 pixels), so a UI scale should cover it |
| Presentation | full screen or window | borderless at the monitor's resolution by default (detected on the first start and saved to `RcCarsRe.ini`, done; the Direct3D 11 swap chain renders at that resolution), window (`Display=window`, the RHW resolution of RCCars.crs), exclusive full screen (later) |
| Renderer | Direct3D 8, fixed-function pipeline | **Direct3D 11**: small shaders emulate the fixed-function states the game uses (texture stages, fog, alpha test, pre-transformed 2D vertices); RTX Remix does not work with it (it needs Direct3D 9) |
| Anti-aliasing | none | done: `AntiAlias` FXAA, MSAA 2x, MSAA 4x (default); DLSS / DLAA later (needs the 3D pass's depth and motion vectors) |
| Frame rate | timer thread, fixed fps | vertical sync, selectable fps limit |
| Input | DirectInput 8 | kept, plus XInput controllers |
| Sound | DirectSound 8 | kept (works on Windows 10/11) |
| Network | DirectPlay 8 (needs an optional Windows feature) | later on UDP, with the game's protocol |
| Files | writes into the game folder | the user folder when the game folder is not writable |
| Checks | machine-binding check (the game never runs it) | none |
| Intro | plays at every start (`AutoRunIntro` 0 skips it; `-dev` skips the main menu too) | `-novid` on the command line: straight to the main menu (asked for 2026-11-11, for development) |

Modern settings go into `RcCarsRe.ini` next to the exe; the original files (`RCCars.crs`, `Config.gm`) are read
by the rebuilt exe the same way as by the original.

```
[Display]
Display=borderless      window | borderless | fullscreen (exclusive full screen later; borderless until then)
Width=2560              game resolution; the first start writes the primary monitor's
Height=1440
DpiScale=1              window sizes follow the monitor DPI (0 = the original pixel sizes)
UiScale=2               text and the menus' pixel-sized parts this many times larger (1 = the original)
TexQual=0               the texture folders' quality: 0 high (Textures.1 first), 1 medium, 2 low; -1 = the game's
                        Video/VIDEO_TexQual (the DVD install's RCCars.crs has 2, low: 128-pixel car textures)
TexThreads=auto         the mods' textures decoded on every logical processor at a map's load (1 = the original's one
                        by one, a number = that many threads; 2026-12-03, src\modern\texpar.c)
ShowFps=1               the frame rate and frame time at the top right (0 = off)
ShowVersion=1           RcCarsRe's version faint at the menus' bottom left (0 = off, the original; 2026-11-21)
AntiAlias=msaa4         off (the original) | fxaa | msaa2 | msaa4; later also a row on the Options screen's
                        Advanced video tab (asked for 2026-11-11), DLSS / DLAA after the 3D draw path
```
