#!/usr/bin/env bash
# Tests that need neither real hardware nor PlatformIO: g++ and nothing else.
#
#   tools/run-tests.sh                 everything
#   tools/run-tests.sh vtile geo       only test/test_vtile.cpp and test/test_geo.cpp
#   SAN=1 tools/run-tests.sh           with AddressSanitizer and UBSan; any finding fails
#   COVERAGE=1 tools/run-tests.sh      line coverage of src/ at the end
#   STRICT=1 tools/run-tests.sh        a skipped test is a failure (for CI)
#   JOBS=8                             parallel compiles, 4 by default
#
# Two kinds of test:
#   - The pure modules are built with no Arduino headers on the include path, so
#     the build itself proves they have no Arduino dependency.
#   - The rest of src/, main.cpp included, is built unmodified against test/fakes.
#
# What this cannot tell you is whether the board behaves like the fakes. Timing,
# SPI, real Wi-Fi and how the screen looks still need the hardware.
set -eu
cd "$(dirname "$0")/.."

flags="-std=c++17 -Wall -Wextra -Werror -O1 -g ${EXTRA_CXXFLAGS:-}"
if [ "${SAN:-0}" = "1" ]; then
  flags="$flags -fsanitize=address,undefined,float-cast-overflow -fno-sanitize-recover=all -fno-omit-frame-pointer"
fi
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
if [ "${COVERAGE:-0}" = "1" ]; then flags="$flags --coverage -O0"; fi
# test_vtrender dumps a PNG here for visual inspection. Created up front because
# the test treats a missing directory as "no picture this time" rather than as a
# failure, and a run with no picture is harder to review than one with.
mkdir -p shots

# Everything but main.cpp, which support/device.h includes.
device_src=$(ls src/*.cpp | grep -v '^src/main.cpp$' | tr '\n' ' ')
fakes="-Itest/fakes"

# What each test links. The default is the module it is named after; anything
# else is listed here. A test that matches neither is an error, never skipped --
# a test that never runs is worse than no test, because the suite still says PASS.
deps() {
  case "$1" in
    place_lang)   echo "src/place_lang.cpp src/vtile.cpp" ;;
    vtile_names)  echo "src/vtile.cpp" ;;
    vtrender|vtrender_zoom) echo "src/vtrender.cpp src/vtile.cpp src/style_table.cpp" ;;
    style)        echo "src/vtrender.cpp src/vtile.cpp src/style_table.cpp tools/style/compile.cpp tools/style/expr.cpp tools/style/json.cpp" ;;
    pmtiles|pmtiles_model) echo "src/pmtiles.cpp src/inflate.cpp" ;;
    far_offsets)  echo "src/pmtiles.cpp src/inflate.cpp" ;;
    inflate_zlib) echo "src/inflate.cpp -lz" ;;
    png_tile)     echo "src/png_tile.cpp src/inflate.cpp -lz" ;;
    damage)       echo "src/vtile.cpp src/vtrender.cpp src/style_table.cpp src/pmtiles.cpp src/inflate.cpp" ;;
    limits)       echo "src/b64.cpp src/ex_cmd.cpp src/geo.cpp src/gps_smooth.cpp src/map_url.cpp src/nmea.cpp src/power_view.cpp src/track_log.cpp src/wigle.cpp" ;;
    stores)       echo "$fakes -Wno-format-truncation src/maps_store.cpp src/map_url.cpp src/wifi_store.cpp src/wigle_store.cpp src/wigle.cpp" ;;
    sd_source)    echo "$fakes src/chunk_map.cpp src/inflate.cpp" ;;
    # main.cpp truncates into fixed screen lines on purpose, and has a few
    # warnings of its own that only -Wextra on a desktop compiler raises.
    firmware)     echo "$fakes -Wno-error -Wno-extra -Wno-format-truncation -Wno-format-zero-length -Wno-unused-but-set-variable $device_src" ;;
    *)            [ -f "src/$1.cpp" ] && echo "src/$1.cpp" ;;
  esac
}

if [ "$#" -gt 0 ]; then names="$*"; else names=$(ls test/test_*.cpp | sed 's|.*/test_||; s|\.cpp$||'); fi

fail=0 failed="" skipped=""
bad() { fail=1; failed="$failed $1"; }

for n in $names; do
  [ -f "test/test_$n.cpp" ] || { echo "no such test: $n" >&2; exit 2; }
  d=$(deps "$n") || { echo "== $n"; echo "FAIL  no src/$n.cpp, and not listed in deps()"; bad "$n"; continue; }
  while [ "$(jobs -rp | wc -l)" -ge "${JOBS:-4}" ]; do sleep 0.05; done
  mkdir -p "$out/$n.d"
  # shellcheck disable=SC2086
  ( g++ $flags -dumpdir "$out/$n.d/" -o "$out/$n" "test/test_$n.cpp" $d > "$out/$n.log" 2>&1 || rm -f "$out/$n" ) &
done
wait

for n in $names; do
  [ -f "$out/$n.log" ] || continue
  echo "== $n"
  cat "$out/$n.log"
  if [ ! -x "$out/$n" ]; then echo "FAIL  did not compile"; bad "$n"; continue; fi
  rc=0; "$out/$n" || rc=$?
  case "$rc" in
    0)  ;;
    77) skipped="$skipped $n"; if [ "${STRICT:-0}" = "1" ]; then bad "$n"; fi ;;
    *)  bad "$n" ;;
  esac
done

if [ "$#" -eq 0 ]; then
  echo "== tools"
  test/test_tools.sh || bad tools
fi

if [ "${COVERAGE:-0}" = "1" ]; then
  echo "== coverage"
  python3 tools/coverage.py "$out"
fi

echo
if [ -n "$skipped" ]; then echo "skipped:$skipped"; fi
if [ "$fail" = "0" ]; then echo "ALL PASS"; else echo "FAILED:$failed"; fi
exit $fail
