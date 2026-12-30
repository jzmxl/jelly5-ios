#!/usr/bin/env bash
# Builds Jelly5 for this Linux machine: the same code as the iPhone app, drawn without a window.
set -euo pipefail
R="$(cd "$(dirname "$0")/../.." && pwd)"; O="${OUT:-/tmp/jelly5-host}"; mkdir -p "$O"
PK="$(pkg-config --cflags freetype2 harfbuzz fribidi mpv libcurl openssl)"
INC="-I$R/port -I$R/port/include -I$R/app/src -I$R/app/src/jf -I$R/app/third_party $PK"
DEF="-include $R/port/include/port_version.h -DJELLY5_AV1=1 -D_GNU_SOURCE ${EXTRA:-}"
SRCS=$(cd "$R" && ls app/src/*.c app/src/*.cpp app/src/*/*.cpp app/third_party/cJSON.c app/tests/host/jf_http_curl.cpp port/*.cpp port/host/*.cpp)
OBJS=""; : > "$O/todo"
for f in $SRCS; do o="$O/$(echo "$f" | tr / _).o"; OBJS="$OBJS $o"
  if [[ ! "$o" -nt "$R/$f" || -n "$(find "$R/app/src" "$R/port" -name '*.h' -newer "$o" -print -quit 2>/dev/null)" ]]; then
    std=-std=gnu11; cc=clang; [[ $f == *.cpp ]] && std=-std=c++17 && cc=clang++
    echo "$cc $std -O1 -g -w -Werror=return-type $INC $DEF -c $R/$f -o $o" >> "$O/todo"; fi; done
xargs -P 4 -I{} sh -c '{}' < "$O/todo"
clang++ $OBJS -o "$O/jelly5" $(pkg-config --libs freetype2 harfbuzz fribidi mpv libcurl openssl) -ljpeg -lpng -lwebp -lEGL -lGLESv2 -lpthread
