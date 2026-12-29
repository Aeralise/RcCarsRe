@echo off
rem Builds the Linux version of the rebuilt game, out\linux\RcCarsRe (an x86_64 Linux ELF), cross-compiled here with
rem Zig 0.17.1 (_re\tools\zig, MIT; `zig cc -target x86_64-linux-gnu.2.31`). The sources are build_vulkan.bat's SRC with
rem the SDL3 / POSIX platform files swapped in (tools\build_linux.py has the list); linked against the link-time
rem libSDL3.so.0 of tools\build_sdl3_linux.bat (made first when missing). To run it on Linux / the Steam Deck: copy
rem out\linux\RcCarsRe next to the game data, have SDL3 (libSDL3.so.0) and a Vulkan 1.3 driver; see
rem _re\research\reimpl\linux.md 9. Nothing of it runs on this Windows machine.
setlocal
cd /d "%~dp0"
if not exist out\linux\sdl3\libSDL3.so.0 (
    call tools\build_sdl3_linux.bat || exit /b 1
)
cd /d "%~dp0"
python tools\build_linux.py %* || exit /b 1
rem the Steam Deck package: out\linux\deck\ (exe, launcher, README_DECK.md) and out\linux\rccarsre-deck.tar.gz
python tools\make_deck.py || exit /b 1
