# Plays the badge's DOOM on the PC. Started by ../build.sh test, needs clang and 32-bit C libraries (gcc-multilib).
# Screenshots (.ppm) and the sound (.wav) land in out/test/<name>/. HOSTFLAGS: more compiler and linker options.
set -euo pipefail
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd); SRC=$W/engine; O=$W/hostobj; T=$OUT/test; DAT=$OUT/doom.dat
[ -f "$SRC/doom_tune.c" ] && [ -f "$DAT" ] || { echo "run ./build.sh data first"; exit 1; }
rm -rf "$O" "$T"; mkdir -p "$O" "$T"; cd "$SRC"
CC=${CC:-clang}
F="-m32 -O2 -g -fno-common -fwrapv -fsigned-char -std=gnu11 -w ${HOSTFLAGS:-}"
CHECK="-fsanitize=bounds,null,integer-divide-by-zero,unreachable,return -fsanitize-trap=all"
E="-ffreestanding -DDMC_FW -DDMC_HASHORDER -DDMC_SINE_L1 -DOVL_RESIDENT -DRC_SETS=256 -DMS_AUTOSTART_EP=1 -DMS_AUTOSTART_MAP=1 -DMS_AUTOSTART_SKILL=2 -DMS_BLOCKS=10"
for d in . engine port/data port/render port/obj port/game port/math port/ovl platform platform/apps controller/rc-n1 tests/lockstep gen engine/stub/include; do E="$E -I$d"; done
export CC F CHECK E O
xargs -P "$JOBS" -I{} sh -c '$CC $F $CHECK $E -c {} -o "$O/$(echo {} | tr / _).o"' < sources.txt
{ printf '#include "doom_port.h"\n#include "onelevel.h"\n'; cat "$HERE/hurt.c"; } > "$O/hurt.c"
$CC $F $E -c "$O/hurt.c" -o "$O/hurt.o"
$CC $F -I. -c "$HERE/host.c" -o "$O/host.o"
$CC $F "$O"/*.o -Wl,--gc-sections -o "$O/doomhost"

play() { # name, data, script or seed, game milliseconds
    mkdir -p "$T/$1"; local rc=0 want=0
    case $1 in bad_*) want=7 ;; esac        # damaged data must end on the error screen
    timeout 90 "$O/doomhost" "$2" "$T/$1" "$3" "$4" > "$T/$1/log" 2>&1 || rc=$?
    echo "$1: exit $rc, $(tail -1 "$T/$1/log" | cut -c1-150)"; [ $rc = $want ]
}
export -f play; export T DAT HERE
python3 - "$DAT" "$T" <<'P'
import random, sys
d = open(sys.argv[1], "rb").read()
w = lambda n, b: open(f"{sys.argv[2]}/{n}.dat", "wb").write(b)
w("bad_empty", b"\xff" * len(d)); w("bad_half", d[:len(d) // 2] + b"\xff" * (len(d) - len(d) // 2))
e = bytearray(d); e[random.Random(5).randrange(4096, len(d) - 4096)] ^= 4; w("bad_bit", e)
P
{ for t in play1:14000 end:13000 die:14000 new:8000 opt:9000 mus:13000; do echo "${t%:*} $DAT $HERE/${t%:*}.txt ${t#*:}"; done
  for i in $(seq 1 "${1:-12}"); do echo "random$i $DAT $i 300000"; done
  for b in empty half bit; do echo "bad_$b $T/bad_$b.dat 7 20000"; done
} | xargs -P "$JOBS" -L1 bash -c 'play "$@"' _ | sort -V || { echo "SOME TESTS FAILED, see out/test"; exit 1; }
for b in empty half bit; do grep -q 'GAME DATA' "$T/bad_$b/log" || { echo "FAILED: damaged data ($b) was not noticed"; exit 1; }; done
echo "ALL OK"
