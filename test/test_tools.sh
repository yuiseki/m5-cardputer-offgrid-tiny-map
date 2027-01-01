#!/usr/bin/env bash
# The scripts in tools/, on files in a temp directory. Nothing here needs root,
# a card, or the network, and no block device is ever opened.
set -u
cd "$(dirname "$0")/.."
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
checks=0 fails=0
ok()   { checks=$((checks + 1)); if ! eval "$2"; then fails=$((fails + 1)); echo "  NG $1"; fi; }
# run <expected exit: 0 or fail> <description> <command...>; output in $T/out
run()  { local want="$1" what="$2" rc=0; shift 2; "$@" > "$T/out" 2>&1 || rc=$?
         checks=$((checks + 1))
         if { [ "$want" = 0 ] && [ "$rc" != 0 ]; } || { [ "$want" = fail ] && [ "$rc" = 0 ]; }; then
           fails=$((fails + 1)); echo "  NG $what (exit $rc)"; sed 's/^/     /' "$T/out" | tail -5; fi; }
said() { ok "says: $1" "grep -qF -- '$1' '$T/out'"; }

# ---- Everything parses ----
for s in tools/*.sh test/*.sh; do run 0 "bash -n $s" bash -n "$s"; done
for p in tools/*.py; do run 0 "compiles: $p" python3 -c "import ast,sys; ast.parse(open(sys.argv[1]).read())" "$p"; done

# ---- gen-map-defaults.py ----
# The committed header must be what maps.txt generates: the firmware is built from
# the header, and a pull request usually touches only maps.txt.
mkdir -p "$T/repo/tools" "$T/repo/src"
cp tools/gen-map-defaults.py "$T/repo/tools/"; cp maps.txt "$T/repo/"
run 0 "generates" python3 "$T/repo/tools/gen-map-defaults.py"
ok "src/map_defaults.h matches maps.txt (run tools/gen-map-defaults.py)" 'cmp -s "$T/repo/src/map_defaults.h" src/map_defaults.h'
run 0 "second run changes nothing" python3 "$T/repo/tools/gen-map-defaults.py"; said "up to date"
gen() { printf "$1" > "$T/repo/maps.txt"; run "$2" "maps.txt: $3" python3 "$T/repo/tools/gen-map-defaults.py"; }
gen 'http://a/{z}/{x}.png\n# maps-version: 1\n' fail "a URL without {y}"; said "maps.txt:1"
gen 'http://a/{z}/{x}/{y}.png\n' fail "no version"
gen '# maps-version: 1\n' fail "no sources"
gen '# quote " and \\\\ here\nhttp://a/{z}/{x}/{y}.png\n# maps-version: 7\n' 0 "quotes and backslashes"
printf '#include "%s"\n#include <stdio.h>\nint main(){fputs(MAPS_TXT_TEMPLATE,stdout);return MAPS_VERSION==7&&MAP_DEFAULT_N==1?0:1;}\n' "$T/repo/src/map_defaults.h" > "$T/m.cpp"
run 0 "generated header compiles" g++ -std=c++17 -o "$T/m" "$T/m.cpp"
ok "and holds maps.txt byte for byte" '"$T/m" > "$T/m.txt" && cmp -s "$T/m.txt" "$T/repo/maps.txt"'

# ---- split-pmtiles.sh, with 4 KiB chunks ----
split() { CHUNK_BITS=12 tools/split-pmtiles.sh "$@"; }
{ printf 'PMTiles\003'; head -c 18000 /dev/urandom; } > "$T/a.pmtiles"
mkdir "$T/card"
run 0 "dry run" split -n "$T/a.pmtiles" "$T/card"
ok "dry run writes nothing" '[ -z "$(ls -A "$T/card")" ]'
run 0 "split" split "$T/a.pmtiles" "$T/card"; said "all chunks verified"
ok "five chunks" '[ "$(ls "$T/card"/map.pmtiles.0?? | wc -l)" = 5 ]'
ok "chunks join back to the source" 'cat "$T/card"/map.pmtiles.0?? | cmp -s - "$T/a.pmtiles"'
ok "chunk size in src/chunk_map.h is the script default" '[ "$(sed -n "s/.*CHUNK_BITS = \([0-9]*\);.*/\1/p" src/chunk_map.h)" = "$(sed -n "s/^CHUNK_BITS=.*:-\([0-9]*\)}\"/\1/p" tools/split-pmtiles.sh)" ]'
run 0 "rerun" split "$T/a.pmtiles" "$T/card"; said "wrote 0, skipped 5"
truncate -s 100 "$T/card/map.pmtiles.002"
run 0 "resume after an interrupted chunk" split "$T/a.pmtiles" "$T/card"; said "wrote 1, skipped 4"
ok "and it is whole again" 'cat "$T/card"/map.pmtiles.0?? | cmp -s - "$T/a.pmtiles"'
# Right size, wrong bytes: only the readback can see it.
printf 'X' | dd of="$T/card/map.pmtiles.001" bs=1 seek=50 conv=notrunc status=none
printf 'Y' | dd of="$T/card/map.pmtiles.001" bs=1 seek=51 conv=notrunc status=none
# In a translated locale where there is one: sha256sum says FAILED in the user's language.
JA=$(locale -a 2>/dev/null | grep -i '^ja_JP' | head -1)
LC_ALL="${JA:-C}" LANGUAGE= run fail "a damaged chunk is reported" split "$T/a.pmtiles" "$T/card"
ok "and removed" '[ ! -e "$T/card/map.pmtiles.001" ]'
run 0 "so that a rerun repairs it" split "$T/a.pmtiles" "$T/card"
ok "completely" 'cat "$T/card"/map.pmtiles.0?? | cmp -s - "$T/a.pmtiles"'
{ printf 'PMTiles\003'; head -c 8184 /dev/zero; } > "$T/even.pmtiles"; mkdir "$T/even"
run 0 "an exact multiple" split "$T/even.pmtiles" "$T/even"
ok "leaves no empty last chunk" '[ "$(ls "$T/even"/map.pmtiles.0?? | wc -l)" = 2 ]'
echo nope > "$T/bad"; run fail "not a PMTiles file" split "$T/bad" "$T/card"; said "magic"
printf 'PMTiles\002xx' > "$T/v2"; run fail "wrong version" split "$T/v2" "$T/card"; said "version 2"
run fail "missing destination" split "$T/a.pmtiles" "$T/none"
run fail "no arguments" env -u PMTILES tools/split-pmtiles.sh
run 0 "PMTILES from the environment" env PMTILES="$T/a.pmtiles" CHUNK_BITS=12 tools/split-pmtiles.sh -n "$T/card"
run 0 "help" tools/split-pmtiles.sh --help; said "Usage:"

# ---- format-sd-card.sh: only that it refuses ----
run fail "format: no arguments" tools/format-sd-card.sh
run fail "format: a plain file" tools/format-sd-card.sh --expect-size 1 "$T/a.pmtiles"; said "not a block device"
run fail "format: a missing device" tools/format-sd-card.sh --dry-run "$T/none"
run fail "format: an unknown option" tools/format-sd-card.sh --force "$T/none"; said "unknown option"
ok "and the file is untouched" 'cat "$T/card"/map.pmtiles.0?? | cmp -s - "$T/a.pmtiles"'
run 0 "format: help" tools/format-sd-card.sh --help; said "This destroys everything"

# ---- check-header.py ----
printf '\351\003\002\057boot' > "$T/boot.bin"; cp "$T/boot.bin" "$T/same.bin"
printf '\351\003\000\077boot' > "$T/qio.bin"; printf '\000\003\002\057' > "$T/noimg.bin"
run 0 "header kept" python3 tools/check-header.py "$T/boot.bin" "$T/same.bin"
run fail "header rewritten to QIO" python3 tools/check-header.py "$T/boot.bin" "$T/qio.bin"; said "will not boot"
run fail "not an ESP image" python3 tools/check-header.py "$T/noimg.bin" "$T/noimg.bin"
run fail "usage" python3 tools/check-header.py

# ---- make-places.py: what it writes is read back with the code of the firmware ----
cat > "$T/places.opl" <<'OPL'
n1 v1 x135.5023 y34.6937 Tplace=city,name=大阪市,name:en=Osaka,name:ja-Hira=おおさかし,wikidata=Q35765,population=2750000
n2 v1 x135.4980 y34.7030 Trailway=station,name=梅田,name:ja-Hira=うめだ
n3 v1 x20.2630 y63.8258 Tplace=city,name=Umeå,wikidata=Q25579,population=91000
n4 v1 x11.5754 y48.1371 Tplace=city,name=München,name:en=Munich,name:ja=ミュンヘン,population=1500000
n5 v1 x-89.6440 y39.7990 Tplace=city,name=Springfield,population=114000
n6 v1 x141.3 y43.0 Tplace=quarter,name=北16条西,name:ja-Hira=きた１６じょうにし
n7 v1 x1 y2 Tplace=town,name=No%20%Man%2c%%20%Land
n8 v1 x1 y2 Tnatural=peak,name=Unknown%20%Hill
n9 v1 x1 y2 Tplace=town
n10 v1 x139.7 y35.6 Tplace=suburb,name=ガッツポーズ
OPL
printf 'en\ta\tUmea\t0.55\tQ25579\nen\tr\tUmea_city\t0.10\tQ25579\nen\ta\tOsaka\t0.73\tQ35765\n' | gzip > "$T/importance.gz"
run 0 "places: builds the reader" g++ -std=c++17 -o "$T/ask" test/support/ask_places.cpp src/place_index.cpp
run 0 "places: makes an index" sh -c 'tools/make-places.py "$1/places.idx" --importance "$1/importance.gz" < "$1/places.opl"' sh "$T"; said "2 of them known to Wikipedia"
asks() { "$T/ask" "$T/places.idx" "$1" > "$T/out" 2>&1; }
asks ume;         said "Umea||city"; said "Umeda|"; ok "by importance" '[ "$(sed -n 2p "$T/out" | cut -c3-6)" = Umea ]'
asks oosaka;      said "Osaka|大阪市|city"                      # typed as the kana are written
asks osakashi;    said "Osaka|大阪市|city"
asks munchen;     said "Munich|ミュンヘン|city"
asks kita16;      said "北16条西|quarter"                       # digits inside a reading
asks "no man";    said "No Man, Land||town"                     # escapes of the OPL format
asks gattsupoozu; said "ガッツポーズ|suburb"
asks unknownhill; ok "a hill nobody wrote about is left out" '[ "$(wc -l < "$T/out")" = 1 ]'
asks umeda;       ok "the position survives" 'grep -q "|34.7030|135.4980|" "$T/out"'
run 0 "places: a smaller one" sh -c 'tools/make-places.py "$1/places.idx" --min-score 100 < "$1/places.opl"' sh "$T"
asks umeda;       ok "without the small places" '[ "$(wc -l < "$T/out")" = 1 ]'

if [ "$fails" = 0 ]; then echo "PASS  $checks checks, 0 failures"; else echo "FAIL  $checks checks, $fails failures"; fi
[ "$fails" = 0 ]
