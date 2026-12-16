#!/bin/sh
# Usage: tests/roguelite/run_engine_test.sh [build-dir] [seeds]   (needs a completed CMake build)
set -e
root=$(cd "$(dirname "$0")/../.." && pwd)
build=${1:-build-cmake}
cd "$root/$build"
obj=mm/CMakeFiles/2ship.dir
# Reuse the exact compiler command the game uses
cmd=$(ninja -t commands "$obj/2s2h/Roguelite/Collision.cpp.o" | tail -1 |
    sed "s| -MD -MT [^ ]* -MF [^ ]* -o [^ ]* -c [^ ]*| -I$root/mm/2s2h/Roguelite|")
eval "$cmd -c $root/tests/roguelite/test_engine_collision.cpp -o /tmp/rl_engine_test.o"
g++ -no-pie -o /tmp/rl_engine_test /tmp/rl_engine_test.o \
    "$obj"/2s2h/Roguelite/Collision.cpp.o "$obj"/2s2h/Roguelite/core/*.o \
    "$obj"/src/code/z_bgcheck.c.o "$obj"/src/code/TwoHeadArena.c.o "$obj"/src/code/sys_math3d.c.o \
    "$obj"/src/code/sys_math.c.o "$obj"/src/code/z_lib.c.o -Wl,--unresolved-symbols=ignore-all
/tmp/rl_engine_test "${2:-200}"
