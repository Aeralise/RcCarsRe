#!/bin/sh
# RC Cars (rebuilt) - the Linux / Steam Deck launcher. New code, not part of the original game (2026-11-17).
#
# Starts ./RcCarsRe (next to this script) on the game's data:
#   1. the folder given in RCCARS_DATA, or as the first argument (if it is a folder),
#   2. this script's own folder or its parent, when the game data is there,
#   3. the RC Cars folder of a Steam library (steamapps/common/RCCars: the libraries listed in Steam's
#      libraryfolders.vdf, the default one, and SD cards under /run/media).
# The game's data is only read (the Steam folder stays untouched): the settings (RcCarsRe.ini), the log
# (game_dbg.log) and the saves (Saves/) are written next to the RcCarsRe executable.
# On the first start this script writes Steam Deck defaults into that RcCarsRe.ini (only when it is missing):
# Vulkan, borderless at 1280 x 800, the pads on, UiScale auto, lighter graphics (FXAA, no SSAO / point lights).
# Delete (or rename) the file to get them again; an ini copied from Windows is never rewritten.
# SDL3: libSDL3.so.0 next to RcCarsRe is used first; else the system's / the Steam Linux Runtime's.
# Every other argument goes to the game (e.g. -novid to skip the intro video).

HERE=$(cd "$(dirname "$0")" && pwd)
EXE="$HERE/RcCarsRe"

has_data() {
    [ -f "$1/RCCars.crs" ] || [ -f "$1/Config.gm" ] || [ -f "$1/config.gm" ]
}

GAMEDIR=""
if [ -n "$RCCARS_DATA" ] && has_data "$RCCARS_DATA"; then
    GAMEDIR="$RCCARS_DATA"
elif [ -n "$1" ] && [ -d "$1" ] && has_data "$1"; then
    GAMEDIR="$1"
    shift
elif has_data "$HERE"; then
    GAMEDIR="$HERE"
elif has_data "$HERE/.."; then
    GAMEDIR=$(cd "$HERE/.." && pwd)
else
    for vdf in "$HOME/.local/share/Steam/steamapps/libraryfolders.vdf" \
               "$HOME/.steam/steam/steamapps/libraryfolders.vdf" \
               "$HOME/.steam/root/steamapps/libraryfolders.vdf"; do
        [ -f "$vdf" ] || continue
        for lib in $(sed -n 's/^[[:space:]]*"path"[[:space:]]*"\(.*\)"[[:space:]]*$/\1/p' "$vdf" | tr ' ' '\001'); do
            lib=$(printf '%s' "$lib" | tr '\001' ' ')
            if has_data "$lib/steamapps/common/RCCars"; then
                GAMEDIR="$lib/steamapps/common/RCCars"
                break 2
            fi
        done
    done
    if [ -z "$GAMEDIR" ]; then
        for d in "$HOME/.local/share/Steam/steamapps/common/RCCars" /run/media/*/steamapps/common/RCCars \
                 /run/media/*/*/steamapps/common/RCCars; do
            if has_data "$d"; then
                GAMEDIR="$d"
                break
            fi
        done
    fi
fi

if [ -z "$GAMEDIR" ]; then
    echo "rccarsre.sh: the RC Cars game data was not found." >&2
    echo "Install RC Cars in Steam, or give its folder: RCCARS_DATA=/path/to/RCCars $0" >&2
    exit 1
fi
if [ ! -x "$EXE" ]; then
    chmod +x "$EXE" 2>/dev/null
fi

INI="$HERE/RcCarsRe.ini"
if [ ! -f "$INI" ]; then
    # the Steam Deck's defaults in the ini's sections (2026-11-17 layout: [Graphics], [VR], [Modern]; the rest of
    # the keys is added by the game with its own defaults). Lighter than the Windows defaults: FXAA instead of MSAA,
    # no SSAO, no point lights, the original's shadows / reflections, no water pass.
    printf '%s\r\n' '[Graphics]' 'Renderer=vulkan' 'Display=borderless' 'Width=1280' 'Height=800' 'UiScale=auto' \
        'DpiScale=0' 'VSync=on' 'FpsLimit=off' 'ShowFps=0' 'AntiAlias=fxaa' 'SSAO=0' 'PointLights=0' \
        'Shadows=original' 'Reflections=original' 'WaterFx=0' \
        '[VR]' 'Vr=0' \
        '[Modern]' 'Gamepad=1' 'Language=english' > "$INI"
fi
# an ini copied from Windows is kept as it is; the game logs a hint line about it (game_dbg.log)

if [ -f "$HERE/libSDL3.so.0" ]; then
    LD_LIBRARY_PATH="$HERE${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
    export LD_LIBRARY_PATH
fi

echo "rccarsre.sh: game data $GAMEDIR" >&2
# the game's own and the libraries' stderr (Mesa / RADV, SDL, an assert's text, the crash handler's copy of its
# report) into rccarsre_stderr.log next to the exe - Steam's game mode shows no terminal; the previous run's is kept
# as rccarsre_stderr.old.log
if [ -f "$HERE/rccarsre_stderr.log" ]; then
    mv -f "$HERE/rccarsre_stderr.log" "$HERE/rccarsre_stderr.old.log" 2>/dev/null
fi
exec "$EXE" -gamedir "$GAMEDIR" "$@" 2>"$HERE/rccarsre_stderr.log"
