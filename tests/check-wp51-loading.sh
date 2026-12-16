#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
root="$(cd -- "$(dirname -- "$0")/.." && pwd)"
cd "$root"
build="${1:-build/linux-x86-64/Debug}"
scratch="$(mktemp -d)"
trap 'rm -rf -- "$scratch"' EXIT

mkdir -p "$scratch/lv2" "$scratch/cache"
cp -r tests/fixtures/lv2-effect.lv2 "$scratch/lv2/"
cat >> "$scratch/lv2/lv2-effect.lv2/effect.ttl" << 'EOF'

<urn:zeroacid:test:broken-effect> a lv2:Plugin ;
    doap:name "Broken Effect Fixture" ;
    lv2:port
        [ a lv2:InputPort, lv2:AudioPort ; lv2:index 0 ; lv2:symbol "in" ; lv2:name "In" ],
        [ a lv2:OutputPort, lv2:AudioPort ; lv2:index 1 ; lv2:symbol "out" ; lv2:name "Out" ] .
EOF
cat >> "$scratch/lv2/lv2-effect.lv2/manifest.ttl" << 'EOF'
<urn:zeroacid:test:broken-effect> a lv2:Plugin ; lv2:binary <fixture.so> ; rdfs:seeAlso <effect.ttl> .
EOF

read -r -a lv2_cflags <<< "$(pkg-config --cflags lv2)"
read -r -a lv2_libs <<< "$(pkg-config --libs lilv-0)"
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -fPIC -shared "${lv2_cflags[@]}" \
    tests/lv2-effect-fixture.c -o "$scratch/lv2/lv2-effect.lv2/fixture.so"

"${CXX:-c++}" -std=c++17 -O2 -Wall -Wextra -Werror -Isrc/model -Ithird_party/miniacid/src/dsp -Ithird_party/miniacid \
    -Ithird_party/schwung-6w6/src/dsp -Ithird_party/schwung-8w8/src/dsp -Ithird_party/schwung-9w9/src/dsp \
    tests/wp51-lv2-loading.cpp "$build/lib0lab_model.a" "$build/libzeroacid_drums.a" \
    "$build/libzeroacid_amy.a" "$build/libschwung_6w6.a" "$build/libschwung_8w8.a" \
    "$build/libschwung_9w9.a" "$build/libminiacid_engine.a" "$build/libzeroacid_lv2.a" \
    "${lv2_libs[@]}" -lm -pthread -o "$scratch/wp51-test"

export XDG_CACHE_HOME="$scratch/cache"
export LV2_PATH="$scratch/lv2"

# 1. Cold cache scan
"$scratch/wp51-test" --check-cache "urn:zeroacid:test:added-effect" "" 0 0

# 2. Warm cache hit (must be ready immediately from cache)
"$scratch/wp51-test" --check-cache "urn:zeroacid:test:added-effect" "" 0 1

# 3. Incremental bundle addition: add a brand-new bundle and verify detection
mkdir -p "$scratch/lv2/added-effect.lv2"
cp "$scratch/lv2/lv2-effect.lv2/fixture.so" "$scratch/lv2/added-effect.lv2/fixture.so"
cat > "$scratch/lv2/added-effect.lv2/manifest.ttl" << 'EOF'
@prefix lv2: <http://lv2plug.in/ns/lv2core#> .
@prefix rdfs: <http://www.w3.org/2000/01/rdf-schema#> .
<urn:zeroacid:test:added-effect> a lv2:Plugin ; lv2:binary <fixture.so> ; rdfs:seeAlso <added.ttl> .
EOF
cat > "$scratch/lv2/added-effect.lv2/added.ttl" << 'EOF'
@prefix doap: <http://usefulinc.com/ns/doap#> .
@prefix lv2: <http://lv2plug.in/ns/lv2core#> .
<urn:zeroacid:test:added-effect> a lv2:Plugin ;
    doap:name "Added Effect v1" ;
    lv2:port
        [ a lv2:InputPort, lv2:AudioPort ; lv2:index 0 ; lv2:symbol "in" ; lv2:name "In" ],
        [ a lv2:OutputPort, lv2:AudioPort ; lv2:index 1 ; lv2:symbol "out" ; lv2:name "Out" ] .
EOF
"$scratch/wp51-test" --check-cache "urn:zeroacid:test:added-effect" "Added Effect v1" 1 0

# 4. Warm hit after addition
"$scratch/wp51-test" --check-cache "urn:zeroacid:test:added-effect" "Added Effect v1" 1 1

# 5. Modify existing bundle .ttl in place: stale-cache invalidation for that bundle
cat > "$scratch/lv2/added-effect.lv2/added.ttl" << 'EOF'
@prefix doap: <http://usefulinc.com/ns/doap#> .
@prefix lv2: <http://lv2plug.in/ns/lv2core#> .
<urn:zeroacid:test:added-effect> a lv2:Plugin ;
    doap:name "Added Effect v2 Updated" ;
    lv2:port
        [ a lv2:InputPort, lv2:AudioPort ; lv2:index 0 ; lv2:symbol "in" ; lv2:name "In" ],
        [ a lv2:OutputPort, lv2:AudioPort ; lv2:index 1 ; lv2:symbol "out" ; lv2:name "Out" ] .
EOF
"$scratch/wp51-test" --check-cache "urn:zeroacid:test:added-effect" "Added Effect v2 Updated" 1 0

# 6. Remove bundle: verify immediate removal & cache pruning
rm -rf "$scratch/lv2/added-effect.lv2"
"$scratch/wp51-test" --check-cache "urn:zeroacid:test:added-effect" "" 0 1

# 7. Corrupt cache resilience
printf 'CORRUPT_CACHE_DATA' > "$scratch/cache/0lab/lv2-catalog-v1.dat"
"$scratch/wp51-test" --check-cache "urn:zeroacid:test:added-effect" "" 0 0

# 8. Background startup warmup concurrency + pointer stability (fresh cold cache)
rm -rf "$scratch/cache/0lab"
"$scratch/wp51-test" --warmup

# 9. Multi-phase progress, cancel atomicity, broken/missing LV2, and off-lock SampleStage
"$scratch/wp51-test" --atomicity "$scratch"

echo "WP 5.1 LV2 catalog cache, warmup, off-lock sample staging, and progress tests passed"
