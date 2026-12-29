#!/bin/sh
# Builds the PC test versions of the Wii client (Win32; any MinGW gcc):
#   sh build.sh   -> $OUT/so_pc_selftest.exe (the self-test)
#                    $OUT/so_pc_game.exe     (fake Melee driving the EXI device)
#                    $OUT/so_pc_opponent.exe (an opponent to play the Wii by hand)
#                    $OUT/so_pc_lobby_mm.exe (the test matchmaking server: Slippi's WebSocket service and 3.6.4's
#                                             ENet one for the 3DS fork's fake peer; lobbies, a version turned away
#                                             (test_online_gates.py), dummy Ranked scenarios (tools/test_ranked_mm.py))
#                    $OUT/so_pc_http.exe     (so_http.c against local fakes: tools/test_ranked_http.py)
#                    $OUT/so_pc_ranked.exe   (fake Melee playing Ranked sets as a test build: tools/test_ranked_sets.py)
# (default OUT: a build dir under TMPDIR)
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$HERE/../.."
OUT="${OUT:-${TMPDIR:-/tmp}/slippi_online_pc}"
mkdir -p "$OUT"
# BearSSL for this PC (so_tls.c): python tools/build_bearssl.py --host --cc "$CC" [--ar ...]
ROOT="$SRC/../../.."
BEAR="$ROOT/build/bearssl/host/libbearssl.a"
[ -f "$BEAR" ] || { echo "no $BEAR: run tools/build_bearssl.py --host first" >&2; exit 1; }
build() {
	main="$1"
	exe="$2"
	${CC:-gcc} -std=gnu99 -O2 -g -Wall -Wno-unused-parameter -DENET_IOS -DSO_SELFTEST=1 $3 \
		-I"$HERE" -I"$HERE/../shim" -I"$SRC" -I"$SRC/enet/include" -I"$ROOT/Nintendont/loader/extlibs/include" \
		"$main" "$HERE/so_platform_win32.c" "$HERE/so_socket_win32.c" "$HERE/so_tcp_win32.c" "$HERE/pc_ws_server.c" \
		"$SRC/so_tls.c" "$SRC/so_http.c" "$SRC/so_ws.c" "$SRC/so_ws_frame.c" "$SRC/so_stun.c" "$SRC/so_stun_io.c" "$SRC/so_suggest.c" "$SRC/so_np_ranked.c" "$SRC/so_mm_ws.c" \
		"$SRC/so_util.c" "$SRC/so_alloc.c" "$SRC/so_json.c" "$SRC/so_config.c" "$SRC/so_pads.c" \
		"$SRC/so_mm_msg.c" "$SRC/so_netplay.c" "$SRC/so_client.c" "$SRC/so_selftest.c" "$SRC/so_sched.c" \
		"$SRC/so_diag.c" "$SRC/so_exi.c" "$SRC/so_exi_ranked.c" "$SRC/so_ranked.c" "$SRC/so_report.c" "$SRC/so_rank.c" \
		"$SRC/so_ranked_replay.c" "$SRC/so_ranked_upload.c" "$SRC/so_replay_reader.c" "$SRC/so_gzip.c" "$SRC/so_disc.c" "$SRC/so_ranked_send.c" "$SRC/so_ranked_job.c" "$SRC/so_text.c" "$SRC/so_files.c" "$SRC/so_logfile.c" "$SRC/so_mq.c" \
		"$SRC"/enet/*.c "$BEAR" \
		-lws2_32 -lwinmm -o "$exe"
	echo "$exe"
}
build "$HERE/pc_main.c" "$OUT/so_pc_selftest.exe"
build "$HERE/pc_game.c" "$OUT/so_pc_game.exe"
build "$HERE/pc_opponent.c" "$OUT/so_pc_opponent.exe"
build "$HERE/pc_lobby_mm.c" "$OUT/so_pc_lobby_mm.exe"
build "$HERE/pc_http.c" "$OUT/so_pc_http.exe"
# (fake Melee as a Ranked test build's kernel: so_config_test_build, for tools/test_ranked_sets.py; so_pc_game.exe
# is a release's, which refuses Ranked)
build "$HERE/pc_game.c" "$OUT/so_pc_ranked.exe" -DSO_RANKED_HOST_TEST
