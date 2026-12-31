/* SlippWii rollback (see glue.s): Slippi's savestates on the Wii's CPU.
 *
 * Write tracking. A savestate only needs the pages the game wrote since the
 * last one (about 0.8 MB a frame of the 7.9 MB Slippi saves), and the CPU's
 * MMU can tell which: with the game's memory mapped through a page table
 * instead of its BATs, the hardware sets a page's C (changed) bit on the
 * first write to it. During online games, the first 2 MB of MEM1 (code and
 * the low data) stay on a BAT and are always copied; the rest of MEM1 goes
 * through a page table in MEM2 (SlippWii's scratch, kernel
 * SO_PPC_SCRATCH_SIZE), reached through the Homebrew Channel's own MEM2 BAT
 * (mem2_mapped). The table is read from memory, never through the data
 * cache (changed_pages). DBAT3 maps the locked cache while its DMA engine
 * does the copies.
 *
 * Only the CPU's writes set C bits: what DMA writes (the disc, the GPU's
 * texture copies, the DSP) goes unseen. That is by design for I/O, which is
 * never rewound (excludes.py); the game's own disc loads finish inside their
 * frame (sync_loads.s), so their data never spans a savestate. Test builds
 * (RB_VERIFY) check every restore, and every 16th load all pages, for bytes
 * that changed without a C bit (verify_load).
 *
 * Savestates. At a game's first frame, every page of Slippi's savestate
 * regions is copied to MEM2 (the base). A capture (0xB1) copies the pages
 * written since the last capture, each a new version of its page; a load
 * (0xB2) of frame F writes back every page written since F's capture, from
 * its newest version up to F (or the base), and drops the later captures.
 * Only the bytes Slippi Dolphin saves are written back: not the parts it
 * leaves out (sound, the XFB, ...), nor the blocks the load must preserve
 * (Slippi's ODB, RXB, SSCB, given with the request). Up to 8 captures are
 * kept (Slippi needs 7); the oldest is folded into the base by moving
 * pointers, no copy.
 *
 * The kernel only predicts (and so only asks for savestates) in a game
 * whose engine said it was ready (EXI 0xD9, so_exi.c). Each game's numbers
 * go to the kernel's log over EXI 0xDA kind 4 ("PERF rb ...").
 *
 * Position independent (tools/pic_code.py): no globals or constant data.
 */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef signed char s8;
typedef int s32;
typedef long long s64;
typedef unsigned long long u64;

#define RB_VERSION 1
/* RB_VERIFY_DEEP (tests: build_online_boot.py --rollback-verify-deep): the engine as a player has it, not
 * built for size and with no check of every 4th load, for a crash that came 0-5 frames after a lag spike's
 * rollback of 6-7 frames, in the game's object allocators each time (2026-11-10: three, about one in 150
 * such spikes). Each copy of a page is made with a sum of the page as the CPU has it then (T_SUMS,
 * page_sum: 15-20 us a page, 4-5 ms a capture), and a load VD_DEPTH captures back or more looks for
 * those sums in the pages it put back, and in every other saved page (vd_check): a copy that is not
 * what was saved, a page put back from the wrong one, a page changed with no C bit. vd_report says
 * what it found. */
#define VD_DEPTH 4
#ifndef RB_SCRATCH
#define RB_SCRATCH 0x11570000u	/* physical, 64 KB aligned: 16 MB (SO_PPC_SCRATCH_SIZE) */
#endif
#define M2(phys) ((phys) | 0x80000000u)	/* MEM2, cached: 0x90000000 = 0x10000000 (mem2_mapped) */
/* The page table (Engine.htab: 64 KB, 1024 groups of 8) and the tables from T_PTE_OF to HOT_END. A first read of a
 * line of MEM2 takes 253 ns, of MEM1 67, and 64 KB come into the locked cache in 142 us from the one, 46 from the
 * other (J1226-080): so in a match they lie in MEM1, above the pool (mem1_find), or in MEM2 (HOT_M2, HTAB_M2)
 * when the game's heap has no room, and once it is gone. The tables are mapped at HOT by a DBAT of their own
 * (DBAT6, which nothing else uses), from mmu_on on; the page table by the game's own mapping of MEM1. */
#define HTAB_M2 RB_SCRATCH
#define HOT_M2 (RB_SCRATCH + 0x50000u)	/* 128 KB, aligned so */
#define HOT_SIZE 0x20000u
#define HOT_FROM 0x10000u
#define HOT_END 0x2B700u
#define HOT_VA 0x81800000u		/* (past MEM1's 24 MB) */
#ifdef RB_HOST
extern u32 host_hot;			/* (the PC's test: where the DBAT maps it) */
#define HOT host_hot
#else
#define HOT HOT_VA
#endif
#define T_PTE_OF 0x10000		/* u16 per MEM1 page: its PTE */
#define T_CLASS 0x13000			/* u8 per MEM1 page: 0 not saved, 1 whole, 2 in part, 3 a file heap's not written yet
					 * (write-protected), 4 a file heap's saved whole from its first write (file_page_save) */
#define T_MEM1_FREE 0x14800		/* u16[MEM1_MAX_SLOTS]: free MEM1 primary store slots (1 KB, between T_CLASS and T_MARK) */
#define T_MARK 0x14C00			/* bit per MEM1 page: on this load's list (clear between loads, from a game's start) */
#define T_MEM1_STAT 0x14F00		/* Mem1Stat: telemetry (slots, cap, ld, recl, low, gives) + reclaim cursors (to T_BASE) */
#define T_LIST 0x2B000			/* the regions and excludes, the heap's filled in (LIST_PAIRS) */
#define T_BASE 0x15000			/* u16 per MEM1 page: the base's copy */
#define T_HEAD 0x18000			/* u16 per MEM1 page: its newest version */
#define T_TRACK 0x1B000			/* u16[]: the pages saved, those below 2 MB first */
#define T_WORK 0x1E000			/* u16[]: a capture's or load's pages */
#define T_REC_STORE 0x21000		/* versions: u16 copy, page, older version, next */
#define T_REC_PAGE 0x23000
#define T_REC_PREV 0x25000
#define T_REC_NEXT 0x27000
#define T_FREE 0x29000			/* u16[]: the free copies */
#define LIST_PAIRS 64
#define T_ALARMS 0x2B200		/* per capture slot: the alarms queued then (count, up to 15) */
#define T_HIST 0x2B400			/* u32 per 128 KB of MEM1: its pages captured (the report) */
#define T_OUT 0x2C600			/* Out: the report line being written */
#define T_FILEW 0x2C700			/* file pages this game (file_page_save): saved, refused, protected, n, then n x (srr0, page << 16 | frame) */
#define FILEW_LOG 16
#define T_FENCE 0x2F000			/* 32 bytes the DMA fence stores into (dma_wait) */
#define T_EVENTS 0x2F100		/* captures and loads, latest last (note_event): the kernel reads them */
#define T_SLOW_FRAME (T_EVENTS + 4 + 96 * 4)	/* tests: test_slow_frame_ms, from the kernel */
#define EVENTS 96
/* (Slippi 3.6.5's answer is 559 bytes: it takes the place the ring's two words had as well, up to
 * T_GAME_FRAMES, and they went up past T_DSI_SAVE; the kernel's ENGINE_* are the same places) */
#define T_REPLAY_HEAD 0x2FE00		/* the replay ring (replay_queue): bytes queued, by the engine */
#define T_REPLAY_TAIL 0x2FE20		/* and bytes taken, by the kernel */
#define T_ANSWER 0x2F2A0		/* the last 0xB0's answer (answer_ready): its frame, and at + 0x20 the answer */
#define T_GAME_FRAMES 0x2F500		/* the frames this game has started: the kernel reads it */
#define PAD_QUEUE_COUNT 0x804C1F7Bu	/* HSD_PadLibData.qcount (HSD_PadGetRawQueueCount) */
#define ER_ON 0x40000000u	/* T_INPUT_WAIT's bit 30: early rollback (rb_idle), not a part of the wait (input_wait) */
#define SK_ON 0x20000000u	/* T_INPUT_WAIT's bit 29: a heavy pass's last capture left out (skip_capture), not a part of the wait */
#define SK_ADAPT 0x10000000u	/* and bit 28 (with 29): X+1's instead when its input is final (skip_capture, sk_final) */
#define SK_FROM 84		/* frames: skip_capture's first (play starts at 84; J1224-004 showed 3-capture 4 ms spikes at f95-113 under 120) */
#define SK_KEEP_US 8500u	/* us: max pass elapsed at X+2's capture to keep X+2 on a late X+1 match (~8.2 ms left for IC Cap+Sim+Render ~7.4 ms <= 16.68 ms) */
#define SK_LATE_US 9000u	/* us: a pass of 4 loops or more this long at its new frame's capture leaves that out (skip_capture): with
				 * the capture, the frame and the GPU's part to come it would end near its retrace or past it */
#define SDA_BASE 0x804DB6A0u	/* r13 */
#define T_INPUT_WAIT (T_GAME_FRAMES + 4)	/* the longest a poll waits for a late input, in microseconds (input_wait): the kernel sets it */
#define FIELD_US 16683	/* a refresh, in microseconds */
#ifdef RB_HOST	/* (the PC's test has the scratch once, not also uncached) */
#define SCRATCH_WORD(off) ((volatile u32 *)M2(RB_SCRATCH + (off)))
#else
#define SCRATCH_WORD(off) ((volatile u32 *)(0xD0000000u | (RB_SCRATCH + (off))))
#endif
#define T_REMOTE_CHANGED (T_REFRESH + 20)	/* the newest frame whose input is not the one before it: the kernel keeps it */
#define T_POLL_EARLY (T_GAME_FRAMES + 20)	/* how long before the retrace the pad is read, in microseconds (poll_early_on), and << 16 how much more in deep rollbacks: the kernel sets it */
#define T_REMOTE_LATE 0x2FE48	/* how long after the read the opponent's inputs come lately, in microseconds (under 0: before it): the kernel keeps it, in T_REFRESH's first line */
#define T_REFRESH 0x2FE40	/* the kernel's: mode, newest frame, T_REMOTE_LATE; at + 32, REFRESH_N x (frame, pad[12]); to 0x2FF60 */
#define T_REMOTE_HEAD (T_REFRESH + 16)	/* the opponent's newest input frame: the kernel keeps it */
/* Teams and Party: how many opponents there are (0 or 1: one). The words above and T_REFRESH's ring are the first's; the
 * others' (i, 1 or 2) are at the same places from T_MORE(i) on (so_netplay.c, on_pad). One that has left is at REMOTE_GONE:
 * waited for no more. */
#define T_REMOTES (T_REFRESH + 12)
#define T_MORE(i) (0x2EB00 + ((u32)(i) - 1) * 0x120)	/* (to 0x2ED40) */
#define REMOTE_GONE 0x7FFFFFFF
#define T_SEEN 0x2ED40	/* the engine's own: each opponent's newest input at the last poll (head_seen is the oldest) */
#define T_NET_LATE (T_GAME_FRAMES + 12)	/* the frame of the last poll that found a lag spike, either way (NET_GRACE; 0: none this game): the kernel sets it */
#define T_PASS2 (T_GAME_FRAMES + 160)	/* uncached, in a line of its own (below), for the kernel (so_exi.c, echo_steer): what a pass with two or three frames run again (3 or 4 loops) takes at the
					 * first timing step, in play: its mean in microseconds (of all so far, of the last 63 or so from the
					 * 63rd on) | how many, at most 63, << 16; 0 none yet; 0xFFFF the game is past that step */
#define T_LOST (T_GAME_FRAMES + 164)	/* uncached, beside T_PASS2, for the kernel (so_exi.c, catch_up): pad renewals
					 * put off in a rollback that found one put off already, each a refresh lost;
					 * it runs on from game to game */
#define T_HOT_AT (T_GAME_FRAMES + 172)	/* uncached, beside them: where the tables and, + 4, the page table are, physical (so_exi.c, post_mortem) */
#define T_TICK (T_GAME_FRAMES + 168)	/* uncached, beside them: T_GAME_FRAMES again, for what the kernel decides by the tick
					 * (so_exi.c, ENGINE_TICK): beside T_GAME_FRAMES lie words the kernel writes, and one of
					 * those may put back the tick it last read there (below) */
/* (T_PASS2, T_LOST and T_TICK share their 32 bytes with nothing. The kernel reads them at every poll, which leaves the line in
 * the ARM's cache, and its next write to any word of that line then writes all 32 bytes back as it last
 * read them. At T_GAME_FRAMES + 44, beside T_LC_ON, that put back a 0 the engine had just made 1, in about
 * one game in 50, 2026-11-21: the locked cache turned on twice, a machine check at the first capture.) */
#define PASS2_FROM 84			/* (the countdown's frames are light) */
#define PASS2_MOST 20000u		/* us: a pass that waited for the disc counts for no more */
#if defined(RB_TRACE) && !defined(RB_PROF)
#define RB_PROF 1	/* (the record has the profiler too) */
#endif
#define T_PROF 0x2B700			/* RB_TRACE: 256 x (address >> 8, samples): where rollback loops spend their time */
#define T_POLL_HW (T_GAME_FRAMES + 104)	/* uncached: Hollywood's timer at the last pad read's interrupt, for the kernel's loop (so_exi_poll_due) */
#define T_HANG_RING 0x2EA00		/* uncached: n, then 16 x (what << 24 | arg, timebase): the last moments, for a hang */
#define T_HANG_DIAG (T_GAME_FRAMES + 64)	/* uncached, for the kernel's hang report: write faults, dar, srr0, pte, same, spurious, -, -, flushed; HID2 */
#define T_LC_ON (T_GAME_FRAMES + 52)	/* 1: the locked cache is on (lc_begin): from a game's first use to its end */
#define T_DIRECT (T_GAME_FRAMES + 28)	/* (its low byte) frames on the screen a refresh sooner (direct_track): 1 from the countdown if the last game's frames fit, 3 the same and only against an opponent already played, 2 always (tests); bit 8 a test's once (not read), bit 9 the first game against this opponent, bit 10 DIRECT_ANSWER_EARLY, bit 11 DIRECT_HOLD_1F: the kernel sets it (rollback_direct) */
#define DIRECT_MULTI 0x1000u	/* its bit 12: more than one opponent (tests: so_exi.c, rollback_wanted) */
#define T_SYNC_EARLY (T_GAME_FRAMES + 24)	/* 1: this side is behind, read the pad earlier (sync_early; << 16: how early at most, us): the kernel sets it */
/* The OS's own: its dispatcher goes by these, whatever the hardware's mask says, so a retrace
 * pending when another interrupt comes would run otherwise */
#define OS_MASK_INTERRUPTS ((u32 (*)(u32))0x8034772Cu)
#define OS_UNMASK_INTERRUPTS ((u32 (*)(u32))0x803477B4u)
#define OS_INTERRUPTMASK_PI_VI 0x80u
#define OS_DISABLE_SCHEDULER ((s32 (*)(void))0x8034AD48u)
#define OS_ENABLE_SCHEDULER ((s32 (*)(void))0x8034AD88u)
#define ALARM_QUEUE 0x804D7358		/* OSAlarm.c's AlarmQueue: head, tail */
#define ALARMS_MAX 15
#define T_REPLAY 0x30000		/* the ring: u32 length (or REPLAY_WRAP: go on at the start), the data */
#define REPLAY_SIZE 0x10000u
#define REPLAY_WRAP 0xFFFFFFFFu
#ifdef RB_TRACE
#define T_TRACE 0x40000u		/* RB_TRACE's record */
#endif
#ifdef RB_VERIFY_DEEP
#define T_SUMS 0x40000u		/* u32 per copy: its page's sum when the copy was made (in T_TRACE's place) */
#endif
#define STORES_AT 0x70000		/* 4 KB copies to the end of the 16 MB */
#define STORES ((0x1000000 - STORES_AT) >> 12)
/* Selective MEM1 primary savestate storage (zero duplicate copies): store IDs 0..STORES-1 live in MEM2,
 * STORES..STORES+mem1_n-1 live in the top of OSAlloc's largest free cell (mem1_find). Locked-cache DMA
 * reads MEM1 in 2.8 us/page vs MEM2 in 8.8 us/page (writes either in 2.6 us/page), saving ~6.0 us/page
 * on every rollback restore with zero capture overhead. */
#define OS_HEAP_ARRAY 0x804D7360u	/* HeapArray, NumHeaps (OSAlloc.c) */
#define OS_CURRENT_HEAP 0x804D5E00u	/* __OSCurrHeap */
#define MEM1_MAX_SLOTS 512		/* 2.0 MiB max (512 x 4 KB); STORES + MEM1_MAX_SLOTS << NONE (0xFFFF) */
#ifndef MEM1_RESERVE			/* (tests: build_online_boot.py --mem1-reserve) */
#define MEM1_RESERVE 0x80000u		/* 512 KiB left at the bottom of the largest free cell */
#endif
#define MEM1_GIVE 64u			/* pages given back at a time when the game's heap runs out (rb_heap_short) */
#define RECS 4096
/* Code that runs once a game, built for size: the codes' region is nearly full */
#if defined(RB_HOST) || defined(__OPTIMIZE_SIZE__)
#define COLD
#else
#define COLD __attribute__((optimize("Os")))	/* (with tools/rollback/savres.s) */
#endif
/* The same for a few that run once a frame, but are bookkeeping, not work (2026-11-23: room for early
 * rollback; the latency probe's build had them so since 2026-11-21, and its input delay check matched) */
#define COLD_PROBE COLD
#define NONE 0xFFFF
#ifdef RB_CENSUS
/* Tests (build_online_boot.py --rollback-census): who writes the pages a savestate takes. After each
 * 8th capture its pages are write-protected; the first write to each faults, and rb_dsi counts the
 * writing instruction (512 of them at T_CEN + 0xC000: instruction, its caller, writes, lowest and highest
 * address). The report: "rb cq instruction caller | writes lowest highest". How the stores of quiet_set
 * were found. The faults make frames late: not for timing.
 * And by the page: "rb pm page captures | looks same instruction caller", for each page in 1 of 20 captures or more: how many
 * took it, how often the census looked, found it the same again, and the last instruction that wrote it first. */
#define T_CEN 0x40000u			/* (T_TRACE's place) */
#define T_CEN_PAGES (T_CEN + 0x1800)	/* u16 per page, three times over: captures, looks, the instruction's place; a u8: same */
#endif
#define CAPS 8
/* A lag spike. The bar excuses a spike's hitches, never lag that outlasts it: and with a spike every few
 * seconds, two late frames within DIRECT_STEP_WINDOW stepped every game down for good (relay spikes of
 * 75-150 ms every 10 s or so each way at 70 ms, 2026-12-01: none of the release's 6 games ended at step 0,
 * and the candidate's first game ended a refresh behind). So a late frame within NET_GRACE of a network
 * event is the network's: the game is put level again (one frame shown twice, the next not shown), as in
 * the first seconds, and nothing counts toward a step. A network event, found by the kernel (T_NET_LATE): a
 * poll with the opponent's newest input further behind than 50 ms over the ping makes it (so_pads.h, so_net_deep;
 * a stall of the opponent's own of 35 ms and more does it at 70 ms). Or a spike the
 * other way, which the opponent's inputs never show: the Wii's own pads held on their way, found
 * as pads unacked 50 ms past the ping (so_exi.c ack_late). Under relay spikes at 70 ms
 * (b157, 12 games), 8 of the 10 late frames not excused came 0.2-1.5 s after a spike toward the PC with
 * none toward the Wii; on the relay's own log the kernel's rule fires 0.1-1.4 s before each of those 8,
 * and never in 48 games at 70, 85 and 100 ms without spikes (build/night/ackage.py). */
#define NET_GRACE 120	/* frames: 2 s from the last such poll, the lost refreshes made up (CATCH_UP_EVERY 3, 4 at most) */

#define DIRECT_RELEVEL 0x10u	/* direct_is: a frame late in play, the game to be put level again */
#define PAGES 6144			/* 24 MB of MEM1 */
#define FIRST 512			/* the pages below 2 MB stay on DBAT0 */
#define VSID 0xABCu
#define BAT_2MB_U 0x8000003Fu		/* 2 MB at 0x80000000 */
#define BAT_LC_U 0xE0000003u		/* the locked cache at 0xE0000000 */
#define BAT_LC_L 0xE0000002u
#define LC 0xE0000000u

#ifdef RB_HOST	/* tools/rollback/test: this code on a PC, its memory simulated */
void host_exi(void *buf, int len, int mode);
int host_dvd_status(void);
#define FN_EXITransferBuffer host_exi
#define DVDGetDriveStatus host_dvd_status
void host_w32(u32 a, u32 v);	/* (a store by the game, or for it: the MMU sees it) */
u32 host_dl_insert(u32 list, u32 cell);
#define GAME_W32(a, v) host_w32(a, v)
#define DL_INSERT(list, cell) host_dl_insert(list, cell)
#else
#define GAME_W32(a, v) (*(volatile u32 *)(a) = (v))
#define DL_INSERT(list, cell) ((u32 (*)(u32, u32))0x80343E44)(list, cell)
#define FN_EXITransferBuffer ((void (*)(void *, int, int))0x800055F0)
#define DVDGetDriveStatus ((int (*)(void))0x80339B4C)
#endif
#define EXI_BRANCH 0x800055F0u
#define CMD_ROLLBACK 0xD9
#define CMD_EARLY_PAD 0xE0
#define INPUT_BRANCH 0x80376A28u	/* HSD_PadRenewRawStatus: Slippi's TriggerSendInput */
#define FN_LOAD_SAVESTATE 0x8000560Cu	/* Slippi's table of its functions */
#define EARLY_HOOK 0x80019618u		/* fn_800195FC, where Slippi's skip of a renewal lands */
#define EARLY_HOOK_INSN 0x8001000Cu	/* lwz r0, 0xC(r1) */
#define IDLE_CALL 0x801A4DA8u		/* Melee's main loop, waiting for a renewal: bl lb_800195D0 (rb_idle) */
#define IDLE_CALL_INSN 0x4BE74829u
#define PADRead ((void (*)(void *))0x8034DA00)

/* glue.s's data: Slippi's regions (4, the heap's bounds filled in at run
 * time), then the parts left out (excludes.py), sorted, ending 0, 0 */
typedef struct {
	u32 list[2 * LIST_PAIRS];
} Data;

typedef struct {
	s32 frame;
	u16 first;		/* its versions (T_REC_NEXT) */
	u16 pool;		/* the MEM1 pool's low edge then, its page: where the game's heap ended for it (load) */
} Cap;

typedef struct {
	u32 installed;		/* 0x00 */
	u32 orig_exi;		/* 0x04: FN_EXITransferBuffer's target (glue.s reads it) */
	u32 end_tb, ends;	/* 0x08, 0x0C: the timebase at the last frame's end, and how many (frame_end.s) */
	u32 load_waits, load_wait_max;	/* 0x10, 0x14: file loads waited for, the longest (sync_loads.s) */
	/* 0x18-0x6F, RB_VERIFY: the GPU's copies to textures lately, start and
	 * end (gx_copy_dst.s, gx_copy_tex.s): bytes it writes with no C bit */
	u32 copy_size, copies_next;
	u32 copies[10][2];
	/* 0x70-0xA7 (glue.s, pad_shim): a pad already sent to the opponent
	 * (rb_early_pad), PADStatus[4]; TriggerSendInput, where pad_shim goes on to */
	u32 early_valid;
	u32 orig_input;
	u8 early_pad[48];
	/* RB_VERIFY (verify_load): the first restored byte that came back wrong;
	 * pages changed without a C bit, counted, and as runs of pages [lo, hi)
	 * with each run's first differing byte (the runs logged so far: told) */
	u32 verify_bad, verify_at, verify_have, verify_want, verify_reported;
	u32 probing, probed, unmarked, unmarked_told;
	u16 unmarked_lo[8], unmarked_hi[8];
	u32 unmarked_at[8];
	u32 start_tb, last_ends, reported;
	u8 mmu, active, was_in_game, scratch_ok;	/* scratch_ok: 1 if kernel gave MEM2 scratch to engine; active: 1 in a
						 * game set up, 2 once its heaps are gone (rb_heaps_reset): no capture or load more */
	u8 in_poll, busy;	/* in rb_vi_interrupt's poll; from a frame's start until its render is built */
	u16 mem1_n;		/* MEM1 primary store slots this game has (0..MEM1_MAX_SLOTS; fewer once some went back: rb_heap_short) */
	u32 bat0u, bat0l, bat2u, bat2l, bat3u, bat3l, sdr1, sr8;
	u32 failed;
	u32 mem1_phys;		/* physical low edge of MEM1 primary store pool (its top never moves in a game: the tables
				 * and the page table are above it) */
	u16 mem1_free_n;	/* free MEM1 slots on T_MEM1_FREE stack */
	u16 mem1_base_n;	/* base[p] entries currently pointing into MEM1 (reclaimed on calm frames) */
	/* frames */
	u32 n, cpu_sum, cpu_max, draw_sum, draw_max;
	u32 hist[8];	/* frames by busy time: < 8, 10, 12, 14, 15, 16, 16.7 ms, more */
	/* the savestates */
	u32 tracked, low;	/* pages saved; of them, below 2 MB (always copied) */
	u32 free_stores, free_recs, rec_free;
	u32 cap_first, caps;
	Cap cap[CAPS];
	u32 captures, cap_pages, cap_pages_max, cap_ticks, cap_ticks_max;
	u32 loads, load_pages, load_pages_max, load_ticks, load_ticks_max, load_depth_max;
	u32 misses, errors, base_ticks;
	u32 disc_busy;	/* savestates with a disc read out */
	u32 ld_scan, ld_whole, ld_part, ld_parts, cap_scan;	/* where a load's (and a capture's) time goes, summed */
	u32 orig_load;		/* FN_LoadSavestate */
	u32 htab;		/* physical: the page table's place */
	u32 saved_late;		/* savestates only so_gct_fix_capture_check takes that were then needed */
	u32 game_frames;	/* T_GAME_FRAMES */
	/* a refresh's work, up to its render built, by the engine loops in it: 1, 2, 3, 4,
	 * more. Count, microseconds, and how many took over a refresh. */
	u32 pass_start, pass_loops;
	u32 pass_from, loop_us;	/* its start, not moved by er_pad; a loop's mean time in passes of 3 and more, us */
	u32 pass_n[5], pass_us[5], pass_over[5];
	/* the time the CPU waits on the EXI, by what for: the 0xB0 sent, its answer, the rest */
	u32 exi_n[3], exi_us[3];
	u32 replay_head;	/* bytes ever queued in the replay ring: it runs on from game to game */
	s32 poll_frame;		/* the 0xB0 whose answer comes next (answer_ready) */
	s32 early_frame;	/* the last pad rb_early_pad sent */
	u32 input_waits, input_arrived, input_wait_ticks;
	u32 wait_end;		/* when the new frame of this poll's rollback is to begin at the latest, waits and all (refresh_wait); 0: no waits */
	s32 head_seen;		/* the opponent's newest input at the last poll (input_wait) */
	u32 orig_vi;		/* the OS's VI interrupt handler (rb_vi_interrupt) */
	u32 orig_pe;		/* and GX's for a finished draw (video_through) */
	u32 video_through;	/* how many: retraces and draws let through a load or capture << 16 | VI_HELD, VI_OLDER */
	u32 poll_cb;		/* HSD's post-retrace callback, the pad's renewal, while it runs from there instead */
	u8 direct_step;		/* the timing step (direct_track): 0 the tournament console's, 1 the answer before (8.3 ms
				 * more), 2 a refresh behind; << 4 the one the game began at */
	u8 pass_peak;		/* a frame's work with no rollback, lately: the most, in 64 us, falling 1 ms a second (input_wait) */
	u8 draw_peak;		/* from a frame's end to its drawn (the GPU's part), lately: the most, in 64 us, falling about
				 * 1 ms a second (input_wait; rb_trace_hook) */
	u8 fb_copied, fb_drawn;	/* frames copied to a frame buffer and drawn (HSD_VICopyXFBAsync, HSD_VIDrawDoneXFB) */
	u8 copy_ends;		/* e->ends at the last copy, its low byte: the frame's end is the next one */
	u16 net_frame;		/* the game's frame (low 16 bits) at the last poll that found a network event (T_NET_LATE) */
	u32 last_retrace_tb;	/* when the last retrace was handled */
	u32 retrace_at;		/* and when it came (vi_retrace) */
	u32 poll_tb;		/* when the last poll came */
	u16 poll_us, poll_next;	/* how long before the retrace it comes, and is to (poll_early_track) */
	u16 renew_rc;		/* the retrace count at the last poll's renewal (poll_count) */
	u16 poll_need, poll_calm, poll_loaded;	/* lately: the most any frame needed, us; frames calm; a load */
	u32 poll_prev_tb;	/* when the poll before it came */
	u32 pass_poll_tb;	/* when the poll of the frame being made, or last made, came */
	u32 built_poll_tb;	/* when the poll of the last frame built came */
	u16 vb_cleared;		/* renders kept from the visual buffer fix's skip (vb_keep_only_if_behind) */
	u16 off_rc;		/* poll_rc of a read put off to its rollback's end, until its renewal; 0: none (poll_count) */
	u32 off_tb;		/* and when its line came */
	/* direct_track: the retrace count at the polls (as poll_tb, poll_prev_tb, pass_poll_tb), and its state */
	u16 poll_rc, poll_prev_rc, pass_poll_rc;	/* (its low 16 bits: differences of a few) */
	u8 direct_skip;		/* a frame not to draw, asked of the visual buffer fix and not taken yet */
	u8 direct_is;		/* 1: frames go up at the retrace after their poll's (since the last skip, or by themselves); 4: the last frame drawn was level; 8: a run level ended in play: no skip (more) in this game */
	u16 direct_hold;	/* frames drawn to stay a refresh behind for, before trying again */
	u16 deep_game;		/* this game's passes too long for a frame level (DIRECT_FIT_US): the report's */
	u16 direct_run;		/* frames drawn since the last skip */
	u32 direct_loads;	/* load_waits, at the last frame drawn */
	u8 direct_skips, direct_overruns;	/* (the report's) */
	u16 direct_behind;	/* (the report's) */
	u16 sync_lead;		/* sync_early: the pad read no later than this before the retrace, to stay level */
	u16 net_excused;	/* late frames in play put level without counting toward a step down: the network's, a file load's (the report) */
	u16 vt_count;		/* video_through's let-throughs, wrapping (RB_VERIFY: a check across one is not made) */
	u8 retrace_none;	/* the last retrace had no new frame to put up (vi_retrace); PUT_UP: got one since (late_flip) */
	u8 late_flips;		/* frames put up just after the retrace they were drawn too late for (this game, to 255) */
	/* early rollback (rb_idle, er_pad) */
	s32 er_frame;		/* the frame renewed early, its pad still to be read (0: none) */
	u32 er_tb;		/* when rb_idle last looked; in a rollback, when its last frame began (refresh_wait) */
	s32 er_off;		/* the last frame er_put_off put its rollback off for */
	u8 er_off_run;		/* and how many frames running */
	u8 er_rng;		/* the random bits that renewal's pad got (RB_NEXT) */
	u8 er_sent;		/* its 0xB0 has gone: 2 its answer not read yet, 1 answered (0 again if the answer was a skip) */
	u8 pq_max;		/* the game's raw pad queue at its polls: the most entries waiting (this game, the report) */
	u8 pq_full;		/* polls that found it full: the push after drops a pad already sent (this game) */
	u16 rerun_us;		/* a frame run again, its mean time lately (refresh_wait) */
	u32 codeset_lo, codeset_hi;	/* the codeset left out of the savestates (codeset_bounds), or 0 */
	u32 ucf_ring;		/* UCF's pad buffer's ring, saved and loaded with the game (codeset_bounds), or 0 */
	u32 er_n;		/* renewals made early (this game) */
	/* skip_capture, sk_fall_back */
	s32 sk_frame;		/* the frame whose capture was left out, while Slippi can still ask for it (0: none) */
	u16 sk_skips[2];	/* captures left out (this game): [0] a pass's X+1 (sk_final), [1] its new frame X+2 */
	u16 sk_falls[2];	/* of them asked for: the frame before loaded and run again, one frame more (this game) */
	u8 sk_state;		/* 1: a load, no capture since; 2: one capture since; 3: more; 0 otherwise */
	u8 sk_lost;		/* asked for, and not to be had (this game): Slippi's state is lost, as on a miss */
	u8 sk_which;		/* sk_frame is a pass's X+1 (0) or X+2 (1) */
	u8 countdown_hold;	/* DIRECT_HOLD_1F: skip one early-poll VI interrupt at poll_early_on (f40) */
} Engine;
typedef char engine_fits_glue[sizeof(Engine) <= 0x360 ? 1 : -1];	/* find_engine.inc: ENGINE_SIZE */

#if defined(RB_CENSUS) && !defined(RB_HOST)
static void census_protect(u32 n);
#endif
static void file_protect(Engine *e);
static void file_unprotect(void);
static void wp_hook(void);
#ifndef RB_HOST
static void hang_mark(u32 what, u32 arg);
#else
#define hang_mark(w, a) ((void)0)
#endif
typedef char engine_early_fields[__builtin_offsetof(Engine, early_pad) == 0x78 ? 1 : -1];	/* glue.s, pad_shim */

u64 timebase(void);
u32 irq_off(void);
void irq_restore(u32 msr);
void flush_code(u32 address, u32 bytes);
void store_lines(u32 address, u32 lines);
void kill_lines(u32 address, u32 lines);
void flush_lines(u32 address, u32 lines);
void zero_lines(u32 address, u32 lines);
u32 rd_bat(int i);
u32 rd_hid4(void);
void set_hid4(u32 v);
u32 rd_xbat(int i);
void set_dbat0(u32 upper, u32 lower);
void set_dbat2(u32 upper, u32 lower);
void set_dbat3(u32 upper, u32 lower);
void set_dbat6(u32 upper, u32 lower);
u32 rd_sdr1(void);
void wr_sdr1(u32 v);
u32 rd_sr(u32 ea);
void wr_sr(u32 ea, u32 v);
void tlb_flush(void);
void tlb_kill(const u16 *pages, u32 n);
void set_dec(u32 ticks);
u32 pad_shim_at(void);
u32 early_shim_at(void);
u32 idle_shim_at(void);
u32 vi_shim_at(void);
u32 dsi_stub_at(void);
u32 dsi_tramp_at(void);
u32 quiet_sites_at(void);
#ifdef RB_PROF
u32 dec_shim_at(void);
#endif
#define DSI_STUB_TRAMP 40	/* dsi_stub's lis/ori of dsi_tramp's address (glue.s) */
u32 load_shim_at(void);
void lc_on(void);
void lc_off(void);
u32 lc_queue(void);
void lc_load(u32 lc, u32 phys, u32 blocks);
void lc_store(u32 lc, u32 phys, u32 blocks);

static u32 rd32(u32 a) { return *(volatile u32 *)a; }
static u8 rd8(u32 a) { return *(volatile u8 *)a; }
static u32 table_at(u32 off) { return off - HOT_FROM < HOT_END - HOT_FROM ? HOT + (off - HOT_FROM) : M2(RB_SCRATCH + off); }
static u16 *t16(u32 off) { return (u16 *)table_at(off); }
static u8 *t8(u32 off) { return (u8 *)table_at(off); }
static u32 *t32(u32 off) { return (u32 *)table_at(off); }
static u32 store_phys(const Engine *e, u32 s)
{
	if (s >= STORES)	/* (counted from the pool's top down: ids stay when pages at its low end go back) */
		return e->mem1_phys + ((STORES + e->mem1_n - 1 - s) << 12);
	return RB_SCRATCH + STORES_AT + (s << 12);
}
typedef struct {
	u32 slots, cap, ld, recl;	/* PERF rb g: m1=<slots>/<cap>/<ld>/<recl>/<low, KiB>/<gives> */
	u32 low;			/* the least the game's heap had free below the pool (mem1_idle_reclaim), bytes */
	u32 gives;			/* times the heap ran out and pages went back to it (rb_heap_short) */
	u32 hd;				/* the heap the pool is in: its descriptor (OSAlloc.c: size, free cells, allocated ones) */
	u32 end;			/* the end of the free cell it and the tables were cut from */
	u16 base_cur;			/* O(1) rotating cursor into T_TRACK[0..tracked-1] for base[] reclaim */
	u16 last_n;			/* last capture's page count (idle headroom target) */
	u8 idle_done;			/* 1: no unprotected MEM1 slots left to reclaim until next capture/retire */
	u8 cap_has_m1;			/* bit i: capture slot i may still hold MEM1 stores (O(1) skip when 0) */
	u8 ends;			/* Engine.ends at the last look at that, its low byte */
	u8 pad;
} Mem1Stat;
typedef char mem1_stat_fits[sizeof(Mem1Stat) <= (T_BASE - T_MEM1_STAT) ? 1 : -1];
static Mem1Stat *m1s(void) { return (Mem1Stat *)t32(T_MEM1_STAT); }
static u32 be32(const u8 *p) { return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3]; }
/* How many opponents (T_REMOTES) */
static u32 remotes(void)
{
	u32 n = *SCRATCH_WORD(T_REMOTES);
	return n == 2 || n == 3 ? n : 1;
}
#ifdef RB_TRACE
static void tr_event(u32 kind, u32 a, u32 b);
#define TR(kind, a, b) tr_event(kind, a, b)
#define tr_vi_state(w) ((void)0)	/* (tr_vi_state: the ring fills, and a game's later events are lost) */
static void tr_stamp(u32 kind);
#define TS(kind) tr_stamp(kind)
#else
#define TR(kind, a, b) ((void)0)
#define tr_vi_state(w) ((void)0)
#define TS(kind) ((void)0)
#endif

/* ---- the report ---------------------------------------------------------- */

/* The line being written: its two fields (0xDA kind 4), and where the next character goes. One, at a fixed place:
 * lines are written from the game's thread only, each to its end, and no writer takes its address or the buffers'
 * (some 200 calls, a word each: the codes' region is nearly full). */
typedef struct {
	char *p, *end;
	char a[48], b[64];
} Out;
#define OUT_LINE ((Out *)t32(T_OUT))

COLD static void put_c(char c)
{
	Out *o = OUT_LINE;
	if (o->p < o->end)
		*o->p++ = c;
}

/* Text without string constants (they would be data): up to 4 characters
 * packed in an immediate, C4('c','p','u','=') */
#define C4(a, b, c, d) (((u32)(a) << 24) | ((u32)(b) << 16) | ((u32)(c) << 8) | (u32)(d))

COLD static void put4(u32 w)
{
	int i;
	for (i = 24; i >= 0; i -= 8)
		if ((w >> i) & 0xFF)
			put_c((char)((w >> i) & 0xFF));
}

COLD static void put_u(u32 v)
{
	char d[10];
	int n = 0;
	do {
		d[n++] = (char)('0' + v % 10);
		v /= 10;
	} while (v);
	while (n)
		put_c(d[--n]);
}

COLD static void put_x(u32 v)
{
	int i;
	for (i = 28; i >= 0; i -= 4) {
		u32 d = (v >> i) & 0xF;
		put_c((char)(d < 10 ? '0' + d : 'a' + d - 10));
	}
}

__attribute__((unused)) COLD static void put_su(char sep, u32 v)
{
	put_c(sep);
	put_u(v);
}

__attribute__((unused)) COLD static void put_sx(char sep, u32 v)
{
	put_c(sep);
	put_x(v);
}

/* A mean, sum / n (0 of none) */
__attribute__((unused)) COLD static void put_avg(char sep, u32 sum, u32 n)
{
	put_su(sep, n ? sum / n : 0);
}

/* " name=avg/max" */
__attribute__((unused)) COLD static void put_stat(u32 name, u32 sum, u32 n, u32 max)
{
	put4(name);
	put_avg('=', sum, n);
	put_su('/', max);
}

/* A line's start: "rb " and up to 2 characters */
__attribute__((unused)) COLD static void out_rb(u32 tag)
{
	Out *o = OUT_LINE;
	o->p = o->a;
	o->end = o->a + 47;
	put4(C4('r', 'b', ' ', tag >> 8));
	if (tag & 0xFF)
		put_c((char)tag);
}

/* Its first field's end, and on in the second */
__attribute__((unused)) COLD __attribute__((noinline)) static void out_b(void)
{
	Out *o = OUT_LINE;
	*o->p = 0;
	o->p = o->b;
	o->end = o->b + 63;
}

__attribute__((unused)) COLD __attribute__((noinline)) static void put_us(const u32 *p, u32 n)
{
	while (n--)
		put_su(' ', *p++);
}

/* The line's end: to the kernel's log (0xDA kind 4: the two fields, 48 and 64 bytes) */
COLD __attribute__((noinline)) static void say(void)
{
	u8 raw[0x80 + 32];
	u8 *buf = (u8 *)(((__UINTPTR_TYPE__)raw + 31) & ~(__UINTPTR_TYPE__)31);
	Out *o = OUT_LINE;
	int i;
	*o->p = 0;
	for (i = 0; i < 0x80; i++)
		buf[i] = 0;
	buf[0] = 0xDA;
	buf[1] = 4;
	for (i = 0; i < 47 && o->a[i]; i++)
		buf[0x10 + i] = (u8)o->a[i];
	for (i = 0; i < 63 && o->b[i]; i++)
		buf[0x40 + i] = (u8)o->b[i];
	FN_EXITransferBuffer(buf, 0x80, 1);
}

/* 0xD9 [version, state]: 0 asks whether to roll back this game (the
 * answer), 1 says ready, 2 failed */
COLD static int tell_kernel(int state)
{
	u8 raw[64];
	u8 *buf = (u8 *)(((__UINTPTR_TYPE__)raw + 31) & ~(__UINTPTR_TYPE__)31);
	buf[0] = CMD_ROLLBACK;
	buf[1] = RB_VERSION;
	buf[2] = (u8)state;
	FN_EXITransferBuffer(buf, 3, 1);
	buf[0] = 0;
	FN_EXITransferBuffer(buf, 1, 0);
	return buf[0] == 1;
}

/* ---- which pages a savestate covers ---------------------------------------- */

static u32 overlap(u32 a0, u32 a1, u32 b0, u32 b1)
{
	u32 lo = a0 > b0 ? a0 : b0, hi = a1 < b1 ? a1 : b1;
	return hi > lo ? hi - lo : 0;
}

/* The savestate's bytes in [p0, p1): the regions less the excludes */
static u32 covered(const u32 *list, u32 p0, u32 p1)
{
	u32 n = 0, r;
	for (r = 0; r < 4; r++) {
		u32 r0 = list[2 * r], r1 = list[2 * r + 1], o = overlap(p0, p1, r0, r1);
		const u32 *x;
		if (!o)
			continue;
		n += o;
		if (r0 < p0)
			r0 = p0;
		if (r1 > p1)
			r1 = p1;
		for (x = list + 8; x[0]; x += 2)
			n -= overlap(r0, r1, x[0], x[1]);
	}
	return n;
}

/* ---- the page table ----------------------------------------------------------- */

/* Map MEM1 page p (0x80000000 + p * 4 KB) in the page table: its primary
 * group, else its secondary one. Returns 0 when both are full. */
static int map_page(u32 htab, u32 p, u32 lower)
{
	u32 ea = 0x80000000u + (p << 12);
	u32 hash = (VSID ^ ((ea >> 12) & 0xFFFF)) & 0x7FFFF;
	u32 api = (ea >> 22) & 0x3F, h, s;
	for (h = 0; h < 2; h++) {
		u32 g = (h ? ~hash : hash) & 0x3FF;
		for (s = 0; s < 8; s++) {
			u32 *w = (u32 *)M2(htab + g * 64 + s * 8);
			if (w[0] & 0x80000000u)
				continue;
			w[1] = (p << 12) | lower;
			w[0] = 0x80000000u | (VSID << 7) | (h << 6) | api;
			t16(T_PTE_OF)[p] = (u16)(g * 8 + s);
			return 1;
		}
	}
	return 0;
}

/* Slippi's region C (0x8065C000-0x8071B000) holds the GPU's command FIFO's
 * end, the OS heaps' descriptors (OSInitAlloc), a small heap, and the audio
 * heap (HSD_AudioMalloc: the sound engine's buffers, HSD DevCom's requests;
 * its handle at 0x804D6018). The FIFO is read by the GPU meanwhile, and the
 * sound engine (whose other state Slippi leaves out already) goes on with the
 * DSP and the disc: rewinding half of it hangs the game at a scene change. So
 * the FIFO, the audio heap and its descriptor are left out. The audio heap's
 * bounds are its cells' (OSAlloc's cells tile a heap: prev, next, size),
 * checked against its size. Appends them to the list at `x` (after the static
 * excludes, in order) and ends it; 0 when the layout is not this one. */
/* Slippi's online codeset, and SlippWii's codes in it: left out of the savestates. Slippi's bootloader
 * puts it at the arena's start (GeckoHeapPtr), on a Wii inside 0x8065C000-0x8071B000, a range Slippi
 * Dolphin saves (there the codeset is in low memory, which it does not). Code does not change, but some
 * codes keep their data inside themselves: a load rewound them on a Wii and not on a PC (seen: the test
 * bot's own state, since it went into the codeset: its presses sent up to 8 frames late or credited
 * to a later read, 2026-11-23). [*lo, *hi): 0 when the list is not what it should be. */
#define GECKO_HEAP_PTR 0x80005600u
/* UCF 0.84's pad buffer (its C2 at 0x8006B460, in the codeset) keeps the raw stick of the last four
 * fighter-input frames of each port inside itself, 48 bytes after its first word (a bl over them),
 * pushed once a frame run. UCF's shield SDI, SDI, dashback and wiggle read the newest sample less the
 * one two pushes before. Left out with the codeset, a re-run frame pushed again: after a load of
 * 1845 and a run of 1845 and 1846, "two before 1846" was 1845's, not 1844's, and the Wii skipped a
 * shield SDI step a straight run takes (b120 s43, and b105 s44 and s65, from every copy in both
 * replays: the ring per copy predicts each side's steps). So the ring is saved and loaded like the
 * game; *ring is its address, or 0 when the codeset has no such code. */
#define UCF_PAD_BUFFER 0xC206B460u
#define UCF_RING_LEN 48u
COLD static void codeset_bounds(u32 *lo, u32 *hi, u32 *ring)
{
	u32 at = rd32(GECKO_HEAP_PTR), end, off = 8;
	*lo = *hi = *ring = 0;
	if (at < 0x80400000u || at >= 0x81700000u || rd32(at) != 0x00D0C0DEu || rd32(at + 4) != 0x00D0C0DEu)
		return;
	end = at + 0x14000u;	/* (so_files.c: MAX_GCT) */
	while (at + off + 8 <= end) {
		u32 w = rd32(at + off), v = rd32(at + off + 4), type = (w >> 24) & 0xFE;
		if (w == UCF_PAD_BUFFER && v > 7 && rd32(at + off + 8) == 0x480000B1u)
			*ring = at + off + 12;
		if ((w & 0xF0FFFFFFu) == 0xF0000000u && v == 0) {
			*lo = at;
			*hi = (at + off + 8 + 31) & ~31u;
			return;
		}
		off += type == 0xC0 || type == 0xC2 ? 8 + v * 8 : type == 0x06 ? 8 + ((v + 7) & ~7u) : 8;
	}
}

COLD static int add_audio_excludes(u32 *x)
{
	u32 heaps = rd32(0x804D7360), n = rd32(0x804D7364), audio = rd32(0x804D6018);
	u32 fifo = 0x80000000u | (rd32(0xCC00300C) & 0x03FFFFE0u), desc, lo = ~0u, hi = 0, l, count = 0;
	x[0] = x[1] = 0;
	if (heaps < 0x8065C000u || heaps >= 0x8071B000u || n > 16 || audio >= n || fifo >= heaps)
		return 0;
	desc = heaps + audio * 12;
	for (l = 1; l <= 2; l++) {	/* the free cells, the allocated ones */
		u32 cell = rd32(desc + l * 4);
		while (cell && count++ < 4096) {
			if (cell < 0x80000000u || cell >= 0x81800000u)
				return 0;
			if (cell < lo)
				lo = cell;
			if (cell + rd32(cell + 8) > hi)
				hi = cell + rd32(cell + 8);
			cell = rd32(cell + 4);
		}
	}
	if (hi - lo != rd32(desc) || lo < heaps + n * 12 || hi > 0x8071B000u)
		return 0;
	*x++ = fifo;	/* the FIFO's end, up to the descriptors */
	*x++ = heaps;
	*x++ = desc;	/* the audio heap's descriptor */
	*x++ = desc + 12;
	*x++ = lo;	/* the audio heap */
	*x++ = hi;
	x[0] = x[1] = 0;
	return 1;
}

/* MEM2 at 0x90000000, cached, by one of Broadway's extra DBATs (HID4's SBE):
 * the scratch is reached there; mapping it again would be two BATs for one
 * address, which the CPU does not define. */
static int mem2_mapped(void)
{
	int i;
	if (!(rd_hid4() & 0x02000000u))
		return 0;
	for (i = 0; i < 8; i += 2) {
		u32 u = rd_xbat(i), l = rd_xbat(i + 1), size = ((u >> 2 & 0x7FF) + 1) << 17;
		if ((u & 2) && (u & 0xFFFE0000u) == 0x90000000u && (l & 0xFFFE0000u) == 0x10000000u &&
		    !(l & 0x28) && RB_SCRATCH + 0x1000000 <= 0x10000000u + size)	/* cached (no I, no W), reaching the scratch */
			return 1;
	}
	return 0;
}

/* A miss of Broadway's second-level cache reads 32 bytes, as Gekko's does. With HID4's L2FM at 1 it
 * reads the 64 of its line, which a pass of several frames, reading its way through the game's objects,
 * finishes 5 to 10% sooner with (J1226-066: 3 loops 0.6 to 0.9 ms). Only while an online match plays:
 * no other scene's timing changes. Interrupts off (set_hid4).
 * The other 32 bytes come unasked, so a copy into memory that is not the CPU's (the disc's) can be
 * behind a line read just before it: disc_fresh.s. */
#define HID4_L2FM 0x60000000u
#define HID4_L2FM_64 0x20000000u
static void fetch64(int on)
{
	set_hid4((rd_hid4() & ~HID4_L2FM) | (on ? HID4_L2FM_64 : 0));
}

/* The tables are at physical `at`, the page table at `table` */
COLD static void hot_map(Engine *e, u32 at, u32 table)
{
	set_dbat6(HOT_VA | 3, at | 2);	/* (128 KB, cached, read/write) */
	*SCRATCH_WORD(T_HOT_AT) = at;
	*SCRATCH_WORD(T_HOT_AT + 4) = e->htab = table;
}

/* Melee's file heaps. At boot HSD_OSInit takes the OS arena whole, from the audio heap's end (Slippi's
 * region C's end) to __OSArenaHi, and lbHeap divides it: the HSD heap, Slippi's fourth region, and around
 * it the heaps the disc's files are loaded into (Seq and Stay below, AllM, the preload cache, above).
 * Slippi Dolphin saves none of the latter (SlippiSavestate.cpp: loaded files taken to stay as loaded),
 * and nor did this engine. (lbHeap's own state at 0x80431FA0 reads 0 there in a game: not its bounds.)
 * But Melee writes some of them in play. Samus's
 * grapple, at its spawn (it_802B75FC), computes its link spacing and retract and pull speeds into the
 * article data of her file, which every grapple reads: a second grapple sets the first one's speeds. A
 * load back across that spawn left the new values, and the first grapple ran the frames again at the
 * wrong speed: item 0x60 ended 1 and 4 frames apart from the other side's (b126h, b143c50s63; in both,
 * by the replays, Slippi Dolphin's rollback was the one that went back across the spawn, 2026-12-02).
 * Here those pages are write-protected at a game's start (class 3); the first write to one faults, and
 * rb_dsi saves the page as it was before it (file_page_save, class 4): from then on it is saved and
 * rewound like the game's. The parts of the arena inside Slippi's regions stay as they were. */
#define OS_ARENA_HI 0x804D7370u	/* __OSArenaHi */

/* MEM1 or MEM2 at physical p, uncached: by a BAT whatever the page table says. The table is flushed and written so: by
 * its own mapping, a flush of one of its lines could walk the table for that line's page and leave in the cache a
 * group this scan then clears in memory, its old C bits still seen (dcbf goes by the physical address). */
#ifdef RB_HOST	/* (the PC's test has memory once) */
#define UNCACHED(p) M2(p)
#else
#define UNCACHED(p) ((p) | 0xC0000000u)
#endif

/* The tables (HOT) to physical `to`, the page table to `table`, interrupts off: copied, then found there. With the
 * MMU on, the page table is in use while it is copied: a page's C bit set meanwhile (the stack's) is added once the
 * copy is the one in use. */
COLD static void hot_to(Engine *e, u32 to, u32 table)
{
	u32 i;
	for (i = 0; i < HOT_END - HOT_FROM; i += 4)
		*(volatile u32 *)M2(to + i) = *(volatile u32 *)(HOT + i);
	flush_lines(HOT, (HOT_END - HOT_FROM) / 32);	/* (none written back later, over what the game puts there) */
	if (e->mmu) {	/* (read from memory, as a scan does: changed_pages) */
		flush_lines(UNCACHED(e->htab), 0x10000 / 32);
		for (i = 0; i < 0x10000; i += 4)
			*(volatile u32 *)M2(table + i) = *(volatile u32 *)M2(e->htab + i);
		flush_lines(M2(table), 0x10000 / 32);
		wr_sdr1(table);
		tlb_flush();
		flush_lines(UNCACHED(e->htab), 0x10000 / 32);
		for (i = 4; i < 0x10000; i += 8)
			if (*(volatile u32 *)M2(e->htab + i) & 0x80)
				*(volatile u32 *)M2(table + i) |= 0x80;
		flush_lines(M2(table), 0x10000 / 32);
	}
	hot_map(e, to, table);
}

/* MEM1 primary savestate pool: claim up to MEM1_MAX_SLOTS 4 KB pages from the top of OSAlloc's
 * largest free cell in the game heap, leaving MEM1_RESERVE at the bottom so OSAlloc allocation
 * choices stay identical to Dolphin. Appends [lo, hi) to T_LIST's exclude list so savestates never
 * track, save, protect, or overwrite our pool pages. They go back to the game's heap at the game's
 * end (mem1_end), or before if the heap runs out (rb_heap_short). Only whole pages are left out: the
 * one the heap ends inside (0x811DE000 in a game) holds nothing of the pool's, and is saved from the
 * start, as nothing would see to it once it had gone back. */
COLD __attribute__((noinline)) static void mem1_find(Engine *e, u32 *list, u32 *x)
{
	u32 heaps = rd32(OS_HEAP_ARRAY), cur = rd32(OS_CURRENT_HEAP), hd = heaps + cur * 12, cell, best = 0, size = 0, n = 0;
	u32 lo_h = list[6], hi_h = list[7], lo, hi, hot, slots;
	if (x + 4 > list + 2 * LIST_PAIRS || heaps < 0x80000000u || heaps >= 0x81800000u || cur >= rd32(OS_HEAP_ARRAY + 4))
		return;
	for (cell = rd32(hd + 4); cell; cell = rd32(cell + 4)) {
		u32 sz = rd32(cell + 8);
		if (cell < lo_h || cell >= hi_h || (cell & 31) || sz > hi_h - cell || n++ >= 4096)
			return;
		if (sz > size) {
			size = sz;
			best = cell;
		}
	}
	/* the cell's top: the tables, 128 KB aligned, the page table right above them if it fits there, else below */
	hot = (best + size - HOT_SIZE) & ~(HOT_SIZE - 1);
	hi = best + size - hot >= HOT_SIZE + 0x10000u ? hot : hot - 0x10000u;
	if (!best || size < MEM1_RESERVE + 2 * HOT_SIZE + 0x12000u)
		return;
	slots = (hi - best - MEM1_RESERVE) >> 12;
	if (slots > MEM1_MAX_SLOTS)
		slots = MEM1_MAX_SLOTS;
	lo = hi - (slots << 12);
	*(volatile u32 *)(__UINTPTR_TYPE__)(best + 8) = lo - best;
	kill_lines(lo, slots * 128);
	e->mem1_phys = lo & 0x3FFFFFFFu;
	e->mem1_n = (u16)slots;
	m1s()->slots = slots;
	m1s()->low = lo - best;
	m1s()->hd = hd;
	m1s()->end = best + size;
	x[0] = lo;
	x[1] = (best + size) & ~0xFFFu;
	x[2] = x[3] = 0;
	hot_to(e, hot & 0x3FFFFFFFu, (hi == hot ? hot + HOT_SIZE : hi) & 0x3FFFFFFFu);
}

/* [lo, hi) to the game's heap at descriptor hd: a free cell more in its list, one with the free cells it
 * touches, by the game's own DLInsert (OSAlloc.c; what OSFreeToHeap ends with) */
COLD __attribute__((noinline)) static void heap_grow(u32 hd, u32 lo, u32 hi)
{
	GAME_W32(lo + 8, hi - lo);
	GAME_W32(hd + 4, DL_INSERT(rd32(hd + 4), lo));
}

/* A game over, or not set up after all: what the pool still has back to the heap it was cut from, which still
 * stands (or rb_heaps_reset left no pool: every heap Melee destroys goes through lbHeap_80015900). The tables go to
 * MEM2 first: with all else given back already, the free cell's header would be written over them, or over the page
 * table in use. */
COLD static void mem1_end(Engine *e)
{
	u32 msr = irq_off();
	if (e->mem1_phys) {
		hot_to(e, HOT_M2, HTAB_M2);
		heap_grow(m1s()->hd, 0x80000000u + e->mem1_phys, m1s()->end);
	}
	e->mem1_n = 0;
	e->mem1_phys = 0;
	irq_restore(msr);
}

/* The page table on: build it (the C bits clear), then hand MEM1 above 2 MB
 * from the BATs to it. Also classifies every page (T_CLASS) and keeps the
 * region list with the heap's bounds (T_LIST). Interrupts off throughout. */
COLD static void mmu_on(Engine *e, Data *d)
{
	u32 msr = irq_off(), p, lower, *list, arena_lo, arena_hi;
	e->bat0u = rd_bat(0);
	e->bat0l = rd_bat(1);
	e->bat2u = rd_bat(4);
	e->bat2l = rd_bat(5);
	e->bat3u = rd_bat(6);
	e->bat3l = rd_bat(7);
	if (e->bat3u || (e->bat0u & 0xFFFE0000u) != 0x80000000u || !mem2_mapped()) {	/* not the layout we know */
		e->failed++;
		irq_restore(msr);
		return;
	}
	e->sdr1 = rd_sdr1();
	e->sr8 = rd_sr(0x80000000u);
	hot_map(e, HOT_M2, HTAB_M2);	/* (until mem1_find) */
	zero_lines(HOT, (HOT_END - HOT_FROM) / 32);

	list = t32(T_LIST);
	for (p = 0; p < 2 * LIST_PAIRS - 2 && (p < 8 || d->list[p] || d->list[p + 1]); p += 2) {
		list[p] = d->list[p];
		list[p + 1] = d->list[p + 1];
	}
	list[p] = list[p + 1] = 0;
	list[6] = rd32(0x804D76B8);	/* the heap */
	list[7] = rd32(0x804D76BC);
	if (!add_audio_excludes(list + p)) {
		e->failed++;
		irq_restore(msr);
		return;
	}
	{
		/* the codeset (codeset_bounds), when it overlaps nothing left out already */
		u32 lo, hi, ring, *x;
		codeset_bounds(&lo, &hi, &ring);
		for (x = list + 8; lo && x[0]; x += 2)
			if (overlap(lo, hi, x[0], x[1]))
				lo = 0;
		if (lo && x + 6 <= list + 2 * LIST_PAIRS) {
			x[0] = lo;
			x[1] = hi;
			if (ring) {	/* the codeset less UCF's ring (codeset_bounds) */
				x[1] = ring;
				x[2] = ring + UCF_RING_LEN;
				x[3] = hi;
				x += 2;
				e->ucf_ring = ring;
			}
			x[2] = x[3] = 0;
			e->codeset_lo = lo;
			e->codeset_hi = hi;
		}
	}
	{
		u32 *x = list + 8;
		while (x[0])
			x += 2;
		mem1_find(e, list, x);
	}
	zero_lines(M2(e->htab), 0x10000 / 32);
	lower = (e->bat0l & 0x78) | 2;	/* the game's WIMG, read/write */
	arena_lo = list[5];	/* (region C's end) */
	arena_hi = rd32(OS_ARENA_HI);
	if (arena_lo >= arena_hi || arena_lo < 0x80000000u + (FIRST << 12) || arena_hi > 0x80000000u + (PAGES << 12))
		arena_lo = arena_hi = 0;	/* (not the layout we know: no file pages) */
	for (p = 0; p < PAGES; p++) {
		u32 p0 = 0x80000000u + (p << 12), c = covered(list, p0, p0 + 4096), r;
		t8(T_CLASS)[p] = (u8)(c == 0 ? 0 : c == 4096 ? 1 : 2);
		if (!c && p >= FIRST && p0 >= arena_lo && p0 + 4096 <= arena_hi) {
			for (r = 0; r < 8 && !overlap(p0, p0 + 4096, list[r], list[r + 1]); r += 2)
				;
			if (r == 8)	/* in none of Slippi's regions (an exclude's page is no file's) */
				t8(T_CLASS)[p] = 3;
		}
		if (p >= FIRST && !map_page(e->htab, p, lower)) {
			e->failed++;
			irq_restore(msr);
			return;
		}
	}
	flush_lines(M2(e->htab), 0x10000 / 32);

	wr_sdr1(e->htab);
	wr_sr(0x80000000u, VSID);
	tlb_flush();
	set_dbat2(0, 0);	/* its 0x81000000-0x81800000 to the page table */
	set_dbat0(BAT_2MB_U, e->bat0l);
	tlb_flush();
	fetch64(1);
	e->mmu = 1;
	irq_restore(msr);
}

COLD static void mmu_off(Engine *e)
{
	u32 msr = irq_off();
	fetch64(0);
	set_dbat0(e->bat0u, e->bat0l);
	set_dbat2(e->bat2u, e->bat2l);
	set_dbat3(e->bat3u, e->bat3l);
	tlb_flush();
	wr_sr(0x80000000u, e->sr8);
	wr_sdr1(e->sdr1);
	e->mmu = 0;
	hot_map(e, HOT_M2, HTAB_M2);
	e->active = 0;
	irq_restore(msr);
}

/* ---- the copies ------------------------------------------------------------- */

/* One 4 KB copy through locked-cache buffer i & 3: physical addresses.
 * HID2's queue length need not count the transfer in progress, so a buffer
 * is reused only with at most 4 operations queued: then its last store is
 * done even with one more running (the 3 newer pages hold the other 3). */
static void dma_page(u32 i, u32 dst, u32 src)
{
	u32 lc = LC + (i & 3) * 4096;
	while (lc_queue() > 4)
		;
	lc_load(lc, src, 128);
	lc_store(lc, dst, 128);
}

/* Every transfer queued so far done. An empty queue may still have its last
 * one running, so a 32-byte store goes in behind it, and once the engine has
 * taken that (the queue empty again), all before it are done: it runs them
 * in order. */
#ifndef RB_HOST
static u32 rd_hid2(void)
{
	u32 v;
	__asm__ volatile("mfspr %0, 920" : "=r"(v));
	return v;
}
/* (diagnostics: a wait that never ends notes HID2, its DMA queue and error bits, for the
 * kernel's hang report: T_HANG_DIAG + 36) */
static void dma_spin(void)
{
	u32 n = 0;
	while (lc_queue())
		if (++n == 5000000)
			*(volatile u32 *)(0xD0000000u | (RB_SCRATCH + T_HANG_DIAG + 36)) = rd_hid2();
}
#else
static void dma_spin(void)
{
	while (lc_queue())
		;
}
#endif

static void dma_wait(void)
{
	dma_spin();
	lc_store(LC, RB_SCRATCH + T_FENCE, 1);
	dma_spin();
}

/* The locked cache stays on from a game's first capture to its end: half the data cache
 * locked, the game was no slower (1-loop passes' start to copy: 5.9-6.6 ms held, 5.3-7.4 not,
 * the same stages), and a capture or load saves turning it on and off (dcbst of 32 KB and
 * dcbz_l of 16 KB each time). */
static void lc_begin(void)
{
	u32 *on = t32(T_LC_ON);
	if (*on)
		return;
	set_dbat3(BAT_LC_U, BAT_LC_L);
	lc_on();
	*on = 1;
}

static void lc_off_now(void)
{
	u32 *on = t32(T_LC_ON);
	if (!*on)
		return;
	dma_wait();
	lc_off();
	set_dbat3(0, 0);
	*on = 0;
}

static void lc_end(void)
{
	dma_wait();
}

/* ---- the savestates ----------------------------------------------------------- */

static void copy_range(u32 lo, u32 hi, u32 src);
static void saved_ranges(u32 p, const u32 *keep, u32 src, Engine *e);
#ifdef RB_VERIFY
static void verify_range(u32 lo, u32 hi, u32 src, Engine *e);
#endif

static u32 alloc_store(Engine *e)
{
	if (e->mem1_free_n) {
		m1s()->cap++;
		return STORES + t16(T_MEM1_FREE)[--e->mem1_free_n];
	}
	return t16(T_FREE)[--e->free_stores];
}

static void free_store(Engine *e, u32 s)
{
	if (s >= STORES)
		t16(T_MEM1_FREE)[e->mem1_free_n++] = (u16)(s - STORES);
	else
		t16(T_FREE)[e->free_stores++] = (u16)s;
}

static void free_rec(Engine *e, u32 r)
{
	t16(T_REC_NEXT)[r] = (u16)e->rec_free;
	e->rec_free = r;
	e->free_recs++;
}

/* ---- the OS alarm queue ---------------------------------------------------------- */

/* The queue (OSAlarm: handler, tag, fire (s64), prev, next, ...) is left out
 * of savestates (glue.s): it links the I/O drivers' alarms, which are not
 * rewound, and the game's (the controller sampling alarm, lb_804329F0), which
 * are. So each capture notes the alarms queued, and each load relinks the
 * queue from the alarms armed after it: the ones queued now and the ones
 * queued at the frame loaded, each as it is now in memory. */
static int alarm_ok(u32 a)
{
	return a >= 0x80000000u && a < 0x81800000u && !(a & 3);
}

#if defined(RB_WALK) && !defined(RB_HOST)
/* ---- RB_WALK: the game's free lists ------------------------------------------------
 *
 * Tests (build_online_boot.py --rollback-walk): the engine as a player has it, and after each load,
 * before each capture and at each frame's end (the game's own thread, between frames) it walks the
 * free lists of the game's three allocators: HSD's memory pieces (class.c: memory_list's entries,
 * each a list as long as its nb_free), HSD's object pools (objalloc.c: alloc_datas, each a list as
 * long as its `free`) and the scene heap's free cells (OSAlloc.c: prev, next, size). The crash after
 * a lag spike's deepest rollback (2026-11-10) was each time an allocation that found data where a
 * list's pointer belongs; this says at which moment a list first is not what it should be:
 *   rb WALK <what: 1 a piece list's pointer, 2 its length, 3 a pool's pointer, 4 its length, 5 a heap
 *            cell> <when: 1 after a load, 2 before a capture, 3 a frame's end> <that frame, or the
 *            game's tick> <the game's tick> <walks so far>
 *   | <the entry, pool or heap> <the pointer that is none, or the length> <the node before it, or the
 *     count> <that node's first three words>
 * and the kernel adds its record of the last polls, captures and loads (so_exi.c). Then, of the page
 * that node is in:
 *   rb WALP <the page> <its class: 1 saved whole, 2 in part> <its C bit> <where in the last load's or
 *            capture's pages, 65535: not among them> <1: a capture's copy of it is kept, 0: only the base's>
 *   | <the node's first word now> <in the page's newest copy> <in the base's> <the last load's frame
 *     << 1, or the last capture's << 1 | 1> <its pages>
 * (the newest copy's word a pointer and the page's not: the load did not put the page back, or not
 * all of it; both alike and no pointer: the copy was made of a page already wrong.) Once a game; at
 * its end, "rb WALK 0 0 <walks> <the most nodes in one>". */
#define WALK_MEMORY_LIST 0x804D7700u	/* memory_list, nb_memory_list */
#define WALK_ALLOC_DATAS 0x804D76E0u	/* alloc_datas */
#define WALK_CURRENT_HEAP 0x804D5E00u	/* current_heap (initialize.c) */
#define WALK_HEAP_ARRAY 0x804D7360u	/* HeapArray: size, free cells, allocated cells */
#define WALK_MOST 0x4000u

#ifdef RB_DIRECT_LOG
/* With the latency probe (build_online_boot.py --latency: RB_DIRECT_LOG) the region has room for this
 * much. HSD's memory pieces only, the lists all three crashes were in; and a list found wrong ends the
 * game there, in a call to 0x57414C48 ("WALH") that the crash report shows (srr0 57414c48) with r3 the
 * entry, r4 the pointer that is none, r5 the node before it, r6 when (1 after a load, 3 a frame's
 * end: not before a capture, for room), r7 that load's frame, or 0; or, the list not
 * as long as its count (r6 | 16), r4 its length and r5 the count. The kernel's record of the last
 * polls, captures and loads follows a crash report as it is. */
#define WALK_TRAP ((void (*)(u32, u32, u32, u32, u32))0x57414C48u)
static void walk_check(Engine *e, u32 when, u32 frame)
{
	u32 list = rd32(WALK_MEMORY_LIST), nb = rd32(WALK_MEMORY_LIST + 4), i;
	if (!e->active)
		return;
	for (i = 0; i < nb; i++) {	/* (interrupts as they are: off after a load; their handlers allocate nothing) */
		u32 entry = rd32(list + i * 4), a, n = 0, prev = 0;
		if (!entry)
			continue;
		for (a = rd32(entry + 0xC); a; prev = a, a = rd32(a), n++)
			if (!alarm_ok(a) || n > WALK_MOST)
				WALK_TRAP(entry, a, prev, when, frame);
		if (n != rd32(entry + 8))
			WALK_TRAP(entry, n, rd32(entry + 8), when | 16, frame);
	}
}
#else
/* A list from `a`, each node's first word its link, `want` nodes long. 0; or 1, w[1] the pointer that
 * is none and w[2] the node before it; or 2, w[1] its length and w[2] `want`. */
static u32 walk_list(u32 a, u32 want, u32 *w, u32 *nodes)
{
	u32 n = 0, prev = 0;
	for (; a; prev = a, a = rd32(a))
		if (!alarm_ok(a) || ++n > WALK_MOST) {
			w[1] = a;
			w[2] = prev;
			return 1;
		}
	*nodes += n;
	if (n != want) {
		w[1] = n;
		w[2] = want;
		return 2;
	}
	return 0;
}

static u32 walk(u32 *w, u32 *nodes)
{
	u32 list = rd32(WALK_MEMORY_LIST), nb = rd32(WALK_MEMORY_LIST + 4), d, i, k;
	for (i = 0; alarm_ok(list) && i < nb && i < 1024; i++) {
		u32 entry = rd32(list + i * 4);
		if (!entry)
			continue;
		w[0] = entry;
		w[1] = list;
		w[2] = i;
		k = alarm_ok(entry) ? walk_list(rd32(entry + 0xC), rd32(entry + 8), w, nodes) : 1;
		if (k)
			return k;
	}
	for (d = rd32(WALK_ALLOC_DATAS), i = 0; d && i < 64; d = rd32(d + 0x28), i++) {
		w[0] = d;
		w[1] = d;
		w[2] = i;
		k = alarm_ok(d) ? walk_list(rd32(d + 4), rd32(d + 0xC), w, nodes) : 1;
		if (k)
			return 2 + k;
	}
	{
		u32 heap = rd32(WALK_HEAP_ARRAY) + rd32(WALK_CURRENT_HEAP) * 12, cell, prev = 0, n = 0;
		w[0] = heap;
		for (cell = alarm_ok(heap) ? rd32(heap + 4) : 0; cell; prev = cell, cell = rd32(cell + 4))
			if (!alarm_ok(cell) || rd32(cell) != prev || ++n > WALK_MOST) {
				w[1] = cell;
				w[2] = prev;
				return 5;
			}
		*nodes += n;
	}
	return 0;
}

static void walk_say(u32 tag, u32 what, u32 when, u32 frame, u32 tick, u32 walks, const u32 *w)
{
	u32 v[5], k;
	v[0] = what;
	v[1] = when;
	v[2] = frame;
	v[3] = tick;
	v[4] = walks;
	out_rb('W' << 8);
	put4(C4('A', 'L', tag, 0));
	for (k = 0; k < 5; k++)
		put_su(' ', v[k]);
	out_b();
	for (k = 0; w && k < 6; k++) {
		/* (the node before the pointer that is none: what is in it now) */
		u32 word = k < 3 || tag == 'P' ? w[k] : (what & 1) && alarm_ok(w[2]) ? rd32(w[2] + (k - 3) * 4) : 0;
		put_x(word);
		put_c(' ');
	}
	say();
}

/* The page of a node found wrong (walk's comment: "rb WALP") */
static void walk_page(Engine *e, u32 at)
{
	u32 p = (at - 0x80000000u) >> 12, r = t16(T_HEAD)[p], in = 0xFFFF, i, c, w[6];
	for (i = 0; i < e->verify_want; i++)
		if (t16(T_WORK)[i] == p) {
			in = i;
			break;
		}
	w[0] = rd32(at);
	c = M2(store_phys(e, r != NONE ? t16(T_REC_STORE)[r] : t16(T_BASE)[p])) + (at & 0xFFCu);
	flush_lines(c, 1);	/* (written by DMA: the cache may hold an older copy) */
	w[1] = rd32(c);
	c = M2(store_phys(e, t16(T_BASE)[p])) + (at & 0xFFCu);
	flush_lines(c, 1);
	w[2] = rd32(c);
	w[3] = e->verify_at;
	w[4] = e->verify_want;
	w[5] = 0;
	walk_say('P', p, t8(T_CLASS)[p], p >= FIRST ? (rd32(M2(e->htab + t16(T_PTE_OF)[p] * 8 + 4)) >> 7) & 1 : 2, in, r != NONE, w);
}

/* (verify_bad: said this game; verify_reported: walks; verify_have: the most nodes in one; verify_want
 * and verify_at: the last load's or capture's pages, T_WORK's, and its frame << 1, a capture's | 1.
 * The fields are RB_VERIFY's, which this build is not.) */
static void walk_check(Engine *e, u32 when, u32 frame)
{
	u32 w[3], nodes = 0, what, msr;
	if (!e->active || e->verify_bad)
		return;
	msr = irq_off();
	what = walk(w, &nodes);
	irq_restore(msr);
	e->verify_reported++;
	if (nodes > e->verify_have)
		e->verify_have = nodes;
	if (what) {
		e->verify_bad = 1;
		walk_say('K', what, when, frame, e->game_frames, e->verify_reported, w);
		if ((what & 1) && alarm_ok(w[2]) && t8(T_CLASS)[(w[2] - 0x80000000u) >> 12] &&
		    t8(T_CLASS)[(w[2] - 0x80000000u) >> 12] != 3)
			walk_page(e, w[2]);
	}
}
#endif
#endif

#if defined(RB_HWTEST) && !defined(RB_HOST)
/* ---- RB_HWTEST: is a read given what was written just before it? ----------------------
 *
 * Tests (build_online_boot.py --rollback-hwtest). The SDK ends DCStoreRange and DCFlushRange with
 * `sc`: a sync with HID0's address broadcast on, which completes on the bus (sync_bus). The engine
 * ends store_lines and flush_lines with a plain sync, clears its page table's C bits by uncached
 * writes, and then reads that memory at once by another way: the locked cache's DMA (a capture's
 * copies, the page table's scan) or a cache line's fill (the MMU's table walk). If the memory
 * controller keeps a written word for a moment and gives a read the old one, a capture has an
 * old line of a page, or a page's C bit is cleared in memory and set in the MMU's copy: a page
 * that is not what a load should have put back, which is what the crash after a lag spike's
 * rollback was (2026-11-10).
 *
 * So, HW_N times each, in the scratch (MEM2) and in the foot of the game's stack (MEM1, never
 * reached), a new word each time, and the read the first thing on the bus after the write:
 *   0  an uncached write, then the DMA's read                 (the page table's scan after its clears)
 *   1  the same with sync_bus between                         (what should never fail)
 *   2  a cached write, dcbst and a plain sync, then the DMA   (a capture's copy)
 *   3  the same with sync_bus
 *   4  dcbf, an uncached write, then a cached read            (a table walk after a C bit's clear)
 *   5  the same with sync_bus
 *   6  as 2, the line first pushed out of the first level cache by five writes to lines of its set
 *      (in MEM2, where the test has 64 KB; a game's written lines are mostly in the second level)
 *   7  the same with sync_bus
 * and each DMA is waited for with a store out of the locked cache (dma_wait), a write that pushes
 * on whatever the controller held. At each game's start, interrupts off (about 0.4 s):
 *   rb HW <1: MEM2, 2: MEM1> <HW_N> <the first read of another word than the one written: its case
 *         << 28 | its turn> <the word it got> | <such reads: case 0, 1, .. 7> */
#define T_HW 0x40000u			/* 64 KB of the scratch (T_TRACE's and T_SUMS's place) */
#define HW_STACK_FOOT 0x804DF000u	/* 2 KB: the game's stack is 0x804DEC00-0x804EEC00 and never this deep; Slippi keeps pointers at 0x804DF9E0 on */
#define HW_N 4096
#define HW_LC (LC + 3 * 4096)

/* The sync the SDK's DCStoreRange and DCFlushRange end with (their `sc`, the OS's SystemCallVector):
 * with HID0's address broadcast on, so that it completes on the bus, where the memory controller
 * sees it. */
static void sync_bus(void)
{
	u32 hid0, with;
	__asm__ volatile("mfspr %0, 1008" : "=r"(hid0));
	with = hid0 | 8;
	__asm__ volatile("mtspr 1008, %0" : : "r"(with));
	__asm__ volatile("isync");
	__asm__ volatile("sync");
	__asm__ volatile("mtspr 1008, %0" : : "r"(hid0));
	__asm__ volatile("isync");
}

static void hw_test_at(u32 cached, u32 uncached, u32 phys, u32 lines, u32 which)
{
	u32 bad[8], first = 0, first_got = 0, k, i, j;
	flush_lines(cached, lines);
	for (k = 0; k < 8; k++) {
		bad[k] = 0;
		for (i = 0; i < HW_N; i++) {
			u32 at = (i % lines) * 32, v = (k << 28) | (which << 24) | ((i * 2654435761u >> 8) & 0xFFFFFE) | 1, got;
			volatile u32 *c = (volatile u32 *)(cached + at), *u = (volatile u32 *)(uncached + at);
			if (k < 2) {
				*u = v;
			} else if (k < 4 || k >= 6) {
				*c = v;
				if (k >= 6 && lines >= 2048)
					for (j = 1; j <= 5; j++)	/* (lines 4 KB apart: one set of the first level's) */
						*(volatile u32 *)(cached + ((at + j * 4096) & 0xFFFF) + 16) = v;
				store_lines(cached + at, 1);
			} else {
				flush_lines(cached + at, 1);
				*u = v;
			}
			if (k & 1)
				sync_bus();
			if (k == 4 || k == 5) {
				got = *c;
				lc_store(LC, RB_SCRATCH + T_FENCE, 1);	/* (a write on the bus, as after the others) */
				dma_spin();
			} else {
				lc_load(HW_LC, phys + at, 1);
				dma_wait();
				got = *(volatile u32 *)HW_LC;
			}
			if (got != v && !bad[k]++ && !first) {
				first = k << 28 | i;
				first_got = got;
			}
		}
	}
	out_rb('H' << 8);
	put4(C4('W', ' ', '0' + which, ' '));
	put_u(HW_N);
	put_sx(' ', first);
	put_sx(' ', first_got);
	out_b();
	for (k = 0; k < 8; k++) {
		put_u(bad[k]);
		put_c(' ');
	}
	say();
}

/* The 64-byte fetch (fetch64), HW_N times each, on pairs of 32-byte lines, A and B, of one 64-byte line:
 *   0  fetch on: B's memory written anew by another way (uncached: a disc read, as the cache sees it) after
 *      a read of A: is a read of B then the old one? (expected: every time. This is what disc_fresh.s is for)
 *   1  the same, B invalidated after the write (disc_fresh.s's way: never)
 *   2  as 0 with the fetch off (never)
 *   3  as 1, the fetch switched off and on between every two steps (never)
 *   4  the region written by the cache with the fetch switched at every line, then read back so (never wrong)
 *   rb HF <1: MEM2, 2: MEM1> <HW_N> | <old or wrong reads: case 0, 1, .. 4> <HID4> */
static void hw_fetch_at(u32 cached, u32 uncached, u32 lines, u32 which)
{
	u32 bad[5], k, i, j;
	for (k = 0; k < 5; k++) {
		bad[k] = 0;
		fetch64(k != 2);
		if (k == 4) {
			for (i = 0; i < lines * 8; i++) {
				fetch64(i >> 3 & 1);
				*(volatile u32 *)(cached + i * 4) = i * 2654435761u;
			}
			for (j = 0; j < lines * 8; j++) {
				i = (j * 1237) & (lines * 8 - 1);
				fetch64(j & 1);
				if (*(volatile u32 *)(cached + i * 4) != i * 2654435761u)
					bad[k]++;
			}
			break;
		}
		for (i = 0; i < HW_N; i++) {
			u32 at = (i * 2 % lines) * 32, b = at + 32, v = (k << 28) | (i << 4) | which;
			if (i & 1) {	/* (the pair's second line read, the first written) */
				b = at;
				at += 32;
			}
			flush_lines(cached + (at & ~63u), 2);
			*(volatile u32 *)(uncached + b) = ~v;
			sync_bus();
			if (k == 3)
				fetch64(0);
			(void)*(volatile u32 *)(cached + at);
			__asm__ volatile("sync");
			if (k == 3)
				fetch64(1);
			*(volatile u32 *)(uncached + b) = v;
			sync_bus();
			if (k == 1 || k == 3)
				kill_lines(cached + b, 1);
			if (k == 3)
				fetch64(0);
			if (*(volatile u32 *)(cached + b) != v)
				bad[k]++;
			if (k == 3)
				fetch64(1);
		}
	}
	fetch64(1);
	out_rb('H' << 8);
	put4(C4('F', ' ', '0' + which, ' '));
	put_u(HW_N);
	out_b();
	for (k = 0; k < 5; k++) {
		put_u(bad[k]);
		put_c(' ');
	}
	put_x(rd_hid4());
	say();
}

static void hw_test(void)
{
	u32 msr = irq_off();
	hw_fetch_at(M2(RB_SCRATCH + T_HW), 0xD0000000u | (RB_SCRATCH + T_HW), 0x10000 / 32, 1);
	hw_fetch_at(HW_STACK_FOOT, HW_STACK_FOOT | 0x40000000u, 2048 / 32, 2);
	lc_begin();
	hw_test_at(M2(RB_SCRATCH + T_HW), 0xD0000000u | (RB_SCRATCH + T_HW), RB_SCRATCH + T_HW, 0x10000 / 32, 1);
	hw_test_at(HW_STACK_FOOT, HW_STACK_FOOT | 0x40000000u, HW_STACK_FOOT & 0x3FFFFFFFu, 2048 / 32, 2);
	irq_restore(msr);
}
#endif

COLD_PROBE static u32 queued_alarms(u32 *out)
{
	u32 a = rd32(ALARM_QUEUE), n = 0;
	while (alarm_ok(a) && n < ALARMS_MAX) {
		out[n++] = a;
		a = rd32(a + 0x14);
	}
	return n;
}

static s64 alarm_fire(u32 a)
{
	return (s64)(((u64)rd32(a + 8) << 32) | rd32(a + 12));
}

COLD_PROBE static void relink_alarms(const u32 *now, u32 n_now, const u32 *then, u32 n_then)
{
	u32 c[2 * ALARMS_MAX], n = 0, i, j;
	for (i = 0; i < n_now + n_then; i++) {
		u32 a = i < n_now ? now[i] : then[i - n_now];
		for (j = 0; j < n; j++)
			if (c[j] == a)
				break;
		if (j < n || !alarm_ok(a) || !rd32(a))	/* a duplicate, or not armed (no handler) */
			continue;
		for (j = n; j > 0 && alarm_fire(c[j - 1]) > alarm_fire(a); j--)	/* by fire time */
			c[j] = c[j - 1];
		c[j] = a;
		n++;
	}
	for (i = 0; i < n; i++) {
		*(volatile u32 *)(c[i] + 0x10) = i ? c[i - 1] : 0;
		*(volatile u32 *)(c[i] + 0x14) = i + 1 < n ? c[i + 1] : 0;
	}
	*(volatile u32 *)ALARM_QUEUE = n ? c[0] : 0;
	*(volatile u32 *)(ALARM_QUEUE + 4) = n ? c[n - 1] : 0;
	set_dec(0x100);	/* soon: the OS looks at the queue's head again, sets its timer */
}

/* Folds the oldest capture into the base: each of its versions becomes its
 * page's base (the oldest version, the end of the page's chain). */
static void retire_oldest(Engine *e)
{
	u32 idx = e->cap_first;
	Cap *c = &e->cap[idx];
	u16 *base = t16(T_BASE), *head = t16(T_HEAD), *prev = t16(T_REC_PREV), *next = t16(T_REC_NEXT);
	u32 r = c->first;
	while (r != NONE) {
		u32 p = t16(T_REC_PAGE)[r], nx = next[r], old_s = base[p], new_s = t16(T_REC_STORE)[r];
		if (old_s >= STORES)
			e->mem1_base_n--;
		free_store(e, old_s);
		base[p] = (u16)new_s;
		if (new_s >= STORES)
			e->mem1_base_n++;
		if (head[p] == r) {
			head[p] = NONE;
		} else {
			u32 q = head[p];
			while (prev[q] != r)
				q = prev[q];
			prev[q] = NONE;
		}
		free_rec(e, r);
		r = nx;
	}
	m1s()->idle_done = 0;
	e->cap_first = (idx + 1) % CAPS;
	e->caps--;
}

/* Drops the newest capture (a load went back before it) */
static void drop_newest(Engine *e)
{
	u32 idx = (e->cap_first + e->caps - 1) % CAPS;
	Cap *c = &e->cap[idx];
	u16 *head = t16(T_HEAD), *next = t16(T_REC_NEXT);
	u32 r = c->first;
	while (r != NONE) {
		u32 p = t16(T_REC_PAGE)[r], nx = next[r];
		head[p] = t16(T_REC_PREV)[r];
		free_store(e, t16(T_REC_STORE)[r]);
		free_rec(e, r);
		r = nx;
	}
	e->caps--;
}

/* The pages written since the last capture (the C bits, cleared), and the
 * pages below 2 MB, always: into T_WORK. Returns how many. The locked cache
 * must be on (lc_begin).
 *
 * The page table comes into the locked cache by the DMA engine, 16 KB at a time
 * (4 KB in 3 us from MEM1, 9 from MEM2), and is read there: read by the CPU from MEM2, one
 * PTE a round trip, a scan took 313 us of its 343 (seen). The tracked pages are in
 * the table's order (make_base), so a scan walks them with it, 8 KB read ahead.
 *
 * The MMU's table walks go through the data cache: a C bit it set may be in a
 * line there, not in memory, where the DMA engine reads (without this flush:
 * a desync at the first load, seen). Only a PTE whose C bit was set is
 * written, straight to memory, uncached. A line the MMU dirties after the
 * flush and writes back later can only set again a bit cleared here (a page
 * saved once more than needed), never lose one; and a bit set between the
 * copy and that write is on a page already taken (it was set in the copy).
 * The TLB entries go below, so the next write to these pages sets it again. */
static u32 changed_pages(Engine *e)
{
	u16 *track = t16(T_TRACK), *work = t16(T_WORK), *pte_of = t16(T_PTE_OF);
	u32 i, n, part, htab = e->htab;
	for (n = 0; n < e->low; n++)
		work[n] = track[n];
	i = e->low;
	flush_lines(UNCACHED(htab), 0x10000 / 32);
	lc_load(LC, htab, 128);
	lc_load(LC + 4096, htab + 4096, 128);
	for (part = 0; part < 16; part += 2) {	/* 8 KB at a time: in buffers 0-1, 2-3, 0-1, ... */
		u32 end = (part + 2) * 4096, buf = LC + (part & 2) * 4096;
		dma_wait();
		if (part + 2 < 16) {
			u32 next = LC + ((part + 2) & 2) * 4096;
			lc_load(next, htab + (part + 2) * 4096, 128);
			lc_load(next + 4096, htab + (part + 3) * 4096, 128);
		}
		for (; i < e->tracked; i++) {
			u32 p = track[i], off = pte_of[p] * 8, w1;
			if (off >= end)
				break;
			w1 = *(const volatile u32 *)(buf + off - part * 4096 + 4);
			if (w1 & 0x80) {
				*(volatile u32 *)UNCACHED(htab + off + 4) = w1 & ~0x80u;
				work[n++] = (u16)p;
			}
		}
	}
	tlb_kill(work + e->low, n - e->low);	/* the pages just cleared */
	return n;
}

#if defined(RB_VERIFY_DEEP) || defined(RB_CENSUS)
/* 4 KB as the CPU has them, in a word; a page's */
static u32 sum_at(u32 at)
{
	const volatile u32 *w = (const volatile u32 *)at;
	u32 sum = 0, i;
	for (i = 0; i < 1024; i++)
		sum = ((sum << 1) | (sum >> 31)) ^ w[i];
	return sum;
}

static u32 page_sum(u32 p)
{
	return sum_at(0x80000000u + (p << 12));
}

#endif
#ifdef RB_VERIFY_DEEP
static void vd_line(u32 kind, const u32 *v, u32 nv, u32 n, const u32 *w);
#endif

/* The base: every saved page, at the game's first frame. The page table must
 * be on. Returns 0 when it does not fit. */
COLD static int make_base(Engine *e)
{
	u32 msr, p, i, n = 0;
	u16 *track = t16(T_TRACK), *base = t16(T_BASE), *head = t16(T_HEAD);
	u8 *class = t8(T_CLASS);
	u64 t0 = timebase();
	for (p = 0; p < PAGES; p++)	/* below 2 MB first */
		if (class[p] && p < FIRST)
			track[n++] = (u16)p;
	e->low = n;
	/* the rest in the page table's order, so a scan reads it straight
	 * through: each PTE's page from its API (the page number's top 6 bits)
	 * and its group (the bottom 10, hashed with VSID; map_page) */
	for (i = 0; i < 0x10000 / 8; i++) {
		u32 w0 = *(u32 *)M2(e->htab + i * 8), hash;
		if (!(w0 & 0x80000000u))
			continue;
		hash = (w0 & 0x40) ? ~(i >> 3) : (i >> 3);
		p = ((w0 & 0x3F) << 10) | ((hash ^ VSID) & 0x3FF);
		if (p >= FIRST && p < PAGES && (class[p] == 1 || class[p] == 2))	/* (a file page from its first write) */
			track[n++] = (u16)p;
	}
	e->tracked = n;
	if (n * 2 > STORES || n > RECS) {
		e->errors++;
		return 0;
	}
	for (i = 0; i < STORES; i++)
		t16(T_FREE)[i] = (u16)(STORES - 1 - i);
	e->free_stores = STORES;
	for (i = 0; i < e->mem1_n; i++)
		t16(T_MEM1_FREE)[i] = (u16)(e->mem1_n - 1 - i);
	e->mem1_free_n = e->mem1_n;
	e->mem1_base_n = 0;
	{
		Mem1Stat *ms = m1s();
		ms->base_cur = 0;
		ms->last_n = 0;
		ms->idle_done = 1;
		ms->cap_has_m1 = 0;
	}
	e->rec_free = NONE;
	e->free_recs = 0;
	for (i = RECS; i > 0; i--)
		free_rec(e, i - 1);
	e->cap_first = e->caps = 0;
	for (p = 0; p < PAGES; p++)
		base[p] = head[p] = NONE;

	msr = irq_off();
	for (i = 0; i < n; i++)
		store_lines(0x80000000u + (track[i] << 12), 128);
	lc_begin();
	for (i = 0; i < n; i++) {
		u32 s = t16(T_FREE)[--e->free_stores];
		base[track[i]] = (u16)s;
#ifdef RB_VERIFY_DEEP
		t32(T_SUMS)[s] = page_sum(track[i]);
#endif
		dma_page(i, store_phys(e, s), track[i] << 12);
	}
	changed_pages(e);	/* clear the C bits: the base is now */
	lc_end();
#ifdef RB_VERIFY_DEEP
	{	/* each copy as it now is in memory against its page's sum: "rb VD b <pages> | <copies not
		 * their pages> [<the first's page> <the copy's sum> <the page's>]" */
		u32 bad = 0, w[3];
		w[0] = w[1] = w[2] = 0;
		for (i = n; i > 0; i--) {	/* (the one reported: the first in the copies' order) */
			u32 s = base[track[i - 1]], sum;
			flush_lines(M2(store_phys(e, s)), 128);	/* (written by DMA: the cache may hold an older copy) */
			sum = sum_at(M2(store_phys(e, s)));
			if (sum != t32(T_SUMS)[s]) {
				bad++;
				w[0] = 0x80000000u + (track[i - 1] << 12);
				w[1] = sum;
				w[2] = t32(T_SUMS)[s];
			}
		}
		irq_restore(msr);
		vd_line('b', &n, 1, bad, w);
	}
#else
	irq_restore(msr);
#endif
	file_protect(e);
	e->base_ticks = (u32)(timebase() - t0);
	return 1;
}

#ifdef RB_HOST
#define video_through(e) ((void)(e))
#else
static void video_through(Engine *e);
#endif

/* A heavy rollback pass's last capture left out (the kernel's rollback_skipcap: T_INPUT_WAIT's SK_ON, one
 * opponent only). A pass of 3 loops loads frame X and runs X again (its input known: no capture), X+1 (its
 * input predicted: captured) and the new frame X+2 (captured): two captures of 1.3 to 1.7 ms each in a pass of
 * 15 to 17 ms in the heavy games, where the console's timing holds only under about 14.7 (docs/FINDINGS.md,
 * "A two-frame rollback takes 10 to 17 ms"). The new frame's is left out when the one before it was taken in
 * this same pass: its pages stay marked (their C bits), so the next capture takes them with its own.
 *
 * Slippi asks for a frame's state when that frame's input is the oldest it predicted wrong. If it asks for
 * the frame left out, sk_fall_back loads the frame before it and has Slippi run one frame more. The next
 * rollback mostly loads X+1 (the next input to come), whose capture is kept; X+2 only when X+1's input was
 * predicted right and X+2's not. Not in a frame renewed early (rb_idle: it has the time), nor when a rollback is
 * waiting for its load (the capture so_gct_fix_capture_check lets Slippi take late: the load that follows
 * asks for it). Returns 1 to leave this capture out.
 *
 * Adaptive (SK_ADAPT, rollback_skipcap 2): with rollback_refresh, X+1 often runs with its own input, which
 * came during the rollback; then Slippi finds X+1 predicted right at the next renewal and asks for X+2
 * whenever X+2's is wrong. So when X+1's prediction is its own input (sk_final), X+1's capture is the one
 * left out and X+2's is kept; otherwise X+2's, as above. Never both: X+2 then has no capture of the frame
 * before it. A skipped X+1 asked for all the same falls back to X, as X+2 to X+1.
 *
 * A pass of 4 loops or more (a natural 3-deep one: load X, run X, X+1, X+2 and the new frame X+3, three
 * captures) leaves out its new frame's, X+2's just taken, only when it runs late (SK_LATE_US). Left out in every
 * such pass (rollback_skipcap 3, until 2026-12-26) it took 1.1 ms off each, but Slippi asked for one in ten, a
 * frame more to run in the next pass, 1.3 ms: as many frames late as without (J1226-093). The late ones are one
 * pass in ten: the ms comes off those, and one pass in a hundred runs the frame more. Not when X+2 ran with its
 * own input: then it is X+3 Slippi asks for. */
static int sk_final(Engine *e, u32 odb, s32 frame);
static int sk_own_before(Engine *e, s32 frame);
static int sk_prev_matched(Engine *e, u32 odb, s32 frame);

static int skip_capture(Engine *e, s32 frame)
{
	u32 st = e->sk_state, word = *SCRATCH_WORD(T_INPUT_WAIT), odb, which;
	s32 end;
	e->sk_state = (u8)(st > 1 ? 3 : st ? 2 : 0);
	if (!st || frame < SK_FROM || !(word & SK_ON) || e->er_frame ||	/* (renewed early: there is time) */
	    !e->caps ||
	    e->cap[(e->cap_first + e->caps - 1) % CAPS].frame != frame - 1)
		return 0;
	odb = rd32(SDA_BASE + OFST_R13_ODB_ADDR);
	if (!rd8(odb + ODB_ROLLBACK_IS_ACTIVE) || rd8(odb + ODB_ROLLBACK_SHOULD_LOAD_STATE))
		return 0;
	end = (s32)rd32(odb + ODB_ROLLBACK_END_FRAME);
	if (st >= 2 && end == frame) {
		which = 1;	/* (the new frame X+2, X+1 captured in this pass) */
		if (st == 3 && (!(word & SK_ADAPT) || (u32)timebase() - e->pass_start < SK_LATE_US * 61u || sk_own_before(e, frame)))
			return 0;
		if (st == 2 && (word & SK_ADAPT) && sk_prev_matched(e, odb, frame))
			return 0;	/* (X+1's exact input arrived late and matched what X+1 consumed, within pass budget:
					 * Slippi will verify X+1 right and roll back to X+2 if X+2 is wrong, so keep X+2) */
	} else if (st == 1 && end == frame + 1 && (word & SK_ADAPT) && sk_final(e, odb, frame)) {
		which = 0;	/* (X+1, the loaded frame X the newest capture: X+2's is taken) */
		e->sk_state = 0;
	} else {
		return 0;
	}
	e->sk_frame = frame;
	e->sk_which = (u8)which;
	e->sk_skips[which]++;
	return 1;
}

/* A word the answer holds at any byte (its layout packs them so) */
static u32 rd32_bytes(u32 a)
{
	return (u32)rd8(a) << 24 | (u32)rd8(a + 1) << 16 | (u32)rd8(a + 2) << 8 | rd8(a + 3);
}

/* Restore-aware MEM1 reclaim: demote base[] MEM1 slots first (O(1) rotating cursor across tracked
 * pages), then strictly oldest captures via per-slot live counts, never touching the newest
 * `protect` captures (mem1_wanted). rb_idle() pre-drains old slots into T_MEM1_FREE between frames
 * so back-to-back rollback captures stay hot in MEM1 and calm capture() only reclaims the small
 * remaining deficit (typically ~40-58 pages vs ~188 previously). */
#define MEM1_RECLAIM_IDLE_CHUNK 32u
#define MEM1_PROMOTE_IDLE_CHUNK 8u	/* (12.4 us each, from MEM2) */

/* How many of the newest captures are still of use: from the one the next load asks for on. While Slippi predicts,
 * that is ODB_SAVESTATE_FRAME's, the first frame run with a predicted input, or (that one left out: skip_capture)
 * the one before it. A load drops the captures after it, so those give their room back by themselves. */
COLD static u32 mem1_wanted(Engine *e)
{
	u32 odb = rd32(SDA_BASE + OFST_R13_ODB_ADDR), k = 1;
	if (odb - 0x80000000u >= 0x1800000u || !rd8(odb + ODB_SAVESTATE_IS_PREDICTING))
		return 1;	/* (none of them: the next frame's, if any) */
	while (k < e->caps && e->cap[(e->cap_first + e->caps - k) % CAPS].frame > (s32)rd32(odb + ODB_SAVESTATE_FRAME))
		k++;
	return k;
}

/* The copies in MEM1 stores from id `from` up, `lim` at most, to MEM2 stores (as many are free: the caller) */
COLD __attribute__((noinline)) static u32 mem1_demote(Engine *e, u32 from, u32 lim, u32 protect)
{
	Mem1Stat *ms = m1s();
	u32 k = 0, i, r;
	u16 *base = t16(T_BASE), *track = t16(T_TRACK), *rs = t16(T_REC_STORE), *rn = t16(T_REC_NEXT);
	u16 *fr = t16(T_FREE), *m1f = t16(T_MEM1_FREE);
	for (i = 0; i <= e->caps && k < lim; i++) {
		u32 j = ms->base_cur, scanned = 0, ci = 0;
		if (!i) {
			if (!e->mem1_base_n || !e->tracked)
				continue;
			r = 0;
		} else {
			if (i - 1 + protect >= e->caps)
				break;
			ci = (e->cap_first + i - 1) & (CAPS - 1);
			if (!(ms->cap_has_m1 & (1u << ci)))
				continue;
			r = e->cap[ci].first;
		}
		while (k < lim && (i ? r != NONE : (scanned < e->tracked && e->mem1_base_n))) {
			u16 *slot;
			if (!i) {
				if (j >= e->tracked)
					j = 0;
				slot = &base[track[j++]];
				scanned++;
			} else {
				slot = &rs[r];
			}
			if (*slot >= from) {
				u32 s = *slot, m2 = fr[--e->free_stores];
				if (!(k & 7))
					video_through(e);
				dma_page(k++, RB_SCRATCH + STORES_AT + (m2 << 12), store_phys(e, s));
#ifdef RB_VERIFY_DEEP
				t32(T_SUMS)[m2] = t32(T_SUMS)[s];
#endif
				*slot = (u16)m2;
				m1f[e->mem1_free_n++] = (u16)(s - STORES);
				if (!i)
					e->mem1_base_n--;
			}
			if (i)
				r = rn[r];
		}
		if (!i)
			ms->base_cur = (u16)(j >= e->tracked ? 0 : j);
		else if (r == NONE && from == STORES)
			ms->cap_has_m1 &= (u8)~(1u << ci);
	}
	if (k) {
		dma_wait();
		ms->recl += k;
	}
	return k;
}

/* Up to `want` MEM1 stores free, by at most max_k copies (0: any), 16 MEM2 stores left */
COLD static u32 mem1_reclaim(Engine *e, u32 want, u32 max_k, u32 protect)
{
	u32 lim;
	if (want > e->mem1_n)
		want = e->mem1_n;
	if (e->mem1_free_n >= want || e->free_stores <= 16)
		return 0;
	lim = want - e->mem1_free_n;
	if (max_k && lim > max_k)
		lim = max_k;
	if (e->free_stores - 16 < lim)
		lim = e->free_stores - 16;
	return mem1_demote(e, STORES, lim, protect);
}

/* Up to a chunk of capture ci's copies from MEM2 to free MEM1 stores: how many */
COLD static u32 mem1_promote(Engine *e, u32 ci)
{
	u16 *rs = t16(T_REC_STORE);
	u32 k = 0, r;
	for (r = e->cap[ci].first; r != NONE && k < MEM1_PROMOTE_IDLE_CHUNK && e->mem1_free_n; r = t16(T_REC_NEXT)[r]) {
		u32 s = rs[r], m1;
		if (s >= STORES)
			continue;
		m1 = STORES + t16(T_MEM1_FREE)[--e->mem1_free_n];
		dma_page(k++, store_phys(e, m1), store_phys(e, s));
#ifdef RB_VERIFY_DEEP
		t32(T_SUMS)[m1] = t32(T_SUMS)[s];
#endif
		rs[r] = (u16)m1;
		t16(T_FREE)[e->free_stores++] = (u16)s;
	}
	if (k) {
		dma_wait();
		m1s()->cap_has_m1 |= (u8)(1u << ci);
	}
	return k;
}

/* 0xB1: the pages written since the last capture, as frame `frame`'s */
static void capture(Engine *e, s32 frame)
{
	u32 msr = irq_off(), n, i;
	int in_rb;
	u16 *work = t16(T_WORK), *head = t16(T_HEAD);
	u64 t0 = timebase();
	Cap *c;
#ifdef RB_VERIFY
	u32 vt0 = e->vt_count;
#endif
	if (skip_capture(e, frame)) {
		irq_restore(msr);
		return;
	}
	hang_mark(12, (u32)frame);
#if defined(RB_CENSUS) && !defined(RB_HOST)
	{	/* the pages rb_dsi saw written first since the last look: the same again now? */
		u32 *pd = t32(T_CEN), k;
		for (k = 0; k < pd[0]; k++)
			if (page_sum(pd[2 + k * 3]) == pd[3 + k * 3]) {
				t32(T_CEN + 0xC000)[pd[1 + k * 3] * 6 + 5]++;
				u8 *same = t8(T_CEN_PAGES + PAGES * 6) + pd[2 + k * 3];
				*same += *same < 255;
			}
		pd[0] = 0;
	}
#endif
	lc_begin();
	n = changed_pages(e);
	video_through(e);
	e->cap_scan += (u32)(timebase() - t0);
	if (e->caps == CAPS)
		retire_oldest(e);
	while ((e->free_stores + e->mem1_free_n < n || e->free_recs < n) && e->caps)
		retire_oldest(e);
	if (e->free_stores + e->mem1_free_n < n || e->free_recs < n) {	/* cannot happen: stores >= 2 x pages */
		e->errors++;
		lc_end();
		irq_restore(msr);
		return;
	}
	{
		u32 odb = rd32(SDA_BASE + OFST_R13_ODB_ADDR);
		in_rb = odb >= 0x80000000u && odb < 0x81800000u && rd8(odb + ODB_ROLLBACK_IS_ACTIVE);
	}
	if (e->mem1_n && !in_rb)
		mem1_reclaim(e, n, 0, mem1_wanted(e));
	{
		u32 ci = (e->cap_first + e->caps) % CAPS;
		Mem1Stat *ms = m1s();
		c = &e->cap[ci];
		{
			u32 *al = t32(T_ALARMS) + ci * 16;
			al[0] = queued_alarms(al + 1);
		}
		e->caps++;
		c->frame = frame;
		c->first = NONE;
		c->pool = (u16)(e->mem1_phys >> 12);
		for (i = 0; i < n; i++) {
			u32 p = work[i], s = alloc_store(e), r = e->rec_free;
			e->rec_free = t16(T_REC_NEXT)[r];
			e->free_recs--;
			t16(T_REC_STORE)[r] = (u16)s;
			t16(T_REC_PAGE)[r] = (u16)p;
			t16(T_REC_PREV)[r] = head[p];
			head[p] = (u16)r;
			t16(T_REC_NEXT)[r] = c->first;
			c->first = (u16)r;
			store_lines(0x80000000u + (p << 12), 128);
#ifdef RB_VERIFY_DEEP
			t32(T_SUMS)[s] = page_sum(p);	/* (a handler let through below writes the cache: neither the sum nor the copy has it) */
#endif
			t32(T_HIST)[p >> 5]++;
#if defined(RB_CENSUS) && !defined(RB_HOST)
			t16(T_CEN_PAGES)[p]++;
#endif
			if (!(i & 15))
				video_through(e);
		}
		if (e->mem1_n)
			ms->cap_has_m1 |= (u8)(1u << ci);
		ms->last_n = (u16)n;
		ms->idle_done = 0;
	}
	for (i = 0; i < n; i++) {
		if (!(i & 7))
			video_through(e);
		dma_page(i, store_phys(e, t16(T_REC_STORE)[head[work[i]]]), work[i] << 12);
	}
	lc_end();
#if defined(RB_CENSUS) && !defined(RB_HOST)
	if (e->captures % 8 == 0 && e->captures > 200)
		census_protect(n);
#endif
#ifdef RB_VERIFY
	/* (each 8th, unless a retrace or a draw went through meanwhile: their handlers write the
	 * OS's thread context and VI's counters, which the copies took before) */
	if (e->captures % 8 == 0 && e->vt_count == vt0) {	/* each 8th: each copy's saved bytes against the page */
		u32 none[6];	/* (one by one: -Os would make it a memset, which the engine has none of) */
		none[0] = none[1] = none[2] = none[3] = none[4] = none[5] = 0;
		for (i = 0; i < n; i++) {
			u32 copy = M2(store_phys(e, t16(T_REC_STORE)[head[work[i]]]));
			flush_lines(copy, 128);
			saved_ranges(work[i], none, copy, e);
		}
	}
#endif
	{
		u32 t = (u32)(timebase() - t0);
#if defined(RB_WALK) && !defined(RB_HOST) && !defined(RB_DIRECT_LOG)
		e->verify_want = n;	/* (walk_page) */
		e->verify_at = (u32)frame << 1 | 1;
#endif
		e->captures++;
		e->cap_pages += n;
		e->cap_ticks += t;
		if (n > e->cap_pages_max)
			e->cap_pages_max = n;
		if (t > e->cap_ticks_max)
			e->cap_ticks_max = t;
		irq_restore(msr);
		if (t > 3000 * 61)
			TR(11, n, t / 61);
	}
}

/* Page p's saved bytes, as ranges [lo, hi): the regions, less the excludes
 * and the blocks a load preserves (keep: 3 address, size pairs), copied from
 * the copy of the page at src (e null) or checked against it. A file page
 * saved from its first write (class 4) is a region of its own. */
static void saved_ranges(u32 p, const u32 *keep, u32 src, Engine *e)
{
	const u32 *list = t32(T_LIST);
	u32 p0 = 0x80000000u + (p << 12), p1 = p0 + 4096, r, file = t8(T_CLASS)[p] == 4;
	for (r = 0; r < 5; r++) {
		u32 lo = r < 4 ? list[2 * r] : file ? p0 : 0, hi = r < 4 ? list[2 * r + 1] : file ? p1 : 0;
		u32 cur = lo > p0 ? lo : p0;
		u32 end = hi < p1 ? hi : p1;
		while (cur < end) {
			/* the next part left out from cur: its start and end */
			u32 xs = end, xe = end, k;
			const u32 *x;
			for (x = list + 8; x[0]; x += 2)
				if (x[1] > cur && x[0] < xs) {
					xs = x[0] > cur ? x[0] : cur;
					xe = x[1];
				}
			for (k = 0; k < 6; k += 2)
				if (keep[k] && keep[k] + keep[k + 1] > cur && keep[k] < xs) {
					xs = keep[k] > cur ? keep[k] : cur;
					xe = keep[k] + keep[k + 1];
				}
			if (xs > end)
				xs = end;
			if (cur < xs) {
#ifdef RB_VERIFY
				if (e)
					verify_range(cur, xs, src + (cur - p0), e);
				else
#endif
					copy_range(cur, xs, src + (cur - p0));
			}
			cur = xe > cur ? xe : cur;
		}
	}
}

/* [lo, hi) from a copy of its page at src (the same offsets) */
static void copy_range(u32 lo, u32 hi, u32 src)
{
	while (lo < hi && (lo & 3))
		*(u8 *)lo++ = *(u8 *)src++;
	while (lo + 4 <= hi) {
		*(u32 *)lo = *(u32 *)src;
		lo += 4;
		src += 4;
	}
	while (lo < hi)
		*(u8 *)lo++ = *(u8 *)src++;
}

/* Writes back page p's saved bytes from its copy in the locked cache at `lc`. */
static void restore_part(u32 p, u32 lc, const u32 *keep)
{
	saved_ranges(p, keep, lc, 0);
}

#ifdef RB_VERIFY
/* Test builds (RB_VERIFY): after a load, saved bytes are read back and
 * compared with the copies of their pages for the frame; the first difference
 * is reported (verify_bad, verify_at, verify_have, verify_want). */
static void verify_range(u32 lo, u32 hi, u32 src, Engine *e)
{
	if (e->probed)
		return;
	for (; lo < hi; lo++, src++) {
		if (!(lo & 3) && lo + 4 <= hi && *(volatile u32 *)lo == *(volatile u32 *)src) {
			lo += 3;
			src += 3;
			continue;
		}
		if (*(volatile u8 *)lo != *(volatile u8 *)src) {
			if (e->probing) {
				e->probed = lo;
				return;
			}
			if (!e->verify_bad++) {
				e->verify_at = lo;
				e->verify_have = *(volatile u8 *)lo;
				e->verify_want = *(volatile u8 *)src;
			}
			return;
		}
	}
}

/* Every place the GPU has copied a picture to in this game (e->copies has the last 10 alone: Pokemon Stadium copies its
 * screen's once, and a stop on its first or last page is no fault: docs/FINDINGS.md). Each is logged as it is first
 * seen, "rb vcopy": a stop outside them all is one. By the frame: more than 10 new ones in one would be missed. */
#define T_COPIES_SEEN T_PROF	/* n, then n x [start, end) */
#define COPIES_SEEN 128
COLD static void copies_seen(Engine *e)
{
	u32 *seen = t32(T_COPIES_SEEN), i, j;
	for (i = 0; i < 10; i++) {
		u32 lo = e->copies[i][0], hi = e->copies[i][1];
		for (j = 0; j < seen[0] && !(lo >= seen[1 + 2 * j] && hi <= seen[2 + 2 * j]); j++)
			;
		if (!lo || j < seen[0] || j == COPIES_SEEN)
			continue;
		seen[1 + 2 * j] = lo;
		seen[2 + 2 * j] = hi;
		seen[0]++;
		out_rb('v' << 8);
		put4(C4('c', 'o', 'p', 'y'));
		put_sx(' ', lo);
		put_sx(' ', hi);
		out_b();
		put_u(*SCRATCH_WORD(T_GAME_FRAMES));
		say();
	}
}

static void verify_page(Engine *e, u32 p, const u32 *keep)
{
	const u32 *seen = t32(T_COPIES_SEEN);
	u32 r = t16(T_HEAD)[p], copy = M2(store_phys(e, r != NONE ? t16(T_REC_STORE)[r] : t16(T_BASE)[p])), i;
	u32 p0 = 0x80000000u + (p << 12);
	for (i = 0; i < 10; i++)	/* a page the GPU writes a texture into: not checked */
		if (overlap(p0, p0 + 4096, e->copies[i][0], e->copies[i][1]))
			return;
	for (i = 0; i < seen[0]; i++)
		if (overlap(p0, p0 + 4096, seen[1 + 2 * i], seen[2 + 2 * i]))
			return;
	flush_lines(copy, 128);	/* (written by DMA: the cache may hold an older copy) */
	saved_ranges(p, keep, copy, e);
}

/* Page p in a run of unmarked pages: a neighbour's run grows, or a new one
 * (8 at most; then only counted). */
static void note_unmarked(Engine *e, u32 p, u32 at)
{
	u32 j, runs = e->unmarked < 8 ? e->unmarked : 8;
	e->unmarked++;
	for (j = 0; j < runs; j++) {
		if (p >= e->unmarked_lo[j] && p < e->unmarked_hi[j])
			return;
		if (p + 1 == e->unmarked_lo[j]) {
			e->unmarked_lo[j] = (u16)p;
			return;
		}
		if (p == e->unmarked_hi[j]) {
			e->unmarked_hi[j] = (u16)(p + 1);
			return;
		}
	}
	for (j = 0; j < 8 && e->unmarked_hi[j]; j++)
		;
	if (j < 8) {
		e->unmarked_lo[j] = (u16)p;
		e->unmarked_hi[j] = (u16)(p + 1);
		e->unmarked_at[j] = at;
	}
}

/* The restored pages; with `all`, then every other saved page too: one that
 * differs was written with no MMU changed bit (by a DMA, say, or the GPU's
 * copies to textures, which nothing reads back) and so not restored: counted,
 * as runs for the report (note_unmarked). T_MARK is clear here. */
static void verify_load(Engine *e, u32 n, const u32 *keep, int all)
{
	u16 *work = t16(T_WORK), *track = t16(T_TRACK);
	u8 *mark = t8(T_MARK);
	u32 i;
	for (i = 0; i < n; i++)
		verify_page(e, work[i], keep);
	if (!all)
		return;
	for (i = 0; i < n; i++)
		mark[work[i] >> 3] |= (u8)(1 << (work[i] & 7));
	e->probing = 1;
	for (i = 0; i < e->tracked; i++) {
		u32 p = track[i];
		if (mark[p >> 3] & (1 << (p & 7)))
			continue;
		e->probed = 0;
		verify_page(e, p, keep);
		if (e->probed)
			note_unmarked(e, p, e->probed);
	}
	e->probing = e->probed = 0;
	for (i = 0; i < n; i++)
		mark[work[i] >> 3] = 0;
}

/* The data BATs and HID4 (its SBE turns on DBAT4-7) as the game runs with
 * the page table: a BAT over MEM1 above 2 MB would hide writes from it. */
static void report_bats(void)
{
	int i;
	for (i = 0; i < 2; i++) {
		int k;
		out_rb('d' << 8);
		put4(C4('b', 'a', 't', ' '));
		for (k = 0; k < 4; k++) {
			put_x(i ? rd_xbat(k) : rd_bat(k));
			put_c(' ');
		}
		out_b();
		for (k = 4; k < 8; k++) {
			put_x(i ? rd_xbat(k) : rd_bat(k));
			put_c(' ');
		}
		if (i)
			put_x(rd_hid4());
		say();
	}
}

/* After a load (interrupts on again), to the kernel's log: each new run of
 * unmarked pages at once, as the game may not last (its first differing
 * byte, and the word there now), and the first restored byte that came back
 * wrong, once: "rb VERIFY", which stops a sweep (tools/sweep/run_sweep.py). */
static void verify_report(Engine *e, s32 frame, u32 depth)
{
	for (; e->unmarked_told < 8 && e->unmarked_hi[e->unmarked_told]; e->unmarked_told++) {
		u32 at = e->unmarked_at[e->unmarked_told];
		out_rb('u' << 8);
		put4(C4('n', 'm', 'a', 'r'));
		put4(C4('k', 'e', 'd', ' '));
		put_x(at);
		out_b();
		put4(C4('f', 'r', 'a', 'm'));
		put4(C4('e', ' ', 0, 0));
		put_u((u32)frame);
		put4(C4(' ', 'n', 'o', 'w'));
		put_sx(' ', rd32(at & ~3u));
		{	/* and in the frame's copy */
			u32 p = (at - 0x80000000u) >> 12, rec = t16(T_HEAD)[p];
			u32 copy = M2(store_phys(e, rec != NONE ? t16(T_REC_STORE)[rec] : t16(T_BASE)[p]));
			put4(C4(' ', 'w', 'a', 's'));
			put_sx(' ', rd32(copy + (at & 0xFFCu)));
		}
		say();
	}
	if (!e->verify_bad || e->verify_reported)
		return;
	e->verify_reported = 1;
	out_rb('V' << 8);
	put4(C4('E', 'R', 'I', 'F'));
	put4(C4('Y', ' ', 0, 0));
	put_x(e->verify_at);
	put4(C4(' ', 'h', 'a', 'v'));
	put4(C4('e', '=', 0, 0));
	put_u(e->verify_have);
	put4(C4(' ', 'w', 'a', 'n'));
	put4(C4('t', '=', 0, 0));
	put_u(e->verify_want);
	out_b();
	put4(C4('f', 'r', 'a', 'm'));
	put4(C4('e', '=', 0, 0));
	put_u((u32)frame);
	put4(C4(' ', 'd', 'e', 'p'));
	put4(C4('t', 'h', '=', 0));
	put_u(depth);
	say();
}

#endif

/* 0xB2: back to frame `frame` (its newest capture), preserving the blocks in
 * the request (address, size; up to 3) */
/* A page a load restores whole: none of it is kept across the load */
static int load_whole(u32 p, const u32 *keep)
{
	u32 p0 = 0x80000000u + (p << 12), j;
	if (t8(T_CLASS)[p] != 1 && t8(T_CLASS)[p] != 4)
		return 0;
	for (j = 0; j < 6; j += 2)
		if (keep[j] && overlap(p0, p0 + 4096, keep[j], keep[j] + keep[j + 1]))
			return 0;
	return 1;
}

#ifdef RB_VERIFY_DEEP
/* Is page p what copy s was made of? 0 if so. Else, in w: the first word of the page that is not the
 * copy's, with the page's and the copy's; or, the two alike (the copy is not what was saved), the page's
 * address | 2, its sum now and the sum the copy was made with. A page the GPU copies a texture into is
 * passed over (it writes when it
 * comes to it, with no C bit: the fighters' shadows, the screen for refraction). */
static int vd_page(Engine *e, u32 p, u32 *w)
{
	u32 r = t16(T_HEAD)[p], s = r != NONE ? t16(T_REC_STORE)[r] : t16(T_BASE)[p], sum, i;
	const volatile u32 *m = (const volatile u32 *)(0x80000000u + (p << 12)), *c = (const volatile u32 *)M2(store_phys(e, s));
	for (i = 0; i < 10; i++)
		if (overlap((u32)m, (u32)m + 4096, e->copies[i][0], e->copies[i][1]))
			return 0;
	sum = page_sum(p);
	if (sum == t32(T_SUMS)[s])
		return 0;
	flush_lines((u32)c, 128);	/* (written by DMA: the cache may hold an older copy) */
	for (i = 0; i < 1024 && m[i] == c[i]; i++)
		;
	if (i < 1024) {
		w[0] = (u32)&m[i];
		w[1] = m[i];
		w[2] = c[i];
	} else {
		w[0] = (u32)m | 2;
		w[1] = sum;
		w[2] = t32(T_SUMS)[s];
	}
	return 1;
}

/* After a deep load's copies (interrupts off, T_MARK clear): the pages it put back whole; then, with
 * `all`, every other page saved whole. Counts in verify_bad and unmarked, the first of each in
 * verify_at.. and unmarked_at[0..2] (vd_page's three words). */
static void vd_check(Engine *e, u32 n, const u32 *keep, int all)
{
	u16 *work = t16(T_WORK), *track = t16(T_TRACK);
	u8 *mark = t8(T_MARK);
	u32 i, w[3];
	for (i = 0; i < n; i++) {
		if (load_whole(work[i], keep) && vd_page(e, work[i], w) && !e->verify_bad++) {
			e->verify_at = w[0];
			e->verify_have = w[1];
			e->verify_want = w[2];
		}
		mark[work[i] >> 3] |= (u8)(1 << (work[i] & 7));
	}
	for (i = 0; all && i < e->tracked; i++) {
		u32 p = track[i];
		if (!(mark[p >> 3] & (1 << (p & 7))) && load_whole(p, keep) && vd_page(e, p, w) && !e->unmarked++) {
			e->unmarked_at[0] = w[0];
			e->unmarked_at[1] = w[1];
			e->unmarked_at[2] = w[2];
		}
	}
	for (i = 0; i < n; i++)
		mark[work[i] >> 3] = 0;
}

/* A check's lines (interrupts on again):
 *   rb VD l <frame> <the load's depth> <pages> <retraces and draws let through meanwhile>
 *         | <pages put back that are not what was saved> [<vd_page's three words for the first>]
 *   rb VD u <frame> | <other saved pages that are not their newest copies> [the same]
 * (not "rb VERIFY", which ends a sweep: a let-through's handlers leave differences that are none) */
static void vd_line(u32 kind, const u32 *v, u32 nv, u32 n, const u32 *w)
{
	u32 k;
	out_rb('V' << 8);
	put4(C4('D', ' ', kind, 0));
	for (k = 0; k < nv; k++)
		put_su(' ', v[k]);
	out_b();
	put_u(n);
	for (k = 0; n && k < 3; k++)
		put_sx(' ', w[k]);
	say();
}

static void vd_report(Engine *e, s32 frame, u32 depth, u32 n, u32 thr)
{
	u32 v[4];
	v[0] = (u32)frame;
	v[1] = depth;
	v[2] = n;
	v[3] = thr;
	vd_line('l', v, 4, e->verify_bad, &e->verify_at);
	if (e->unmarked)
		vd_line('u', v, 1, e->unmarked, e->unmarked_at);
	e->verify_bad = e->unmarked = 0;
}
#endif

/* Slippi asks for the state of `frame`, whose capture skip_capture left out: the frame before it was
 * captured. Its state is loaded instead, and Slippi told so (ODB_SAVESTATE_FRAME, in the ODB, which a load
 * keeps): StartEngineLoop sets the frame from it after the load (its ODB_FRAME, "Since ODB is preserved
 * through savestate"), and the rollback then runs that frame again, one frame more, to its end frame as
 * always. Renewals wait while a rollback is active (rb_vi_interrupt), so nothing changes that word between
 * this load and StartEngineLoop's read of it. What the frame run again needs, checked here first:
 *  - its local pad: TriggerSendInput's rollback copy keeps LOCAL_INPUTS_COUNT (14) back from the end frame;
 *  - the opponent's pad for it in the RXB, the answer to the 0xB0 that set the rollback off: at most
 *    RXB_INPUTS_COUNT (7) back from its newest, and not older than the finalized frame that 0xB0 sent
 *    (ODB_STABLE_FINALIZED_FRAME, not changed since), before which the kernel leaves them out, as Dolphin
 *    (so_exi.c, fill_remote_inputs). By the kernel's own rule that frame is never past `frame` - 1 (it is
 *    at most the newest input before this one), nor the newest input more than 6 past it: so these hold.
 * Its pad is the one the opponent played (Slippi found the one predicted for it the same, or it would ask
 * for that frame). Returns the capture's index (load's k), or 0: then the state is lost, as on a miss. */
COLD_PROBE static u32 sk_fall_back(Engine *e, s32 frame)
{
	u32 odb = rd32(SDA_BASE + OFST_R13_ODB_ADDR), rxb = rd32(odb + ODB_RXB_ADDR), k, n = rd8(rxb + RXB_OPNT_COUNT);
	s32 before = frame - 1, head;
	if (!rd8(odb + ODB_ROLLBACK_SHOULD_LOAD_STATE) || (s32)rd32(odb + ODB_SAVESTATE_FRAME) != frame ||
	    (s32)rd32(odb + ODB_STABLE_SAVESTATE_FRAME) != frame ||
	    (s32)rd32(odb + ODB_ROLLBACK_END_FRAME) - before + 1 > 2 * ROLLBACK_MAX_FRAME_COUNT ||
	    n < 1 || n > 3 ||
	    (s32)rd32(odb + ODB_STABLE_FINALIZED_FRAME) > before)
		return 0;
	/* (each opponent's: one whose input for it was still to come would have had Slippi ask for that frame or one before) */
	for (k = 0; k < n; k++) {
		head = (s32)rd32_bytes(rxb + RXB_OPNT_FRAME_NUMS + k * 4);
		if (head < before || head - before >= ROLLBACK_MAX_FRAME_COUNT)
			return 0;
	}
	for (k = e->caps; k > 0; k--)
		if (e->cap[(e->cap_first + k - 1) % CAPS].frame == before)
			return k;
	return 0;
}

static u32 load_phys(const Engine *e, u32 p)
{
	u32 r = t16(T_HEAD)[p], s = r != NONE ? t16(T_REC_STORE)[r] : t16(T_BASE)[p];
	if (s >= STORES)
		m1s()->ld++;
	return store_phys(e, s);
}

/* Returns the rollback's depth: its end frame less the frame loaded (the one before, if sk_fall_back), so
 * 1 for a pass of 2 loops; 1 if nothing was loaded. */
__attribute__((noinline)) static u32 load(Engine *e, s32 frame, const u8 *blocks)
{
	u32 msr = irq_off(), n, i, k, keep[6], depth, fell = 0;
	s32 rdepth;
	u32 alarms_now[ALARMS_MAX], alarms_now_n, alarms_then[ALARMS_MAX], alarms_then_n;
	u16 *work = t16(T_WORK);
	u8 *mark = t8(T_MARK);
	u64 t0 = timebase(), t_start = t0;
#if defined(RB_VERIFY) || defined(RB_VERIFY_DEEP)
	u32 vt0 = e->vt_count;
#endif
	for (k = 0; k < 3; k++) {
		keep[2 * k] = be32(blocks + k * 8);
		keep[2 * k + 1] = keep[2 * k] ? be32(blocks + k * 8 + 4) : 0;
	}
	for (k = e->caps; k > 0; k--)
		if (e->cap[(e->cap_first + k - 1) % CAPS].frame == frame)
			break;
	if (!k && frame && frame == e->sk_frame) {
		fell = e->sk_which + 1u;
		k = sk_fall_back(e, frame);
		if (k) {
			frame--;	/* (the state loaded: Slippi runs from it, sk_fall_back) */
		} else {
			fell = 0;
			if (e->sk_lost < 0xFF)
				e->sk_lost++;
		}
	}
	e->sk_state = 1;
	e->sk_frame = 0;
	if (!k) {	/* Slippi asks for a frame it did not capture: report it at once */
		if (!e->misses++) {
			out_rb('M' << 8);
			put4(C4('I', 'S', 'S', ' '));
			put_u((u32)frame);
			out_b();
			irq_restore(msr);
			say();
			return 1;
		}
		irq_restore(msr);
		return 1;
	}
	/* (not the captures dropped, e->caps - k: a capture skip_capture left out is not one, and a rollback over
	 * it would look a frame shallower than it is) */
	rdepth = (s32)rd32(rd32(SDA_BASE + OFST_R13_ODB_ADDR) + ODB_ROLLBACK_END_FRAME) - frame;
	if (rdepth < 1 || rdepth > CAPS + 2)
		rdepth = (s32)(e->caps - k) + 1;	/* (no rollback's end frame to go by) */
	depth = (u32)rdepth - 1;	/* (the frames run again before the new one) */
	{
		u32 *al = t32(T_ALARMS) + ((e->cap_first + k - 1) % CAPS) * 16, i2;
		alarms_then_n = al[0] > ALARMS_MAX ? 0 : al[0];
		for (i2 = 0; i2 < alarms_then_n; i2++)
			alarms_then[i2] = al[1 + i2];
		alarms_now_n = queued_alarms(alarms_now);
	}

	/* what changed since: written since the last capture, and in the later captures */
	hang_mark(10, (u32)frame);
	lc_begin();
	n = changed_pages(e);
	video_through(e);
	e->ld_scan += (u32)(timebase() - t0);
	t0 = timebase();
	for (i = 0; i < n; i++)
		mark[work[i] >> 3] |= (u8)(1 << (work[i] & 7));
	while (e->caps > k) {
		Cap *c = &e->cap[(e->cap_first + e->caps - 1) % CAPS];
		u32 r;
		for (r = c->first; r != NONE; r = t16(T_REC_NEXT)[r]) {
			u32 p = t16(T_REC_PAGE)[r];
			if (!(mark[p >> 3] & (1 << (p & 7)))) {
				mark[p >> 3] |= (u8)(1 << (p & 7));
				work[n++] = (u16)p;
			}
		}
		drop_newest(e);
	}

	/* whole pages straight back; the rest through the locked cache, in part. Their cache
	 * lines go first, all of them: a dcbi competes for the bus with a copy under way, and
	 * interleaved with the copies a load took 4.8 ms, not 3.8. This pass is for dirty lines,
	 * which could be written back over a page once it is restored. */
	for (i = 0; i < n; i++) {
		if (load_whole(work[i], keep))
			kill_lines(0x80000000u + (work[i] << 12), 128);
		if (!(i & 15))
			video_through(e);
	}
	for (i = k = 0; i < n; i++) {
		u32 p = work[i];
		if (!(i & 7))
			video_through(e);
		if (load_whole(p, keep))
			dma_page(k++, p << 12, load_phys(e, p));
	}
	dma_wait();
	/* And this one for clean lines: a load on a mispredicted path may have brought one back
	 * while its page was being restored, and the game would read that old copy. (Seen once
	 * in a verify build, one word in 15 games; a pass costs 0.2 ms.) */
	for (i = 0; i < n; i++)
		if (load_whole(work[i], keep))
			kill_lines(0x80000000u + (work[i] << 12), 128);
	{
		u64 t1 = timebase();
		e->ld_whole += (u32)(t1 - t0);
		t0 = t1;
	}
	for (i = 0; i < n; i++) {
		u32 p = work[i];
		mark[p >> 3] = 0;
		if (load_whole(p, keep))
			continue;
		lc_load(LC, load_phys(e, p), 128);
		dma_wait();
		restore_part(p, LC, keep);
		e->ld_parts++;
		video_through(e);
	}
	lc_end();
#ifdef RB_VERIFY
#ifdef RB_VERIFY_ALL
	if (e->vt_count == vt0)	/* (as in capture: not across a retrace let through) */
		verify_load(e, n, keep, 1);	/* every load, all pages: slow */
#else
	if (e->loads % 4 == 0 && e->vt_count == vt0)	/* each 4th, each 16th all pages: the timing stays a game's */
		verify_load(e, n, keep, e->loads % 16 == 0);
#endif
#endif
#ifdef RB_VERIFY_DEEP
	/* (the pages put back whatever went through meanwhile; every other saved page only if nothing
	 * did: a retrace's handlers write pages that are not the load's) */
	if (depth >= VD_DEPTH)
		vd_check(e, n, keep, e->vt_count == vt0);
#endif
	/* (Memory is frame `frame` again. The copies leave no C bits; the few this code's own
	 * writes leave only have those pages saved once more than they need.) */
	relink_alarms(alarms_now, alarms_now_n, alarms_then, alarms_then_n);
	k = e->cap[(e->cap_first + e->caps - 1) % CAPS].pool;
	if (k != e->mem1_phys >> 12)	/* (pages went back to the game's heap since this capture, whose free list does not have them) */
		heap_grow(m1s()->hd, 0x80000000u + (k << 12), e->mem1_phys ? 0x80000000u + e->mem1_phys : m1s()->end);
	if (fell) {	/* (sk_fall_back) */
		u32 odb = rd32(SDA_BASE + OFST_R13_ODB_ADDR);
		*(volatile u32 *)(odb + ODB_SAVESTATE_FRAME) = (u32)frame;
		/* Slippi's log of the sounds is a ring of 7 frames found by how far a frame lies behind the newest
		 * run, at most the 7 its own rollbacks go back: from 8 back its first entry can be the one before
		 * the ring, where the ODB's savestate buffers' addresses lie. So the newest is 7 on at most: the
		 * frame past it runs as a new one (a sound of its own may play twice). */
		if ((s32)rd32(odb + ODB_LATEST_FRAME) - frame >= ROLLBACK_MAX_FRAME_COUNT)
			*(volatile u32 *)(odb + ODB_LATEST_FRAME) = (u32)(frame + ROLLBACK_MAX_FRAME_COUNT - 1);
		e->sk_falls[fell - 1]++;
	}
	hang_mark(11, (u32)frame);
	e->ld_part += (u32)(timebase() - t0);
	t0 = t_start;
	{
		u32 t = (u32)(timebase() - t0);
#if defined(RB_WALK) && !defined(RB_HOST) && !defined(RB_DIRECT_LOG)
		e->verify_want = n;	/* (walk_page) */
		e->verify_at = (u32)frame << 1;
#endif
		e->loads++;
		e->load_pages += n;
		e->load_ticks += t;
		if (n > e->load_pages_max)
			e->load_pages_max = n;
		if (t > e->load_ticks_max)
			e->load_ticks_max = t;
		if (depth > e->load_depth_max)
			e->load_depth_max = depth;
		irq_restore(msr);
		TR(4, depth, t / 61);
	}
#ifdef RB_VERIFY
	verify_report(e, frame, depth);
#endif
#ifdef RB_VERIFY_DEEP
	if (depth >= VD_DEPTH)
		vd_report(e, frame, depth, n, e->vt_count - vt0);
#endif
	return (u32)rdepth;
}


/* ---- FN_EXITransferBuffer --------------------------------------------------- */

/* Slippi's branch at 0x800055F0 to its function, pointed at exi_wrapper
 * (again if anything rewrites it) */
static u32 branch_to(u32 at, u32 to)
{
	return 0x48000000u | ((to - at) & 0x03FFFFFCu);
}

/* What ran last, for a report of what went wrong (so_exi.c reads it from MEM2,
 * uncached, so it survives a crash): op, a millisecond clock, the frame. */
enum { EV_CAPTURE, EV_LOAD, EV_SAVED_LATE, EV_LOST };

static void note_event(u32 op, s32 frame)
{
#ifndef RB_HOST
	volatile u32 *ring = (volatile u32 *)(0xD0000000u | (RB_SCRATCH + T_EVENTS));
	u32 i = ring[0];
	ring[1 + i % EVENTS] = op << 30 | ((u32)(timebase() >> 16) & 0x3FF) << 20 | ((u32)frame & 0xFFFFF);
	ring[0] = i + 1;
#else
	(void)op;
	(void)frame;
#endif
}

static void write_code(u32 at, u32 insn)
{
	*(volatile u32 *)at = insn;
	flush_code(at, 4);
}

/* Takes over the b at `at`, keeping its target in *orig. 1 once it is ours;
 * 0 when there is no b (Slippi's codes are not in). */
static int take_branch(u32 at, u32 to, u32 *orig)
{
	u32 insn = rd32(at), off = insn & 0x03FFFFFCu;
	if (insn == branch_to(at, to))
		return 1;
	if ((insn & 0xFC000003u) != 0x48000000u)
		return 0;
	*orig = at + (off & 0x02000000u ? off | 0xFC000000u : off);
	write_code(at, branch_to(at, to));
	return 1;
}

/* ---- pages saved at their first write --------------------------------------------
 *
 * A file page (class 3) is write-protected (PP 11, read-only for supervisor with Ks 0) until the game
 * writes it: that faults (DSI, protection), and rb_dsi saves the page as it was and lets the write go on.
 * The page table's entries change through the data cache, as the MMU's table walks read them: an
 * uncached write could be hidden by a line there. (Up to 2026-12-26 a capture's copies could also go on
 * behind the game like this, "background saves": in a build without them no more frames came late,
 * docs/FINDINGS.md.) */
#define T_WP 0x2C800			/* Wp */
#define T_DSI_SAVE 0x2F600		/* the DSI handler's registers (0x98) and stack, 0x800 */
#define OS_LOAD_CONTEXT(c) ((void (*)(void *))0x80345174u)(c)
#define OS_SYSTEM_TIME() ((s64 (*)(void))0x8034C410u)()
#define VECTOR_DSI 0x80000300u
#define VECTOR_DSI_INSN 0x7C9043A6u	/* mtsprg 0, r4: the OS's vector's first */
#define DEC_BRANCH 0x80343E40u		/* DecrementerExceptionHandler's b to its callback */
#define DEC_CALLBACK 0x80343BC8u

typedef struct {
	u32 hooked, dec_hooked;		/* the DSI vector's first instruction ours; the decrementer's (RB_TRACE) */
	Engine *engine;
	u32 spurious;
} Wp;

static volatile Wp *wp(void) { return (volatile Wp *)t32(T_WP); }

/* (diagnostics) 1 DSI in, 2 out, 8 VI interrupt, 10 load in, 11 load out, 12 capture in */
#ifndef RB_HOST
static void hang_mark(u32 what, u32 arg)
{
	volatile u32 *r = (volatile u32 *)(0xD0000000u | (RB_SCRATCH + T_HANG_RING));
	u32 i = r[0]++ & 15;
	r[1 + i * 2] = what << 24 | (arg & 0xFFFFFF);
	r[2 + i * 2] = (u32)timebase();
}
#endif

static void wp_set_pte(u32 p, int ro)
{
	volatile u32 *w1 = (volatile u32 *)M2(wp()->engine->htab + t16(T_PTE_OF)[p] * 8 + 4);
	u32 v = *w1;
	*w1 = ro ? ((v & ~0x80u) | 3u) : ((v & ~3u) | 2u);
}

/* Idle-time MEM1 upkeep (called from Melee's VSync wait loop, rb_idle): while !e->busy and no pad
 * poll is queued, in short bursts: base[] and the captures older than the one the next load asks for
 * (mem1_wanted) go to MEM2, so that the next captures find room, and what of that one is in MEM2
 * comes to MEM1: the load reads it there in half the time. Until 2026-12-26 the two newest were
 * kept and the rest went: in passes of 4 loops, the third newest, the very one loaded next. */
COLD static void mem1_idle_reclaim(Engine *e)
{
	Mem1Stat *ms = m1s();
	u32 want, msr, keep, k = 0;
	if (!e->mem1_n || e->busy)
		return;
#ifndef RB_DIRECT_LOG	/* (the latency probe's build has no room for the line it is in) */
	if (ms->ends != (u8)e->ends) {
		/* once a frame: what the game's heap has free below the pool, the size of the free cell that ends
		 * there (in the free list, the last or so). For the report alone: what keeps the heap from
		 * running out is rb_heap_short. */
		u32 cell = rd32(ms->hd + 4), size = 0, n = 1024;
		ms->ends = (u8)e->ends;
		while (cell && --n && cell + (size = rd32(cell + 8)) != 0x80000000u + e->mem1_phys)
			cell = rd32(cell + 4);
		if (!cell)
			size = 0;
		if (n && size < ms->low)
			ms->low = size;
	}
#endif
	if (ms->idle_done)
		return;
	want = e->mem1_n >> 1;
	if (ms->last_n < want)
		want = ms->last_n;
	msr = irq_off();
	if (t32(T_LC_ON)[0]) {
		keep = mem1_wanted(e);
		if (keep <= e->caps)
			k = mem1_promote(e, (e->cap_first + e->caps - keep) % CAPS);
		if (!k && !mem1_reclaim(e, want, MEM1_RECLAIM_IDLE_CHUNK, keep))
			ms->idle_done = 1;
	}
	irq_restore(msr);
}

/* A DSI (glue.s, dsi_stub): a protection fault. Interrupts off, its own stack; the write goes on when
 * this returns. */
#ifdef RB_HOST
#define HANG_DIAG(k) (t32(T_HANG_DIAG) + (k))
#else
#define HANG_DIAG(k) SCRATCH_WORD(T_HANG_DIAG + 4 * (k))
#endif

/* A file page's first write in this game (rb_dsi, the write not made yet): the page as it is now becomes its
 * base, and it is saved from here on like the game's (class 4, in the tracked pages' page-table order). As
 * make_base, it keeps two copies' room a page; past that the page goes on unsaved, as before (refused).
 * A page the pool gave back to the game's heap (rb_heap_short) goes the same way but is never refused: it
 * holds the game's own state. (At most MEM1_MAX_SLOTS of them and the tables' 79, on make_base's 1992
 * pages or fewer: 1401 copies or more stay for the captures. With none free, the oldest capture makes room, as in capture.) */
COLD static void file_page_save(Engine *e, u32 p, u32 srr0)
{
	u32 *fw = t32(T_FILEW), *list = t32(T_LIST), i, s;
	u32 heap = overlap(0x80000000u + (p << 12), 0x80001000u + (p << 12), list[6], list[7]);
	u16 *track = t16(T_TRACK), *pte_of = t16(T_PTE_OF);
	const volatile u32 *src = (const volatile u32 *)(0x80000000u + (p << 12));
	volatile u32 *dst;
	while (heap && !e->free_stores && e->caps)
		retire_oldest(e);
	if (!e->free_stores || (!heap && (e->tracked + 1) * 2 > STORES) || e->tracked + 1 > RECS) {
		t8(T_CLASS)[p] = 0;
		fw[1]++;
		return;
	}
	s = t16(T_FREE)[--e->free_stores];
	dst = (volatile u32 *)M2(store_phys(e, s));
	zero_lines((u32)dst, 128);	/* (the store's lines made in the cache: not read from MEM2 first, to be overwritten) */
	for (i = 0; i < 1024; i++)
		dst[i] = src[i];
	flush_lines((u32)dst, 128);	/* (loads read the copies by DMA) */
	t16(T_BASE)[p] = (u16)s;
	t16(T_HEAD)[p] = NONE;
	for (i = e->tracked; i > e->low && pte_of[track[i - 1]] > pte_of[p]; i--)
		track[i] = track[i - 1];
	track[i] = (u16)p;
	e->tracked++;
	t8(T_CLASS)[p] = 4;
	fw[0]++;
	if (fw[3] < FILEW_LOG) {
		fw[4 + fw[3] * 2] = srr0;
		fw[5 + fw[3] * 2] = p << 16 | (e->game_frames & 0xFFFF);
		fw[3]++;
	}
}

/* At a game's first frame (make_base): the file pages write-protected, the DSI vector to rb_dsi. Not
 * without the vector: a fault would go to the OS. */
COLD static void file_protect(Engine *e)
{
	u32 msr = irq_off(), p, n = 0, *fw = t32(T_FILEW);
	u8 *class = t8(T_CLASS);
	fw[0] = fw[1] = fw[2] = fw[3] = 0;
	wp()->engine = e;
	if (!wp()->hooked)
		wp_hook();
	/* (for the report: lbHeap's arena as read, the file pages found, the hook and what it checks) */
	fw[36] = t32(T_LIST)[5];
	fw[37] = rd32(OS_ARENA_HI);
	for (p = FIRST, fw[38] = 0; p < PAGES; p++)
		fw[38] += class[p] == 3;
	fw[39] = wp()->hooked;
	fw[40] = rd32(VECTOR_DSI);
	fw[41] = rd32(DEC_BRANCH);
	for (p = FIRST; p < PAGES; p++) {
		if (class[p] != 3)
			continue;
		if (wp()->hooked) {
			wp_set_pte(p, 1);
			n++;
		} else {
			class[p] = 0;
		}
	}
	tlb_flush();
	fw[2] = n;
	irq_restore(msr);
}

/* At a game's end, before the DSI vector is the OS's again: the file pages not written writable */
COLD static void file_unprotect(void)
{
	u32 p;
	u8 *class = t8(T_CLASS);
	for (p = FIRST; p < PAGES; p++)
		if (class[p] == 3) {
			wp_set_pte(p, 0);
			class[p] = 0;
		}
	tlb_flush();
}

/* The game's heap at descriptor hd has no free cell of the size asked for (alloc_short.s, in OSAllocFromHeap,
 * where the game would get no memory and stop). If the pool was cut from that heap, MEM1_GIVE of its pages, or
 * all it has left, and last the tables' place (HOT: they move to MEM2), go back from its low end, to the free cell there: 1, look again. 0: nothing to give.
 *
 * So the game never runs out before it would without the pool, however much it asks for in one frame, and
 * its blocks go where they would have (but one that leaves exactly 0x20 bytes under the pool's edge takes
 * them too, as the game's allocator does at a cell's end: the blocks after it then lie 0x20 higher). Nothing here runs until then; then, up to 64 copies to MEM2 for each
 * 256 KiB.
 *
 * The pages are the game's from here on, and saved like a file heap's: write-protected, each saved as it is
 * now at its first write (class 3, file_page_save). What they held before was nothing of the game's, so that
 * is every earlier frame's as well. A load back past this moment puts back a free list without them: load
 * adds them again (Cap.pool). */
COLD u32 rb_heap_short(Engine *e, u32 hd)
{
	u32 n = e->mem1_n, c = n < MEM1_GIVE ? n : MEM1_GIVE, left = n - c, lo = 0x80000000u + e->mem1_phys, hi, msr, i, k, p, *x;
	u32 used = n - e->mem1_free_n;
	u16 *m1f = t16(T_MEM1_FREE);
	if (!e->mem1_phys || hd != m1s()->hd)
		return 0;
	msr = irq_off();
	if (n) {
		/* (room for as many copies as they can hold: Slippi may still ask for any capture kept, the oldest too) */
		while (e->free_stores < (used < c ? used : c) && e->caps)
			retire_oldest(e);
		mem1_demote(e, STORES + left, c, 0);
		for (i = k = 0; i < e->mem1_free_n; i++)
			if (m1f[i] < left)
				m1f[k++] = m1f[i];
		e->mem1_free_n = (u16)k;
		e->mem1_n = (u16)left;
		e->mem1_phys += c << 12;
		hi = lo + (c << 12);
	} else {	/* the last of it: the tables' own */
		hot_to(e, HOT_M2, HTAB_M2);
		e->mem1_phys = 0;
		hi = m1s()->end;
	}
	for (x = t32(T_LIST) + 8; x[0] != lo; x += 2)	/* (mem1_find's exclude) */
		;
	x[0] = hi < x[1] ? hi : x[1];
	kill_lines(lo, (x[0] - lo) / 32);	/* (the copies came by DMA: the cache may hold older lines) */
	for (p = (lo - 0x80000000u) >> 12; p < (hi - 0x80000000u) >> 12; p++) {
		t8(T_CLASS)[p] = 3;
		if (wp()->hooked)
			wp_set_pte(p, 1);
		else
			file_page_save(e, p, 0);	/* (no write would fault: saved now) */
	}
	tlb_flush();
	heap_grow(hd, lo, hi);
	m1s()->gives++;
	irq_restore(msr);
	return 1;
}

COLD void rb_dsi(Engine *e, u32 dar)
{
	u32 p = (dar - 0x80000000u) >> 12;
	u32 srr0 = *(volatile u32 *)M2(RB_SCRATCH + T_DSI_SAVE + 4);
	hang_mark(1, dar >> 8);
	(*HANG_DIAG(0))++;
	*HANG_DIAG(1) = dar;
	if (*HANG_DIAG(2) == srr0) {
		/* the same instruction again and again: its page's entry to memory as well, in case
		 * the MMU reads it from there (diagnostics: how the hang in run 20261107-171450 came) */
		if (++*HANG_DIAG(4) >= 64 && p >= FIRST && p < PAGES) {
			flush_lines(UNCACHED(e->htab + t16(T_PTE_OF)[p] * 8), 1);
			(*HANG_DIAG(8))++;
		}
	} else {
		*HANG_DIAG(2) = srr0;
		*HANG_DIAG(4) = 0;
	}
	if (dar >= 0x80000000u && p >= FIRST && p < PAGES && t8(T_CLASS)[p] == 3) {
		u16 one = (u16)p;	/* a file page's first write this game: saved as it is before it */
		file_page_save(e, p, srr0);
		wp_set_pte(p, 0);
		tlb_kill(&one, 1);
	} else if (dar >= 0x80000000u && p >= FIRST && p < PAGES) {
		u16 one = (u16)p;	/* a protection left behind: writable */
		wp_set_pte(p, 0);
		tlb_kill(&one, 1);
#ifdef RB_CENSUS
		{
			u32 *q = t32(T_CEN + 0xC000), lr = *(volatile u32 *)M2(RB_SCRATCH + T_DSI_SAVE + 0x14);
			u32 h = ((srr0 >> 2) * 2654435761u) >> 23, k;
			for (k = 0; k < 512; k++, h = (h + 1) & 511) {
				u32 *r = q + h * 6;
				if (!r[0]) {
					r[0] = srr0;
					r[1] = lr;
					r[3] = r[4] = dar;
				}
				if (r[0] == srr0) {
					r[2]++;
					if (dar < r[3])
						r[3] = dar;
					if (dar > r[4])
						r[4] = dar;
					{	/* the page as it is before this write, for capture() to compare */
						u32 *pd = t32(T_CEN), n = pd[0];
						if (n < 500) {
							t16(T_CEN_PAGES)[PAGES + p]++;
							t16(T_CEN_PAGES)[2 * PAGES + p] = (u16)h;
							pd[1 + n * 3] = h;
							pd[2 + n * 3] = p;
							pd[3 + n * 3] = page_sum(p);
							pd[0] = n + 1;
						}
					}
					break;
				}
			}
		}
#endif
		wp()->spurious++;
		(*HANG_DIAG(5))++;
	}
	if (p >= FIRST && p < PAGES)
		*HANG_DIAG(3) = *(volatile u32 *)M2(e->htab + t16(T_PTE_OF)[p] * 8 + 4);
	hang_mark(2, dar >> 8);
}

#if defined(RB_PROF) && !defined(RB_HOST)
/* The profiler (tests): a look at what runs every PROF_TICK_US in a game, from the decrementer (glue.s,
 * dec_shim). The OS's branch to its callback goes through the shim only between its alarms: never back
 * through the shim into the callback, which hung, every time (runs 20261107-1731..1737), while a tick that
 * went back to the game itself (OSLoadContext) never did. So when an alarm is due the OS's branch goes back
 * and its timer goes off at once: its own handler runs, untouched, and sets its timer. The hook comes back
 * with the next VI interrupt. */
#define PROF_TICK_US 200
/* A sample: the interrupted instruction, by 256 bytes, while a rollback runs (RB_TRACE) or all through a frame's
 * work (--rollback-prof) */
static void prof_sample(u32 pc)
{
	u32 *t = t32(T_PROF), key = pc >> 8, h = (key * 2654435761u) >> 24, k;
	for (k = 0; k < 16; k++, h = (h + 1) & 255) {
		if (t[h * 2 + 1] && t[h * 2] != key)
			continue;
		t[h * 2] = key;
		t[h * 2 + 1]++;
		return;
	}
}

static void prof_on(void)
{
	volatile Wp *w = wp();
	u32 orig;
	if (!w->hooked)
		return;
	if (!w->dec_hooked) {
		take_branch(DEC_BRANCH, dec_shim_at(), &orig);
		w->dec_hooked = 1;
	}
	set_dec(PROF_TICK_US * 61);
}

COLD_PROBE void rb_dec(Engine *e, void *context)
{
	u32 head = rd32(ALARM_QUEUE), odb = rd32(0x804DB6A0u + OFST_R13_ODB_ADDR);	/* (r13: SDA_BASE) */
	(void)e;
	(void)odb;
#ifdef RB_TRACE
	if (odb >= 0x80000000u && odb < 0x81800000u && rd8(odb + ODB_ROLLBACK_IS_ACTIVE))
#else
	if (e->busy && e->active && e->game_frames > 84)
#endif
		prof_sample(*(u32 *)((u8 *)context + 0x198));
	if (head && alarm_fire(head) <= OS_SYSTEM_TIME()) {
		write_code(DEC_BRANCH, branch_to(DEC_BRANCH, DEC_CALLBACK));
		wp()->dec_hooked = 0;
		set_dec(0x100);	/* (the OS's handler: its alarms, its timer) */
	} else {
		set_dec(PROF_TICK_US * 61);
	}
	OS_LOAD_CONTEXT(context);
}
#endif

#ifndef RB_HOST
/* Stores that change nothing. Each frame's render assigns every texture its slot, its matrix slot and
 * its palette's name (HSD_TObjAssignResources, HSD_TObjSetup, HSD_TExpSetupTev): the same values as the
 * frame before, written again, and the write alone makes the page one a savestate must copy and a
 * load put back: about 60 of 260 pages a frame, by the fault probe (RB_CENSUS, 2026-11-21). In an
 * online game each such store (a stw) runs through a copy of itself that looks first:
 *   lwz r12, d(rA); cmpw cr7, r12, rS; beq cr7, +8; stw rS, d(rA); b back
 * Memory ends up the same either way. r12 and cr7 are used nowhere in the functions patched.
 *
 * A second round (the census with its same-page count, 2026-11-22: in the heavy matchup 48 of about
 * 190 pages a capture were written and yet unchanged): flag stores that set a bit already set, an
 * animation's values assigned again, a camera's position copied over itself. A stb goes the same way
 * (lbz); should the register hold more than the byte the compare fails and the store runs, as before.
 * And HSD_JObjSetCurrent, which the display calls around every joint it draws: it counts a reference
 * up, and down again when the next joint or none becomes current, 15 pages a frame written for a
 * count that ends where it began. In an online game it only sets the current joint. (A joint is not
 * removed while it is being drawn; were one, it would be freed a moment sooner than Melee does.)
 *
 * The copies are built in the codeset, in disc_fresh.s's code (QUIET_N x 20 bytes after its first
 * instruction), found by the branch the code handler put at its hook. */
#define QUIET_N 42
#define DISC_FRESH_HOOK 0x8038F210u
#define JOBJ_SET_CURRENT 0x80372168u
COLD static void quiet_set(int on)
{
	const u32 *site = (const u32 *)quiet_sites_at();
	u32 stub = rd32(DISC_FRESH_HOOK), i;
	if (stub >> 26 != 18)
		return;
	stub = DISC_FRESH_HOOK + (u32)((s32)(stub << 6) >> 6) + 4;
	/* stw r3, current_jobj(r13); blr  /  mflr r0; stw r0, 4(r1) */
	write_code(JOBJ_SET_CURRENT, on ? 0x906DBFF4u : 0x7C0802A6u);
	write_code(JOBJ_SET_CURRENT + 4, on ? 0x4E800020u : 0x90010004u);
	for (i = 0; i < QUIET_N; i++, stub += 20) {
		u32 at = site[i], insn = rd32(at), op = insn >> 26;
		if (!on) {
			if (insn == branch_to(at, stub))
				write_code(at, rd32(stub + 12));
		} else if (op == 36 || op == 38) {	/* stw, stb: lwz, lbz */
			write_code(stub, (op - 4) << 26 | 12u << 21 | (insn & 0x001FFFFFu));
			write_code(stub + 4, 0x7F8C0000u | ((insn >> 21) & 31) << 11);
			write_code(stub + 8, 0x419E0008u);
			write_code(stub + 12, insn);
			write_code(stub + 16, branch_to(stub + 16, at + 4));
			write_code(at, branch_to(at, stub));
		}
	}
}

static u32 lis_r3(u32 v) { return 0x3C600000u | (v >> 16); }
static u32 ori_r3(u32 v) { return 0x60630000u | (v & 0xFFFF); }

/* The DSI vector's first instruction to dsi_stub (real mode: its physical address), put back at the game's end */
COLD static void wp_hook(void)
{
	volatile Wp *b = wp();
	u32 stub = dsi_stub_at(), tramp = dsi_tramp_at(), save = M2(RB_SCRATCH + T_DSI_SAVE);
	if (b->hooked || rd32(VECTOR_DSI) != VECTOR_DSI_INSN)
		return;
	write_code(stub + DSI_STUB_TRAMP, lis_r3(tramp));
	write_code(stub + DSI_STUB_TRAMP + 4, ori_r3(tramp));
	write_code(tramp, lis_r3(save));
	write_code(tramp + 4, ori_r3(save));
	write_code(VECTOR_DSI, 0x48000002u | (stub & 0x03FFFFFCu));	/* ba: real mode, physical */
	b->hooked = 1;
}

COLD static void wp_unhook(void)
{
	volatile Wp *b = wp();
	if (!b->hooked)
		return;
	write_code(VECTOR_DSI, VECTOR_DSI_INSN);
#ifdef RB_PROF
	write_code(DEC_BRANCH, branch_to(DEC_BRANCH, DEC_CALLBACK));	/* (prof_on) */
	b->dec_hooked = 0;
#endif
	b->hooked = 0;
}
#else
static void wp_hook(void) { wp()->hooked = 1; }
static void wp_unhook(void) { wp()->hooked = 0; }
#endif

#if defined(RB_CENSUS) && !defined(RB_HOST)
COLD static void census_protect(u32 n)
{
	u16 *work = t16(T_WORK);
	u32 i;

	if (!wp()->hooked)
		wp_hook();
	for (i = 0; wp()->hooked && i < n; i++) {
		u32 p = work[i];
		u16 one = (u16)p;
		if (p >= FIRST) {
			wp_set_pte(p, 1);
			tlb_kill(&one, 1);
		}
	}
}
#endif

#ifdef RB_TRACE
static void tr_off(void);
#endif

COLD static void install(Engine *e, u32 wrapper)
{
	if (!e->installed && take_branch(EXI_BRANCH, wrapper, &e->orig_exi)) {
		e->installed = 1;
		/* The MEM2 scratch is the engine's only when the kernel says so: next to a big
		 * memory card it is the disc cache's or the card's own (ISO.c). And it outlives a
		 * reboot: whatever the last session, the Homebrew Channel or the loader left there
		 * is junk. Copies it left "active" went on from stale pages into a locked cache that
		 * was off from the online CSS on: a console frozen as Direct opened, every boot
		 * (hand test 2026-11-08, runs 20261108-212722 and -213057). So: ask (through the
		 * wrapper just installed), then reset what is read before a game's first frame. At boot nothing is hooked: the OS's code is fresh. */
		e->scratch_ok = tell_kernel(3);
		if (e->scratch_ok) {
			volatile Wp *b = wp();
			b->hooked = b->dec_hooked = 0;
#ifdef RB_TRACE
			tr_off();	/* (the record's `on` too: the marker would go on every menu frame) */
#endif
		}
	} else if (take_branch(EXI_BRANCH, wrapper, &e->orig_exi)) {
		e->installed = 1;
	}
#ifndef RB_HOST
	/* the pad's way in first: nothing may stash a pad before it can be used */
	if (take_branch(INPUT_BRANCH, pad_shim_at(), &e->orig_input) && rd32(EARLY_HOOK) == EARLY_HOOK_INSN)
		write_code(EARLY_HOOK, branch_to(EARLY_HOOK, early_shim_at()));
	if (rd32(IDLE_CALL) == IDLE_CALL_INSN)	/* (early rollback: rb_idle) */
		write_code(IDLE_CALL, branch_to(IDLE_CALL, idle_shim_at()) | 1);
	take_branch(FN_LOAD_SAVESTATE, load_shim_at(), &e->orig_load);
#endif
}

#ifndef RB_HOST
/* The inputs on time. Slippi sends a frame's input to the opponent from the
 * VI retrace's input renewal, and puts that renewal off while a rollback runs
 * (PreventPadAlarmDuringRollback.asm), until the main loop is back from
 * rendering. A rollback takes a PC a millisecond or two; on a Wii it reaches
 * past the next retrace (a 2-frame one: a load, then 3 frames and captures, 17-20
 * ms), so that frame's input left 2-8 ms late, and the PC player rolled back on it.
 *
 * So at the retrace put off (early_shim), this reads the pad, cleans it as
 * TriggerSendInput will (its sections 2 and 3), sends it to the kernel, which
 * sends it on, and keeps it: the renewal, when it comes, uses this same pad
 * (pad_shim), and the game goes on as ever. Its frame: the renewal's next one,
 * one past the rollback's end. Not in the first 2 s: the inputs are cleared until
 * the game's start, and the kernel may still make the game wait by time sync. (Several opponents: from
 * frame 81, as the inputs count from 78 less the delay on and the kernel's last wait is at 80. Such a game is level
 * from its start, so its first rollbacks come as players start to move, each pad then 8 ms late: 9, 0 and
 * 6 in three games, all by frame 116, 2026-12-29.) */
#define EARLY_FROM 120
#define EARLY_FROM_MULTI 80	/* (so_exi.c has both too) */

static void clamp_stick(u8 *stick)
{
	if ((s8)stick[0] >= -2 && (s8)stick[0] <= 2 && (s8)stick[1] >= -2 && (s8)stick[1] <= 2)
		stick[0] = stick[1] = 0;
}

/* A read with no new answer takes the answer the SI holds.
 *
 * The SDK's PADRead gives a port PAD_ERR_TRANSFER when the SI's "new answer" flag is clear (SIGetResponse,
 * 0x8034A32C: RDST), and Slippi's TriggerSendInput then plays the pad of the frame before: a press played a
 * frame late. But the flag only says nobody has read the answer yet, and any read of the channel's input
 * words clears it, not the game's alone: the kernel reads them for its input suggestions (so_exi.c: the snap,
 * the read at the poll, the tick), and after a rollback the renewal reads again behind its early pad. With a
 * controller in the Wii's port, 1 delay frame and 83 ms of ping, 20 to 116 of a game's 3600 reads came up
 * empty, most of them just after one of those reads had found the answer (2026-12-10, J1210-016); with a calm
 * connection none.
 *
 * The words hold the controller's newest answer all the same. So an empty read of the player's port takes them
 * as PADRead does (0x8034DC94 on, without the flag's test): not while a transfer has the channel, not an answer
 * with the error bit, through the SDK's own MakeStatus, and an answer that asks for its origin is left to
 * PADRead. When nothing newer has come since the last read it makes the pad Slippi would have played again.
 * Only in an online game: offline is the SDK's read alone.
 *
 * The words' address is the one the running game reads, not the disc's: Nintendont moves the game's SI from
 * 0xCC006400 to the Wii's own at 0xCD806400 when it loads (kernel/Patch.c, DisableSIPatch; SIGetResponse's
 * "lis r3, 0xCC00" at 0x8034A368). */
#define SI_IS_CHAN_BUSY ((s32 (*)(s32))0x803494DCu)
#define SI_INPUT(chan) ((volatile u32 *)(0xCD806404u + (u32)(chan) * 12))	/* SICnINBUFH, L */
#define PAD_MAKE_STATUS 0x804D5C48u	/* pad.c's MakeStatus: (chan, PADStatus *, the two words) */

/* The pad the SI's words make, as PADRead makes one: 0 when they hold none to play. */
static int si_pad(u32 chan, u8 *pad)
{
	u32 data[2];
	if (SI_IS_CHAN_BUSY((s32)chan))
		return 0;
	data[0] = SI_INPUT(chan)[0];
	data[1] = SI_INPUT(chan)[1];
	if (data[0] & 0x80000000u)
		return 0;
	((void (*)(s32, u8 *, u32 *))rd32(PAD_MAKE_STATUS))((s32)chan, pad, data);
	if (pad[0] & 0x20)	/* (PAD_ORIGIN, 0x2000: PADRead reads the origin again and gives no pad) */
		return 0;
	pad[1] &= 0x7F;		/* (as PADRead: button &= ~0x0080) */
	pad[0xA] = 0;
	return 1;
}

COLD_PROBE __attribute__((noinline)) void rb_pad_fresh(u8 *status)
{
	u32 chan;
	u8 made[PAD_REPORT_SIZE], *pad;
	int i;
	if (rd8(0x80479D30) != 8 || rd8(0x80479D33) != 2)
		return;
	chan = rd8(rd32(SDA_BASE + OFST_R13_ODB_ADDR) + ODB_INPUT_SOURCE_INDEX);
	pad = status + chan * PAD_REPORT_SIZE;
	if (chan > 3 || (s8)pad[0xA] != -3 || !si_pad(chan, made))
		return;
	for (i = 0; i < PAD_REPORT_SIZE; i++)
		pad[i] = made[i];
}

/* The pad read now, clamped as TriggerSendInput does (its sections 2 and 3), at its place in `pads` (4 of them).
 * No new answer since the last read: the last pad, as TriggerSendInput plays it and the opponent must get. */
COLD __attribute__((noinline)) static u8 *pad_now(u8 *pads, u32 odb)
{
	u8 *pad = pads + rd8(odb + ODB_INPUT_SOURCE_INDEX) * PAD_REPORT_SIZE;
	int i;
	PADRead(pads);
	rb_pad_fresh(pads);	/* (an empty read takes the SI's answer, as at the renewal) */
	clamp_stick(pad + 2);
	clamp_stick(pad + 4);
	if ((s8)pad[0xA] == -3)
		for (i = 0; i < PAD_REPORT_SIZE; i++)
			pad[i] = rd8(odb + ODB_LAST_LOCAL_INPUTS + i);
	return pad;
}

/* That pad to the kernel, for `frame`, without an answer: CMD_EARLY_PAD */
COLD __attribute__((noinline)) static void pad_send(const u8 *pad, u32 odb, s32 frame)
{
	u8 raw[TXB_SIZE + 32];
	u8 *buf = (u8 *)(((__UINTPTR_TYPE__)raw + 31) & ~(__UINTPTR_TYPE__)31);
	int i;
	buf[0] = CMD_EARLY_PAD;
	for (i = 0; i < 4; i++)
		buf[TXB_FRAME + i] = (u8)((u32)frame >> (24 - 8 * i));
	buf[TXB_DELAY] = rd8(odb + ODB_DELAY_FRAMES);
#ifdef RB_NEXT
	for (i = TXB_PAD + PAD_REPORT_SIZE; i < TXB_SIZE; i++)
		buf[i] = 0;	/* (the source port and "is leaving": the kernel reads neither here) */
#endif
	for (i = 0; i < PAD_REPORT_SIZE; i++)
		buf[TXB_PAD + i] = pad[i];
	FN_EXITransferBuffer(buf, TXB_SIZE, 1);
}

COLD void rb_early_pad(Engine *e)
{
	u32 odb = rd32(SDA_BASE + OFST_R13_ODB_ADDR);
	s32 frame = (s32)rd32(odb + ODB_ROLLBACK_END_FRAME) + 1;
	u8 *pad;
	if (e->early_valid || frame <= (*SCRATCH_WORD(T_DIRECT) & DIRECT_MULTI ? EARLY_FROM_MULTI : EARLY_FROM))
		return;	/* (a second retrace in one rollback waits for its renewal) */
	pad = pad_now(e->early_pad, odb);
#ifdef RB_NEXT
	/* (Slippi 3.6.5: the random bits the last answer gave for this pad, as TriggerSendInput will put
	 * them there: the opponent must get the very pad the game sends) */
	pad[PAD_RNG_BITS] = rd8(rd32(odb + ODB_RXB_ADDR) + RXB_NEXT_PAD_RNG_BITS);
#endif
	pad_send(pad, odb, frame);
	e->early_valid = 1;
	e->early_frame = frame;
}

#endif

/* A wait for a late input. With the input here, a poll needs no prediction, so no
 * rollback: an input a moment late, on a good connection (or the opponent's frame a
 * moment behind), is waited for and nobody sees it, as with delay based netcode;
 * predicted, it costs a rollback the next frame. The game has the time: a frame's
 * work is 6-7 ms of the 16.7, and the third frame buffer takes what is left over.
 *
 * A frame that rolls back needs all its time. So only when this poll has no rollback due (or after it: refresh_wait): no
 * input that came since the last poll differs from the one before it, which is what the game
 * predicted. (Without the check, at a 70 ms ping: a frame shown twice, then a jump, 34 times in
 * 80 s, each just after a wait. Without the waits: four times the rollbacks.)
 *
 * Only the game waits: the player's pad goes to the opponent first (0xE0, as
 * rb_early_pad), so what the opponent sees does not change.
 *
 * Only with the game idle: its last frame done, and no poll it has yet to start on. The
 * poll is in the retrace interrupt, and the game's thread waits with it. Taken from a
 * frame still running, the wait makes it later, so that the next poll lands in it too.
 * With a poll still queued the game may never get going (seen: 12 refreshes without a
 * frame, polls overflowing HSD's queue of 5, every input a frame off: a desync).
 *
 * Here and by the timebase, not in the kernel: a kernel sleep below IOS's network
 * module can last 10 ms more. A poll past the next retrace runs a second poll before
 * the game has taken the first: inputs a frame off for good, a desync (seen). From
 * frame 120: until then the kernel's time sync may hold the game back.
 *
 * With the inputs frames late, by the connection, waiting cannot help. So only while they come
 * within the time there is (T_REMOTE_LATE). Nor for an input
 * more than this frame's away: the frame before it has not come either, and at a high ping
 * every such wait is in vain (seen: 271 a game, none got it, each a frame's 5 ms gone).
 *
 * The poll runs in the retrace's interrupt, so with interrupts off, and the sound engine
 * runs from the AI's, every 5 ms: a wait of 5 ms on top of the poll leaves it a whole block
 * late, and the sound breaks up (seen: gaps of 10-17 ms on most frames at a 30 ms ping). So
 * the devices' interrupts are let through while it waits. They nest as the OS allows (each
 * handler has its own context, and the scheduler is off in them), and none comes back here.
 * The alarms are held off, as an alarm may renew the pad, here in the middle of renewing it. */
#define INPUT_WAIT_FROM 120
/* With the pad read before the retrace, the rest of the poll after a wait (the 0xB0, Slippi's own
 * work) runs with interrupts off, about 0.7 ms and up to 2: a wait that ends nearer the retrace than
 * that holds it past the vertical blank, and the frame goes up a refresh late (seen: 28 of 41 late
 * retraces at 30 ms ping, after waits of 4-5 ms). A frame predicted instead costs nothing seen. */
#define INPUT_WAIT_BEFORE_RETRACE_US 2500
/* The kernel's word, its top bit: a wait may go on through the retrace (rollback_wait_ms over 5). An
 * input a few ms late is the common case at a ping near a delay frame's limit (at 70 ms and 2 delay
 * frames each side's inputs come a median of 1-5 ms late, 2026-11-21), and a frame with no rollback
 * leaves 10 ms of its refresh unused. */
#define INPUT_WAIT_THROUGH 0x80000000u
#define ER_MARK 0x80u			/* in an early renewal's 0xB0, its delay's byte (so_exi.c) */
#define ER_OFF 0x40u			/* in a usual one's: er_put_off (so_exi.c) */
#define ER_RESP_SKIP 2			/* the 0xB0's answer RESP_SKIP (so_exi.c): the game polls the frame again */
/* (after the wait come the 0xB0's trip and the rest of the poll, 1-3 ms that a pass's time does not
 * count, and a frame's work varies by 2 ms: at 1500, games lost their timing step, 4 of 8, 2026-11-21) */
#define INPUT_WAIT_MARGIN_US 3500
/* The least a frame with no rollback is counted at, for the wait's cap through the retrace: a wait
 * then ends no later than about 1.7 ms past it. The recent peak falls 1 ms a second, to about 4 ms in
 * a calm stretch, while frames of 8 to 11 ms come in play at any time. b112 (70 ms, 216 games): 13 of
 * 29 frames shown twice came after a wait that ended 0.6 to 5.6 ms past the retrace, then 8.8 to 14.6
 * ms of work; ended at 1.7, 11 of them would have fitted. */
#define INPUT_WAIT_PASS_LEAST 7500
#define PAD_QUEUE_NUM 0x804C1F78u	/* HSD_PadLibData.qnum: the queue's length (5) */
#define MSR_EE 0x8000u

/* What the opponents' inputs are up to (T_REMOTES: one opponent, or the 2 or 3 of Teams and Party). A frame needs the
 * inputs of all, so the head is the oldest of their newest ones; a rollback comes when any of them has one newer than the
 * last poll knew that isn't the one before it (T_REMOTE_CHANGED), so what a poll knew is kept for each (T_SEEN). */
static s32 *seen(void) { return (s32 *)M2(RB_SCRATCH + T_SEEN); }

/* A word of opponent `who`'s, `at` the first's */
COLD __attribute__((noinline)) static s32 remote_word(u32 who, u32 at)
{
	return (s32)*SCRATCH_WORD(who ? T_MORE(who) + (at - T_REFRESH) : at);
}

COLD __attribute__((noinline)) static s32 remote_head(void)
{
	s32 head = REMOTE_GONE, h;
	u32 i = remotes();
	while (i--)
		if ((h = remote_word(i, T_REMOTE_HEAD)) < head)
			head = h;
	return head;
}

/* The newest frame with a changed input that the last poll did not know; 0: none */
COLD __attribute__((noinline)) static s32 remote_changed(void)
{
	s32 changed = 0, c;
	u32 i = remotes();
	while (i--)
		if ((c = remote_word(i, T_REMOTE_CHANGED)) > seen()[i] && c > changed)
			changed = c;
	return changed;
}

COLD __attribute__((noinline)) static void seen_least(Engine *e)
{
	u32 i = remotes();
	e->head_seen = REMOTE_GONE;
	while (i--)
		if (seen()[i] < e->head_seen)
			e->head_seen = seen()[i];
}

/* The heads as they are now are what the game knows. Returns the newest changed frame it did not know, 0: no rollback
 * comes. (The heads are read first: the kernel writes a changed word before the head that brings it.) */
COLD __attribute__((noinline)) static s32 remote_seen(Engine *e)
{
	s32 head[3], changed;
	u32 i;
	for (i = 0; i < 3; i++)
		head[i] = remote_word(i, T_REMOTE_HEAD);
	changed = remote_changed();
	for (i = 0; i < 3; i++)
		seen()[i] = head[i];
	seen_least(e);
	return changed;
}

/* The game runs `frame` with opponent `who`'s own input: no rollback comes for that one (rb_idle) */
static void remote_came(Engine *e, u32 who, s32 frame)
{
	if (seen()[who] == frame - 1)
		seen()[who] = frame;
	seen_least(e);
}

#ifdef RB_NEXT
static int input_here(s32 frame);
static void pass_waits(Engine *e, s32 most);
#else
#define input_here(frame) 0
#define pass_waits(e, most) ((void)0)
#endif

/* How long from now, `since` us after the last retrace, a new frame may begin at the latest, in us: its work is to fit
 * before its picture: the render built POLL_RENDER_TO_SCREEN + POLL_SPARE before the retrace after the coming one, less what
 * a frame with no rollback has taken in this game, less a margin. */
COLD __attribute__((noinline)) static s32 start_most(const Engine *e, u32 since)
{
	/* (not the game's mean: a frame 3.5 ms heavier than that came up a refresh late after a
	 * wait, about once in 6 bot games at 70 ms of ping, by the picture) */
	u32 pass = e->pass_n[0] >= 16 ? (u32)e->pass_peak << 6 : 7500;
	/* (the GPU's part: 3.5 ms, or what it has taken lately when more. With two Ice Climbers a
	 * side it took 9 ms, and a frame waited for came up a refresh late, b110) */
	u32 draw = (u32)e->draw_peak << 6;
	if (pass < INPUT_WAIT_PASS_LEAST)
		pass = INPUT_WAIT_PASS_LEAST;
	if (draw < 3500)
		draw = 3500;
	return (s32)((since < FIELD_US ? FIELD_US - since : 0) + FIELD_US - 500 - INPUT_WAIT_MARGIN_US) - (s32)(draw + pass);	/* (POLL_SPARE) */
}

/* How long the frame whose pad is read then may wait for the opponent's input: through the coming retrace, as far as its
 * work still fits after it. *past 0: no room after the coming retrace, and the wait ends before it. */
COLD __attribute__((noinline)) static u32 wait_most(const Engine *e, u32 since, int *past)
{
	s32 left = since < FIELD_US ? (s32)(FIELD_US - since) : 0, most = start_most(e, since);
	*past = most > left;
	/* No room after the retrace: the wait ends before it, by what is missing, and out of the
	 * last INPUT_WAIT_BEFORE_RETRACE_US. (Taken as no room at all, it went on to the retrace:
	 * frames of 4 to 5 ms read 1.3 to 2 ms past it, then 12 ms of the GPU's, drawn 1.6 to 1.8
	 * ms into the next refresh, b137 s99 and s104.) */
	if (!*past && most > left - INPUT_WAIT_BEFORE_RETRACE_US)
		most = left - INPUT_WAIT_BEFORE_RETRACE_US;
	return most > 0 ? (u32)most : 0;
}

/* The same without the wait through the retrace: it ends before it */
COLD __attribute__((noinline)) static u32 wait_cap(const Engine *e, u32 since, u32 through, u32 most, int *past)
{
	u32 cap;
	*past = 0;
	if (through)
		cap = wait_most(e, since, past);
	else
		cap = since + INPUT_WAIT_BEFORE_RETRACE_US < FIELD_US ? FIELD_US - INPUT_WAIT_BEFORE_RETRACE_US - since : 0;
	return cap < most ? cap : most;
}

/* Early rollback's (rb_idle, below) */
#define ER_FROM 90			/* frames: past the start's time sync (its last look at 80) and the countdown's skip (85): the first heavy seconds of play are where frames come up late.
					 * 7 less with several opponents, whose lobby has no such skip: from play's first frame, 84 (85 ms of ping: the first
					 * passes ran 4 frames each from the read on, 19 to 21 ms, 2026-12-29) */
#define ER_LEAST_US 2500		/* no later than this before the read (a renewal's trip is about 1 ms) */
#define ER_LOOK_US 200			/* how often the waiting loop looks */
#define ER_ROOM_US 5000			/* and with the read's own time before the retrace (7 ms, at step 1 15), from the read to the
					 * picture (19 ms, 27), less what a long pass takes over the mean and its frame's drawing */

/* At a read with nothing due, and the opponent's input for a frame already run still to come: a pass begun now runs its
 * frame without it, and the next one goes back for it, a frame deeper. So the poll waits for it, while the load, the frames
 * from it on and the new one still fit.
 *
 * How much longer from now, `since` us after the last retrace, in us; 0 or less: not at all. *next: the input's frame. */
#define WAIT_SPARE_US 1000
#define HOLD_ANSWER_US 500	/* from an input's arrival to an answer with it (so_netplay.c, early_tell) */
#define HOLD_OVER_US 3000	/* past its usual time it may be any time: no longer */
#define HOLD_LOAD_US 1000	/* a rollback's load */
#ifndef RB_HOST
COLD __attribute__((noinline)) static s32 hold_for(const Engine *e, s32 frame, u32 since, s32 *next)
{
	s32 at = remote_head() + 1, come, room;
	*next = at;
	if (!(*SCRATCH_WORD(T_INPUT_WAIT) & INPUT_WAIT_THROUGH) || !(*SCRATCH_WORD(T_INPUT_WAIT) & ER_ON) || !*SCRATCH_WORD(T_REFRESH) ||
	    frame <= INPUT_WAIT_FROM || at >= frame || frame - at >= ROLLBACK_MAX_FRAME_COUNT || !(e->direct_is & 4))
		return 0;
	come = (s32)*SCRATCH_WORD(T_REMOTE_LATE) - (frame - at) * FIELD_US + HOLD_ANSWER_US;
	room = start_most(e, since) - HOLD_LOAD_US - (frame - at) * (s32)e->rerun_us;
	if (come + WAIT_SPARE_US > room)
		return 0;	/* (it comes too late) */
	return come + HOLD_OVER_US < room ? come + HOLD_OVER_US : room;
}
#endif

#ifndef RB_HOST
COLD_PROBE static void input_wait(Engine *e, const u8 *b0)
{
	u32 most = *(volatile u32 *)(0xD0000000u | (RB_SCRATCH + T_INPUT_WAIT));
	s32 frame = (s32)be32(b0 + TXB_FRAME);
	u8 raw[TXB_SIZE + 32];
	u8 *buf = (u8 *)(((__UINTPTR_TYPE__)raw + 31) & ~(__UINTPTR_TYPE__)31);
	u32 t0, ticks, msr, mask, zone = 0xFFFFFFFFu, rt = 0, through = most & INPUT_WAIT_THROUGH;
	s32 want = frame, hold = 0;
	int i, past;
	s32 due = e->er_off == frame ? 1 : remote_seen(e);	/* (put off, er_put_off: known no sooner than it is run) */
	e->wait_end = 0;
	{	/* (the kernel's word: written at its last poll, so the frame before this one while the pads stay unacked) */
		s32 late = (s32)*SCRATCH_WORD(T_NET_LATE);
		int fresh = late && (u32)(frame - late) < 2;
#if defined(RB_MARKER) && !defined(RB_HOST)
		t32(T_PROF)[398] += fresh;	/* (polls that found it fresh, for "rb sh ... nx excused/late") */
#endif
		if (fresh)
			e->net_frame = (u16)e->game_frames;	/* (a network event: direct_track) */
	}
	/* A rollback comes: its answer now, and its frames wait for their inputs as they come round (refresh_wait) */
	if (due || frame == e->er_frame) {
		if (through && frame > INPUT_WAIT_FROM && e->poll_cb && (e->in_poll || frame == e->er_frame))
			pass_waits(e, (s32)(most & ~(INPUT_WAIT_THROUGH | ER_ON | SK_ON | SK_ADAPT)));
		return;
	}
	/* A poll from the game's own thread, one put off by a rollback: the pad's line interrupt could
	 * come in the wait below, and run a second poll of this frame inside it (seen: frame 135 polled
	 * 3 times in 11 ms, and a desync two frames on). */
	if (e->poll_cb && !e->in_poll)
		return;
	t0 = (u32)timebase();
	if (e->poll_cb && e->er_off != frame) {
		hold = hold_for(e, frame, (t0 - e->last_retrace_tb) / 61, &want);
		if (hold <= 0)
			want = frame;
	}
	most &= ~(INPUT_WAIT_THROUGH | ER_ON | SK_ON | SK_ADAPT);
	if (!most || e->busy || rd8(PAD_QUEUE_COUNT) || frame <= INPUT_WAIT_FROM || frame == e->early_frame || frame == e->er_frame ||
	    remote_head() >= frame ||
	    (remote_head() < frame - 1 && hold <= 0))
		return;
#ifdef RB_NEXT
	if (hold <= 0) {
		/* A prediction Slippi marked (Slippi 3.6.5, TriggerSendInput's section 11): a frame in which this side's
		 * Peach pulled a turnip, its Game & Watch judged or its Luigi misfired spent the opponent's random
		 * bits, which were predicted; it is run again when that input comes, whatever the input. The changed
		 * word cannot know: rollback passes after a wait came only in those three characters' games, 7 in 6
		 * games at 70 ms (b139). */
		u32 odb = rd32(SDA_BASE + OFST_R13_ODB_ADDR), k = 0;
		do {
			u32 i = rd8(odb + ODB_ROLLBACK_PREDICTED_INPUTS_READ_IDXS + k), n, end = rd8(odb + ODB_ROLLBACK_PREDICTED_INPUTS_WRITE_IDXS + k);
			for (n = 0; i != end && n < PREDICTED_INPUTS_COUNT; n++, i = i + 1 < PREDICTED_INPUTS_COUNT ? i + 1 : 0)
				if (rd8(odb + ODB_ROLLBACK_PREDICTED_INPUTS + (k * PREDICTED_INPUTS_COUNT + i) * PAD_REPORT_SIZE + PAD_RNG_ROLLBACK_MARKER))
					return;
		} while (++k < remotes());
	}
#endif
	/* No time for one, or the opponent's inputs come later than it can last: the pad goes with the poll, one trip and not
	 * two. (Tried all the same, at 85 ms of ping and 2 delay frames, a wait was 8 ms for nothing with the frame's work still
	 * to come, and a frame heavier than the game's mean then came up a refresh late: the same frame of the same bot game in 4
	 * runs of 4, read from the picture, 2026-11-22. Judged by the misses instead, 8 in a row and then one try in 64, a burst of
	 * them at 46 ms turned the waits off for up to 480 of a game's 2400 frames: J1226-275.) */
	if (hold <= 0 && e->poll_cb && e->last_retrace_tb &&
	    (s32)*SCRATCH_WORD(T_REMOTE_LATE) > (s32)wait_cap(e, (t0 - e->last_retrace_tb) / 61, through, most, &past))
		return;
	for (i = 0; i < TXB_SIZE; i++)
		buf[i] = b0[i];
	buf[0] = CMD_EARLY_PAD;
	((void (*)(u8 *, int, int))e->orig_exi)(buf, TXB_SIZE, 1);
	ticks = (u32)timebase() - t0;	/* (the trip) */
	t0 += ticks;
	if (e->poll_cb && e->in_poll && e->last_retrace_tb) {
		u32 since = (t0 - e->last_retrace_tb) / 61, left = since < FIELD_US ? FIELD_US - since : 0;
		most = wait_cap(e, since, through, most, &past);
		if (past) {
			/* (Only the end of a wait may not come in the last INPUT_WAIT_BEFORE_RETRACE_US before the
			 * retrace: one that would goes on until the retrace has been handled, below.) */
			zone = (left > INPUT_WAIT_BEFORE_RETRACE_US ? left - INPUT_WAIT_BEFORE_RETRACE_US : 0) * 61;
			rt = e->last_retrace_tb;
		}
		if (hold > 0) {	/* (and never into that time: the pass after it has frames to run again) */
			hold -= (s32)(ticks / 61);
			if (hold > (s32)left - INPUT_WAIT_BEFORE_RETRACE_US)
				hold = (s32)left - INPUT_WAIT_BEFORE_RETRACE_US;
			most = hold > 0 ? (u32)hold : 0;
			zone = 0xFFFFFFFFu;
		}
	} else if (most > 5000) {
		most = 5000;
	}
	if (!most || (hold <= 0 && (s32)*SCRATCH_WORD(T_REMOTE_LATE) > (s32)most))	/* (as above, the trip done) */
		return;
	most *= 61;	/* 60.75 ticks a microsecond */
	/* The sound's interrupts go on through this. The retrace's may not: its poll, nested
	 * in this one, is a whole frame's input with this frame's number, and when this one
	 * goes on, the same number again. The game's frames then run ahead of its polls, every
	 * input after that is sent for the wrong frame: a desync, or a savestate asked for that
	 * was never taken. (A poll here need not be near its retrace: one put off by a rollback
	 * comes from the game's own thread, at any time.) */
	msr = irq_off();
	set_dec(0x7FFFFFFF);
	/* (With the pad read before the retrace, poll_early_on, the retrace has no poll in it and may
	 * come through. It must: handled past the vertical blank, the frame it puts up shows a refresh
	 * late. The pad's own line interrupt does not come round again in a wait.) */
	mask = e->poll_cb ? OS_INTERRUPTMASK_PI_VI : OS_MASK_INTERRUPTS(OS_INTERRUPTMASK_PI_VI);
	irq_restore(msr | MSR_EE);
	do
		ticks = (u32)timebase() - t0;
	while ((remote_head() < want && ticks < most) ||
	       (ticks >= zone && *(volatile u32 *)&e->last_retrace_tb == rt && ticks < most + 5000 * 61));
	irq_restore(msr);
	if (!(mask & OS_INTERRUPTMASK_PI_VI))
		OS_UNMASK_INTERRUPTS(OS_INTERRUPTMASK_PI_VI);
	set_dec(0x100);	/* soon: the OS looks at the alarm queue's head again, sets its timer */
	e->input_waits++;
	remote_seen(e);	/* (an input that came for this poll is not predicted) */
	e->input_arrived += e->head_seen >= want || input_here(want);	/* (the second: refresh_answer puts it in, or rb_refresh) */
	e->input_wait_ticks += ticks;
	if (ticks > 4000 * 61)
		TR(8, remote_head() >= frame, ticks / 61);
}

#endif

/* Early rollback: a rollback's work in the idle time of the frame before.
 *
 * A rollback is found at a pad's renewal (TriggerSendInput, at the poll): the opponent's input for a
 * frame already run is not what was predicted. The load and the frames run again then all come after
 * the pad's read, with the new frame's work: 19 ms at the tournament console's timing, and at a high
 * ping or in a heavy game that is where frames come up late. Yet the input that calls for the
 * rollback mostly came well before that read, while the game sat idle with its frame done.
 *
 * With delay frames the pad read at a renewal is only stored and sent: the frame it starts plays a
 * pad read frames ago. So the renewal can come early, as soon as such an input is in (the kernel's
 * T_REMOTE_CHANGED past what the last renewal knew), with the pad as it reads then; the load, the
 * frames run again and the new frame run at once, and at the console's usual read (er_pad) the pad is
 * read again, put where the renewal put its stand-in (ODB_LAST_LOCAL_INPUTS and the delay buffer's
 * slot, which nothing reads before the next renewal) and sent: the opponent gets the pad of the
 * usual moment, at the usual moment, and so does this game, frames later. Slippi's own main loop
 * makes the renewal (ForceEngineOnRollback: ODB_SHOULD_FORCE_PAD_RENEW while it waits, interrupts
 * off), and the kernel holds the renewal's pad back (the 0xB0's delay byte has bit 7, ER_MARK) until
 * er_pad's 0xE0.
 *
 * The frame is shown at the usual retrace: the renewal comes in the refresh its read is in, after
 * that refresh's retrace, so vi_retrace holds it as any frame drawn before its time. */

/* A rollback for `frame` found `early` us before its read (or after it: negative) does not fit before the frame's
 * picture, by this game's mean time for a frame run again, and may wait for the next frame's renewal: not past
 * Slippi's limit, and not more than twice running. (Once was not enough: 6 loops at a read end 6 ms before the read
 * after the next one's, so with only the one between put off there was no idle time to renew early in, and a heavy
 * game at 150 ms went on like that, each second frame's 6 loops at its read: J1226-122.) */
static int multi(void)
{
	return (*SCRATCH_WORD(T_DIRECT) & DIRECT_MULTI) != 0;
}

/* With several opponents a rollback put off once is renewed early as soon as there is idle time, room or not: their frame
 * run again takes 4 to 5 ms, not 2 to 3, and one put off twice came back as 5 or 6 loops, 23 to 25 ms (85 ms of ping,
 * 2026-12-29). Twice only at a read, where no idle time came before it: once alone, 4 loops at every second read, 21 ms
 * each and the frame between done just before the next, went on for a second and more on Final Destination. */
COLD __attribute__((noinline)) static int er_no_room(const Engine *e, s32 frame, s32 early)
{
	s32 loops = frame - e->head_seen;
	return loops * (s32)e->loop_us >= ER_ROOM_US + e->poll_us + early && loops < ROLLBACK_MAX_FRAME_COUNT && (e->er_off != frame - 1 || e->er_off_run < 2 - (early > 0 && multi()));
}

COLD void rb_idle(Engine *e)
{
	u32 now = (u32)timebase(), odb, since, read_at;
	s32 frame, changed;
	if (!rd8(PAD_QUEUE_COUNT))
		mem1_idle_reclaim(e);
	if (!e->poll_cb || e->busy || e->er_frame || rd8(PAD_QUEUE_COUNT) || now - e->er_tb < ER_LOOK_US * 61)
		return;
	e->er_tb = now;
	if (!(*SCRATCH_WORD(T_INPUT_WAIT) & ER_ON))
		return;
	odb = rd32(SDA_BASE + OFST_R13_ODB_ADDR);
	frame = (s32)rd32(odb + ODB_FRAME);
	/* (after the retrace that follows the last poll: in the refresh of the read it stands in for) */
	/* (and only with the game level, its last frame up at the retrace after its poll's: a game a refresh
	 * behind would have its frames shown a refresh sooner) */
	if (frame <= ER_FROM - 7 * multi() || !(e->direct_is & 4) || rd8(odb + ODB_ROLLBACK_IS_ACTIVE) ||
	    rd8(odb + ODB_SHOULD_FORCE_PAD_RENEW) || (s32)(e->last_retrace_tb - e->poll_tb) <= 0)
		return;
	since = (now - e->last_retrace_tb) / 61;
	read_at = FIELD_US > e->poll_us ? FIELD_US - e->poll_us : 0;
	if (since + ER_LEAST_US >= read_at)
		return;
	changed = remote_changed();
	if (!changed || changed >= frame)
		return;	/* (nothing new that the frames run did not have; or only for frames not run yet) */
	if (er_no_room(e, frame, (s32)(read_at - since)))
		return;	/* (at the read er_put_off puts it off) */
	e->er_frame = frame;
	e->er_sent = 0;
	*(volatile u8 *)(odb + ODB_SHOULD_FORCE_PAD_RENEW) = 1;
}

/* A usual renewal, for `frame`, that would bring a rollback with no room for it (er_no_room): 1, and the kernel
 * answers with the inputs the game has already, so the frame runs with nothing run again and the next one's early
 * renewal, from the coming retrace on, brings the rollback, a frame deeper, with 9 ms more. These are the inputs
 * that come late before a read, or find the frame before still at work: all the late frames left with early
 * rollback on. The opponent's picture is put right a refresh later for it.
 * At step 1 no early renewal follows (its read is 1.7 ms after the retrace), nor in a game a refresh behind; but past
 * 150 ms of ping 6 loops take a heavy game more than a refresh, and rollbacks one after another fall further behind
 * with each. A frame with nothing run again gives 10 ms back. A game behind only for a late frame, to be put level
 * (direct_track), has no refresh more here: it is to catch up. */
COLD static int er_put_off(Engine *e, s32 frame)
{
	s32 changed = remote_changed(), room = 0;
	/* (poll_cb: with Melee's own reads, at the retrace, there is no line to count from) */
	if (!(*SCRATCH_WORD(T_INPUT_WAIT) & ER_ON) || !e->poll_cb || frame <= ER_FROM - 7 * multi() || !changed || changed >= frame)
		return 0;
	if (!(e->direct_is & (1 | 4 | DIRECT_RELEVEL)))	/* (a refresh behind to stay) */
		room = FIELD_US;
	if (!e->in_poll)	/* (put off by the last rollback: from its line on) */
		room -= (s32)(((u32)timebase() - e->off_tb) / 61);
	if (!er_no_room(e, frame, room))
		return 0;
	e->er_off_run = e->er_off == frame - 1 ? e->er_off_run + 1 : 1;
	e->er_off = frame;
	return 1;
}

#ifndef RB_HOST
/* At the read's line (rb_vi_interrupt), for a frame renewed early: 1, the pad read, put in and sent;
 * 0, the renewal has not come (the game thread had not come round to it): taken back, the usual one now. */
COLD static int er_pad(Engine *e)
{
	u8 pads[48], *pad;
	u32 odb = rd32(SDA_BASE + OFST_R13_ODB_ADDR), slot, now = (u32)timebase();
	s32 frame = e->er_frame;
	int i;
	e->er_frame = 0;
	/* (by its 0xB0, which rb_exi marks: not by ODB_FRAME, which a rollback's load winds back and its loops
	 * count up again, past this frame's number. The renewal runs with interrupts off from Slippi's look at
	 * the flag to its end, so this comes before it or after it.) */
	if (!e->er_sent) {
		*(volatile u8 *)(odb + ODB_SHOULD_FORCE_PAD_RENEW) = 0;
		return 0;
	}
	e->er_n++;
	/* (no new answer since the last read: the last pad, which is what the early renewal's own read left in
	 * ODB_LAST_LOCAL_INPUTS if it took the newest answer: either way the pad the usual read would play. A
	 * stand-in read for the renewal was tried and never took: Slippi's codeset has its own code at that call,
	 * 0x80376A24, SkipNewInputFetchOnRollback.) */
	pad = pad_now(pads, odb);
	/* the slot the renewal wrote: the one before its index now */
	slot = rd8(odb + ODB_DELAY_BUFFER_INDEX);
	slot = (slot ? slot : rd8(odb + ODB_DELAY_FRAMES)) - 1;
	for (i = 0; i < PAD_REPORT_SIZE; i++)
		*(volatile u8 *)(odb + ODB_LAST_LOCAL_INPUTS + i) = pad[i];
#ifdef RB_NEXT
	pad[PAD_RNG_BITS] = e->er_rng;
#endif
	for (i = 0; i < PAD_REPORT_SIZE; i++)
		*(volatile u8 *)(odb + ODB_DELAY_BUFFER + slot * PAD_REPORT_SIZE + i) = pad[i];
	pad_send(pad, odb, frame);
	/* (the pass is timed from here, running or over: what must fit is what comes after the read, none of it if it is
	 * over (count_frame); and the read's lead, poll_early_track, by when the read was, not the renewal) */
	e->pass_start = now;
	e->poll_tb = now;
	return 1;
}
#endif

#ifndef RB_HOST
/* A trip over the EXI is a wait for the kernel's main loop: about 1 ms a trip, and half of a
 * frame's 5 ms of game work (`rb exi`). A rollback's frame must be ready for its refresh too,
 * so what needs no such wait does not wait.
 *
 * Replay data needs no answer. It goes in a ring in MEM2, for the kernel's main loop to take
 * when it comes round (so_exi_replay_next), in the same order. */

static void replay_queue(Engine *e, const u8 *buf, u32 len)
{
	volatile u32 *to = SCRATCH_WORD(T_REPLAY);
	u32 head = e->replay_head, at = head % REPLAY_SIZE, need = 4 + ((len + 3) & ~3u), i;
	u32 skip = at + need > REPLAY_SIZE ? REPLAY_SIZE - at : 0;
	while (REPLAY_SIZE - (head - *SCRATCH_WORD(T_REPLAY_TAIL)) < skip + need)
		;
	if (skip) {
		to[at / 4] = REPLAY_WRAP;
		head += skip;
		at = 0;
	}
	to[at / 4] = len;
	for (i = 0; i < (len + 3) / 4; i++)
		to[at / 4 + 1 + i] = rd32((u32)(__UINTPTR_TYPE__)buf + i * 4);
	e->replay_head = head + need;
	__asm__ volatile("sync");
	*SCRATCH_WORD(T_REPLAY_HEAD) = e->replay_head;
}

/* The 0xB0's answer is ready by the time the kernel acknowledges the 0xB0, so a second trip
 * only to fetch it is a wait for nothing: the kernel leaves it in MEM2 too (publish_answer).
 * 1: it did for this poll, and it is in buf. */
static int answer_ready(Engine *e, u8 *buf, int len)
{
	const volatile u32 *from = SCRATCH_WORD(T_ANSWER);
	s32 frame = e->poll_frame;
	int i;
	e->poll_frame = 0;
	if (!frame || (s32)from[0] != frame)
		return 0;
	for (i = 0; i < len / 4; i++)
		*(u32 *)(buf + i * 4) = from[8 + i];
	if (len & 3) {
		u32 last = from[8 + i];
		for (i = len & ~3; i < len; i++)
			buf[i] = (u8)(last >> (24 - 8 * (i & 3)));
	}
	return 1;
}

static void poll_early_track(Engine *e);
#endif

/* Slippi's visual buffer fix (Binary/LagReduction/PD+VB.bin): when a frame had to wait for a
 * free frame buffer, this flag (r2-0x3EB0) makes the next engine loop skip its render. On a PC
 * Normal Lag Reduction jumps over the code that sets it; here it's live, and it means "behind".
 * With the pad read before the retrace a frame that's just fast waits too, and each such frame
 * cost a frame shown twice, then a jump. So the skip stays only when the game really is behind:
 * another poll already waiting when the wait is over. */
#define VB_FLAG 0x804DBB30u

#ifndef RB_HOST
static void vb_keep_only_if_behind(Engine *e)
{
	if (e->poll_cb && (s32)rd32(VB_FLAG) == -1 && !rd8(PAD_QUEUE_COUNT)) {
		*(volatile u32 *)VB_FLAG = 0;
		e->vb_cleared++;
	}
}
#endif

/* (From here to direct_after_load the PC's test compiles too: tools/rollback/test, test_direct.) */

#define RETRACE_COUNT 0x804D7420u

/* A frame's poll, by the retrace count: direct_track calls a frame level or a refresh behind by the retraces from
 * its read's line to its picture built. A read that comes in a rollback is put off to the rollback's end
 * (rb_vi_interrupt), and a rollback that made its frame late ends past the retrace after that line: the count is the
 * line's, not the renewal's. (Until 2026-12-26 it was the renewal's, one too high there. So the frame after a late
 * one, a refresh behind as well, read as level: the skip that puts the game level was taken back or never asked for,
 * a frame 2 to 5 later was late again, and that second one was a step down: 8 ms more for the rest of the game, for
 * one hitch. J1226-031 and -033, a trace of each frame.)
 * The first renewal after that line has its count, a later line's own too: it plays the pad read there (pad_shim).
 * poll_prev_rc is for two polls waiting at a frame's start, which Melee runs together, drawing the newer's frame: by
 * the older one's renewal, in the same refresh as the newer's read. */
static inline void poll_put_off(Engine *e)
{
	e->off_rc = (u16)rd32(RETRACE_COUNT);
	e->off_tb = (u32)timebase();
}

static inline void poll_count(Engine *e)
{
	e->poll_prev_rc = e->renew_rc;
	e->renew_rc = (u16)rd32(RETRACE_COUNT);
	e->poll_rc = e->off_rc ? e->off_rc : e->renew_rc;
	e->off_rc = 0;
}

#ifdef RB_NEXT
/* A rollback's frames with the opponent's inputs that came while it ran.
 *
 * Slippi decides on a rollback at a pad's renewal, from the answer the kernel gave then (TriggerSendInput's
 * sections 5 and 9), and runs every frame of it from that one answer: no frame of a rollback asks the
 * kernel again (its rollback handler goes straight to section 10). A frame past the answer's newest input
 * is played with a prediction, and when the input that came meanwhile is another, the next renewal rolls
 * back again: at 60-66 ms, about half the runs of 2-frame rollbacks had that input here within the first
 * 5 ms of the rollback before (jobs J1211-012/014/016, the relay's times against the replays).
 *
 * The prediction is the answer's own choice: for each of the 7 frames after the opponent's newest input,
 * the answer holds the input to predict it with (RXB_OPNT_PREDICTED_INPUTS: that input, or Slippi
 * 3.7.0's input suggestion), and section 10 copies the frame's one both into the game's pad and into its
 * history of predictions (PREDICT_INPUTS_OPP). So before each of a rollback's frames (pad_shim, at the
 * renewal Slippi's SkipNewInputFetchOnRollback leaves for a rollback's inputs) this puts in that place
 * the frame's own input when the kernel has it (T_REFRESH, so_netplay.c refresh_put), or (mode 2) the
 * newest one it has, where the answer predicted with its newest (no suggestion), as Slippi predicts.
 * Nothing else changes: the answer's frame numbers and inputs, the finalized frame, what is sent. The
 * input stays a prediction to Slippi, checked at the next renewal against the next answer's inputs as any
 * other (section 9), so one that is wrong (or read wrong) is a rollback, never a desync; and a right one is
 * the rollback that does not come. A prediction with Slippi's random-bits mark (section 11) still rolls
 * back, whatever it was. */
#define REFRESH_N 16
#define REFRESH_NONE 0x80000000u
/* and its receive thread's, for the inputs of a packet the network thread has not taken yet (so_netplay.c,
 * early_put; the kernel's key rollback_refresh_early): the newest frame put there, then EARLY_N entries as above */
#define T_EARLY_HEAD 0x2FF60
#define T_EARLY 0x2FFC0	/* (to 0x30000) */
#define EARLY_N 4
#ifndef SDA_BASE
#define SDA_BASE 0x804DB6A0u	/* r13 */
#endif
/* Its counts, this game (the report's "rb rf"), in the engine's own part of the scratch (the Engine is full,
 * and glue.s has code at its end): a rollback's frames past the answer's newest input; of them, with their
 * own input come since (and of those, the ones it changed), predicted from the newest input come since
 * (changed), with none come since, past the answer's predictions, read while the kernel wrote the entry;
 * rollbacks that went back to a frame a refresh changed */
typedef struct {
	u32 checked, exact, changed, newest, missing, out, torn, again;
	u32 early;	/* (of the inputs put in, those from the receive thread's ring) */
	u32 loads;	/* e->loads at the last refresh: a new rollback when it differs */
	s32 lo, hi;	/* the frames refreshed with another input in that rollback (hi 0: none) */
	s32 own;	/* the last frame given its own input (mode 1's way), in the rollback of own_loads (sk_final) */
	u32 own_loads;
	u32 sk_kept;	/* X+2 captures kept by late-arrival match of X+1 (this game, sk_prev_matched) */
	u32 read_tb;	/* when the pad of this poll's frame is read, or was (input_wait; for refresh_wait) */
} Rf;
#define T_RF 0x2FF80	/* (past T_REFRESH's lines, which only the kernel writes) */
typedef char rf_fits[sizeof(Rf) <= (T_EARLY - T_RF) ? 1 : -1];
static Rf *rf(void) { return (Rf *)M2(RB_SCRATCH + T_RF); }

/* The kernel's entry at t for `frame` into w (12 bytes): 1, or 0 (not there; *torn: changed while read). */
static int refresh_at(u32 t, s32 frame, u32 *w, int *torn)
{
	const volatile u32 *at = SCRATCH_WORD(t);
	if ((s32)at[0] != frame)
		return 0;
	w[0] = at[1];
	w[1] = at[2];
	w[2] = at[3];
#ifndef RB_HOST
	__asm__ volatile("sync");
#endif
	if ((s32)at[0] == frame)
		return 1;
	*torn = 1;
	return 0;
}

/* Opponent `who`'s input for `frame` into w: 1 from the queue's ring, 2 from the receive thread's (the one opponent's
 * only), 0 none */
static int refresh_pad(u32 who, s32 frame, u32 *w, int *torn)
{
	if (refresh_at((who ? T_MORE(who) : T_REFRESH) + 32 + ((u32)frame % REFRESH_N) * 16, frame, w, torn))
		return 1;
	return who ? 0 : refresh_at(T_EARLY + ((u32)frame % EARLY_N) * 16, frame, w, torn) << 1;
}

/* `frame`'s input is in, every opponent's */
COLD __attribute__((noinline)) static int input_here(s32 frame)
{
	u32 w[3];
	int torn;
	if (remotes() > 1)
		return remote_head() >= frame;	/* (each was in its ring before that) */
	return refresh_pad(0, frame, w, &torn);
}

/* At a poll with a rollback to come (input_wait), at the pad's read or renewed early: when its new frame is to begin at the
 * latest, `most` us after the read at the most. */
COLD __attribute__((noinline)) static void pass_waits(Engine *e, s32 most)
{
	u32 read = FIELD_US > e->poll_us ? FIELD_US - e->poll_us : 0;	/* (after the retrace) */
	s32 room = start_most(e, read);
	rf()->read_tb = e->last_retrace_tb + read * 61;
	e->wait_end = (rf()->read_tb + (u32)((room < most ? room : most) * 61)) | 1;
}

/* Before each of a rollback's frames, `more` of them still to run again before the new one (0: this is it): its input, if
 * it is still to come but in time, is waited for. In time: with the frames after it, the new one begins by wait_end.
 * What is known runs again at once, in the idle time before the pad's read, and only what is not waits.
 *
 * Without it a pass begun just before the opponent's next input ran that frame without it, and the next pass went back for
 * it: a frame deeper, and as each pass then has a rollback due from the retrace on (rb_idle), it stayed so. At 60 ms of
 * ping, the inputs 1 to 4 ms before the read, nearly every rollback ran two frames again where one was enough (1.1 on
 * average without early rollback, 1.95 with: J1226-237). (The whole pass held back instead: 1.5 to 2.0, J1226-288: the frame
 * before the late one, to run again too, took its room.)
 *
 * Slippi's start of a frame has interrupts off; a frame's own run has them on in a rollback too, with any poll put off, so
 * here they are, for the sound, the retrace and the pad's read of a frame renewed early (er_pad). Not the alarms nor
 * another thread: this is in the middle of a pad's renewal. */
COLD __attribute__((noinline)) static void refresh_wait(Engine *e, s32 frame, s32 more)
{
	u32 end = e->wait_end, now = (u32)timebase(), from = now, start = e->pass_start, msr;
	if (rf()->loads == e->loads) {	/* (not its first: the time since the last is a frame's) */
		u32 us = (now - e->er_tb) / 61;
		e->rerun_us += ((s32)(us < 6000 ? us : 6000) - (s32)e->rerun_us) / 8;
	}
	e->er_tb = now;
	if (more <= 0)
		e->wait_end = 0;
	if (!end || input_here(frame))
		return;
	end -= (u32)(more * (s32)e->rerun_us * 61);
	if ((s32)(end - now) <= 0 || (s32)(rf()->read_tb - end) / 61 + (s32)*SCRATCH_WORD(T_REMOTE_LATE) - more * FIELD_US + WAIT_SPARE_US > 0)
		return;	/* (no time left; or it comes later than that) */
#ifndef RB_HOST
	msr = irq_off();
	OS_DISABLE_SCHEDULER();
	set_dec(0x7FFFFFFF);
	irq_restore(msr | MSR_EE);
#endif
	do
		now = (u32)timebase();
	while (!input_here(frame) && (s32)(end - now) > 0);
#ifndef RB_HOST
	irq_restore(msr);
	set_dec(0x100);	/* soon: the OS looks at the alarm queue's head again, sets its timer */
	OS_ENABLE_SCHEDULER();
#else
	(void)msr;
#endif
	e->input_waits++;
	e->input_arrived += input_here(frame);
	e->input_wait_ticks += now - from;
	/* (none of the pass's work; the read came in it, and the pass is timed from there: from here) */
	e->pass_start = e->pass_start == start ? start + (now - from) : now;
	e->pass_from += now - from;
	e->er_tb = now;
}

static void refresh_frame(Engine *e, u32 odb, u32 rxb, s32 frame, u32 mode);

/* Before each of a rollback's frames (glue.s, pad_shim) */
COLD_PROBE void rb_refresh(Engine *e)
{
	u32 odb = rd32(SDA_BASE + OFST_R13_ODB_ADDR), mode;
	s32 frame;
	if (!e->scratch_ok)
		return;	/* (the scratch is the disc cache's: no ring there) */
	mode = *SCRATCH_WORD(T_REFRESH);
	if (!mode || odb < 0x80000000u || odb >= 0x81800000u || !rd8(odb + ODB_ROLLBACK_IS_ACTIVE) ||
	    rd8(odb + ODB_ROLLBACK_SHOULD_LOAD_STATE))
		return;
	frame = (s32)rd32(odb + ODB_FRAME);
	refresh_wait(e, frame, (s32)rd32(odb + ODB_ROLLBACK_END_FRAME) - frame);
	refresh_frame(e, odb, rd32(odb + ODB_RXB_ADDR), frame, mode);
}

/* And the answer to a usual poll's 0xB0, for `frame`: with the frame's input in the rings and not in the answer
 * (the network thread takes a packet when its ack is out, 1.4 ms after it came), the game would predict it. */
COLD __attribute__((noinline)) static void refresh_answer(Engine *e, s32 frame)
{
	u32 odb = rd32(SDA_BASE + OFST_R13_ODB_ADDR);
	if (frame && e->scratch_ok && *SCRATCH_WORD(T_REFRESH) && odb >= 0x80000000u && odb < 0x81800000u &&
	    !rd8(odb + ODB_ROLLBACK_IS_ACTIVE) && (remotes() > 1 || input_here(frame)))
		refresh_frame(e, odb, rd32(odb + ODB_RXB_ADDR), frame, 1);
}

/* Opponent `who`'s part: 1, the frame runs with its own input */
COLD_PROBE __attribute__((noinline)) static int refresh_one(Engine *e, u32 rxb, u32 who, s32 frame, u32 mode)
{
	u32 slot, w[3], i, first = rxb + RXB_OPNT_INPUTS + who * ROLLBACK_MAX_FRAME_COUNT * PAD_REPORT_SIZE;
	s32 latest, newest, early, k;
	int torn = 0, own = 0, same = 1, got;
	Rf *c = rf();
	latest = (s32)rd32_bytes(rxb + RXB_OPNT_FRAME_NUMS + who * 4);
	k = frame - latest - 1;
	if (k < 0)
		return 1;	/* (the answer has this frame's input) */
	c->checked++;
	if (k >= ROLLBACK_MAX_FRAME_COUNT) {
		c->out++;	/* (section 10 predicts with the newest input itself: nothing here is this frame's alone) */
		return 0;
	}
	slot = rxb + RXB_OPNT_PREDICTED_INPUTS + (who * ROLLBACK_MAX_FRAME_COUNT + (u32)k) * PAD_REPORT_SIZE;
	newest = remote_word(who, T_REFRESH + 4);
	early = who ? (s32)REFRESH_NONE : (s32)*SCRATCH_WORD(T_EARLY_HEAD);
	if (early > newest && early < frame)	/* (REFRESH_NONE is the lowest s32; one past this frame without
						 * it among its EARLY_N: the queue's newest, as without that ring) */
		newest = early;
	if ((got = refresh_pad(who, frame, w, &torn))) {
		own = 1;
		c->exact++;
		remote_came(e, who, frame);
	} else if (mode >= 2 && newest > latest && newest < frame && (got = refresh_pad(who, newest, w, &torn))) {
		for (i = 0; i < PAD_REPORT_SIZE; i++)	/* (an input suggestion is newer than any input: kept) */
			if (rd8(slot + i) != rd8(first + i))
				return 0;
	} else {
		c->torn += torn;
		c->missing += !torn;
		return 0;
	}
	for (i = 0; i < PAD_REPORT_SIZE; i++) {
		u8 b = (u8)(w[i / 4] >> (24 - 8 * (i & 3)));
		if (i < 8 && rd8(slot + i) != b)	/* (the inputs: the random bits after them differ as a rule) */
			same = 0;
		*(volatile u8 *)(slot + i) = b;
	}
	store_lines(slot & ~31u, 2);	/* (before any DMA of the next answer into it) */
	c->early += got >> 1;
	if (same)
		return own;
	if (own)
		c->changed++;
	else
		c->newest++;
	if (!c->hi)
		c->lo = frame;
	c->hi = frame;
	return own;
}

COLD_PROBE __attribute__((noinline)) static void refresh_frame(Engine *e, u32 odb, u32 rxb, s32 frame, u32 mode)
{
	u32 who, n = rd8(rxb + RXB_OPNT_COUNT), own = 0, was;
	Rf *c = rf();
	if (c->loads != e->loads) {	/* (a rollback since the last: did it go back to a frame a refresh changed?) */
		c->loads = e->loads;
		if (c->hi && frame >= c->lo && frame <= c->hi)
			c->again++;
		c->hi = 0;
	}
	/* (section 10 takes the answer's newest input itself in the countdown and once the game is over) */
	if ((frame > (s32)rd32(odb + ODB_ROLLBACK_END_FRAME) && rd8(odb + ODB_ROLLBACK_IS_ACTIVE)) ||
	    frame < START_SYNC_FRAME - (s32)rd8(odb + ODB_DELAY_FRAMES) || rd8(odb + ODB_IS_GAME_OVER))
		return;
	if (n != remotes())
		return;
	was = c->exact;
	for (who = 0; who < n; who++)
		own += refresh_one(e, rxb, who, frame, mode);
	/* (from either ring: an early input is the opponent's own pad too; were it wrong, sk_fall_back restores) */
	if (own == n && c->exact != was) {	/* (changed or not: the frame's predictions are its inputs; sk_final) */
		c->own = frame;
		c->own_loads = e->loads;
	}
}

/* skip_capture, at X+1's capture in a pass of 3 loops: 1 if X+1's input is final, so Slippi will not ask for
 * its state. Its renewal (this frame's TriggerSendInput, which runs before StartEngineLoop's capture) ran with
 * the frame's own input, put in by rb_refresh in this rollback (not the newest input's prediction, mode 2's
 * way), and section 11 did not mark that prediction for its random bits (section 9 rolls back to a marked
 * one whatever its input). The mark is in the prediction section 10 has just written for this frame, the
 * one before the opponent's write index. */
static int sk_final(Engine *e, u32 odb, s32 frame)
{
	u32 i, k = 0;
	if (!e->scratch_ok || rf()->own != frame || rf()->own_loads != e->loads)
		return 0;
	do {	/* (several opponents: one whose input the answer had is looked at by its last prediction, marked or not) */
		i = rd8(odb + ODB_ROLLBACK_PREDICTED_INPUTS_WRITE_IDXS + k);
		i = (i ? i : PREDICTED_INPUTS_COUNT) - 1;
		if (i >= PREDICTED_INPUTS_COUNT ||
		    rd8(odb + ODB_ROLLBACK_PREDICTED_INPUTS + (k * PREDICTED_INPUTS_COUNT + i) * PAD_REPORT_SIZE + PAD_RNG_ROLLBACK_MARKER))
			return 0;
	} while (++k < remotes());
	return 1;
}
/* (skip_capture, a pass of 4 loops or more: the frame before `frame` ran with its own input in this rollback) */
static int sk_own_before(Engine *e, s32 frame)
{
	return rf()->own == frame - 1 && rf()->own_loads == e->loads;
}

/* skip_capture, at a 3-loop pass's new frame X+2 (st == 2, end == frame): 1 if X+1's exact input arrived
 * late in a refresh ring (after X+1 ran), matches the prediction X+1 consumed (Slippi TriggerSendInput.asm
 * section 9: unmarked, buttons 0x1F/0x7F, sticks exact, triggers deadzone <= 42), and the pass still fits
 * within SK_KEEP_US before X+2's capture + sim + render. Authorizes keeping X+2's capture only. */
COLD __attribute__((noinline)) static int sk_prev_matched(Engine *e, u32 odb, s32 frame)
{
	u32 i, slot, w[3], p0, p1;
	u8 a6, p6, a7, p7;
	int torn = 0;
	if (!e->scratch_ok || !*SCRATCH_WORD(T_REFRESH) || remotes() > 1 || rd8(odb + ODB_IS_GAME_OVER))
		return 0;
	if ((u32)((u32)timebase() - e->pass_start) > SK_KEEP_US * 61u)
		return 0;
	i = rd8(odb + ODB_ROLLBACK_PREDICTED_INPUTS_WRITE_IDXS);
	if (i >= PREDICTED_INPUTS_COUNT)
		return 0;
	i = i >= 2 ? i - 2 : i + PREDICTED_INPUTS_COUNT - 2;
	slot = odb + ODB_ROLLBACK_PREDICTED_INPUTS + i * PAD_REPORT_SIZE;
	if (rd8(slot + PAD_RNG_ROLLBACK_MARKER))
		return 0;
	if (!refresh_pad(0, frame - 1, w, &torn) || torn)
		return 0;
	p0 = rd32_bytes(slot);
	if ((w[0] ^ p0) & 0x1F7FFFFFu)
		return 0;
	p1 = rd32_bytes(slot + 4);
	if ((w[1] ^ p1) & 0xFFFF0000u)
		return 0;
	a6 = (u8)(w[1] >> 8);
	p6 = (u8)(p1 >> 8);
	if (a6 != p6 && (a6 > 42 || p6 > 42))
		return 0;
	a7 = (u8)w[1];
	p7 = (u8)p1;
	if (a7 != p7 && (a7 > 42 || p7 > 42))
		return 0;
	rf()->sk_kept++;
	return 1;
}
#else
void rb_refresh(Engine *e)	/* (Slippi 3.6.4's answer has no predictions to refresh) */
{
	(void)e;
}

static int sk_final(Engine *e, u32 odb, s32 frame)
{
	(void)e;
	(void)odb;
	(void)frame;
	return 0;
}

static int sk_own_before(Engine *e, s32 frame)
{
	(void)e;
	(void)frame;
	return 0;
}

static int sk_prev_matched(Engine *e, u32 odb, s32 frame)
{
	(void)e;
	(void)odb;
	(void)frame;
	return 0;
}
#endif

/* Frames on the screen a refresh sooner.
 *
 * A frame polled a little before a retrace is drawn after it, copied to the free frame buffer and
 * shown at the next retrace: a refresh and the poll's lead from the pad to the screen. One frame
 * drawn too late for that (a deep rollback, a load) is shown a refresh late, and so is every frame
 * after it: Melee has two frame buffers, and with one on the screen and one waiting its turn, each
 * frame's copy waits for the retrace, and its work starts when the copy before it is done. The
 * game stays there, a refresh behind (measured with tools/latency_probe: 105 of 106 presses of a
 * game at a 30 ms one-way delay, 121 of 121 at 15 ms; 74.7 ms from the pad to the screen with 2
 * delay frames, where 58 was meant). Being behind is smooth: a frame has up to two refreshes
 * before another is shown twice. It costs the player 16.7 ms.
 *
 * One frame not drawn brings the game level again: the next one starts at its poll. Slippi's
 * visual buffer fix does that when its flag is set (the next frame outside a rollback: a
 * rollback's loops go round its check), so this sets the flag, again after each frame drawn and
 * each savestate loaded (rb_exi: the flag is in them) until it is taken (count_frame). On the
 * screen that is one frame left out, once.
 *
 * When: in the countdown or not at all. A skip changes how soon the game answers its player, by a
 * whole frame: in the frozen countdown that is nothing, in play it is the timing a player's hands
 * have just settled on. So a skip is asked only before DIRECT_LAST (players move from tick 84), and
 * after a frame late while level (the one before it shown twice) the game stays a refresh behind to
 * its end: the lag a game starts with is the lag it keeps, but for that one step. (T_DIRECT 2, for
 * tests: level whatever comes, a skip whenever a frame is found behind.)
 *
 * Which step a game begins at is the kernel's word alone, by the ping (so_exi.c, direct_wanted): step 0
 * under its limit, step 1 a band over it, a refresh behind over that. Nothing is carried from one game
 * to the next: the same ping gives the same start, a rule a player can be told. (Until 2026-11-23 the
 * engine kept a number for the opponent from game to game, by each game's passes too long for its step,
 * and began the next games a step down when it was high. With early rollback the passes after the read
 * take 7-10 ms where they took 14-16, the number mostly sent clean games' successors a step down, and
 * it made one game's lag differ from the next's for reasons the player could not see: docs/FINDINGS.md,
 * "What the simplification took out".) In the first seconds of play (DIRECT_CALM) a frame late only puts
 * the game level again; after them a second frame late within DIRECT_STEP_WINDOW is a step down for the
 * rest of the game. A first game against someone whose ping is not measured yet (the word's 3 with bit
 * 9) is played a refresh behind. */
#define DIRECT_FIT_US 19000
#define DIRECT_FIT_EARLY_US 27000	/* with the pad read an answer earlier (POLL_ANSWER_BEFORE): 8 ms more */
#define DIRECT_ANSWER_EARLY 0x400u	/* the kernel's word, bit 10: no game at step 0 (a ping over its limit, or tests) */
#define DIRECT_HOLD_1F 0x800u		/* the kernel's word, bit 11: hold 1 refresh at poll_early_on (f40) */
#define DIRECT_STEP_WINDOW 600	/* frames: a second frame late within this of the last skip is a step down */
#define DIRECT_STEP_RAMP 30	/* frames behind, after a step down, while the pad's read moves 8 ms earlier */
#define DIRECT_MULTI_EVERY 300	/* frames: with several opponents (DIRECT_MULTI) no game goes a refresh behind to its end (Stadium: two
				 * frames late in the first second of play did it); at step 1 a skip in play at most every so many */
#define DIRECT_EXCUSED 0xFFFFu	/* direct_run, from a late frame that counts for nothing to its recovery: that starts no
				 * DIRECT_STEP_WINDOW either, the excuse over by then or not */
#define DIRECT_RETRY 0x20u	/* direct_is: a run ended in the countdown, to be tried once more at DIRECT_SETTLED. (By
				 * a flag, not by the tick: ticks count a rollback's loops, and on a heavy connection
				 * they passed DIRECT_LAST before the retry, which was then never made: a game a
				 * refresh behind to its end, 2 in 8 at 2 delay frames and 83 ms, 2026-11-17.) */
#define DIRECT_FROM 40		/* (POLL_EARLY_FROM) */
#define DIRECT_START 8		/* frames drawn behind, from the early poll's start (frame 40): the skip in the frozen
				 * countdown, where a frame left out is not seen (players can move from 84) */
#define DIRECT_SETTLED 85	/* the kernel's first time sync may hold the game back until frame 80 (120 until
				 * 2026-11-22, and this 125: a frame late at 86 was then taken for the sync's): a run that
				 * ends before this is tried again here, once */
#define DIRECT_LAST 160		/* no skip is asked from here on: the game is being played */
/* The first seconds of play. What fits least is the start: the Wii begins 10-20 ms ahead, so a frame or
 * two late once players move, its passes back to back and no idle time for the rollbacks. Before this
 * frame a late frame only puts the game level again, no step down: a step down costs 8.3 ms of lag for the
 * rest of the game (2026-11-23, at 85 ms: an Ice Climbers game stepped at frame 101 for a hitch of its
 * start). */
#define DIRECT_CALM 420

#if defined(RB_DIRECT_LOG) && !defined(RB_NO_DX)
/* Tests (build_online_boot.py --latency): what the first runs level ended on, for the report
 * (tools/latency/analyze.py reads it). T_DIRECT_LOG: how many, then 4 words each: what (1 a run
 * level ended, 2 a skip asked, 5 a pass over DIRECT_FIT_US; 3 and 4 were a test's)
 * << 28 | loops << 20 | frame, the pass's busy time and the time
 * since its poll (timebase ticks), the run << 16 | retraces since the poll << 8 | polls queued.
 * In T_PROF's place (a trace build's; cleared at each game's start), through the cache as all
 * of it: not beside T_GAME_FRAMES' words, which the kernel shares and nothing caches (a cached
 * line written back late would put an old T_POLL_HW over a new one). */
#define T_DIRECT_LOG (T_PROF + 0x700)
#define DIRECT_LOGS 15	/* (to the end of T_PROF's 2 KB) */
static void direct_log(Engine *e, u32 what)
{
	u32 *log = t32(T_DIRECT_LOG), now = (u32)timebase();
	if (log[0] < DIRECT_LOGS) {
		u32 *r = log + 1 + log[0]++ * 4;
		r[0] = what << 28 | e->pass_loops << 20 | e->game_frames;
		r[1] = now - e->pass_start;
		r[2] = now - e->pass_poll_tb;
		r[3] = (u32)e->direct_run << 16 | ((rd32(RETRACE_COUNT) - e->pass_poll_rc) & 0xFF) << 8 | rd8(PAD_QUEUE_COUNT);
	}
}
#else
#define direct_log(e, what) ((void)0)
#endif

/* tests (build_online_boot.py --late-at): the first eight of direct_overruns: the frame << 12 | the refresh's loops << 8 |
 * its work in 128 us, in T_DIRECT_LOG's place */
#define T_LATE_AT (T_PROF + 0x700)
/* and the passes of play's first LATE_PASSES frames, from 84 on, for the kernel to log at the game's end (so_exi.c,
 * say_first_passes): when each began, its pad's read, its end, its loops */
#define T_LATE_PASSES T_PROF
#define LATE_PASSES 108
#if defined(RB_LATE_AT) && defined(RB_DIRECT_LOG)
#error --late-at and --latency use the same place
#endif

COLD_PROBE static void direct_track(Engine *e)
{
	u32 mode = e->poll_cb ? *SCRATCH_WORD(T_DIRECT) & 0xFF : 0;	/* (poll_cb: in a game the engine runs) */
	int net, calming, not_yet;
	/* A file load waited for (Stadium's transformations; a rollback over one waits again, up to 4 ms a
	 * loop): the disc's, as a spike is the network's, no measure of whether the game fits its step. (Run
	 * 20261225-155657: one of the two late frames that took an 8 ms step for the rest of the game.) */
	if (e->load_waits != e->direct_loads) {
		e->direct_loads = e->load_waits;
		e->net_frame = (u16)e->game_frames;
	}
	net = (u16)((u16)e->game_frames - e->net_frame) < NET_GRACE;
	calming = e->game_frames < DIRECT_CALM || net || e->direct_run == DIRECT_EXCUSED;
	/* (a first game against someone whose ping is not measured yet: behind, as long as it isn't) */
	not_yet = mode == 3 && (*SCRATCH_WORD(T_DIRECT) & 0x200);
	/* (in a game the engine runs, after the tick its pad's read moved at: the report's) */
	if (e->poll_cb && e->game_frames > DIRECT_FROM && ((u32)timebase() - e->pass_start) / 61 >
	    ((e->direct_step & 3) == 1 ? DIRECT_FIT_EARLY_US : DIRECT_FIT_US)) {
		if (e->deep_game < 0xFFFF)
			e->deep_game++;
		direct_log(e, 5);
	}
	/* (the last frame drawn: level, or a refresh behind) */
	e->direct_is = (u8)((e->direct_is & 0x39) | (e->poll_cb && (u16)(rd32(RETRACE_COUNT) - e->pass_poll_rc) < 2 ? 4 : 0));
	if (!mode) {
		/* (the kernel's word gone to 0 with a skip asked and not taken: the ping, measured in the
		 * countdown, is too far over its limit. Not asked any more.) */
		if (e->direct_skip) {
			*(volatile u32 *)VB_FLAG = 0;
			e->direct_is &= 0xE;
		}
		e->direct_skip = 0;
		return;
	}
	if (e->direct_skip) {	/* (asked: not taken yet) */
		/* Level by itself meanwhile: rollbacks came first (their loops go round the check), one ran over
		 * 25 ms and left two polls waiting, and Melee's loop ran both frames and drew one. Nothing is
		 * left to leave out: a second frame not drawn would only be a frame not drawn. (direct_run as the
		 * asking set it: an excused frame's skip, withdrawn, starts no DIRECT_STEP_WINDOW.) */
		if (e->direct_is & 4) {
			e->direct_skip = 0;
			*(volatile u32 *)VB_FLAG = 0;
			return;
		}
		*(volatile u32 *)VB_FLAG = 0xFFFFFFFFu;
		return;
	}
	if (e->direct_run < 0xFFFF)
		e->direct_run++;
	if (e->direct_is & 4) {	/* level: copied before the second retrace after its poll */
		/* By itself, no skip asked (the kernel's hold at tick 40, DIRECT_HOLD_1F, does it): a run level as
		 * any other from here on, its first frame late in play a first one. (Until 2026-12-25 only a skip
		 * began a run, and such a game's first late frame in play left it a refresh behind to its end: 2 of
		 * 25 held games at 77 ms, J1225-025.) After a late frame, the skip not asked yet, it is that skip's
		 * run; not in a step down's ramp, the pad's read still on its way. */
		int again = e->direct_is & DIRECT_RELEVEL;
		if (e->game_frames >= DIRECT_SETTLED && !(e->direct_is & (1 | 8)) && !not_yet && !(again && e->direct_hold)) {
			e->direct_is = (u8)((e->direct_is & ~(DIRECT_RELEVEL | DIRECT_RETRY)) | 1);
			e->direct_hold = 0;
			e->direct_run = again && !calming ? 0 : DIRECT_STEP_WINDOW;
		}
		return;
	}
	if (e->direct_behind < 0xFFFF)
		e->direct_behind++;
	if (e->direct_hold) {
		e->direct_hold--;
		return;
	}
	if ((e->direct_is & 1) && mode != 2) {	/* a run level has ended */
		direct_log(e, 1);
#ifdef RB_LATE_AT
		if (e->direct_overruns < 8) {
			u32 *l = t32(T_LATE_AT) + e->direct_overruns;
			l[0] = e->game_frames << 12 | e->pass_loops << 8 | ((u32)timebase() - e->pass_start) / (61 * 128);
		}
#endif
		if (e->direct_overruns < 0xFF)
			e->direct_overruns++;
		e->direct_is &= 0xE;
		if (e->game_frames < DIRECT_SETTLED) {	/* (the start's time sync: once more, there) */
			e->direct_hold = (u16)(DIRECT_SETTLED - e->game_frames);
			e->direct_is |= DIRECT_RETRY;
			return;
		}
		/* In play. The first frame late in a while: level again at once, the timing the player has
		 * kept (one frame shown twice, the next not shown). A second within DIRECT_STEP_WINDOW: a step
		 * down for the rest of the game, the pad read an answer earlier (8.3 ms more, the same in every
		 * frame, and 8 ms more for each frame's work), its read moved while the game stays behind for
		 * DIRECT_STEP_RAMP frames; from there, a refresh behind. Never back up in a game: the lag a
		 * player's hands have settled on moves at most twice, and only ever by one step. */
		if (net && e->game_frames >= DIRECT_CALM && e->net_excused < 0xFFFF)
			e->net_excused++;
		if (e->direct_run < DIRECT_STEP_WINDOW && !calming) {
			if ((e->direct_step & 3) == 0) {
				e->direct_step++;
				e->direct_hold = DIRECT_STEP_RAMP;
			} else if (*SCRATCH_WORD(T_DIRECT) & DIRECT_MULTI) {
				if (e->direct_run < DIRECT_MULTI_EVERY)
					e->direct_hold = (u16)(DIRECT_MULTI_EVERY - e->direct_run);
			} else {
				e->direct_step = (u8)((e->direct_step & 0xF0) | 2);
				e->direct_is |= 8;	/* behind to the game's end */
				return;
			}
		}
		if (calming)
			e->direct_run = DIRECT_EXCUSED;
		e->direct_is |= DIRECT_RELEVEL;
		return;
	}
	/* (the word as it is now: a new connection's ping is first measured as the game starts, and the
	 * kernel's 3 may be 1 a few frames on) */
	if (mode != 2) {
		if ((e->direct_is & 8) || (e->direct_step & 3) >= 2 || not_yet)
			return;	/* (behind, this game) */
		if (!(e->direct_is & DIRECT_RELEVEL) && e->game_frames >= DIRECT_LAST && !(e->direct_is & DIRECT_RETRY))
			return;	/* (in play, behind by itself: the countdown's skip was never taken) */
	}
	direct_log(e, 2);
	e->direct_skip = 1;
	e->direct_is = (u8)((e->direct_is & ~(DIRECT_RELEVEL | DIRECT_RETRY)) | 1);
	/* (a skip in play starts DIRECT_STEP_WINDOW; one in the first seconds does not: a frame late just after
	 * DIRECT_CALM is a first one) */
	e->direct_run = calming ? DIRECT_STEP_WINDOW : 0;
	if (e->direct_skips < 0xFF)
		e->direct_skips++;
	*(volatile u32 *)VB_FLAG = 0xFFFFFFFFu;
}

/* (Two waiting polls run one a loop while the game is meant to be a refresh behind, so that Melee's
 * loop does not catch up by running both and drawing one: a test, the kernel's test_one_a_loop,
 * 2026-11-10, taken out again. Its case, two polls a refresh apart, never came, at 1 delay frame and
 * 70 ms or at 2 and 100: a poll that Slippi puts off during a rollback is taken at the rollback's
 * end, a millisecond before the next one, and by their times those two are the kernel's own advance
 * of a frame, which must run both.) */

/* A game's start (poll_early_on, tick 40): the step by the kernel's word alone, the tournament console's
 * timing unless the ping is over its limit (bit 10, DIRECT_ANSWER_EARLY: step 1 at best). */
COLD static void direct_begin(Engine *e)
{
	u32 word = *SCRATCH_WORD(T_DIRECT);
	u32 step = (word & DIRECT_ANSWER_EARLY) ? 1 : 0;
	e->direct_step = (u8)(step << 4 | step);
	e->countdown_hold = (u8)((word & DIRECT_HOLD_1F) != 0);
	e->direct_skip = e->direct_is = 0;
#ifndef RB_HOST
	*SCRATCH_WORD(T_PASS2) = 0;	/* (the kernel looks at it from frame 84) */
#endif
	e->direct_hold = DIRECT_START;
	e->deep_game = e->direct_run = e->direct_skips = e->direct_overruns = e->direct_behind = e->late_flips = 0;
	e->net_frame = (u16)(e->game_frames - NET_GRACE);	/* (no network event yet) */
	e->net_excused = 0;
}

/* A game's end (rb_frame, its report made). Nothing goes on to the next game. */
COLD static void direct_end(Engine *e)
{
	e->deep_game = 0;
	e->direct_is = 0;
	e->countdown_hold = 0;
}

/* One-shot countdown poll hold armed by DIRECT_HOLD_1F in direct_begin(). */
static inline int vi_countdown_hold(Engine *e)
{
	if (!e->countdown_hold)
		return 0;
	e->countdown_hold--;
	return 1;
}

/* A savestate is loaded (rb_exi). direct_track's flag is game memory, so in the savestates, and is now
 * what it was at that frame: a skip asked since then was gone (and count_frame read that as taken: 10
 * of 23 skips at a 70 ms ping, 7 of 9 with 1 delay frame, each a run "level" that never was); one
 * asked before it and taken since would be taken again. */
static void direct_after_load(Engine *e)
{
	if (e->poll_cb && rd32(VB_FLAG) != (e->direct_skip ? 0xFFFFFFFFu : 0))
		*(volatile u32 *)VB_FLAG = e->direct_skip ? 0xFFFFFFFFu : 0;
}

#ifndef RB_HOST
/* The frame's render is built (frame_end.s). */
COLD_PROBE void rb_render_built(Engine *e)
{
#ifdef RB_WALK
#ifdef RB_DIRECT_LOG
	walk_check(e, 3, 0);	/* (beside the probe, for 4 bytes of room: the kernel's record has the frames) */
#else
	walk_check(e, 3, e->game_frames);
#endif
#endif
	if (!e->direct_skip)
		vb_keep_only_if_behind(e);
	direct_track(e);
	if (e->poll_cb)
		poll_early_track(e);
	e->built_poll_tb = e->pass_poll_tb;
	e->busy = 0;
}
#endif

#define FIELD_TICKS 1013512u	/* a refresh: 262.5 lines of 858 pixels at 13.5 MHz, in ticks of 60.75 MHz, less half a tick */

/* When this retrace came, its interrupt handled at `now`, the one before it at `last`. Handled late (a stretch with
 * interrupts off), it still came a refresh after the last, and is taken so. Two ticks are added each time (2 us a
 * second), or the half tick left out would have the estimate ever earlier: as it is, it can only run late, and the
 * next interrupt handled at once, before it, puts it right. */
static u32 retrace_time(u32 now, u32 last)
{
	u32 at = last + FIELD_TICKS + 2;
	return now - at < 3000 * 61 ? at : now;
}

/* Is that its time? Not for one handled later still: when it came is not known, and no frame may go up after it
 * (late_flip), which would tear the picture. */
static int retrace_timely(u32 now, u32 last)
{
	return (s32)(now - last - FIELD_TICKS) < 3000 * 61;
}

/* Is a frame drawn at `now` the one the retrace at `retrace` had none for, and can that refresh still show it?
 * `poll`: its pad's read. All in timebase ticks (late_flip). */
#define LATE_FLIP_US 1150u	/* (every one of 2300 refreshes given their frame 0.1 to 1.2 ms late showed it whole, by the
				 * capture card; at 1.3 ms the first slipped a refresh, J1226-095) */
static int late_flip_due(u32 now, u32 retrace, u32 poll)
{
	return now - retrace < LATE_FLIP_US * 243 / 4 && retrace - poll - FIELD_TICKS < 0x40000000u;
}

/* The two lines the pad is read at, `us` before each of a frame's two retraces. `second`: the line the
 * frame's second field starts at, where its first retrace comes (DI0's: 263 in 480i, 526 in 480p); the
 * other retrace is at line 1, after the frame's last line. */
static void poll_line_pair(u32 second, u32 us, u32 *first_read, u32 *second_read)
{
	u32 lines;
	if (second < 300) {	/* 480i: a field 262.5 lines */
		lines = us * second / FIELD_US;
		*second_read = second * 2 - 1 - lines;
	} else {		/* 480p: a field 525 lines, half as long each */
		lines = us * (second - 1) / FIELD_US;
		*second_read = (second - 1) * 2 + 1 - lines;
	}
	*first_read = second - lines;
}

#ifndef RB_HOST
/* The pad read a little before the retrace.
 *
 * Melee reads the pad at the retrace (the polling drift fix's post-retrace callback), so a
 * frame has one refresh until it is on screen. Most take 8-15 ms, but a rollback's take up to
 * about 21 ms on a Wii, and a frame not drawn by its refresh is shown a refresh late, the frame
 * before it twice, then the next one skipped. The poll need not be at a retrace: nothing ties
 * them but this callback. So the poll goes to a line interrupt of its own (VI's third and
 * fourth, DI2 and DI3, which the OS's handler passes over), and a frame has one refresh and
 * this much. The player's lag grows by this much, not by a refresh, as with another frame
 * buffer (tried: every frame 33 ms from poll to screen, 22 with this, and as smooth).
 *
 * How much: T_POLL_EARLY while there are rollbacks (poll_early_track). A load runs with
 * interrupts off from just after the poll, and if the retrace falls in it, the frame the retrace
 * puts up is shown a refresh late, past the vertical blank. With no rollbacks, as on a LAN, it
 * starts at and comes back down to what the frames need, and the player has that much less lag.
 * A change takes no frame shown twice or skipped: the time between two polls is a little longer
 * or shorter.
 *
 * A fast frame can be drawn before the coming retrace. Shown at it, it would be a refresh sooner
 * than a slow frame next to it, and the picture would go back and forth between the two (seen:
 * hundreds of frames shown twice, then a jump, in a game). So a frame whose poll came after the
 * last retrace waits for the next one (vi_retrace). (This went by whether an older frame was still
 * to be shown at the poll. Often so of a frame that then finished in time, and the next frame through
 * was shown early, a repeat a minute or so at a 70 ms ping.)
 *
 * VI counts lines over a frame of two fields, each field a refresh with its own retrace: 1-525 in
 * 480i (retraces at lines 263 and 1), 1-1050 in 480p, where a field is a whole picture of 525 lines
 * (retraces at 526 and 1). So a read before every retrace is two line interrupts in both. (Until
 * 1.5.0 480p was taken for one field a count, with one read: a player's 480p games ran at half
 * speed, a frame every other refresh, 2026-11-11.)
 *
 * The controller answers the SI when the SI polls it, not when the game reads, and that is the moment
 * a press is taken: the read only fetches the SI's last answer. Melee's setting (131 lines, twice a
 * field) has the answers in about 9 and 140 lines after each retrace: 16.1 and 7.8 ms before the
 * next (2026-11-17: the hardware's own register, 0x00830280 with a controller in port 1, and a look
 * at when its answers come). So any read less than 7.8 ms before the retrace plays the answer of
 * 7.8 ms before it, the one Slippi Nintendont's polling drift fix plays with its read at the
 * retrace: a frame level with 1 delay frame is on the screen as soon after the press as a
 * tournament console's (docs/INPUT_DELAY.md), whatever the read's lead. A read EARLIER than that
 * answer plays the one before it, 8.3 ms older: POLL_BEFORE_ANSWER keeps every read after it.
 * (Until then the lead went to 8.0 ms in deep rollbacks and for the time sync, 0.2 ms too early: a
 * player's lag half a frame up in the middle of a game. And the engine set the SDK's 1 ms sampling
 * rate for its games, to have a fresh answer at any read: that never reached the hardware, since
 * SISetXY changes the SDK's copy only and the register is written when a controller's polling is
 * turned on or off. Had one been plugged in during a game it would have: an answer a millisecond
 * old from then on, the lag down by up to 5 ms and moving with the lead. Left as Melee has it.)
 *
 * From frame 40, in the frozen countdown, as the change of timing costs a repeat (at frame 120, one in every game; players can move from 84). The first frames, the kernel's first time sync, are as ever. Neither the
 * handler's table nor HSD_VIData is in the savestates. */
#define VI_POST_CB 0x804C1F5Cu		/* HSD_VIData.post_cb */
#define VI_DI0 ((volatile u16 *)0xCC002030u)
#define VI_DI2 ((volatile u16 *)0xCC002038u)
#define VI_DI3 ((volatile u16 *)0xCC00203Cu)
#define POLL_BEFORE_ANSWER 7000u	/* us: no read earlier than this before the retrace (the answer is in 7.8 ms before
				 * it by the look above, 7.4 by Dolphin's count of the SI's lines with a transfer's
				 * own time: this side of both) */
#define VI_INT 0x8000u
#define VI_INT_ENABLE 0x1000u
#define OS_INTERRUPT_PI_VI 24
#define OS_INTERRUPT_PI_PE_TOKEN 18
#define OS_INTERRUPT_PI_PE_FINISH 19
#define GX_TOKEN_INTERRUPT_HANDLER ((void (*)(s32, void *))0x8033CE80u)
#define VI_HELD 0x4000u		/* and: this retrace passes over a frame from its own poll */
#define VI_OLDER 0x1000u	/* and, two bits by buffer: holding an older frame at this frame's start */
#define OS_CURRENT_CONTEXT 0x800000D4u
#define PI_CAUSE ((volatile u32 *)0xCC003000u)
#define PI_MASK ((volatile u32 *)0xCC003004u)
#define PI_VI 0x100u
#if 0
/* (diagnostics) the VI's state now, as an event: which 0xF5 load in, 0xF6 load out, 0xF7 capture
 * in. b: its line << 16, then DI0..DI3 pending (bits 0-3), the PI's VI cause and mask (4, 5), and
 * interrupts on (6) */
static void tr_vi_state(u32 which)
{
	u32 msr;
	__asm__ volatile("mfmsr %0" : "=r"(msr));
	TR(0, which, (u32)(*(volatile u16 *)0xCC00202Cu & 0x7FF) << 16 | !!(VI_DI0[0] & VI_INT) | !!(VI_DI0[2] & VI_INT) << 1 |
	   !!(VI_DI2[0] & VI_INT) << 2 | !!(VI_DI3[0] & VI_INT) << 3 | !!(*PI_CAUSE & PI_VI) << 4 | !!(*PI_MASK & PI_VI) << 5 |
	   !!(msr & 0x8000) << 6);
}
#endif
#define PI_PE_TOKEN 0x200u
#define PI_PE_FINISH 0x400u
#define OS_SET_INTERRUPT_HANDLER ((u32 (*)(s32, u32))0x803473B0u)
#define OS_CLEAR_CONTEXT ((void (*)(void *))0x80345254u)
#define OS_SET_CURRENT_CONTEXT ((void (*)(void *))0x8034508Cu)
#define VI_DATA 0x804C1D80u
#define VI_XFB(i) (VI_DATA + 0x58 + (i) * 0x60)	/* buffer, status, vi_all (0x58 bytes) */
#define VI_XFB_WAITDONE 4
#define VI_XFB_DRAWDONE 5
#define VI_XFB_NEXT 6
#define POLL_EARLY_FROM 40
typedef char direct_from_is_the_polls[DIRECT_FROM == POLL_EARLY_FROM ? 1 : -1];
#define POLL_EARLY_LEAST 2000	/* us, with no rollbacks */
#define POLL_RENDER_TO_SCREEN 3500	/* the GPU's part, after the CPU has built the render */
#define POLL_SPARE 500
#define POLL_DOWN_STEP 1000
#define POLL_CALM_FRAMES 120

static void poll_lines(Engine *e)
{
	u32 first_read, second_read;
	poll_line_pair(VI_DI0[0] & 0x7FF, e->poll_us, &first_read, &second_read);
	VI_DI2[1] = 1;
	VI_DI2[0] = (u16)(VI_INT_ENABLE | first_read);
	VI_DI3[1] = 1;
	VI_DI3[0] = (u16)(VI_INT_ENABLE | second_read);
}

COLD static void poll_early_on(Engine *e)
{
	u32 us = *SCRATCH_WORD(T_POLL_EARLY), msr;
	if (!us || e->poll_cb || !rd32(VI_POST_CB))
		return;
	msr = irq_off();
	if (!e->orig_vi)
		e->orig_vi = OS_SET_INTERRUPT_HANDLER(OS_INTERRUPT_PI_VI, vi_shim_at());
	if (!e->orig_pe) {
		e->orig_pe = OS_SET_INTERRUPT_HANDLER(OS_INTERRUPT_PI_PE_FINISH, 0);
		OS_SET_INTERRUPT_HANDLER(OS_INTERRUPT_PI_PE_FINISH, e->orig_pe);
	}
	e->poll_cb = rd32(VI_POST_CB);
	*(volatile u32 *)VI_POST_CB = 0;
	/* (the read at the lead play has with its first rollbacks, the most poll_early_track allows (T_POLL_EARLY's
	 * two halves: 5.5 + 2.5 ms, at most POLL_BEFORE_ANSWER): until 2026-11-23 it began at POLL_EARLY_LEAST, 2 ms,
	 * the calm countdown kept it there, and the first rollbacks of play had 5 ms less room than a second later,
	 * a frame late after each in a heavy matchup's first second; and the read's move then put the Wii 6 ms
	 * further ahead of its opponent after the time sync's last look. The same controller answer either way: any
	 * read under POLL_BEFORE_ANSWER plays it. It comes down as before once play is calm, POLL_CALM_FRAMES.) */
	e->poll_us = e->poll_next = (*SCRATCH_WORD(T_POLL_EARLY) & 0xFFFF) + (*SCRATCH_WORD(T_POLL_EARLY) >> 16) > POLL_EARLY_LEAST ?
		(*SCRATCH_WORD(T_POLL_EARLY) & 0xFFFF) + (*SCRATCH_WORD(T_POLL_EARLY) >> 16) : POLL_EARLY_LEAST;
	e->sync_lead = 0;
	e->poll_need = e->poll_calm = e->poll_loaded = e->vb_cleared = 0;
	direct_begin(e);
	e->pass_poll_tb = e->built_poll_tb = e->last_retrace_tb = 0;
	e->video_through = 0;
	poll_lines(e);
	irq_restore(msr);
}

COLD static void poll_early_off(Engine *e)
{
	u32 msr = irq_off();
	e->countdown_hold = 0;
	if (e->poll_cb) {
		VI_DI2[0] = 0;
		VI_DI3[0] = 0;
		*(volatile u32 *)VI_POST_CB = e->poll_cb;
		e->poll_cb = 0;
	}
	irq_restore(msr);
}

/* A frame's render is built: what it needed, from its poll until it is on screen */
COLD_PROBE static void poll_early_track(Engine *e)
{
	u32 need = ((u32)timebase() - e->poll_tb) / 61 + POLL_RENDER_TO_SCREEN + POLL_SPARE, floor, want;
	want = need > FIELD_US ? need - FIELD_US : 0;
	/* (no further for a frame that needs more: tried, up to 12 ms, and at a 90 ms ping far more frames
	 * were shown twice, not fewer: the fast frames among them are done too soon) */
	if (e->poll_loaded || want > (*SCRATCH_WORD(T_POLL_EARLY) & 0xFFFF))
		want = *SCRATCH_WORD(T_POLL_EARLY) & 0xFFFF;
	/* Rollbacks of 2 frames or more take a little over a refresh each, so a few in a row eat into
	 * this; more time, for the player's lag only while they last (at 90 ms ping: 30 repeats a
	 * minute at 5.5 ms, 5 at 8; a read 10 ms early, far too many fast frames waiting). */
	if (e->poll_loaded > 1)
		want += *SCRATCH_WORD(T_POLL_EARLY) >> 16;
	if (want > e->poll_need)
		e->poll_need = want;
	e->poll_loaded = 0;
	if (want > e->poll_next) {
		e->poll_next = want;
		e->poll_calm = 0;
		return;
	}
	if (++e->poll_calm < POLL_CALM_FRAMES)
		return;
	floor = POLL_EARLY_LEAST;
	want = e->poll_need > floor ? e->poll_need : floor;
	if (want < e->poll_next)
		e->poll_next = e->poll_next - want > POLL_DOWN_STEP ? e->poll_next - POLL_DOWN_STEP : want;
	e->poll_need = e->poll_calm = 0;
}

/* Staying level with the opponent, when the kernel says this side is behind: the pad read earlier, a line a frame,
 * as long as that's no more than POLL_SYNC_MOST before the retrace. The opponent and the kernel's time sync go by
 * when the pad is sent, not by the picture, so that is as good as running faster. The cost is the player's: their
 * pad that much older when the frame is on screen (none before the controller's next answer: POLL_BEFORE_ANSWER).
 * The read stays at least that early for the rest of the game (sync_lead), so poll_early_track's coming back
 * down, as the rollbacks stop, does not put the Wii behind again.
 *
 * Nothing here touches the VI's timing, nor may it. Until 1.9.1 a Wii that was further behind ended frames a line
 * early (the blanking after the picture a line shorter, every second field, 2 ms a second). A field of 261.5 lines is a
 * signal some receivers drop: a player's capture card went black for a field at a time after the opponent's
 * connection stalled (2026-12-28), a BVM showed "the interlacing" (2026-12-23), a digital display went dark in 480p (2026-11-11,
 * where it was stopped then). Ours only showed a line's move, so no run here says what a picture survives. What
 * brings the two sides level instead: so_pads.h, so_echo_pull (the PC runs a little slower), and
 * over 8 ms a frame advanced (so_exi.c, fine_sync). */
#define VI_LINE ((volatile u16 *)0xCC00202Cu)
#define POLL_SYNC_MOST 8000	/* us, unless the kernel says (a read 10 ms early: rb LOST, once) */
#define POLL_SYNC_STEP 64	/* us: a line of 480i */

/* Or, by the kernel's word (T_DIRECT, DIRECT_ANSWER_EARLY: tests, rollback_answer_early), 15 ms before
 * the retrace: after the field's FIRST answer (in 16.1 ms before the retrace, 0.6 ms after the one
 * before), which the read then plays. The player's lag is 8.3 ms more, the same in every frame, and
 * every frame has 8 ms more for its work: for a connection whose rollbacks do not fit otherwise, where
 * the game is a whole refresh behind today. Not between the two: a read in the 0.8 ms around the
 * second answer would play one or the other. */
#define POLL_ANSWER_BEFORE 15000u
#define POLL_STEP_UP 500u

static u32 poll_target(Engine *e)
{
	u32 us = e->poll_next > e->sync_lead ? e->poll_next : e->sync_lead;
	/* (direct_track's step 1: the answer before; only in a game the kernel lets be level at all. Over its
	 * limits a game is what it was before the steps: a game read that early and left to itself is level
	 * by nature, its late frames unmanaged: 27 a minute at 1 delay frame and 100 ms, 2026-11-17) */
	if ((e->direct_step & 3) == 1 && (*SCRATCH_WORD(T_DIRECT) & 0xFF))
		return POLL_ANSWER_BEFORE;
	return us < POLL_BEFORE_ANSWER ? us : POLL_BEFORE_ANSWER;
}

COLD_PROBE static void sync_early(Engine *e)
{
	u32 want = *SCRATCH_WORD(T_SYNC_EARLY), lead = poll_target(e) + POLL_SYNC_STEP;
	if ((want & 1) && lead <= (want >> 16 ? want >> 16 : POLL_SYNC_MOST) && lead <= POLL_BEFORE_ANSWER)
		e->sync_lead = (u16)lead;
}

/* The retrace, in the OS's handler */
COLD_PROBE static void vi_retrace(Engine *e, s32 exception, void *context)
{
	s32 held = -1, i;
	u32 now = (u32)timebase();
	/* The frame waiting: an older one (there at the start of this frame's work), or this frame's,
	 * drawn before its work is over and marked built. By age, as the timebase's low word wraps in
	 * 70 s: a stamp from long ago is never newer. Never two running: a frame held at one retrace
	 * goes at the next, whatever its stamp says. */
	if (e->poll_cb && !(e->video_through & VI_HELD))
		for (i = 0; i < 2; i++)
			if (rd32(VI_XFB(i) + 4) == VI_XFB_NEXT) {
				u32 stamp = e->busy && !(e->video_through & (VI_OLDER << i)) ? e->pass_poll_tb : e->built_poll_tb;
				if ((u32)timebase() - stamp < (u32)timebase() - e->last_retrace_tb)
					held = i;
			}
	e->video_through = (e->video_through & ~VI_HELD) | (held >= 0 ? VI_HELD : 0);
	if (held >= 0) {
		TS('H');
		*(volatile u32 *)(VI_XFB(held) + 4) = VI_XFB_DRAWDONE;
	}
	e->retrace_none = rd32(VI_XFB(0) + 4) != VI_XFB_NEXT && rd32(VI_XFB(1) + 4) != VI_XFB_NEXT &&
	                  retrace_timely(now, e->retrace_at);
	e->retrace_at = retrace_time(now, e->retrace_at);
	TS('W');
	((void (*)(s32, void *))e->orig_vi)(exception, context);
	TS('w');
	if (held >= 0)
		*(volatile u32 *)(VI_XFB(held) + 4) = VI_XFB_NEXT;
	e->last_retrace_tb = (u32)timebase();
	if (e->poll_cb)
		sync_early(e);
	/* (just past a retrace, a new line for the read can come neither twice in a field nor never) */
	if (e->poll_cb && poll_target(e) != e->poll_us) {
		if (e->poll_next >= e->sync_lead)
			TR(0, 0xF4, e->poll_next);	/* (not each line of a sync lead's) */
		/* (to the answer before: half a millisecond a refresh, as the time sync's read moves) */
		e->poll_us = poll_target(e) == POLL_ANSWER_BEFORE && e->poll_us + POLL_STEP_UP < POLL_ANSWER_BEFORE ?
		             e->poll_us + POLL_STEP_UP : poll_target(e);
		poll_lines(e);
	}
}

/* A frame drawn just too late still goes up.
 *
 * The retrace's interrupt comes at a field's first line, and its picture starts 21 lines on (1.33 ms). The
 * hardware takes the frame buffer's address up to there (LATE_FLIP_US), once a field, so a frame done in that time
 * is put up by it, not a refresh late with the frame before it shown twice: a frame has that much longer, at no
 * lag. Most of what still came late at 1 delay frame did by less than this (docs/FINDINGS.md, "A late frame still
 * goes up").
 *
 * Done: its copy to the frame buffer started (copy_start.s's token). The copy goes from the top down, all of it in
 * 0.4 ms where the picture takes 15, so it stays ahead of the picture. When that interrupt comes too late to tell
 * (a stretch with interrupts off), the finished draw's still can.
 *
 * Only when that retrace had no frame to put up, and this one was for it: polled over a refresh before it (one
 * polled just before a retrace and drawn just after is for the next). What the retrace does for a frame is done
 * here, for this one: the VI's registers (the SDK's own copies, which the next retrace writes once more), and,
 * drawn, the buffers' states. `state`: the address of its buffer's, just written (a finished draw); 0: the copy
 * has started. In that interrupt. */
#define VI_XFB_FREE 2
#define VI_XFB_DISPLAY 7
#define VI_SHADOW 0x804A8A68u		/* the SDK's shdwRegs, u16 each: VIFlush's, for the next retrace */
#define VI_SET_NEXT_FRAME_BUFFER ((void (*)(u32))0x80350094u)
#define VI_FLUSH ((void (*)(void))0x8034FF78u)
#define PUT_UP 2	/* retrace_none: this refresh's picture is a frame still being copied */
COLD static int late_flip(Engine *e, u32 state)
{
	u32 i, prev, is = state ? VI_XFB_NEXT : VI_XFB_WAITDONE;
	if (!state)
		state = rd32(VI_XFB(0) + 4) == VI_XFB_WAITDONE ? VI_XFB(0) + 4 : VI_XFB(1) + 4;
	prev = state == VI_XFB(0) + 4 ? VI_XFB(1) + 4 : VI_XFB(0) + 4;
	if (!e->retrace_none || rd32(state) != is || rd32(prev) != VI_XFB_DISPLAY)
		return 0;
	if (e->retrace_none != PUT_UP) {
		if ((VI_DI0[0] & 0x7FF) >= 300)
			return 0;	/* (480p: by the SDK's timings the same, but no card here has seen it) */
		if (!e->poll_cb || (u8)e->ends == e->copy_ends ||	/* (copied, its poll not noted yet: rb_render_built) */
		    !late_flip_due((u32)timebase(), e->retrace_at, e->built_poll_tb))
			return 0;
		VI_SET_NEXT_FRAME_BUFFER(rd32(state - 4));
		VI_FLUSH();
		for (i = 0x1C; i < 0x28; i += i & 2 ? 6 : 2)	/* (TFBL's two halves, then BFBL's, at 0x24) */
			*(volatile u16 *)(0xCC002000u + i) = *(volatile u16 *)(VI_SHADOW + i);
		if (e->late_flips < 0xFF)
			e->late_flips++;
		if (is == VI_XFB_WAITDONE) {
			e->retrace_none = PUT_UP;
			return 0;
		}
	}
	*(volatile u32 *)prev = VI_XFB_FREE;
	*(volatile u32 *)state = VI_XFB_DISPLAY;
	e->retrace_none = 0;
	if (e->direct_skip) {	/* (level after all: nothing to leave out, direct_track) */
		e->direct_skip = 0;
		*(volatile u32 *)VB_FLAG = 0;
	}
	return 1;
}

/* The OS's handler for the VI's interrupts, with this one's before it (glue.s, vi_shim) */
COLD_PROBE void rb_vi_interrupt(Engine *e, s32 exception, void *context)
{
	TS('V');
	hang_mark(8, *(volatile u16 *)0xCC00202Cu);
#if defined(RB_PROF) && !defined(RB_HOST)
	if (!wp()->dec_hooked)
		prof_on();
#endif
	if ((VI_DI2[0] | VI_DI3[0]) & VI_INT) {
		u32 own[0x2D0 / 4] __attribute__((aligned(8)));
		VI_DI2[0] = VI_DI2[0] & ~VI_INT;
		VI_DI3[0] = VI_DI3[0] & ~VI_INT;
		if (vi_countdown_hold(e)) {
		} else if (e->poll_cb) {
			/* when this frame's pad goes to the kernel, in its own clock: it then wakes in
			 * time for the next one, as the VI's line interrupts keep to the refresh */
			*SCRATCH_WORD(T_POLL_HW) = *(volatile u32 *)0xCD800010u;	/* HW_TIMER */
			OS_CLEAR_CONTEXT(own);
			OS_SET_CURRENT_CONTEXT(own);
			/* Slippi puts off a renewal that comes during a rollback, until the main loop is
			 * back from rendering (PreventPadAlarmDuringRollback.asm). It knows the retrace's by
			 * the caller's address, which this is not: it would run in the middle of the
			 * rollback, so this does what Slippi's check does, and the pad goes out at once. */
			e->in_poll = 1;
			if (e->er_frame && er_pad(e)) {
				/* (renewed early: this read was its pad's) */
			} else if (rd8(rd32(SDA_BASE + OFST_R13_ODB_ADDR) + ODB_ROLLBACK_IS_ACTIVE)) {
				volatile u8 *renew = (volatile u8 *)(rd32(SDA_BASE + OFST_R13_ODB_ADDR) + ODB_SHOULD_FORCE_PAD_RENEW);
				/* (one already put off in this rollback: the two renew once, a refresh lost, which
				 * the kernel makes up, so_exi.c catch_up) */
				if (*renew)
					*SCRATCH_WORD(T_LOST) += 1;
				*renew = 1;
				poll_put_off(e);
				rb_early_pad(e);
			} else {
				((void (*)(u32))e->poll_cb)(0);
			}
			e->in_poll = 0;
			OS_CLEAR_CONTEXT(own);
			OS_SET_CURRENT_CONTEXT(context);
		}
		if (!((VI_DI0[0] | VI_DI0[2]) & VI_INT))
			return;
	}
	vi_retrace(e, exception, context);
}

/* A load or capture has interrupts off for 2-4 ms, and starts when the frame before it is done, so
 * after a slow frame one can reach across the retrace. The frame just drawn then misses it twice
 * over: its finished draw isn't noted, and the retrace isn't handled in the vertical blank. Shown
 * a refresh late, the frame before it twice, and the next frame finds no free buffer. So between
 * pages these two go through, called as the OS would call them, and nothing else does: no alarm,
 * no pad, no thread switch.
 *
 * It can't be seen mid-restore: what they touch (HSD_VIData, VI's and GX's own) isn't in the
 * savestates, or a load would already put it back, at whatever moment it comes. A read's line
 * interrupt waiting too means the poll is due, which can't run in here: then nothing goes through,
 * as the OS's retrace handler would clear that interrupt. */
COLD_PROBE static void video_through(Engine *e)
{
	u32 cause = *PI_CAUSE & *PI_MASK & (PI_VI | PI_PE_TOKEN | PI_PE_FINISH);
	void *context;
	if (!cause || !e->poll_cb || !e->orig_pe)
		return;
	if ((cause & PI_VI) && ((VI_DI2[0] | VI_DI3[0]) & VI_INT))
		cause &= ~PI_VI;
	if (!cause)
		return;
	context = *(void **)OS_CURRENT_CONTEXT;
	OS_DISABLE_SCHEDULER();
	/* (the draw first: this retrace can then put it up) */
	if (cause & PI_PE_TOKEN)
		GX_TOKEN_INTERRUPT_HANDLER(OS_INTERRUPT_PI_PE_TOKEN, context);
	if (cause & PI_PE_FINISH)
		((void (*)(s32, void *))e->orig_pe)(OS_INTERRUPT_PI_PE_FINISH, context);
	if ((cause & PI_VI) && ((VI_DI0[0] | VI_DI0[2]) & VI_INT)) {
		vi_retrace(e, OS_INTERRUPT_PI_VI, context);
	}
	OS_ENABLE_SCHEDULER();
	if (e->video_through < 0xFFFF0000u)
		e->video_through += 0x10000;
	e->vt_count++;
}
#endif

/* A scene's heaps are about to go (heaps_reset.s): the game is over */
COLD void rb_heaps_reset(Engine *e)
{
	if (e->scratch_ok) {
		u32 msr = irq_off();
		lc_off_now();
		fetch64(0);	/* (before the next scene's files are read) */
		/* (the pool goes with its heap, and the savestates with the pool: no capture nor load from here on
		 * (rb_exi). The rest goes on as active until rb_frame sees the game over and reports) */
		if (e->mem1_phys)
			hot_to(e, HOT_M2, HTAB_M2);
		e->mem1_phys = 0;
		e->mem1_n = e->caps = 0;
		if (e->active)
			e->active = 2;
		irq_restore(msr);
	}
#ifndef RB_HOST
	poll_early_off(e);
#endif
}

#if (defined(RB_TRACE) || defined(RB_MARKER)) && !defined(RB_HOST)
#define TR_LOGIC_FRAMES 0x80479D58u
/* What's on screen, from the outside: the frame's number in blocks at the top of its frame
 * buffer, which a capture of the video output can read (tools/sweep/decode_marker.py). */
#define TR_MARK_TOP 32
#define TR_MARK_FOOT 416	/* (again there: another frame's number than the top's is a torn picture) */
#define TR_MARK_LINES 16
#define TR_MARK_LEFT 24	/* in 2-pixel words */
#define TR_MARK_BLOCK 14
#define TR_WHITE 0xEB80EB80u
#define TR_BLACK 0x10801080u

static void tr_marker(u32 idx, u32 frame)
{
	u32 low = frame & 255, gray = low ^ (low >> 1), y, b, x;
	u32 base = 0xC0000000u | (rd32(VI_XFB(idx)) & 0x3FFFFFFFu);
	for (y = 0; y < 2 * TR_MARK_LINES; y++) {
		u32 row = y < TR_MARK_LINES ? TR_MARK_TOP + y : TR_MARK_FOOT + y - TR_MARK_LINES;
		volatile u32 *line = (volatile u32 *)(base + row * 1280 + TR_MARK_LEFT * 4);
		for (b = 0; b < 10; b++) {
			u32 v = b == 0 ? TR_WHITE : b == 1 ? TR_BLACK : gray >> (9 - b) & 1 ? TR_WHITE : TR_BLACK;
			for (x = 0; x < TR_MARK_BLOCK; x++)
				*line++ = v;
		}
	}
}
#endif

/* The GPU's part of a frame, for input_wait's cap through the retrace: from the frame's end (HSD_PerfSetTotalTime,
 * after its copy to a frame buffer was asked for, and after any wait for a free buffer: a hold to the retrace
 * is no part of it) to its drawn. Taken only when the frame drawn is the last one copied and has ended, so a
 * drawn is never matched with another frame's end. */
static void draw_time(Engine *e, u32 kind)
{
	if (kind == 1) {
		e->fb_copied++;
		e->copy_ends = (u8)e->ends;
	} else if (kind == 2 && e->fb_copied != e->fb_drawn) {
		if ((u8)(e->fb_copied - e->fb_drawn) == 1 && (u8)e->ends != e->copy_ends) {
			u32 us = ((u32)timebase() - e->end_tb) / 61, pk = us >> 6 > 255 ? 255 : us >> 6;
			if (us < 2 * FIELD_US) {
				if (pk >= e->draw_peak)
					e->draw_peak = (u8)pk;
				else if (!(e->fb_drawn & 3))
					e->draw_peak--;
			}
		}
		e->fb_drawn++;
	}
}

#ifdef RB_TRACE
/* ---- RB_TRACE: what the player sees and hears ------------------------------------
 *
 * Counters of the game's work say little about the screen. This records, at each
 * refresh, which game frame the VI is given (tagged at its copy to the frame buffer), and
 * what may disturb the player: a retrace handled late (the VI's registers are written
 * while it draws: a flip that takes a refresh more, or tears), sound frames late (the
 * sound engine runs from the AI's interrupt, every 5 ms: late by a block, a block
 * repeats), long stretches with interrupts off. All by refresh number, as a list of
 * events, sent at the game's end; and the player's marks: a D-pad press (which does
 * nothing in a game) at the moment something felt wrong. tools/rollback/trace_view.py
 * reads it. The engine need not be active: a delay based game gets the same record.
 * Test builds only (build_online_boot.py --rollback-trace). */
#define TR_REPEAT 1	/* a refresh with no new frame: b the frame on screen */
#define TR_JUMP 2	/* a new frame, not the next: a how far, b the frame */
#define TR_LAG 3	/* refreshes from a frame's poll to its showing changed: a to what, b the frame */
#define TR_LOAD 4	/* a rollback's load: a its depth, b us with interrupts off */
#define TR_PASS 5	/* a long pass of the main loop: a engine loops in it, b us */
#define TR_LATE 6	/* a retrace long after the last: a the VI's line then (at most 255), b us since the last */
#define TR_AUDIO 7	/* the AI's interrupt late: a the DSP's state, b us since the last */
#define TR_WAIT 8	/* a long wait for a late input: a got it, b us */
#define TR_POLL 9	/* a long poll: b us on the EXI */
#define TR_MARK 10	/* the player's mark: a the D-pad's bits, b the frame polled */
#define TR_CAPTURE 11	/* a long capture: a pages, b us with interrupts off */
#define TR_FRAME 12	/* a frame long from poll to drawn: a poll to copy, in 0.25 ms; b us in all */
#define TR_SECOND 13	/* every 60 refreshes, of the frames drawn: a the longest poll to copy, in 0.25 ms;
			 * b the longest poll to drawn << 16 | their average, in us */
#define TR_FRAME_FROM_US 13500
#define TR_STAMP 15	/* (shared with TR_DISC, whose a is 0) a moment before a repeat: a which (tr_stamp), b us before its retrace */
#define TR_SHIFT 14	/* an idle poll's frame no longer the game's plus what it was: a the new difference, b the frame */
#define TR_DISC 15	/* every 60 refreshes, if any: b the polls in them that found the disc busy */
#define TR_POLLS 0	/* a frame polled twice: the last polls, a flags, b frame << 16 | the game's; then a 0xFF, b saved << 16 | end */
#define TR_STATES 6
#define TR_EVENTS 6900
#define TR_STAMPS 32
#define TR_STAMP_DUMPS 24
#define TR_AX_DSP_READY 0x804D753Cu	/* __AXOutDspReady: 2 at an AI interrupt: the DSP is a frame behind */
#define TR_VI_LINE 0xCC00202Cu		/* VCT: the retrace interrupt comes at the field's last line */
#define TR_XFB_NEXT VI_XFB_NEXT
#define TR_XFB_WAITDONE VI_XFB_WAITDONE

typedef struct {
	u32 on, refresh, last_retrace, last_ai, shown, have_shown;
	u32 pending[4], pending_in, pending_out, skip_done;	/* frames copied, in the GPU's order */
	u32 tag[3];
	s32 off, last_poll;	/* a logic frame's poll: its number + off */
	u32 have_off, last_lag, buttons;
	u32 moved[5];		/* frames shown, by how far on: repeats, 1, 2, 3, other */
	u32 lag[8];		/* frames shown, by refreshes since their poll */
	u32 line[9];		/* retraces, by the VI's line then: 0, 1, 2-3, 4-7, ... 128-255, 256 on */
	u32 audio[7];		/* AI interrupts, by the gap: < 5.5, 6, 7, 8, 10, 15 ms, more */
	u32 audio_behind;	/* with the DSP a frame behind */
	u32 slack[8];		/* frames drawn, by whole ms left to the next refresh; none, 1, ... */
	u32 poll_t, pending_t[4], pending_cpu[4];	/* when a frame's poll came; for those copied: that, and on to the copy */
	u32 cost[20];		/* frames drawn, by whole ms from their poll: 0..18, more */
	u32 sec_cpu, sec_max, sec_sum, sec_n, sec_disc;
	u32 st[TR_STATES][3], st_n;	/* the last polls: frame << 16 | the game's frame; saved << 16 | end; flags */
	u32 st_lr[TR_STATES], awaiting_read;	/* who called; a 0xB0 written, its answer not read yet */
	u32 n, lost;
	u32 poll_at[256];
	u32 poll_tb[256];	/* when each poll came */
	u32 screen[20];	/* frames by ms from their poll to the refresh that showed them, 14..33 */
	u32 stamp_n, stamp_kind[TR_STAMPS], stamp_tb[TR_STAMPS], dumps, dumped_at;	/* (before ev: tr_start clears up to it) the last moments, for a repeat */
	u32 ev[TR_EVENTS][2];
} Trace;
typedef char trace_fits[sizeof(Trace) <= 0x10000 ? 1 : -1];	/* T_TRACE */

static volatile Trace *tr(void)
{
	return (volatile Trace *)(0xD0000000u | (RB_SCRATCH + T_TRACE));
}

static void tr_off(void)
{
	tr()->on = 0;
}

static void tr_event(u32 kind, u32 a, u32 b)
{
	volatile Trace *t = tr();
	u32 msr = irq_off();
	if (t->on) {
		if (t->n < TR_EVENTS) {
			t->ev[t->n][0] = (t->refresh << 12) | (kind << 8) | (a & 0xFF);
			t->ev[t->n][1] = b;
			t->n++;
		} else {
			t->lost++;
		}
	}
	irq_restore(msr);
}

static u32 tr_log2(u32 v)
{
	u32 k = 0;
	while (v && k < 8) {
		v >>= 1;
		k++;
	}
	return k;
}

static void tr_start(void)
{
	volatile Trace *t = tr();
	u32 i, *p = (u32 *)t;	/* (uncached: whole words) */
	u32 inflight = 0;
	t->on = 0;
	for (i = 0; i < (__builtin_offsetof(Trace, ev)) / 4; i++)
		((volatile u32 *)p)[i] = 0;
	for (i = 0; i < 3; i++)
		inflight += rd32(VI_XFB(i) + 4) == TR_XFB_WAITDONE;
	t->skip_done = inflight;
	t->last_poll = -1000;
	t->last_retrace = t->last_ai = (u32)timebase();
	t->on = 1;
}

/* 'R'etrace, 'I' the pad's interrupt, 'P'oll, 'S'tart of a pass, 'E'nd, 'L'oad, 'l' done, 'C'apture, 'c' done,
 * 'X' the copy, 'D' drawn, 'H' a retrace holding a frame */
static void tr_stamp(u32 kind)
{
	volatile Trace *t = tr();
	u32 i = t->stamp_n++ % TR_STAMPS;
	t->stamp_kind[i] = kind;
	t->stamp_tb[i] = (u32)timebase();
}

static void tr_retrace(Engine *e)
{
	volatile Trace *t = tr();
	u32 now, gap, line, i;
	if (!t->on)
		return;
	now = (u32)timebase();
	gap = (now - t->last_retrace) / 61;
	t->last_retrace = now;
	t->refresh++;
	tr_stamp('R');
	line = *(volatile u16 *)TR_VI_LINE & 0x7FF;
	{	/* lines past the retrace's own: two a frame, at DI0's line and after the last (480i; 480p's are at 526 and 1) */
		u32 at = VI_DI0[0] & 0x7FF;
		if (at < 300 && line >= at * 2 - 1)
			line -= at * 2 - 1;
		else if (line >= at)
			line -= at;
	}
	t->line[tr_log2(line)]++;
	if (gap > 18500 || line >= 16)	/* (16 lines: past the vertical blank in 480i) */
		tr_event(TR_LATE, line > 255 ? 255 : line, gap);
	if (line >= 20) {
		if (t->dumps < TR_STAMP_DUMPS) {
			u32 n = t->stamp_n < 20 ? t->stamp_n : 20, k;
			t->dumps++;
			for (k = 0; k < n; k++) {
				u32 at = (t->stamp_n - n + k) % TR_STAMPS;
				tr_event(TR_STAMP, t->stamp_kind[at], (now - t->stamp_tb[at]) / 61);
			}
		}
	}
	if (t->refresh % 60 == 0) {
		tr_event(TR_SECOND, t->sec_cpu > 255 ? 255 : t->sec_cpu,
			 (t->sec_max > 0xFFFF ? 0xFFFF : t->sec_max) << 16 | (t->sec_n ? t->sec_sum / t->sec_n : 0));
		if (t->sec_disc)
			tr_event(TR_DISC, 0, t->sec_disc);
		t->sec_cpu = t->sec_max = t->sec_sum = t->sec_n = t->sec_disc = 0;
	}
	for (i = 0; i < 3; i++)
		if (rd32(VI_XFB(i) + 4) == TR_XFB_NEXT)
			break;
	if (i == 3) {
		t->moved[0]++;
		if (t->have_shown) {	/* a: why, the buffers' states and what the game was doing */
			tr_event(TR_REPEAT, rd32(VI_XFB(0) + 4) << 4 | rd32(VI_XFB(1) + 4),
				t->shown | ((e->video_through & VI_HELD) != 0) << 16 | (e->busy != 0) << 17 |
				(u32)rd8(PAD_QUEUE_COUNT) << 19);
			if (t->dumps < TR_STAMP_DUMPS && t->refresh - t->dumped_at > 60) {
				u32 n = t->stamp_n < TR_STAMPS ? t->stamp_n : TR_STAMPS, k;
				t->dumps++;
				t->dumped_at = t->refresh;
				for (k = 0; k < n; k++) {
					u32 at = (t->stamp_n - n + k) % TR_STAMPS;
					tr_event(TR_STAMP, t->stamp_kind[at], (now - t->stamp_tb[at]) / 61);
				}
			}
		}
		return;
	}
	{
		u32 f = t->tag[i];
		s32 d = (s32)(f - t->shown);
		if (t->have_shown) {
			t->moved[d >= 1 && d <= 3 ? d : 4]++;
			if (d != 1)
				tr_event(TR_JUMP, (u32)d, f);
		}
		t->shown = f;
		t->have_shown = 1;
		if (t->have_off) {
			u32 ms = (now - t->poll_tb[(f + (u32)t->off) & 255]) / 61 / 1000;
			u32 lag = t->refresh - t->poll_at[(f + (u32)t->off) & 255];
			t->screen[ms < 14 ? 0 : ms > 33 ? 19 : ms - 14]++;
			t->lag[lag > 7 ? 7 : lag]++;
			if (lag != t->last_lag) {
				tr_event(TR_LAG, lag, f);
				t->last_lag = lag;
			}
		}
	}
}

static void tr_copy(void)
{
	volatile Trace *t = tr();
	if (t->on) {
		u32 i = t->pending_in++ & 3;
		t->pending[i] = rd32(TR_LOGIC_FRAMES);
		t->pending_t[i] = t->poll_t;
		t->pending_cpu[i] = ((u32)timebase() - t->poll_t) / 61;
		tr_stamp('X');
	}
}

static void tr_drawn(u32 idx)
{
	volatile Trace *t = tr();
	u32 used;
	if (!t->on || idx > 2)
		return;
	tr_stamp('D');
	if (t->skip_done) {
		t->skip_done--;
		return;
	}
	{
		u32 i = t->pending_out++ & 3;
		u32 total = ((u32)timebase() - t->pending_t[i]) / 61;
		u32 cpu = t->pending_cpu[i] / 250;
		t->tag[idx] = t->pending[i];
		tr_marker(idx, t->pending[i]);
		t->cost[total / 1000 > 19 ? 19 : total / 1000]++;
		if (cpu > t->sec_cpu)
			t->sec_cpu = cpu;
		if (total > t->sec_max)
			t->sec_max = total;
		t->sec_sum += total;
		t->sec_n++;
		if (total > TR_FRAME_FROM_US)
			tr_event(TR_FRAME, cpu > 255 ? 255 : cpu, total);
	}
	used = ((u32)timebase() - t->last_retrace) / 61;
	used = used >= 16683 ? 0 : (16683 - used) / 1000 + 1;
	t->slack[used > 7 ? 7 : used]++;
}

static void tr_ai(void)
{
	volatile Trace *t = tr();
	u32 now, gap, ready;
	if (!t->on)
		return;
	now = (u32)timebase();
	gap = (now - t->last_ai) / 61;
	t->last_ai = now;
	tr_stamp('A');
	ready = rd32(TR_AX_DSP_READY);
	t->audio[gap < 5500 ? 0 : gap < 6000 ? 1 : gap < 7000 ? 2 : gap < 8000 ? 3 : gap < 10000 ? 4 : gap < 15000 ? 5 : 6]++;
	t->audio_behind += ready == 2;
	if (gap >= 10000 || ready == 2)	/* (10 ms: a whole block late) */
		tr_event(TR_AUDIO, ready, gap);
}

static void tr_poll(Engine *e, const u8 *b0)
{
	volatile Trace *t = tr();
	s32 frame = (s32)be32(b0 + TXB_FRAME);
	u32 dpad = b0[TXB_PAD + 1] & 0x0F;
	int repeated;
	if (!t->on)
		return;
	repeated = frame == t->last_poll;
	if (frame > t->last_poll) {
		t->last_poll = frame;
		t->poll_at[(u32)frame & 255] = t->refresh;
		t->poll_tb[(u32)frame & 255] = (u32)timebase();
		t->poll_t = (u32)timebase();
	}
	if (DVDGetDriveStatus() != 0)
		t->sec_disc++;
	if (frame > 120) {
		u32 odb = rd32(SDA_BASE + OFST_R13_ODB_ADDR), k = t->st_n++ % TR_STATES, i;
		t->st[k][0] = (u32)frame << 16 | (rd32(0x80479D60u) & 0xFFFF);
		t->st[k][1] = rd32(odb + ODB_SAVESTATE_FRAME) << 16 | (rd32(odb + ODB_ROLLBACK_END_FRAME) & 0xFFFF);
		t->st[k][2] = rd8(odb + ODB_ROLLBACK_IS_ACTIVE) | rd8(odb + ODB_ROLLBACK_SHOULD_LOAD_STATE) << 1 |
			(e->busy ? 4 : 0) | rd8(PAD_QUEUE_COUNT) << 4;
		{
			u32 m = irq_off();
			irq_restore(m);
			if (m & MSR_EE)
				t->st[k][2] |= 8;
		}
		if (t->awaiting_read)
			t->st[k][2] |= 0x80;
		t->st_lr[k] = (u32)__builtin_return_address(0);
		if (repeated) {	/* a frame polled twice: the polls up to this one */
			for (i = 0; i < TR_STATES; i++) {
				u32 j = (t->st_n + i) % TR_STATES;
				tr_event(TR_POLLS, t->st[j][2], t->st[j][0]);
				tr_event(TR_POLLS, 0xFF, t->st[j][1]);
			}
		}
	}
	if (frame > 120 && !e->busy && !rd8(PAD_QUEUE_COUNT)) {
		s32 off = frame - (s32)rd32(TR_LOGIC_FRAMES) - 1;
		if (t->have_off && off != t->off)
			tr_event(TR_SHIFT, (u32)off, (u32)frame);
		t->off = off;
		t->have_off = 1;
	}
	if (dpad && !t->buttons)
		tr_event(TR_MARK, dpad, (u32)frame);
	t->buttons = dpad;
}

/* Called from trace_hook.s, at engine + 0x308: 0 the retrace's start, 1 a copy to a frame
 * buffer (HSD_VICopyXFBAsync), 2 one drawn (HSD_VIDrawDoneXFB), 3 the AI's interrupt, 4 and 5 an audio
 * frame's work, its start and nearly its end */
COLD_PROBE void rb_trace_hook(Engine *e, u32 kind, u32 arg)
{
	(void)e;
	if (kind == 0)
		tr_retrace(e);
	else if (kind == 1)
		tr_copy();
	else if (kind == 2)
		tr_drawn((arg - VI_XFB(0)) / 0x60);
	else if (kind == 3)
		tr_ai();
}

static void tr_say(void)
{
	u64 t0 = timebase();
	say();
	while (timebase() - t0 < 12 * 60750)	/* the kernel's log goes out a line or so at a time */
		;
}

static void tr_list(u32 name, const volatile u32 *v, u32 n)
{
	u32 i;
	out_rb('T' << 8);
	put4(name);
	out_b();
	for (i = 0; i < n; i++) {
		if (i)
			put_su(' ', v[i]);
	}
	tr_say();
}

/* The game is over: the record goes to the log */
static void tr_report(void)
{
	volatile Trace *t = tr();
	u32 i = 0, n = t->n;
	u32 head[3];
	t->on = 0;
	head[0] = t->refresh;
	head[1] = n;
	head[2] = t->lost;
	tr_list(C4('h', 'e', 'a', 'd'), head, 3);
	tr_list(C4('m', 'o', 'v', 'e'), t->moved, 5);
	tr_list(C4('l', 'a', 'g', ' '), t->lag, 8);
	tr_list(C4('l', 'i', 'n', 'e'), t->line, 9);
	tr_list(C4('a', 'u', 'd', 'i'), t->audio, 7);
	head[0] = t->audio_behind;
	tr_list(C4('b', 'e', 'h', 'i'), head, 1);
	tr_list(C4('s', 'l', 'a', 'c'), t->slack, 8);
	tr_list(C4('c', 'o', 's', 't'), t->cost, 20);
	tr_list(C4('s', 'c', 'r', 'n'), t->screen, 20);
	while (i < n) {
		u32 k;
		out_rb('E' << 8);
		for (k = 0; k < 2 && i < n; k++, i++) {
			put_sx(' ', t->ev[i][0]);
			put_x(t->ev[i][1]);
		}
		out_b();
		for (k = 0; k < 3 && i < n; k++, i++) {
			put_sx(' ', t->ev[i][0]);
			put_x(t->ev[i][1]);
		}
		tr_say();
	}
}
#else
/* (RB_MARKER, build_online_boot.py --rollback-marker: only the frame's number on the picture, in the
 * engine a player has, for a capture of the video output. The trace build no longer fits the codes'
 * region, and its engine is built for size.) */
COLD_PROBE void rb_trace_hook(Engine *e, u32 kind, u32 arg)
{
	draw_time(e, kind);
#ifndef RB_HOST
#ifdef RB_MARKER
	u32 flipped = 0, over = ~0u;
	if (kind == 2 && e->retrace_none && e->retrace_at - e->built_poll_tb - FIELD_TICKS < 0x40000000u)
		over = ((u32)timebase() - e->retrace_at) / 61;
	/* (a frame put up late is shown by the retrace before: in the count below as if drawn before it) */
	flipped = kind == 2 && late_flip(e, arg);
	if (kind == 4)
		late_flip(e, 0);
#else
	if (kind == 2 || kind == 4)
		late_flip(e, kind == 2 ? arg : 0);
#endif
#endif
#if defined(RB_MARKER) && !defined(RB_HOST)
	u32 *q = t32(T_PROF);	/* (the trace's place: 4 frames copied and not yet drawn, how many in, out) */
	if (!e->active || !e->scratch_ok)
		return;
	if (kind == 1) {
		u32 i = q[4]++ & 3;
		q[i] = rd32(TR_LOGIC_FRAMES);	/* as tr_copy: the frame a copy to a frame buffer holds */
		q[20 + i] = (u32)timebase();	/* (and when the copy was asked for, the CPU's part done; its drawn: q[24 + i]) */
	} else if (kind == 2 && q[5] != q[4]) {
		q[24 + (q[5] & 3)] = (u32)timebase();
		/* Exactly what the screen got, at every new frame (the card samples one field in two): the
		 * refreshes the frame before stayed up (more than 1: shown again) and how far the frame moved
		 * on (more than 1: frames never shown). q[6] the retrace and q[7] the frame of the last one,
		 * q[11] frames shown this game; q[8], q[9] held and skipped in the first 300, q[10], q[12]
		 * after; q[13] the first of those after (frames shown). The report's "rb sh". */
		u32 f = q[q[5]++ & 3], rc = rd32(RETRACE_COUNT) - flipped, g = rc - q[6], d = f - q[7], late = q[11] >= 300;
#ifdef RB_EV
		u32 line = *VI_LINE & 0x7FF;
#endif
		tr_marker((arg - VI_XFB(0)) / 0x60, f);
		if (late && over != ~0u)	/* (a retrace had none and this frame was for it: how late it was drawn, "rb fl") */
			q[140 + (over / 250 > 15 ? 15 : over / 250)]++;
		if (q[11]++ && g < 60 && d < 60) {
			if (g > 1)
				q[late ? 10 : 8] += g - 1;
			if (d > 1)
				q[late ? 12 : 9] += d - 1;
			if (!late && e->game_frames >= 83 && (g > 1 || d > 1)) {	/* (from the game's frame 84: "rb ss") */
				q[17] += g > 1 ? g - 1 : 0;
				q[18] += d > 1 ? d - 1 : 0;
			}
			if (late && (g > 1 || d > 1) && !q[13])
				q[13] = q[11];
#ifdef RB_EV
			if (late && (g > 1 || d > 1) && q[16] < 6) {	/* (each, with the last 4 passes: "rb ev") */
				u32 *r = q + 256 + q[16]++ * 20, i;
				r[0] = e->game_frames;
				r[1] = g << 16 | d;
				r[2] = line << 16 | (f & 0xFFFF);	/* (f: the logic frame now shown, to find its pass) */
				for (i = 0; i < 8; i++)
					r[3 + i] = q[32 + ((q[14] * 2 + i) & 7)];
				for (i = 0; i < 4; i++) {	/* the 4 frames copied last, slot order: frame << 16 | its copy, and its
								 * drawn << 16, in 4 us from the last retrace (signed; 0x7FFF: not drawn) */
					s32 c = (s32)(q[20 + i] - e->last_retrace_tb) / 244, w = (s32)(q[24 + i] - e->last_retrace_tb) / 244;
					r[12 + 2 * i] = q[i] << 16 | (u16)c;
					r[13 + 2 * i] = (u32)(u16)((s32)(q[24 + i] - q[20 + i]) < 0 ? 0x7FFF : w) << 16 | (q[5] & 3) << 8 | (q[4] & 3);
				}
				{	/* the pass running now, not yet in the 4: its loops, where it started, its us so far */
					s32 ds = (s32)(e->pass_start - e->last_retrace_tb) / 61;
					u32 so_far = (u32)((u32)timebase() - e->pass_start) / 61;
					r[11] = e->pass_loops << 24 | (u32)((ds % FIELD_US + FIELD_US) % FIELD_US) >> 7 << 16 |
						(so_far > 0xFFFF ? 0xFFFF : so_far);
				}
			}
#endif
		}
		q[6] = rc;
		q[7] = f;
	}
#endif
}
#endif

/* 1: handled here (0xB1 capture, 0xB2 load, replay data, the 0xB0's answer); 0: on to Slippi's function */
#if defined(RB_FS) && !defined(RB_HOST)
/* "rb fs" (a marker build with --rollback-fs): does a load give the fighters back the state their frame started with?
 * The shield-SDI desyncs (FINDINGS, b105, b114, b118) take the step when the frame the stick moved in
 * and the next run in one pass, and lose it when the next frame starts after a load or a pass's
 * boundary, with Dolphin's inputs. So at each loop's start the engine keeps 32 words of each fighter
 * (ports 1 and 2, each with its second, Nana): its action, x, the input block 0x620 to 0x684 (the
 * sticks and their history, the buttons, the stick timers SDI reads), the hitlag left, and the flag
 * words 0x2218, 0x221C and 0x2224. A load is then checked against the newest start of the frame it
 * gives back ("ok"), or failing that the one before it, an older timeline ("stale"), or neither
 * ("other"); and each capture against the start of the frame it was taken in. The first 8
 * differences are kept: which words, and their two values. */
#define T_FS 0x40000u
#ifndef RB_MARKER
#error "rb fs is a marker build's"
#endif
#if defined(RB_TRACE) || defined(RB_VERIFY_DEEP) || defined(RB_CENSUS) || defined(RB_HWTEST)
#error "rb fs takes T_TRACE's place"
#endif
#define FS_W 32
#define FS_SLOTS 32
#define FS_SLOT (8 + 2 * 4 * FS_W * 4)	/* bytes: two tags, then the newest and the older start */
#define FS_RING (T_FS + 0x800)
/* (the words: no table, the engine's code takes no .rodata) */
static u32 fs_off(u32 i)
{
	return i == 0 ? 0x10 : i == 1 ? 0xB0 : i < 28 ? 0x620 + (i - 2) * 4 : i == 28 ? 0x195C : 0x2218 + (i - 29) * 4;
}
static u32 fs_fighter(u32 k)
{
	u32 g = rd32(0x80453080u + (k >> 1) * 0xE90 + 0xB0 + (k & 1) * 4);
	if (g < 0x80000000u || g >= 0x81800000u)
		return 0;
	g = rd32(g + 0x2C);
	return g >= 0x80000000u && g < 0x81800000u ? g : 0;
}
static void fs_snap(u32 *dst)
{
	u32 k, i;
	for (k = 0; k < 4; k++) {
		u32 f = fs_fighter(k);
		for (i = 0; i < FS_W; i++)
			dst[k * FS_W + i] = f ? rd32(f + fs_off(i)) : 0;
	}
}
/* 1 if the same; else keeps the difference (the first 8, and each fighter's words that differed) */
static int fs_same(u32 kind, u32 frame, s32 slippi, const u32 *now, const u32 *was)
{
	u32 *h = t32(T_FS), k, i, same = 1;
	for (k = 0; k < 4; k++) {
		u32 m = 0, i1 = 99, i2 = 99;
		for (i = 0; i < FS_W; i++)
			if (now[k * FS_W + i] != was[k * FS_W + i]) {
				m |= 1u << i;
				if (i1 == 99)
					i1 = i;
				else if (i2 == 99)
					i2 = i;
			}
		if (!m)
			continue;
		same = 0;
		h[16 + kind * 4 + k] |= m;
		if (h[6] < 8) {
			u32 *r = h + 32 + h[6]++ * 8;
			r[0] = kind << 28 | k << 24 | (frame & 0xFFFFFF);
			r[1] = m;
			r[2] = i1 << 8 | (i2 == 99 ? 0xFF : i2);
			r[3] = was[k * FS_W + i1];
			r[4] = now[k * FS_W + i1];
			r[5] = i2 == 99 ? 0 : was[k * FS_W + i2];
			r[6] = i2 == 99 ? 0 : now[k * FS_W + i2];
			r[7] = (u32)slippi;
		}
	}
	return same;
}
static u8 *fs_slot(u32 frame) { return t8(FS_RING) + (frame % FS_SLOTS) * FS_SLOT; }
/* "rb fu": UCF's ring (codeset_bounds) checked the same way, by a sum of its 48 bytes kept with each
 * frame's start: a load's ring against its frame's newest start (ok), the older timeline's (stale) or
 * neither (other). "rb fk": which of the codeset's 512-byte chunks (the ring left out) change in play,
 * one chunk summed a loop, so every code that keeps data in itself and writes it in a game is seen. */
#define FS_UCF (T_FS + 0xB000)	/* per slot: the ring's sum at the newest start, at the older */
#define FS_CK (T_FS + 0xB100)	/* each chunk's last sum, then (FS_CHUNKS on) its changes in play */
#define FS_CHUNK 512u
#define FS_CHUNKS 192u
static u32 fs_sum(u32 a, u32 n, u32 lo, u32 hi)
{
	u32 s = 0, i;
	for (i = 0; i < n; i += 4)
		if (a + i < lo || a + i >= hi)
			s = (s << 5 | s >> 27) ^ rd32(a + i);
	return s;
}
/* "rb fr": at each loop's start, each fighter in a shield's hitlag (GuardSetOff, 0xB5): the words SDI
 * reads, the last 256 kept (FS_REC); with the loop's kind, to read a desync's frame against Dolphin's */
#define FS_REC (T_FS + 0x9000)
/* at a loop's start: this frame's start, the one before it kept as the older timeline */
static void fs_loop(Engine *e)
{
	u32 frame = rd32(TR_LOGIC_FRAMES), *tag = (u32 *)fs_slot(frame), *nw = tag + 2, *old = nw + 4 * FS_W, i;
	if (tag[0] == frame) {
		for (i = 0; i < 4 * FS_W; i++)
			old[i] = nw[i];
		tag[1] = frame;
	} else {
		tag[1] = 0xFFFFFFFFu;
	}
	fs_snap(nw);
	if (e->ucf_ring) {
		u32 *u = t32(FS_UCF) + (frame % FS_SLOTS) * 2;
		u[1] = tag[1] == frame ? u[0] : 0;
		u[0] = fs_sum(e->ucf_ring, UCF_RING_LEN, 0, 0);
	}
	tag[0] = frame;
	if (e->codeset_lo) {
		u32 *h = t32(T_FS), *ck = t32(FS_CK), n = (e->codeset_hi - e->codeset_lo + FS_CHUNK - 1) / FS_CHUNK, c, a, s;
		if (n > FS_CHUNKS)
			n = FS_CHUNKS;
		c = h[100] % n;
		a = e->codeset_lo + c * FS_CHUNK;
		s = fs_sum(a, a + FS_CHUNK > e->codeset_hi ? e->codeset_hi - a : FS_CHUNK, e->ucf_ring, e->ucf_ring + (e->ucf_ring ? UCF_RING_LEN : 0));
		if (h[100] >= n && ck[c] != s && e->game_frames > 300)
			ck[FS_CHUNKS + c]++;
		ck[c] = s;
		h[100]++;
	}
	{
		u32 *h = t32(T_FS), k, kind = h[9] | (e->pass_loops && e->ends == e->last_ends) << 1;
		h[9] = 0;
		for (k = 0; k < 4; k++) {
			const u32 *w = nw + k * FS_W;
			if (w[0] != 0xB5)
				continue;
			{
				u32 *r = t32(FS_REC) + (h[8]++ & 255) * 8;
				/* frame, fighter << 4 | kind (1 a load before it, 2 inside a pass); x; the sticks' x;
				 * the timers 670-673; flags 2218 (0x221A: allow_sdi) */
				r[0] = frame;
				r[1] = k << 4 | kind;
				r[2] = w[1];
				r[3] = w[2];
				r[4] = w[4];
				r[5] = w[6];
				r[6] = w[22];
				r[7] = w[29];
			}
		}
	}
}
/* what = 0 a capture of Slippi's frame `slippi`, 1 a load of it (after the load) */
static void fs_check(Engine *e, u32 what, s32 slippi)
{
	u32 frame = rd32(TR_LOGIC_FRAMES), *h = t32(T_FS), *tag = (u32 *)fs_slot(frame), *nw = tag + 2, *now = t32(T_FS + 0x400);
	fs_snap(now);
	if (e->ucf_ring) {	/* ("rb fu": h[101] ok, 102 stale, 103 other, 104 none kept, 105 captures differing) */
		u32 *u = t32(FS_UCF) + (frame % FS_SLOTS) * 2, s = fs_sum(e->ucf_ring, UCF_RING_LEN, 0, 0);
		if (tag[0] != frame)
			h[104]++;
		else if (!what)
			h[105] += s != u[0];
		else
			h[s == u[0] ? 101 : tag[1] == frame && s == u[1] ? 102 : 103]++;
	}
	h[13 + what] = (u32)(slippi - (s32)frame);
	if (what)
		h[9] = 1;	/* (the next loop's start comes after a load) */
	if (tag[0] != frame) {
		h[what ? 3 : 5]++;	/* (no start of that frame kept) */
	} else if (!what) {
		h[fs_same(0, frame, slippi, now, nw) ? 4 : 7]++;
	} else if (fs_same(3, frame, slippi, now, nw)) {
		h[0]++;
	} else {
		/* (the newest start is not it: the older one?) */
		u32 *old = nw + 4 * FS_W, k, eq = tag[1] == frame;
		for (k = 0; eq && k < 4 * FS_W; k++)
			eq = now[k] == old[k];
		h[eq ? 1 : 2]++;
		if (eq && h[6] && (h[32 + (h[6] - 1) * 8] & 0xFFFFFF) == (frame & 0xFFFFFF))
			h[32 + (h[6] - 1) * 8] = (h[32 + (h[6] - 1) * 8] & 0x0FFFFFFF) | 1u << 28;	/* (kind 1: stale) */
	}
}
static void fs_reset(void)
{
	u32 i, *h = t32(T_FS);
	for (i = 0; i < 0x100; i++)
		h[i] = 0;
	for (i = 0; i < 2 * FS_CHUNKS; i++)
		t32(FS_CK)[i] = 0;
	for (i = 0; i < FS_SLOTS; i++)
		((u32 *)fs_slot(i))[0] = ((u32 *)fs_slot(i))[1] = 0xFFFFFFFFu;
}
#endif

int rb_exi(Engine *e, u8 *buf, int len, int mode)
{
#ifndef RB_HOST
	/* Most of the engine's start-of-frame runs with interrupts off (StartEngineLoop.asm), in EXI
	 * calls and between them. (Not from a poll's interrupt: the handler is what's running.) */
	if (!e->in_poll) {
		u32 m = irq_off();
		if (!(m & MSR_EE))
			video_through(e);
		irq_restore(m);
	}
#endif
#ifdef RB_TRACE
	if (mode == 1 && buf[0] == 0xB0) {
		tr_poll(e, buf);
		tr()->awaiting_read = 1;
	} else if (mode == 0) {
		tr()->awaiting_read = 0;
	}
	if (!e->active && mode == 1 && buf[0] == 0xB0) {	/* (delay based: its polls timed as well) */
		u64 t0 = timebase();
		((void (*)(u8 *, int, int))e->orig_exi)(buf, len, mode);
		if (timebase() - t0 > 2000 * 61)
			TR(9, 0, (u32)(timebase() - t0) / 61);
		return 1;
	}
#endif
	if (mode != 1 || len != 33 || (buf[0] != 0xB1 && buf[0] != 0xB2) || !e->active) {
#ifndef RB_HOST
		if (e->active) {
			u64 t0;
			int k = mode != 1 ? 1 : buf[0] == 0xB0 || buf[0] == 0xE0 ? 0 : 2;
			if (mode == 1 && buf[0] >= 0x35 && buf[0] <= 0x3F && len <= 0x4000) {
				replay_queue(e, buf, (u32)len);
				return 1;
			}
			if (mode == 1 && buf[0] == 0xB0) {
				TS('P');
				e->poll_prev_tb = e->poll_tb;
				e->poll_tb = (u32)timebase();
				poll_count(e);
				{	/* The raw pad queue (HSD_PadInit(5, ..., type 0)): a push into a full one drops its oldest entry,
					 * a pad already sent, and every pad after it is played a frame early (Multishine's pad
					 * queue guard; counted here first). */
					u8 q = rd8(PAD_QUEUE_COUNT);
					if (q > e->pq_max)
						e->pq_max = q;
					if (q >= rd8(PAD_QUEUE_NUM) && e->pq_full < 0xFF)
						e->pq_full++;
				}
				{
					s32 frame = (s32)be32(buf + TXB_FRAME);
					int off = frame != e->er_frame && er_put_off(e, frame);
					input_wait(e, buf);
					if (off)
						buf[TXB_DELAY] |= ER_OFF;
				}
				e->busy = 1;	/* until this poll's frame is done */
				if ((s32)be32(buf + TXB_FRAME) == e->er_frame && e->er_frame) {
					e->er_sent = 2;	/* (its answer: below, at the read that follows) */
#ifdef RB_NEXT
					e->er_rng = buf[TXB_PAD + PAD_RNG_BITS];
#endif
					buf[TXB_DELAY] |= ER_MARK;	/* (back as it was below: nothing reads it after) */
				}
			}
			t0 = timebase();
			{
				s32 polled = mode == 1 ? 0 : e->poll_frame;
				if (mode == 1 || !answer_ready(e, buf, len))
					((void (*)(u8 *, int, int))e->orig_exi)(buf, len, mode);
#ifdef RB_NEXT
				refresh_answer(e, polled);
#endif
			}
			if (mode == 1 && buf[0] == 0xB0)
				buf[TXB_DELAY] &= ~(ER_MARK | ER_OFF);
			/* An early renewal's 0xB0 answered with a skip (the opponent's inputs at the rollback limit): the
			 * game polls the frame again, so er_pad must not put a pad in nor send one. It would write the
			 * slot before the delay buffer's index, the frame before's pad that this frame plays, and its
			 * 0xE0 would reach the kernel as a pad sent ahead for the frame: two pads for one frame, the
			 * opponent's not the game's (b154 sp46s60, "PAD SENT AHEAD IS WRONG: for frame 4779, this is
			 * frame 4779"; b160, the last polls: 0xB0 answer 0x12, then a lone 0xE0). */
			if (mode != 1 && e->er_sent == 2) {
				e->er_sent = buf[0] == ER_RESP_SKIP ? 0 : 1;
			}
			if (mode == 1 && buf[0] == 0xB0)
				e->poll_frame = (s32)be32(buf + TXB_FRAME);
			e->exi_n[k]++;
			e->exi_us[k] += (u32)(timebase() - t0) / 61;
			if (k == 0 && timebase() - t0 > 2000 * 61)
				TR(9, 0, (u32)(timebase() - t0) / 61);
			return 1;
		}
#endif
		return 0;
	}
	if (e->active != 1)	/* (the game's heaps are gone: rb_heaps_reset) */
		return 1;
	if (DVDGetDriveStatus() != 0)
		e->disc_busy++;	/* (fine: the I/O drivers are not rewound) */
	note_event(buf[0] == 0xB1 ? EV_CAPTURE : EV_LOAD, (s32)be32(buf + 1));
	if (buf[0] == 0xB1) {
		TS('C');
		tr_vi_state(0xF7);
#if defined(RB_WALK) && !defined(RB_HOST) && !defined(RB_DIRECT_LOG)	/* (beside the probe: after a load and at a frame's end) */
		walk_check(e, 2, be32(buf + 1));
#endif
#if defined(RB_FS) && !defined(RB_HOST)
		fs_check(e, 0, (s32)be32(buf + 1));
#endif
		capture(e, (s32)be32(buf + 1));
		TS('c');
#ifndef RB_HOST
		{
			/* the frame a rollback just asked for, and it had not run yet: the race
			 * of so_gct_fix_capture_check (so_files.h), each time counted */
			u32 odb = rd32(SDA_BASE + OFST_R13_ODB_ADDR);
			s32 frame = (s32)be32(buf + 1);
			if (rd8(odb + ODB_ROLLBACK_SHOULD_LOAD_STATE) && !rd8(odb + ODB_STABLE_ROLLBACK_IS_ACTIVE) &&
			    frame == (s32)rd32(odb + ODB_SAVESTATE_FRAME) && frame == (s32)rd32(odb + ODB_STABLE_FINALIZED_FRAME)) {
				e->saved_late++;
				note_event(EV_SAVED_LATE, frame);
			}
		}
#endif
	} else {
		u32 depth;
		TS('L');
		tr_vi_state(0xF5);
		depth = load(e, (s32)be32(buf + 1), buf + 5);
#if defined(RB_FS) && !defined(RB_HOST)
		fs_check(e, 1, (s32)be32(buf + 1));
#endif
#if defined(RB_WALK) && !defined(RB_HOST)
		walk_check(e, 1, be32(buf + 1));
#endif
		TS('l');
		tr_vi_state(0xF6);
		e->poll_loaded = depth >= 2 ? 2 : 1;	/* (2: a rollback of 2 frames or more; load's depth, by its end frame) */
#ifndef RB_HOST
		direct_after_load(e);
#endif
	}
	return 1;
}

#ifndef RB_HOST
/* Slippi's FN_LoadSavestate asserts (b 0: a frozen console) when it has no
 * savestate of the frame asked for. Here it is checked first (load_shim). A
 * frame lost can only end the game: this says so to the kernel, with what the log
 * needs, and the kernel disconnects; meanwhile the game gets the nearest
 * savestate, to run on until then. args: FN_LoadSavestate's r3, r4, r5. */
COLD u32 rb_load_check(Engine *e, u32 *args)
{
	u32 sscb = args[2], odb = rd32(SDA_BASE + OFST_R13_ODB_ADDR), i;
	s32 frame = (s32)args[1], near = -1, best = -1;
	for (i = 0; i < ROLLBACK_MAX_FRAME_COUNT; i++) {
		s32 f = (s32)rd32(sscb + SSCB_SSDB_START + i * SSDB_SIZE + SSDB_FRAME);
		if (f == frame)
			return e->orig_load;
		if (f > best)
			best = f;
		if (f < frame && f > near)
			near = f;
	}
	if (near < 0)
		near = best;
	note_event(EV_LOST, frame);
	out_rb('L' << 8);
	put4(C4('O', 'S', 'T', ' '));
	put_u((u32)frame);
	put_su(' ', rd32(0x80479D60u));
	put_su(' ', rd32(odb + ODB_FRAME));
	put_su(' ', rd32(odb + ODB_FINALIZED_FRAME));
	put_su(' ', rd32(odb + ODB_STABLE_FINALIZED_FRAME));
	out_b();
	put_u(rd8(sscb + SSCB_WRITE_INDEX));
	for (i = 0; i < ROLLBACK_MAX_FRAME_COUNT; i++)
		put_su(' ', rd32(sscb + SSCB_SSDB_START + i * SSDB_SIZE + SSDB_FRAME));
	say();
	out_rb('o' << 8);
	put4(C4('d', 'b', ' ', ' '));
	put_u(rd32(odb + ODB_SAVESTATE_FRAME));
	put_su(' ', rd32(odb + ODB_STABLE_SAVESTATE_FRAME));
	put_su(' ', rd32(odb + ODB_PLAYER_SAVESTATE_FRAME));
	put_su(' ', rd32(odb + ODB_STABLE_ROLLBACK_END_FRAME));
	put_su(' ', rd32(odb + ODB_ROLLBACK_END_FRAME));
	out_b();
	put_u(rd8(odb + ODB_SAVESTATE_IS_PREDICTING));
	put_u(rd8(odb + ODB_PLAYER_SAVESTATE_IS_PREDICTING));
	put_u(rd8(odb + ODB_ROLLBACK_IS_ACTIVE));
	put_u(rd8(odb + ODB_ROLLBACK_SHOULD_LOAD_STATE));
	put_u(rd8(odb + ODB_STABLE_ROLLBACK_IS_ACTIVE));
	put_u(rd8(odb + ODB_IS_FRAME_ADVANCE));
	say();
	args[1] = (u32)near;
	return near < 0 ? 0 : e->orig_load;
}
#endif

/* ---- each frame ------------------------------------------------------------------ */

COLD static void reset(Engine *e)
{
	e->n = e->cpu_sum = e->cpu_max = e->draw_sum = e->draw_max = 0;
	{
		int i;
		for (i = 0; i < 8; i++)
			e->hist[i] = 0;
	}
	e->captures = e->cap_pages = e->cap_pages_max = e->cap_ticks = e->cap_ticks_max = 0;
	e->loads = e->load_pages = e->load_pages_max = e->load_ticks = e->load_ticks_max = e->load_depth_max = 0;
	e->misses = e->errors = e->saved_late = 0;
	e->sk_skips[0] = e->sk_skips[1] = e->sk_falls[0] = e->sk_falls[1] = e->sk_lost = 0;
	e->sk_frame = 0;
	e->sk_state = 0;
	e->countdown_hold = 0;
	e->pass_loops = 0;
	{
		int i;
		for (i = 0; i < 5; i++)
			e->pass_n[i] = e->pass_us[i] = e->pass_over[i] = 0;
		for (i = 0; i < 3; i++)
			e->exi_n[i] = e->exi_us[i] = 0;
		e->input_waits = e->input_arrived = e->input_wait_ticks = e->busy = e->head_seen = seen()[0] = seen()[1] = seen()[2] = 0;
		e->early_frame = 0;
		e->er_frame = e->er_off = 0;
		e->loop_us = e->rerun_us = 3500;	/* (a game's first passes are its slowest) */
		e->pq_max = e->pq_full = 0;
		e->er_n = 0;
#ifdef RB_NEXT
		for (i = 0; i < (int)(sizeof(Rf) / 4); i++)
			((u32 *)rf())[i] = 0;
#endif
	}
	e->disc_busy = e->load_waits = e->load_wait_max = 0;
	e->ld_scan = e->ld_whole = e->ld_part = e->ld_parts = e->cap_scan = 0;
	e->early_valid = 0;
	e->unmarked = e->unmarked_told = 0;
	{
		int i;
		for (i = 0; i < 8; i++)
			e->unmarked_lo[i] = e->unmarked_hi[i] = 0;
	}
#if defined(RB_CENSUS) && !defined(RB_HOST)
	{
		int i;
		for (i = 0; e->scratch_ok && i < 512 * 6; i++)
			t32(T_CEN + 0xC000)[i] = 0;
		if (e->scratch_ok)
			t32(T_CEN)[0] = 0;
		for (i = 0; e->scratch_ok && i < PAGES * 7 / 4; i++)
			t32(T_CEN_PAGES)[i] = 0;
	}
#endif
}

/* The last frame's busy time, from its start (here) to its end (HSD_PerfSetTotalTime,
 * after the render is built; frame_end.s), in microseconds; and the time between
 * two frames' starts. With the savestates' work. */
COLD_PROBE static void count_frame(Engine *e)
{
	u32 now = (u32)timebase();
#if defined(RB_FS) && !defined(RB_HOST)
	fs_loop(e);
#endif
	/* (direct_track's skip, taken: the visual buffer fix's check has cleared its flag, and the frame
	 * before this one was not drawn. Its loop is no part of this frame's pass.) */
	if (e->direct_skip && (s32)rd32(VB_FLAG) != -1) {
		e->direct_skip = 0;
		e->pass_loops = 0;
	}
	if (e->ends != e->last_ends && e->pass_loops) {
		/* (over before its pad's read: er_pad) */
		u32 busy = (s32)(e->end_tb - e->pass_start) < 0 ? 0 : (e->end_tb - e->pass_start) / 61;
		u32 k = e->pass_loops > 5 ? 4 : e->pass_loops - 1;
		if (k > 1) {
			u32 us = (e->end_tb - e->pass_from) / 61 / e->pass_loops;
			e->loop_us += ((s32)(us < 6000 ? us : 6000) - (s32)e->loop_us) / 8;	/* (more: it waited for the disc) */
		}
		e->pass_n[k]++;
		e->pass_us[k] += busy;
		if (!k) {
			u32 pk = busy >> 6 > 255 ? 255 : busy >> 6;
			if (pk >= e->pass_peak)
				e->pass_peak = (u8)pk;
			else if (!(e->pass_n[0] & 3))
				e->pass_peak--;
		}
		e->pass_over[k] += busy > 16683;
#ifdef RB_LATE_AT
		if (e->game_frames - 84u < LATE_PASSES) {
			volatile u32 *w = SCRATCH_WORD(T_LATE_PASSES) + (e->game_frames - 84) * 4;
			w[0] = e->pass_from;
			w[1] = e->pass_start;
			w[2] = e->end_tb;
			w[3] = e->pass_loops;
		}
#endif
#ifndef RB_HOST
		if (e->direct_step & 3) {
			*SCRATCH_WORD(T_PASS2) = 0xFFFF;
		} else if ((k & 2) && e->game_frames > PASS2_FROM) {	/* (3 loops or 4) */
			u32 was = *SCRATCH_WORD(T_PASS2), n = was >> 16;
			if (n < 63)
				n++;
			if (was != 0xFFFF)
				*SCRATCH_WORD(T_PASS2) = ((was & 0xFFFF) * (n - 1) + (busy < PASS2_MOST ? busy : PASS2_MOST)) / n | n << 16;
		}
#endif
		if (busy > 12000 || e->pass_loops > 1)
			TR(5, e->pass_loops, busy);
#if defined(RB_MARKER) && !defined(RB_HOST)
		{	/* (the marker build: the last 4 passes, for "rb ev": loops << 24 | where it started, in 128 us
			 * from the last retrace << 16 | us; the input wait's us << 16 | the logic frame it ended on, its low 16
			 * bits, to match with the frame a late refresh showed) */
			u32 *q = t32(T_PROF), *r = q + 32 + (q[14]++ & 3) * 2, w = (e->input_wait_ticks - q[15]) / 61;
			s32 ds = (s32)(e->pass_start - e->last_retrace_tb) / 61;
			q[15] = e->input_wait_ticks;
			r[0] = e->pass_loops << 24 | (u32)((ds % FIELD_US + FIELD_US) % FIELD_US) >> 7 << 16 | (busy > 0xFFFF ? 0xFFFF : busy);
			r[1] = (w > 0xFFFF ? 0xFFFF : w) << 16 | (rd32(TR_LOGIC_FRAMES) & 0xFFFF);
		}
#endif
		e->pass_loops = 0;
		TS('E');
	}
	if (!e->pass_loops) {
		e->pass_start = e->pass_from = now;
		TS('S');
#ifndef RB_HOST
		/* (with a poll waiting behind this frame's, the older one is this frame's) */
		{
			int older = rd8(PAD_QUEUE_COUNT) > 1;
			e->pass_poll_tb = older ? e->poll_prev_tb : e->poll_tb;
			e->pass_poll_rc = older ? e->poll_prev_rc : e->poll_rc;
		}
		{
			u32 i, msr = irq_off();
			e->video_through &= ~(3 * VI_OLDER);
			for (i = 0; i < 2; i++) {
				u32 status = rd32(VI_XFB(i) + 4);
				if (status == VI_XFB_WAITDONE || status == VI_XFB_NEXT)
					e->video_through |= VI_OLDER << i;
			}
			irq_restore(msr);
		}
#endif
	}
	e->busy = 1;
	e->pass_loops++;
	if (e->start_tb && e->ends != e->last_ends) {
		u32 busy = (e->end_tb - e->start_tb) / 61;	/* 60.75 ticks a microsecond */
		u32 period = (now - e->start_tb) / 61;
		e->n++;
		e->hist[busy < 8000 ? 0 : busy < 10000 ? 1 : busy < 12000 ? 2 : busy < 14000 ? 3 : busy < 15000 ? 4 :
			busy < 16000 ? 5 : busy < 16683 ? 6 : 7]++;
		e->cpu_sum += busy;
		e->draw_sum += period;
		if (busy > e->cpu_max)
			e->cpu_max = busy;
		if (period > e->draw_max)
			e->draw_max = period;
	}
	e->last_ends = e->ends;
	e->start_tb = now;
}


/* Each game, and every 1200 frames:
 *   rb n=<frames> cpu=<avg>/<max> drw=<avg>/<max> base=<ticks>
 *   | cap=<n> pg=<avg>/<max> t=<avg>/<max> | ld=<n> pg= t= dep=<max> miss= err=
 */
COLD static void report(Engine *e)
{
#if defined(RB_WALK) && !defined(RB_HOST) && !defined(RB_DIRECT_LOG)
	walk_say('K', 0, 0, e->verify_reported, e->verify_have, e->verify_bad, 0);
	e->verify_bad = e->verify_reported = e->verify_have = 0;
#endif
#ifndef RB_DIRECT_LOG	/* (the latency probe's build: no room for these three lines; its tools read the rest) */
	out_rb('n' << 8);
	put_su('=', e->n);
	put_stat(C4(' ', 'b', 'u', 's'), e->cpu_sum, e->n, e->cpu_max);
	put_stat(C4(' ', 'p', 'e', 'r'), e->draw_sum, e->n, e->draw_max);
	out_b();
	put4(C4('b', 'a', 's', 'e'));
	put_su('=', e->base_ticks);
	put4(C4(' ', 'c', 'a', 'p'));
	put_su('=', e->captures);
	put_stat(C4(' ', 'p', 'g', 0), e->cap_pages, e->captures, e->cap_pages_max);
	put_stat(C4(' ', 't', 0, 0), e->cap_ticks, e->captures, e->cap_ticks_max);
	say();
	out_rb(('l' << 8) | 'd');
	put_su('=', e->loads);
	put_stat(C4(' ', 'p', 'g', 0), e->load_pages, e->loads, e->load_pages_max);
	put_stat(C4(' ', 't', 0, 0), e->load_ticks, e->loads, e->load_ticks_max);
	out_b();
	put4(C4('d', 'e', 'p', '='));
	put_u(e->load_depth_max);
	put4(C4(' ', 'm', 'i', 's'));
	put4(C4('s', '=', 0, 0));
	put_u(e->misses);
	put4(C4(' ', 'e', 'r', 'r'));
	put_su('=', e->errors + e->failed);
	put4(C4(' ', 't', 'r', 'k'));
	put_su('=', e->tracked);
	put4(C4(' ', 'o', 'n', '='));
	put_u(e->active != 0);
	say();
	out_rb(('h' << 8) | '=');	/* frames by busy time (count_frame) */
	{
		int i;
		for (i = 0; i < 8; i++) {
			if (i)
				put_c(',');
			put_u(e->hist[i]);
		}
	}
	out_b();
	put4(C4('l', 'd', 0, 0));	/* a load's ticks: scan / whole pages / parts, and parts */
	put_avg('=', e->ld_scan, e->loads);
	put_avg('/', e->ld_whole, e->loads);
	put_avg('/', e->ld_part, e->loads);
	put_avg('/', e->ld_parts, e->loads);
	put4(C4(' ', 's', 'v', '='));	/* savestates saved late (so_gct_fix_capture_check) */
	put_u(e->saved_late);
	put4(C4(' ', 'c', 's', 0));	/* a capture's scan ticks */
	put_avg('=', e->cap_scan, e->captures);
	put4(C4(' ', 'd', 'v', 'd'));	/* savestates with a disc read out */
	put_su('=', e->disc_busy);
	put4(C4(' ', 'l', 'w', '='));	/* file loads waited for (sync_loads.s), the longest in us */
	put_u(e->load_waits);
	put_su('/', e->load_wait_max / 61);
	say();
#endif
	{
		int i;
		out_rb(('p' << 8) | ' ');	/* a refresh's work by its loops: count/us/over a refresh */
		for (i = 0; i < 5; i++) {
			if (i == 2)
				out_b();
			put_u(e->pass_n[i]);
			put_avg('/', e->pass_us[i], e->pass_n[i]);
			put_su('/', e->pass_over[i]);
			put_c(' ');
		}
		/* those asked for and lost (first: the line may be cut at its end), then captures left out (skip_capture)
		 * / of them asked for, a frame more run (sk_fall_back): a pass's X+1, then its X+2. (The passes of 4
		 * loops: the 4th group before it.) */
		put4(C4('s', 'k', ' ', 0));
		put_u(e->sk_lost);
		for (i = 0; i < 2; i++) {
			put_su(' ', e->sk_skips[i]);
			put_su('/', e->sk_falls[i]);
		}
#ifdef RB_NEXT
		put_su(' ', rf()->sk_kept);
#endif
		say();
#ifndef RB_DIRECT_LOG	/* (no room for these two lines in the test build's codes) */
		out_rb(('e' << 8) | 'x');	/* the EXI's wait: 0xB0, its answer, the rest: count/us */
		put4(C4('i', ' ', 0, 0));
		for (i = 0; i < 3; i++) {
			put_u(e->exi_n[i]);
			put_avg('/', e->exi_us[i], e->exi_n[i]);
			put_c(' ');
		}
		out_b();
		say();
		if (e->mmu) {	/* the MEM1 pool, and write faults no page was waiting for (a game that waited for inputs has
				 * neither; the first since boot, not even the tables: DBAT6) */
			out_rb('g' << 8);
			put_su(' ', wp()->spurious);
			out_b();
			put4(C4(' ', 'm', '1', '='));
			put_u(m1s()->slots);
			put_su('/', m1s()->cap);
			put_su('/', m1s()->ld);
			put_su('/', m1s()->recl);
			put_su('/', m1s()->low >> 10);
			put_su('/', m1s()->gives);
			say();
		}
#endif
#ifdef RB_PROF
		{	/* the profiler (rb_dec): the 72 busiest 256-byte pieces of code, 6 a line */
			u32 *t = t32(T_PROF), line, k2, best, bi;
			for (line = 0; line < 12; line++) {
				out_rb('f' << 8);
				out_b();
				for (k2 = 0; k2 < 6; k2++) {
					u32 h;
					best = 0;
					bi = 0;
					for (h = 0; h < 256; h++)
						if (t[h * 2 + 1] > best) {
							best = t[h * 2 + 1];
							bi = h;
						}
					if (!best)
						break;
					put_x(t[bi * 2] << 8);
					put_su(':', best);
					put_c(' ');
					t[bi * 2 + 1] = 0;
				}
				say();
			}
		}
#endif
		out_rb('w' << 8);	/* polls that waited for a late input/got it/us each */
		put_su(' ', e->input_waits);
		put_su('/', e->input_arrived);
		put_avg('/', e->input_wait_ticks / 61, e->input_waits);
		put4(C4(' ', 'f', 'l', ' '));	/* (frames put up just after their retrace: late_flip) */
		put_u(e->late_flips);
#ifndef RB_DIRECT_LOG	/* (no room in the latency probe's build: here, and below) */
		put4(C4(' ', 'p', 'q', ' '));	/* the raw pad queue: most waiting/polls that found it full */
		put_u(e->pq_max);
		put_su('/', e->pq_full);
#endif
		out_b();
		put4(C4('e', 'a', 'r', 'l'));	/* the pad read this long before the retrace, us; times it changed */
		put_su(' ', e->poll_us);
#ifndef RB_DIRECT_LOG
		put4(C4(' ', 'v', 'b', ' '));
		put_u(e->vb_cleared);
		put4(C4(' ', 't', 'h', 'r'));	/* video_through */
		put_su(' ', e->video_through >> 16);
#endif
		/* direct_track: skips/runs level ended/frames drawn behind/passes over DIRECT_FIT_US/the step
		 * (began << 4 | ended) */
#ifndef RB_DIRECT_LOG
		put4(C4(' ', 'e', 'r', ' '));
		put_u(e->er_n);
		put_c(e->codeset_lo ? '/' : '!');	/* (the codeset left out of the savestates, or not) */
		put_c(e->ucf_ring ? 'u' : '-');	/* (UCF's ring saved with the game, or no UCF found) */
#endif
		put4(C4(' ', 'd', 'i', 'r'));
		put_su(' ', e->direct_skips);
		put_su('/', e->direct_overruns);
		put_su('/', e->direct_behind);
		put_su('/', e->deep_game);
		put_su('/', e->direct_step >> 4);	/* (direct_track's step: began, ended) */
		put_u(e->direct_step & 15);
		say();
#ifdef RB_LATE_AT
		{	/* "rb la <what> ...", hex: when the first runs level ended (T_LATE_AT) */
			int i;
			out_rb(('l' << 8) | 'a');
			for (i = 0; i < 8 && i < e->direct_overruns; i++)
			{
				put_c(' ');
				put_x(t32(T_LATE_AT)[i]);
			}
			say();
		}
#endif
#if defined(RB_NEXT) && !defined(RB_DIRECT_LOG)
		{	/* rb_refresh (Rf): "rb rf <mode> <checked>/<own input>/<changed>/<newest, changed>", then
			 * "<none come>/<past the answer's>/<read while written>/<rolled back to one changed>/<from the
			 * receive thread's ring>" */
			int i;
			out_rb(('r' << 8) | 'f');
			put_su(' ', *SCRATCH_WORD(T_REFRESH));
			for (i = 0; i < 9; i++) {
				if (i == 4) {
					out_b();
				} else {
					put_c(i ? '/' : ' ');
				}
				put_u(((u32 *)rf())[i]);
			}
			say();
		}
#endif
#ifdef RB_MARKER
		{
			const u32 *q = t32(T_PROF);
			out_rb(('s' << 8) | 'h');	/* frames shown again/skipped: the first 300, after; the first after */
			put_su(' ', q[8]);
			put_su('/', q[9]);
			put_su(' ', q[10]);
			put_su('/', q[12]);
			put_su(' ', q[13]);
			/* (the timing step again, ended/began: "rb w"'s dir field is the last of a 63-character
			 * line, and a game with long numbers before it lost its last digits: 39 of b137's 183) */
			put_su(' ', e->direct_step & 15);
			put_su('/', e->direct_step >> 4);
			out_b();	/* (late frames excused as the network's, direct_track, / polls that found this side's pads late; the
				 * step, began << 4 | ended, whole here) */
			put4(C4('n', 'x', ' ', 0));
			put_u(e->net_excused);
			put_su('/', q[398]);
			put4(C4(' ', 's', 't', ' '));
			put_x(e->direct_step);
			say();
			out_rb(('s' << 8) | 's');	/* from the game's frame 84 to the 300th shown: "rb ss held/skipped" */
			put_su(' ', q[17]);
			put_su('/', q[18]);
			out_b();
			say();
#ifdef RB_EV
			{	/* Melee's file pages this game (file_page_save): "rb fw saved/refused/protected", then each
				 * page's first write: "rb fx <the writing instruction> | <the page> <the game's frame>" */
				const u32 *fw = t32(T_FILEW);
				u32 k;
				out_rb(('f' << 8) | 'w');
				put_su(' ', fw[0]);
				put_su('/', fw[1]);
				put_su('/', fw[2]);
				out_b();	/* (lbHeap's arena, the file pages found, hooked, the DSI vector's word, the decrementer's) */
				put_x(fw[36]);
				put_sx(' ', fw[37]);
				put_su(' ', fw[38]);
				put_su(' ', fw[39]);
				put_sx(' ', fw[40]);
				put_sx(' ', fw[41]);
				say();
				for (k = 0; k < fw[3] && k < FILEW_LOG; k++) {
					out_rb(('f' << 8) | 'x');
					put_sx(' ', fw[4 + k * 2]);
					out_b();
					put_x(0x80000000u + (fw[5 + k * 2] >> 16 << 12));
					put_su(' ', fw[5 + k * 2] & 0xFFFF);
					say();
				}
			}
#endif
			{
#ifdef RB_EV
				u32 n, i;
				for (n = 0; n < q[16] && n < 6; n++) {	/* "rb ev frame g/d line shown": the 4 passes before, oldest first, then the one running */
					const u32 *r = q + 256 + n * 20;
					out_rb(('e' << 8) | 'v');
					put_su(' ', r[0]);
					put_su(' ', r[1] >> 16);
					put_su('/', r[1] & 0xFFFF);
					put_su(' ', r[2] >> 16);
					put_su(' ', r[2] & 0xFFFF);
					for (i = 0; i < 2; i++)
						put_sx(' ', r[3 + i]);
					out_b();
					for (i = 2; i < 9; i++)	/* (the last: the pass running at the refresh, r[11]) */
						put_sx(' ', r[3 + i]);
					say();
					out_rb(('e' << 8) | 'f');	/* "rb ef": the 4 frames copied last, their copy and drawn against the retrace */
					for (i = 0; i < 4; i++)
						put_sx(' ', r[12 + i]);
					out_b();
					for (i = 4; i < 8; i++)
						put_sx(' ', r[12 + i]);
					say();
				}
#endif
				out_rb(('f' << 8) | 'l');	/* "rb fl": the frames in play drawn after the retrace they were for, by how late, 250 us
							 * a bin (late_flip puts the first ones up all the same), then the GPU's part's peak at
							 * the game's end, in us */
				put_us(q + 140, 8);
				out_b();
				put_us(q + 148, 8);
				put_su(' ', (u32)e->draw_peak << 6);
				say();
#if defined(RB_FS) && !defined(RB_HOST)
				{	/* "rb fs": loads ok stale other (no start kept) | captures same (none kept) differing, records,
					 * Slippi's frame less the game's at the last capture and load; "rb fm": the words that
					 * differed, each fighter, at captures | at loads; "rb fx": each difference kept */
					u32 *h = t32(T_FS), n;
					out_rb(('f' << 8) | 's');
					for (i = 0; i < 4; i++)
						put_su(' ', h[i < 6 ? i : i == 6 ? 7 : i == 7 ? 6 : i + 5]);
					out_b();
					for (i = 4; i < 10; i++)
						put_su(' ', h[i < 6 ? i : i == 6 ? 7 : i == 7 ? 6 : i + 5]);
					say();
					out_rb(('f' << 8) | 'm');
					for (i = 0; i < 4; i++)
						put_sx(' ', h[16 + i]);
					out_b();
					for (i = 0; i < 4; i++)
						put_sx(' ', h[28 + i]);
					say();
					{	/* "rb fc": the newest start kept, to check the words against the replay: the game's frame,
						 * Slippi's less the game's, then ports 1 and 2's action, x and stick x */
						u32 f = rd32(TR_LOGIC_FRAMES), *nw = (u32 *)fs_slot(f) + 2;
						out_rb(('f' << 8) | 'c');
						put_sx(' ', ((u32 *)fs_slot(f))[0]);
						put_sx(' ', h[13]);
						out_b();
						for (i = 0; i < 6; i++)
							put_sx(' ', nw[(i / 3) * 2 * FS_W + i % 3]);
						say();
					}
					{	/* "rb fu": the ring at loads ok stale other, none kept, captures differing | "rb fk": chunks
						 * changed in play, then up to 9 of them, offset in the codeset << 12 | changes */
						u32 *ck = t32(FS_CK), m = 0, c;
						out_rb(('f' << 8) | 'u');
						for (i = 101; i < 106; i++)
							put_su(' ', h[i]);
						out_b();
						say();
						for (c = 0; c < FS_CHUNKS; c++)
							m += ck[FS_CHUNKS + c] != 0;
						out_rb(('f' << 8) | 'k');
						put_su(' ', m);
						put_sx(' ', e->codeset_hi - e->codeset_lo);	/* (the codeset's size: where the chunks are) */
						for (c = 0, n = 0; c < FS_CHUNKS && n < 9; c++)
							if (ck[FS_CHUNKS + c]) {
								if (n == 3) {
									out_b();
								}
								put_sx(' ', c * FS_CHUNK << 12 | (ck[FS_CHUNKS + c] > 0xFFF ? 0xFFF : ck[FS_CHUNKS + c]));
								n++;
							}
						if (n <= 3)
							out_b();
						say();
					}
					for (n = h[8]; n < h[8]; n++) {	/* ("rb fr" not sent: 256 lines a game crowd the log, b123 lost every game report of its first run) */
						u32 *r = t32(FS_REC) + (n & 255) * 8;
						out_rb(('f' << 8) | 'r');
						for (i = 0; i < 4; i++)
							put_sx(' ', r[i]);
						out_b();
						for (i = 4; i < 8; i++)
							put_sx(' ', r[i]);
						say();
					}
					for (n = 0; n < h[6] && n < 8; n++) {
						u32 *r = h + 32 + n * 8;
						out_rb(('f' << 8) | 'x');
						for (i = 0; i < 4; i++)
							put_sx(' ', r[i]);
						out_b();
						for (i = 4; i < 8; i++)
							put_sx(' ', r[i]);
						say();
					}
				}
#endif
			}
		}
#endif
#if defined(RB_DIRECT_LOG) && !defined(RB_NO_DX)
		{
			u32 *log = t32(T_DIRECT_LOG), i, k;
			out_rb(('d' << 8) | 'x');	/* direct_log's records, as they are */
			for (i = 0; i < log[0]; i++) {
				out_b();
				for (k = 0; k < 4; k++) {
					put_x(log[1 + i * 4 + k]);
					put_c(' ');
				}
				say();
			}
		}
#endif
	}
#if !defined(RB_DIRECT_LOG) && !defined(RB_MARKER) && !defined(RB_LATE_AT)	/* (no room for both in the test build's codes, nor beside the marker) */
	if (e->captures) {	/* where the captured pages are: the 7 busiest 128 KB, pages a capture x 10 */
		u32 *hist = t32(T_HIST), done[7], k, i;
		out_rb('w' << 8);
		put4(C4('r', 'o', 't', 'e'));
		for (k = 0; k < 7; k++) {
			u32 best = 0;
			done[k] = PAGES;
			for (i = 0; i < PAGES / 32; i++) {
				u32 j;
				for (j = 0; j < k && done[j] != i; j++)
					;
				if (j == k && hist[i] > best) {
					best = hist[i];
					done[k] = i;
				}
			}
			if (!best)
				break;
			if (k == 3) {
				out_b();
			}
			put_sx(' ', 0x80000000u + (done[k] << 17));
			put_su(':', best * 10 / e->captures);
		}
		if (k <= 3)
			out_b();
		say();
	}
#endif
#if defined(RB_CENSUS) && !defined(RB_HOST)
	{
		u32 *q = t32(T_CEN + 0xC000), i;
		for (i = 0; i < 512; i++) {
			u32 *r = q + i * 6;
			if (r[2] < 4)
				continue;
			out_rb(('c' << 8) | 'q');
			put_sx(' ', r[0]);
			put_sx(' ', r[1]);
			out_b();
			put_u(r[2]);
			put_sx(' ', r[3]);
			put_sx(' ', r[4]);
			put_su(' ', r[5]);	/* of those pages, the ones the next capture found as they were */
			say();
		}
		for (i = 0; i < PAGES; i++) {
			u16 *m = t16(T_CEN_PAGES) + i;
			if (m[0] * 20 < e->captures)
				continue;
			out_rb(('p' << 8) | 'm');
			put_sx(' ', i);
			put_su(' ', m[0]);
			out_b();
			put_u(m[PAGES]);
			put_su(' ', t8(T_CEN_PAGES + PAGES * 6)[i]);
			put_sx(' ', m[PAGES] ? q[m[2 * PAGES] * 6] : 0);
			put_sx(' ', m[PAGES] ? q[m[2 * PAGES] * 6 + 1] : 0);
			say();
		}
	}
#endif
#ifdef RB_VERIFY
	if (e->unmarked) {	/* (verify_load): one line a run */
		u32 i;
		for (i = 0; i < 8 && e->unmarked_hi[i]; i++) {
			out_rb('u' << 8);
			put4(C4('n', 'm', 'a', 'r'));
			put4(C4('k', 'e', 'd', ' '));
			put_x(0x80000000u + ((u32)e->unmarked_lo[i] << 12));
			put_c('-');
			put_x(0x80000000u + ((u32)e->unmarked_hi[i] << 12));
			out_b();
			put4(C4('o', 'f', ' ', 0));
			put_u(e->unmarked);
			say();
		}
	}
#endif
}

COLD_PROBE void rb_frame(Engine *e, u32 wrapper, Data *d, u32 *regs)
{
	(void)regs;	/* (the host's tests have no game loop) */
	u8 major = rd8(0x80479D30), minor = rd8(0x80479D33);
	int in_game = major == 8 && minor == 2;

	if (major == 8)
		install(e, wrapper);
	if (!in_game) {
		if (e->was_in_game && e->scratch_ok) {
			{
				u32 msr = irq_off();
				if (e->mmu)
					file_unprotect();	/* (before the DSI vector is the OS's again) */
				wp_unhook();
#ifndef RB_HOST
				quiet_set(0);
#endif
				lc_off_now();
				mem1_end(e);
				irq_restore(msr);
			}
			report(e);
#ifdef RB_TRACE
			tr_report();
#endif
			if (e->mmu)
				mmu_off(e);
			direct_end(e);
			reset(e);
		}
		e->was_in_game = 0;
		return;
	}
	if (!e->scratch_ok) {
		/* (not the engine's memory: Slippi's own delay-based play; nothing here touches it) */
		e->was_in_game = 1;
		return;
	}
	if (!e->was_in_game) {
		/* the game's first frame: ask the kernel, then set up */
		e->was_in_game = 1;
		t32(T_LC_ON)[0] = 0;	/* (off: the last game turned it off; at boot never on) */
		{
			volatile Wp *b = wp();
			u32 k;
			if (e->mmu)
				file_unprotect();	/* (a game that never ended may have left them) */
			b->hooked = 1;
			wp_unhook();	/* (a game that never ended may have left them) */
#if !defined(RB_HOST) && !defined(RB_NO_QUIET)	/* (tests: build_online_boot.py --no-quiet) */
			quiet_set(1);
#endif
			b->spurious = 0;
			for (k = 0; k < 10; k++)
				*HANG_DIAG(k) = 0;
			/* (T_MARK, a load's marks, starts clear with all the tables, in mmu_on. They were whatever
			 * MEM2 held, and a bit set there was a page no load took from a later capture: left as the
			 * frames rolled back made it. 2026-11-10: every game desynced at its first rollback over the
			 * countdown's end, some crashed.) */
			for (k = 0; k < 512; k++)
				t32(T_PROF)[k] = 0;
#if defined(RB_FS) && !defined(RB_HOST)
			fs_reset();
#endif
		}
#ifdef RB_TRACE
		tr_start();
#endif
		e->failed = 0;
		e->start_tb = 0;
		reset(e);
		e->game_frames = 0;
#ifndef RB_HOST
		*(volatile u32 *)(0xD0000000u | (RB_SCRATCH + T_GAME_FRAMES)) = 0;
		*SCRATCH_WORD(T_TICK) = 0;
		/* The kernel takes its end of the ring from here on this tell_kernel. The count runs
		 * on from game to game: never back, or a kernel still at the old count would take all
		 * that lies between for replay data. */
		e->poll_frame = 0;
		*SCRATCH_WORD(T_REPLAY_HEAD) = e->replay_head;
#endif
		if (e->installed && tell_kernel(0)) {
			mmu_on(e, d);
#ifdef RB_VERIFY
			report_bats();
			t32(T_COPIES_SEEN)[0] = 0;
#endif
			if (e->mmu && make_base(e)) {
				e->active = 1;
				tell_kernel(1);
#if defined(RB_HWTEST) && !defined(RB_HOST)
				hw_test();
#endif
			} else {
				mem1_end(e);
				if (e->mmu)
					mmu_off(e);
				tell_kernel(2);
			}
		}
	}
	count_frame(e);
#ifdef RB_VERIFY
	if (e->active == 1)
		copies_seen(e);
#endif
#ifndef RB_HOST
	*(volatile u32 *)(0xD0000000u | (RB_SCRATCH + T_GAME_FRAMES)) = ++e->game_frames;
	*SCRATCH_WORD(T_TICK) = e->game_frames;
	if (e->game_frames == POLL_EARLY_FROM && e->active)
		poll_early_on(e);
	{
		/* tests: interrupts are on here, just before Slippi's StartEngineLoop: polls
		 * land between queued inputs, as they do when a Wii falls behind. (In a game
		 * only; the kernel has cleared this by then: so_exi.c, clear_engine_words.) */
		u32 slow = *(volatile u32 *)(0xD0000000u | (RB_SCRATCH + T_SLOW_FRAME));
		if (slow) {
			u64 t0 = timebase();
			while (timebase() - t0 < (u64)slow * 60750)
				;
		}
	}
#endif
#ifdef RB_VERIFY
	/* (a dozen trips over the EXI: a late frame, so not in a game played. It ends with one.) */
	if (e->n && e->n % 1200 == 0 && e->n != e->reported) {
		e->reported = e->n;
		report(e);
	}
#endif
}
