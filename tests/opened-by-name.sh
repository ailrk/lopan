#!/bin/sh
# opened-by-name.sh PROGRAM: SDL opens some libraries by their names while it runs, and does without them, in silence, if they are
# not found: ldd doesn't show them. (Without libdbus it knew no folder dialog, no input method and not whether the desktop is dark.)
# Each name in the SDL that PROGRAM is linked with has to be found where that one looks, or to stand here as left out. For Linux.
set -eu
LC_ALL=C
export LC_ALL
left_out='
libayatana-appindicator3.so libayatana-appindicator3.so.1 libappindicator3.so libappindicator3.so.1  the tray: lopan has no sign there
libgdk-3.so.0 libgtk-3.so.0                                                                          the tray, too
libudev.so.0 libudev.so.1                                                                            game controllers
libsteam_api.so                                                                                      saved games
libGLES_CM.so.1                                                                                      an old name of libGLESv1_CM.so.1
'
sdl=$(ldd "$1" | sed -n 's/.*libSDL3[^ ]* => \([^ ]*\) .*/\1/p')
[ -n "$sdl" ] || { echo "FAIL  $1 is not linked with an SDL3 of its own file"; exit 1; }
where=$(readelf -d "$sdl" | sed -n 's/.*R.*PATH.*\[\(.*\)\]$/\1/p' | tr ':' ' ')
linked=$(readelf -d "$sdl" | sed -n 's/.*(NEEDED).*\[\(.*\)\]$/\1/p; s/.*(SONAME).*\[\(.*\)\]$/\1/p')

found=0 bad=0
for name in $(strings -a "$sdl" | grep -E '^(/[^ ]*/)?lib[A-Za-z0-9_+.-]*\.so(\.[0-9]+)*$' | sort -u); do
    case " $(echo $linked $left_out) " in *" $name "*) continue ;; esac
    at=
    case $name in
    /*) [ ! -e "$name" ] || at=$name ;;
    *) for dir in $where; do [ ! -e "$dir/$name" ] || at=$dir/$name; done ;;
    esac
    if [ -n "$at" ]; then
        found=$((found + 1))
    else
        echo "FAIL  SDL opens $name by its name, and it is not where it looks"
        bad=1
    fi
done
[ "$found" -gt 0 ] || { echo "FAIL  no name was found in $sdl: is this check still right?"; bad=1; }
[ "$bad" = 0 ] && echo "ok    what SDL opens by name is there ($found libraries)"
exit "$bad"
