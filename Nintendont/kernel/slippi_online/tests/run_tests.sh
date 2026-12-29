#!/bin/sh
# Builds and runs the slippi_online host unit tests with any C99 compiler:
#   sh run_tests.sh            (uses $CC, default gcc)
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$HERE/.."
OUT="${TMPDIR:-/tmp}/slippi_online_tests"
mkdir -p "$OUT"
FAT="$SRC/../../fatfs"
LOADER="$SRC/../../loader"
# Twice: as a build for Slippi 3.6.4 and as one for the version after it (SO_SLIPPI_NEXT, so_config.h:
# the version reported and the netcode it implies; matchmaking is the WebSocket service's in both).
for NEXT in 0 1; do
# (the second also as a Ranked test build's, SO_RANKED_HOST_TEST: so_config_test_build; the first as a release's)
RANKED_TEST=
if [ $NEXT = 1 ]; then RANKED_TEST=-DSO_RANKED_HOST_TEST; fi
${CC:-gcc} -std=gnu99 -O1 -g -Wall -Wextra -Wno-unused-parameter -Werror -DSO_LOGFILE_TEST -DENET_IOS -DSO_SLIPPI_NEXT=$NEXT $RANKED_TEST \
	-fsanitize=undefined -fsanitize-trap=undefined -pthread \
	-I"$HERE/shim" -I"$HERE" -I"$SRC" -I"$SRC/enet/include" -I"$SRC/../../loader/include" \
	"$HERE/test_main.c" "$HERE/test_mq.c" "$HERE/test_netplay.c" "$HERE/test_next.c" "$HERE/test_suggest.c" "$HERE/test_ranked.c" "$HERE/test_disc.c" "$HERE/host_platform.c" "$HERE/test_np_ranked.c" "$HERE/test_report.c" "$HERE/test_http.c" "$HERE/test_rank.c" "$HERE/test_replay.c" "$HERE/test_exi_ranked.c" "$HERE/inflate.c" "$HERE/test_iso_cache.c" "$HERE/test_ranked_job.c" \
	"$SRC/so_util.c" "$SRC/so_json.c" "$SRC/so_alloc.c" "$SRC/so_config.c" "$SRC/so_pads.c" "$SRC/so_mm_msg.c" "$SRC/so_text.c" "$SRC/so_files.c" "$SRC/so_logfile.c" "$SRC/so_mq.c" "$SRC/so_sched.c" "$SRC/so_stun.c" "$SRC/so_suggest.c" "$SRC/so_ranked.c" "$SRC/so_ws_frame.c" "$SRC/so_disc.c" "$SRC/so_np_ranked.c" "$SRC/so_report.c" "$SRC/so_http.c" "$SRC/so_ws.c" "$SRC/so_rank.c" "$SRC/so_ranked_day.c" "$SRC/so_gzip.c" "$SRC/so_replay_reader.c" "$SRC/so_ranked_replay.c" "$SRC/so_ranked_upload.c" "$SRC/so_exi_ranked.c" "$SRC/so_ranked_send.c" \
	-o "$OUT/test_main$NEXT" 2>&1
echo "== SO_SLIPPI_NEXT=$NEXT"
"$OUT/test_main$NEXT"
done
# The kernel's replay ring (SlippiMemory.c), from a copy beside its stand-in headers (tests/slipmem)
mkdir -p "$OUT/slipmem/slippi_online"
cp "$HERE/slipmem/"*.h "$SRC/../SlippiMemory.c" "$SRC/../SlippiMemory.h" "$OUT/slipmem/"
cp "$SRC/so_replay_reader.h" "$OUT/slipmem/slippi_online/"
${CC:-gcc} -std=gnu99 -O1 -g -Wall -Wextra -Wno-unused-parameter -Werror -fsanitize=undefined -fsanitize-trap=undefined \
	-fno-sanitize=shift-base `# (updateMetadata's frame number: u8 << 24, as the ARM build does)` \
	-I"$OUT/slipmem" -I"$HERE/shim" "$HERE/test_slipmem.c" "$OUT/slipmem/SlippiMemory.c" "$SRC/so_replay_reader.c" \
	-o "$OUT/test_slipmem" 2>&1
echo "== SlippiMemory.c"
"$OUT/test_slipmem"
# The loader's deleting of Ranked's old replay files (loader/source/ranked_legacy.c) on FatFS in the loader's
# configuration (__PPC__), over a RAM disk (tests/fat): built as the embedded code it is (tests/fat/ff_integer.h)
mkdir -p "$OUT/ppc"
for F in "$FAT/ff.c" "$FAT/option/ccsbcs.c" "$HERE/fat/host_fat.c" "$LOADER/source/ranked_legacy.c"; do
	${CC:-gcc} -std=gnu99 -O1 -g -w -D__PPC__ -include "$HERE/fat/ff_integer.h" -I"$FAT" -I"$HERE/shim" -I"$LOADER/include" -c "$F" -o "$OUT/ppc/$(basename "$F" .c).o"
done
${CC:-gcc} -std=gnu99 -O1 -g -Wall -Wextra -Werror -I"$HERE/shim" -I"$HERE" -I"$LOADER/include" "$HERE/test_legacy_ppc.c" \
	"$OUT/ppc/ff.o" "$OUT/ppc/ccsbcs.o" "$OUT/ppc/host_fat.o" "$OUT/ppc/ranked_legacy.o" -o "$OUT/test_legacy_ppc" 2>&1
echo "== ranked_legacy.c, the loader's FatFS"
"$OUT/test_legacy_ppc"
