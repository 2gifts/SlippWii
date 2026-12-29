/* slippi_online/so_diag.c
 * Hardware diagnostics through Slippi's LAN broadcast (see so_diag.h).
 */
#include "so_diag.h"
#include "so_alloc.h"
#include "so_client.h"
#include "so_exi.h"
#include "so_platform.h"
#include "so_prefetch.h"
#include "so_socket.h"
#include "so_util.h"
#include "string.h"

extern char __slippi_online_diag_stack_addr, __slippi_online_diag_stack_size;

#define WATCH_PRIORITY 0x20	/* below the main loop online too (online_main_priority): the scan of the heap takes
				 * milliseconds, and the game waits for the main loop to answer its polls */
#define WATCH_PERIOD_US 100000	/* (so_client_log_tick's; the rest once a second) */

volatile u32 so_kernel_loops;
const char *volatile so_phase = "boot";
volatile u32 so_step_pause_us;

static u32 start_ticks;
static u8 beacon_on;
static u32 beacons;
static char text[32];

#define HUNG_S 10
#define STUCK_S 10

void DIDiag(void);	/* DI.c */
/* A game that has stopped with its interrupts going on: what the kernel holds that it could be waiting
 * for. (Not the game's own memory: its newest writes are in the PPC's cache, and what the kernel reads
 * of its threads is seconds old. tools/ppc/stall.s, with --stall-all, says where the game is.) */
static int checkpoint(char *out, int size, int thread);
static void game_line(void);
void so_diag_where(void)
{
	char where[48];
	int n = 0, i;
	SoSocketStats st;
	DIDiag();
	so_fs_diag();
	so_pf_diag();
	/* each thread's last checkpoint (net, receive, send completion, test) and how long ago, the game's
	 * main thread as the kernel can see it (the PPC's newest writes may still be in its cache), and the
	 * network's counts: a stop on the network thread, or with nothing received, is told from the disc's */
	for (i = 0; i < SO_THREAD_COUNT && n < (int)sizeof(where) - 12; i++)
		n += checkpoint(where + n, (int)sizeof(where) - n, i);
	game_line();
	so_socket_stats_peek(&st);
	so_log("where: threads%s, the net one %u ms ago; game %s; network: received %u, sent %u, errors %u/%u, dropped %u",
		where, (unsigned)so_ticks_to_ms(so_ticks() - so_traces[SO_THREAD_NET].ticks), text, (unsigned)st.received,
		(unsigned)st.sent, (unsigned)st.send_errors, (unsigned)st.receive_errors, (unsigned)st.send_dropped);
	u32 now = so_time_ms();
	so_log("UDP: last send/receive errors %d/%d, consecutive %u/%u, failing for %u/%u ms, dropped %u/%u",
		(int)st.tx_error, (int)st.rx_error, (unsigned)st.tx_failures, (unsigned)st.rx_failures,
		(unsigned)(st.tx_failures ? now - st.tx_since_ms : 0),
		(unsigned)(st.rx_failures ? now - st.rx_since_ms : 0),
		(unsigned)st.send_dropped, (unsigned)st.receive_dropped);
}
#define SILENT_S 3
/* Past ENet's longest peer timeout (30 s): an opponent that vanished without a word (a closed window) is
 * given up by the netcode first, as in a release build. At 3 s it took the Wii away before that
 * (runs 20261216-114136-L3/L4, the PC killed at game 2's start). */
#define SILENT_HOME_S 35
#define BOOT_HUNG_S 45
void so_patch_check_codes(void);	/* Patch.c */
static int test_control;
static u8 exit_asked;	/* so_diag_request_exit: the kernel starts the Homebrew Channel itself */

/* Checks the heap's free-space pattern once a second (so_alloc.h); in tests,
 * every 10 s, the exit word and the PPC's retrace count (exit.s) as the
 * kernel sees them. */
static u32 WatchThread(void *unused)
{
	u32 n = 0, retraces = 0, still = 0, booting = 0, polls = 0, stuck = 0, received = 0, silent = 0, versus = 0, tick = 0;
	/* (this word outlives a reboot: last run's count, standing still until the game's first
	 * retrace, would look like a hung PowerPC if the game takes over 10 s to get there) */
	if (test_control)
		so_set_ppc_word(SO_TEST_RETRACES, 0);
	(void)unused;
	for (;;) {
		so_sleep_us(WATCH_PERIOD_US);
		/* (every build: the card's log and the problem reports, below the main loop and the network) */
		so_client_log_tick();
		if (++tick % 10)
			continue;
		/* (not in a game: it holds the heap's lock for ms, and the network thread, needing
		 * that with the lock the game's polls wait for, holds up a poll: a player's build
		 * has no such thing (beacon off), and a test should not measure it) */
		if (beacon_on && !so_client_online_game())
			so_alloc_check();
		if (!test_control)
			continue;
		if (++n % 10 == 0) {
			so_log("diag: test word %08x, retraces %u", (unsigned)so_ppc_word(SO_TEST_EXIT_WORD),
				(unsigned)so_ppc_word(SO_TEST_RETRACES));
			/* out of a game, what the menus see (a sweep once sat on the CSS with its bot's
			 * cursor on its character, never picked): the scene, the CSS's port in control and
			 * its door's icon (picked), each port's buttons held (HSD_PadMasterStatus) */
			if ((so_ppc_word(0x00479D30) & 0xFF0000FF) != 0x08000002) {	/* not in a match */
				u32 port = so_ppc_word(0x004D6CF0) >> 24 & 3;
				so_log("diag: menus: scene %08x, CSS port %u icon %02x, buttons %08x %08x %08x %08x",
					(unsigned)so_ppc_word(0x00479D30), (unsigned)port,
					(unsigned)(so_ppc_word((0x003F0DFC + port * 0x24 + 0x0E) & ~3u) >> (8 * (3 - ((0x0E + port * 0x24) & 3))) & 0xFF),
					(unsigned)so_ppc_word(0x004C1FAC), (unsigned)so_ppc_word(0x004C1FAC + 0x44),
					(unsigned)so_ppc_word(0x004C1FAC + 0x88), (unsigned)so_ppc_word(0x004C1FAC + 0xCC));
				/* The versus screen lasts 140 frames. A lobby of four sat on it for good while its three
				 * PCs waited at READY (run 20261114-220434): what the kernel's side of a disc read is
				 * doing, the second time it is seen here. */
				if ((so_ppc_word(0x00479D30) & 0xFF0000FF) == 0x08000004) {
					if (++versus >= 2)
						so_diag_where();
				} else {
					versus = 0;
				}
			}
		}
		/* A game whose own thread has stopped while its interrupts go on counts retraces all the
		 * same, and nothing says so until the sweep gives up on a silent log. By its polls, then: one
		 * a frame in a match. (Not seen yet: the one taken for it, run 20261110-010310, was an earlier
		 * sweep's exit request.) */
		if (so_client_online_game() && (so_ppc_word(0x00479D30) & 0xFF0000FF) == 0x08000002) {
			u32 now = so_exi_poll_count();
			if (now != polls) {
				polls = now;
				stuck = 0;
			} else if (++stuck == STUCK_S) {
				so_log("diag: GAME STUCK: no poll for %u s in a match, retraces going on (%u)", (unsigned)STUCK_S,
					(unsigned)so_ppc_word(SO_TEST_RETRACES));
				so_diag_where();
				so_exi_report_last();
				so_diag_launch_loader();
			}
		} else {
			stuck = 0;
		}
		/* The network gone. In a match a datagram comes every frame, and ENet gives the opponent up after 5 to 30 s.
		 * So none at all for SILENT_S is worth a line. It reaches the PC only if the network comes back
		 * by itself, as a loose cable's does (2026-11-09 and 10, four times: one in an Ethernet splitter; since then
		 * 5 in some 2000 runs, on three of the four Wiis, and nobody knows which kind). And one still silent at
		 * SILENT_HOME_S: back to the Homebrew Channel, whose reload of IOS brings back a network that IOS
		 * had lost, and the sweep goes on by itself. Not once the connection has ended (a disconnect, either
		 * side's: Ranked's quality rule too): nothing is sent to it then, and the game ends by itself, or plays
		 * on to its timer as Slippi Dolphin's has when its DISCONNECTED was undone by that frame's rollback. Run
		 * 20261215-122305-L2 was sent away 4 s after its own verdict, where a release build goes on. */
		if (silent >= SILENT_S || (so_client_online_game() && (so_ppc_word(0x00479D30) & 0xFF0000FF) == 0x08000002)) {
			SoSocketStats st;
			so_socket_stats_peek(&st);
			if (st.received != received || so_np_status() != SO_NP_CONNECTED) {
				if (silent >= SILENT_S && st.received != received)
					so_log("diag: NETWORK BACK after %u s", (unsigned)silent);
				received = st.received;
				silent = 0;
			} else if (++silent == SILENT_S) {
				so_log("diag: NETWORK SILENT: nothing received for %u s in a match (sent %u, errors %u/%u, dropped %u)",
					(unsigned)SILENT_S, (unsigned)st.sent, (unsigned)st.send_errors,
					(unsigned)st.receive_errors, (unsigned)st.send_dropped);
			} else if (silent == SILENT_HOME_S) {
				/* (not so_diag_launch_loader: it sends the log out first, and a send may never
				 * come back from a network in this state) */
				static const u32 titles[] = { 0x4C554C5A, 0x4A4F4449, 0x48415858 };
				unsigned i;
				so_log("diag: still silent after %u s (sent %u, errors %u/%u)", (unsigned)silent, (unsigned)st.sent,
					(unsigned)st.send_errors, (unsigned)st.receive_errors);
				so_sleep_us(1000000);
				for (i = 0; i < sizeof(titles) / sizeof(titles[0]); i++)
					so_launch_title(0x0001000100000000ULL | titles[i]);
			}
		}
		/* A PowerPC that has stopped takes no exit request: nothing comes back from
		 * this but a power cycle, unless the kernel starts the next title itself. */
		if (so_ppc_word(SO_TEST_RETRACES) != retraces) {
			retraces = so_ppc_word(SO_TEST_RETRACES);
			still = 0;
		} else if (!retraces && ++booting == BOOT_HUNG_S) {
			/* A game that never got to its first retrace: tests go back by themselves */
			so_log("diag: PPC HUNG: no first retrace in %u s", (unsigned)BOOT_HUNG_S);
			so_patch_check_codes();
			so_exi_report_last();
			so_diag_launch_loader();
		} else if (retraces && ++still == HUNG_S) {
			so_log("diag: PPC HUNG: no retrace for %u s", (unsigned)HUNG_S);
			so_exi_report_last();
			so_diag_launch_loader();
		}
	}
	return 0;
}

void so_diag_exit_watch(void)
{
	u32 step = 0, t;
	for (t = 0; t < 100; t++) {
		if (so_ppc_word(SO_EXIT_STEP) != step) {
			step = so_ppc_word(SO_EXIT_STEP);
			so_log("exit: the PPC's step %u", (unsigned)step);
		}
		/* SlippWii's own exit (tools/ppc/exit_to_loader.inc) stops at step 1 and
		 * waits for the kernel: no reason to wait here. Nintendont's (a USB
		 * controller's exit buttons) goes on by itself: its steps, for 10 s. */
		if (step == 1 || (exit_asked && t >= 20))
			break;
		so_sleep_us(100000);
	}
}

void so_diag_launch_loader(void)
{
	/* the Homebrew Channel: LULZ (1.1 on), OHBC (the Open Homebrew Channel), JODI, HAXX
	 * (older); and, with none of them on the console, the Wii Menu */
	static const u64 titles[] = {
		0x000100014C554C5AULL, 0x000100014F484243ULL, 0x000100014A4F4449ULL, 0x0001000148415858ULL,
		0x0000000100000002ULL,
	};
	unsigned i;
	if (!test_control && !exit_asked)
		return;	/* (an exit of Nintendont's own: its reload stub's to finish) */
	so_log("exit: starting the Homebrew Channel");
	for (i = 0; i < sizeof(titles) / sizeof(titles[0]); i++) {
		int res;
		so_client_flush_logs();
		res = so_launch_title(titles[i]);	/* restarts the console, if it works */
		so_log("exit: launching %08x: %d", (unsigned)titles[i], res);
	}
	so_client_flush_logs();
}

void so_diag_request_exit(const char *who)
{
	exit_asked = 1;
	so_set_ppc_word(SO_TEST_EXIT_WORD, SO_TEST_EXIT);
	so_log("exit: %s asked to go back to the Homebrew Channel", who);
}

static void request_exit(void)
{
	so_diag_request_exit("the PC");
}

void so_diag_start(const SoConfig *config)
{
	start_ticks = so_ticks();
	if (config->test_control && config->log_host) {
		test_control = 1;
		so_set_ppc_word(SO_TEST_EXIT_WORD, SO_TEST_ARMED);
		so_socket_set_control(config->log_host, request_exit);
	}
	/* (the watcher runs in every build: the problem reports are its own; the heap's checks and the
	 * beacon only with status_beacon) */
	if (config->status_beacon) {
		beacon_on = 1;
		so_alloc_fill_free();
		so_alloc_check();
	}
	if (so_thread_start(WatchThread, NULL, &__slippi_online_diag_stack_addr,
			(u32)(size_t)&__slippi_online_diag_stack_size, WATCH_PRIORITY) < 0)
		so_log("diag: could not start the watcher");
}

/* "cl212": the first two letters of the checkpoint's file, and its line. */
static int checkpoint(char *out, int size, int thread)
{
	volatile SoTrace *t = &so_traces[thread];
	const char *file = t->file;
	if (!t->count || !file)
		return so_snprintf(out, size, " -");
	return so_snprintf(out, size, " %c%c%u", file[0], file[1] ? file[1] : '_', (unsigned)t->line);
}

/* "G <scene> <pc> <lr>": Melee's scene controller (current major, pending
 * major, previous major, current minor), and where the OS's current thread
 * context last stood (after a crash: the faulting instruction). */
static void game_line(void)
{
	/* Melee 1.02's main thread (DefaultThread): its context's srr0 and lr. */
	u32 scene = so_game_word(0x80479D30), pc = so_game_word(0x804A83C8 + 0x198), lr = so_game_word(0x804A83C8 + 0x84);
	so_snprintf(text, sizeof(text), "G %08x %08x %08x", (unsigned)scene, (unsigned)pc, (unsigned)lr);
}

/* Every other text is the phase. Between them: the game every other time,
 * then the EXI device, and checkpoints, counters and heap in turn. */
const char *so_diag_beacon(void)
{
	u32 count = beacons++, slot;
	int n, i;
	if (count % 16 == 6) {
		/* The interrupt flight recorder (tools/ppc/flight.s), oldest first:
		 * D disable, E enable, R restore (r: one that leaves interrupts
		 * off). The CPU flushes each entry, so these reads are current
		 * (the kernel's other reads of game memory miss the CPU's cache). */
		u32 ring = 0x80197000, next = so_game_word(ring), k, m[9];
		char line[150];
		int len = so_snprintf(line, sizeof(line), "irq %u:", (unsigned)next);
		for (k = next > 12 ? next - 12 : 0; k < next && len < (int)sizeof(line) - 12; k++) {
			u32 e = so_game_word(ring + 0x20 + (k % 64) * 8);
			static const char tags[] = "RDEr";
			len += so_snprintf(line + len, sizeof(line) - len, " %c%08x", tags[e & 3], (unsigned)(e & ~3u));
		}
		if (next)
			so_log("%s", line);
		so_exi_debug(m);
		if (m[0] || m[3])
			so_log("exi mailbox %08x %08x %08x unhandled %u (%08x dev %u)", (unsigned)m[0], (unsigned)m[1],
				(unsigned)m[2], (unsigned)m[3], (unsigned)m[4], (unsigned)m[5]);
	}
	if (count % 2 == 0) {
		slot = 0;
	} else if (count % 4 == 1) {
		game_line();
		return text;
	} else if (count % 8 == 3) {
		SoExiStats e;
		so_exi_stats(&e);
		if (e.panics)	/* Melee panicked: see the log's PANIC line */
			so_snprintf(text, sizeof(text), "P %u n%u", (unsigned)e.panics, (unsigned)e.commands);
		else if (e.crash_srr0)	/* Melee crashed: where, and on what address */
			so_snprintf(text, sizeof(text), "X %08x %08x", (unsigned)e.crash_srr0, (unsigned)e.crash_dar);
		else if (e.heartbeats)	/* Melee's own heartbeats: count, last position */
			so_snprintf(text, sizeof(text), "H %u %08x n%u", (unsigned)e.heartbeats, (unsigned)e.heartbeat_pc,
				(unsigned)e.commands);
		else
			so_snprintf(text, sizeof(text), "E n%u l%02x r%u f%u", (unsigned)e.commands, (unsigned)e.last_command,
				(unsigned)e.reads, (unsigned)e.file_loads);
		return text;
	} else {
		slot = 1 + 2 * ((count / 8) % 3);	/* L, C, A in turn */
	}
	if (slot == 0) {
		so_snprintf(text, sizeof(text), "%us k%u %s", (unsigned)(so_ticks_to_ms(so_ticks() - start_ticks) / 1000),
			(unsigned)so_kernel_loops, so_phase);
	} else if (slot == 1) {
		n = so_snprintf(text, sizeof(text), "L");
		for (i = 0; i < SO_THREAD_COUNT; i++)
			n += checkpoint(text + n, sizeof(text) - n, i);
	} else if (slot == 3) {
		/* Racy reads on purpose: the broadcast thread must never wait. */
		SoSocketStats st;
		so_socket_stats_peek(&st);
		so_snprintf(text, sizeof(text), "C r%u s%u e%u/%u d%u tf%u", (unsigned)st.received, (unsigned)st.sent,
			(unsigned)st.send_errors, (unsigned)st.receive_errors, (unsigned)st.send_dropped,
			(unsigned)so_timer_failures);
	} else {
		SoAllocIntegrity in;
		so_alloc_integrity(&in);
		if (!in.bad_kind)
			so_snprintf(text, sizeof(text), "A ok c%u", (unsigned)in.checks);
		else
			so_snprintf(text, sizeof(text), "A %c%08x %08x c%u/%u", in.bad_kind == 1 ? 'h' : 'p',
				(unsigned)in.bad_addr, (unsigned)in.bad_value, (unsigned)in.first_bad_check,
				(unsigned)in.checks);
	}
	return text;
}
