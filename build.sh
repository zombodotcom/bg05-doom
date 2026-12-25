#!/usr/bin/env bash
# Builds DOOM for the BG05 badge from public sources. Linux or WSL, x86-64. See README.md.
#   ./build.sh fetch      download everything (about 2 GB, checksums and commits are pinned)
#   ./build.sh data       convert the level and import the engine -> out/doom.dat
#   ./build.sh test       play the game on the PC with scripted fingers (optional)
#   ./build.sh firmware   build the badge firmware -> out/bg05-doom.ufw
#   ./build.sh            fetch, data and firmware
# WORK=dir   where the downloads and build trees go (default: work/)
# JOBS=n     parallel compile jobs
# STOCK=file a 2 MiB dump of your own badge's stock V35924 flash; adds checks against it (optional)
set -euo pipefail
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
W=${WORK:-$HERE/work}; OUT=$HERE/out; JOBS=${JOBS:-$(nproc)}
mkdir -p "$W/dl" "$OUT"; W=$(cd "$W" && pwd)
SDKREPO=$W/ecats/tools/community-re/jieli-sdks/e_badge_707_sdk_200; SDK=$SDKREPO/SDK
CONV=$W/dmc100/build/badge
export GIT_TERMINAL_PROMPT=0

die() { echo "STOPPED: $*" >&2; exit 1; }

download() { # file url sha256
    [ -f "$W/dl/$1" ] || { curl -fsSL --retry 3 -o "$W/dl/$1.part" "$2" && mv "$W/dl/$1.part" "$W/dl/$1"; }
    echo "$3  $W/dl/$1" | sha256sum -c --quiet - || die "$1 is not the expected file"
}
checkout() { # dir url commit
    if [ ! -d "$W/$1/.git" ]; then git init -q "$W/$1"; git -C "$W/$1" remote add origin "$2"; fi
    if [ "$(git -C "$W/$1" rev-parse -q --verify HEAD || true)" != "$3" ]; then
        git -C "$W/$1" fetch -q --depth 1 origin "$3"; git -C "$W/$1" checkout -q -f "$3"
    fi
}
unpack() { # archive dir
    [ -f "$W/$2/.done" ] || { mkdir -p "$W/$2"; tar -xJf "$W/dl/$1" -C "$W/$2" --strip-components=1; touch "$W/$2/.done"; }
}

fetch() {
    local jl=https://jl-update.oss-cn-shenzhen.aliyuncs.com tc=jieli-linux-toolchains-20250805.1.tar.xz \
          pb=jieli-linux-post-build-tools-20260908.1.tar.xz pids=() p
    ( download $tc $jl/$tc f686586bcfb45e0f0bb27fd2b39c7a7f313cb4f0e88a66a14da621ffa8225958; unpack $tc toolchain; echo "ok: compiler" ) & pids+=($!)
    ( download $pb $jl/$pb db95ce04689f39ef2b74775fbb722330a2f7a8d4d99a57204184bb5791fec52c; unpack $pb postbuild; echo "ok: packaging tools" ) & pids+=($!)
    ( checkout ecats https://github.com/ElectronicCats/jieli-ble-badge-research 45c0e96251141b14597fbc23ebf7bab168a94ceb
      [ -f "$SDK/Makefile" ] || git -C "$W/ecats" submodule --quiet update --init --depth 1 "${SDKREPO#"$W/ecats/"}"
      echo "ok: badge firmware and JieLi SDK" ) & pids+=($!)
    ( checkout dmc100 https://github.com/ArturBieniek4/DMC100-Doom 0cdc78eb66cdddacc43112d5f79c258c4a5440b7; echo "ok: level converter" ) & pids+=($!)
    ( checkout usbdoom https://github.com/atc1441/USB-Flash-Drive-DOOM-MOVESPEED-MSSU10 e277212ed96b49f01418a80a906f9041149e377d
      echo "1d7d43be501e67d927e415e0b8f3e29c3bf33075e859721816f652a526cac771  $W/usbdoom/wad/DOOM1.WAD" | sha256sum -c --quiet -; echo "ok: engine" ) & pids+=($!)
    ( download squashware.zip https://github.com/fragglet/squashware/releases/download/squashware-1.3/squashware-1lev-1.3.zip \
          b928f61459d6f37f54368e7012cf870787633a7f588f41be88f3fefb213d8fab
      python3 -c 'import sys,zipfile; z=zipfile.ZipFile(sys.argv[1]); open(sys.argv[2],"wb").write(z.read("newdoom1_1lev.wad"))' "$W/dl/squashware.zip" "$W/level.wad"
      echo "16adfba97be4f781533753d5a9fd3a9be2718131fc17c2fdeccc3f824a57ac26  $W/level.wad" | sha256sum -c --quiet -; echo "ok: level" ) & pids+=($!)
    for p in "${pids[@]}"; do wait "$p" || die "a download failed; run it again, finished parts are kept"; done
}

data() {
    [ -f "$W/level.wad" ] || die "run ./build.sh fetch first"
    python3 "$HERE/doom/add_pack.py" "$W/dmc100/tools/conv/pack.py"
    make -C "$W/dmc100" -j"$JOBS" IWAD="$W/level.wad" BUILD=build/badge CONV_PACKS=BADGE packs > "$OUT/data.log" 2>&1 \
        || { tail -20 "$OUT/data.log"; die "the level converter failed"; }
    python3 "$HERE/doom/import_doom.py" "$W/usbdoom/src/doom" "$CONV/gen" "$W/engine"
    python3 "$HERE/doom/gen_sounds.py" "$W/level.wad" "$W/engine/engine/sounds.h" "$W/engine/doom_sounds.c"
    python3 "$HERE/doom/gen_music.py" "$W/usbdoom/wad/DOOM1.WAD" D_E1M1 "$W/engine/doom_tune.c"
    printf 'doom_sounds.c\ndoom_tune.c\n' >> "$W/engine/sources.txt"
    cp "$CONV/packs/BADGE/DOOM.DAT" "$OUT/doom.dat"
    echo "game data: out/doom.dat, $(stat -c %s "$OUT/doom.dat") bytes"
}

firmware() {
    [ -f "$W/engine/doom_tune.c" ] || die "run ./build.sh data first"
    if [ ! -f "$W/.patched" ]; then             # always from clean sources, so that a broken run cannot leave half an edit
        git -C "$W/ecats" checkout -q -f . ; git -C "$SDKREPO" checkout -q -f . ; git -C "$SDKREPO" clean -fdxq
        python3 "$HERE/firmware/port_bg05.py" "$W/ecats"
        git -C "$SDKREPO" apply --whitespace=nowarn "$W/ecats/patches/badge/badge-menu.patch"
        sed -i "s#/opt/jieli/pi32v2/bin#$W/toolchain/pi32v2/bin#" "$SDK/Makefile"
        mkdir -p "$SDK/tools/linux"
        install -m755 "$W"/postbuild/{isd_download,ufw_maker,fw_add,packres,json_to_res,fat_comm,remove_tailing_zeros} "$SDK/tools/linux/"
        for s in shrink_lock_image trim_menu trim_audio; do python3 "$HERE/firmware/$s.py" "$SDK"; done
        touch "$W/.patched"
    fi
    python3 "$HERE/firmware/apply_doom.py" "$SDK" "$W/engine"
    echo "compiling, this takes a few minutes"
    ( cd "$W/ecats" && JL_TC=$W/toolchain/pi32v2 MAKEFLAGS=-j$JOBS bash scripts/build-badge-fw.sh --board bg02 \
        --ota "$OUT/bg05-doom.ufw" ${STOCK:+--stock-dump "$(realpath "$STOCK")"} ) > "$OUT/firmware.log" 2>&1 \
        || { grep -aE 'rror|undefined|FAIL|not fit' "$OUT/firmware.log" | head -20; tail -5 "$OUT/firmware.log"; rm -f "$OUT/bg05-doom.ufw"; die "see out/firmware.log"; }
    cp "$SDK/cpu/br35/tools/app.bin" "$OUT/app.bin"
    echo "firmware: out/bg05-doom.ufw, $(stat -c %s "$OUT/bg05-doom.ufw") bytes; app $(stat -c %s "$OUT/app.bin") of 983040"
    ( cd "$OUT" && sha256sum bg05-doom.ufw doom.dat app.bin )
}

case ${1:-all} in
    fetch|data|firmware) "$1" ;;
    test) W=$W OUT=$OUT JOBS=$JOBS bash "$HERE/host/test.sh" "${@:2}" ;;
    all) fetch; data; firmware ;;
    *) sed -n 2,11p "$0"; exit 1 ;;
esac
