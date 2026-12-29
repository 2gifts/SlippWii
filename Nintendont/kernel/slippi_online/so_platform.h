/* slippi_online/so_platform.h
 * Platform services for Slippi Online in the Nintendont kernel (Starlet/IOS):
 * time, sleeping, randomness, mutexes, wake-up events, threads and logging.
 *
 * Everything above this layer (sockets, ENet, matchmaking, netplay) uses only
 * these functions, so the kernel's IOS syscalls stay in one place.
 */
#ifndef SO_PLATFORM_H
#define SO_PLATFORM_H

#include "global.h"
#include "so_replay_reader.h"

/* ---- time ---------------------------------------------------------------- */

/* Monotonic time since boot. The Starlet timer is 32-bit at ~1.9 MHz and
 * wraps every ~37 minutes; these extend it to 64 bits. Thread-safe. */
u64 so_time_us(void);
u32 so_time_ms(void);
/* Blocks the calling thread (an IOS timer, not a busy wait); 0 returns at
 * once. */
void so_sleep_us(u32 us);

/* xorshift32, seeded from the timer and the MAC address. */
u32 so_random(void);

/* ---- synchronisation ----------------------------------------------------- */

/* A mutex built on a one-slot IOS message queue (receive = lock, send =
 * unlock). Not recursive. */
typedef struct {
	s32 queue;
	u32 slot[8] __attribute__((aligned(32)));
} SoMutex;

int so_mutex_init(SoMutex *m);
void so_mutex_lock(SoMutex *m);
int so_mutex_try(SoMutex *m);	/* 1: locked; 0: another thread has it (never waits) */
void so_mutex_unlock(SoMutex *m);

/* A wake-up event: any thread may signal it, one thread waits on it with a
 * timeout. Signals coalesce (a waiter wakes once for several signals), so
 * the queue never fills and signalling never blocks. */
typedef struct {
	s32 queue;
	volatile u32 pending;	/* a signal is queued */
	u32 slots[16] __attribute__((aligned(32)));
} SoEvent;

int so_event_init(SoEvent *e);
void so_event_signal(SoEvent *e);
/* Returns 1 if signalled, 0 on timeout. A timeout of 0 waits for a signal
 * only (no timer), as does a wait that gets no IOS timer (counted in
 * so_timer_failures). */
int so_event_wait(SoEvent *e, u32 timeout_us);
/* The sleep between two passes of the kernel's main loop (main.c). While the game stands still for something another
 * thread brings (so_main_loop_waited), that thread ends the sleep (so_main_loop_wake): the game's command, which is
 * then on its way, waited half a millisecond at most for a loop that knew nothing of it. */
int so_main_loop_init(void);
void so_main_loop_nap(u32 us);
void so_main_loop_wake(void);
int so_main_loop_woken(void);	/* 1: so_main_loop_wake lately, and the command it is for is yet to come */
extern volatile u32 so_main_loop_waited;
/* How many waits could not get an IOS timer (diagnostics). */
extern volatile u32 so_timer_failures;

/* ---- threads ------------------------------------------------------------- */

/* Starts a kernel thread and returns once it is running. `stack_top` and
 * `stack_size` come from kernel.ld. Returns the IOS thread id, or < 0. */
s32 so_thread_start(u32 (*entry)(void *), void *arg, void *stack_top, u32 stack_size, u32 priority);

/* ---- logging ------------------------------------------------------------- */

/* Lines go to a ring buffer that so_log_take() drains (the client forwards
 * them to the debug host when one is configured). Thread-safe; never blocks
 * on I/O. */
void so_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
/* A line with a name in it (the player's, an opponent's): to the PC's log as any
 * other, never to a file on the card (so_logfile.c) */
void so_log_private(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
/* Copies the oldest pending line into `out` (NUL-terminated); returns its
 * length, or 0 when the ring is empty. */
int so_log_take(char *out, int size);

/* Short status shown in Slippi Nintendont's LAN broadcast (the nickname
 * field), so a PC on the network can see where the client is. */
void so_set_status(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
const char *so_status(void);

/* ---- checkpoints --------------------------------------------------------- */

/* Each thread records the last source line it passed; the watchdog
 * (so_diag.h) reports them, so a hang on hardware shows where every thread
 * is. SO_TRACE needs SO_FILE_ID (a short name) defined in the .c file. */
enum { SO_THREAD_NET, SO_THREAD_RX, SO_THREAD_DONE, SO_THREAD_TEST, SO_THREAD_COUNT };

typedef struct {
	const char *file;
	u32 line;
	u32 ticks;	/* so_ticks() when it got there */
	u32 count;	/* checkpoints passed */
} SoTrace;

/* The raw timer, without locks (so_time_* take one). */
u32 so_ticks(void);
u32 so_ticks_to_ms(u32 ticks);

extern volatile SoTrace so_traces[SO_THREAD_COUNT];
#define SO_TRACE(thread) do { \
	volatile SoTrace *t_ = &so_traces[thread]; \
	t_->file = SO_FILE_ID; \
	t_->line = __LINE__; \
	t_->ticks = so_ticks(); \
	t_->count++; \
} while (0)

/* The step the client is about to take (a string literal), for the
 * diagnostics beacon (so_diag.h). */
extern const char *volatile so_phase;
#define SO_PHASE(text) (so_phase = (text))

/* In diagnostics runs (diag_step_pause_ms) a step is announced as the phase
 * and held before it runs, so the beacon shows which step a hang is in;
 * otherwise it does nothing. */
extern volatile u32 so_step_pause_us;
#define SO_STEP(text) do { \
	if (so_step_pause_us) { \
		SO_PHASE(text); \
		so_sleep_us(so_step_pause_us); \
	} \
} while (0)

/* ---- the kernel's main thread (experiments) -------------------------------- */

/* Remembers the calling thread (so_client_init runs on the kernel's main
 * thread, priority 0x50) and sets its priority; returns the IOS result. */
void so_capture_main_thread(void);
int so_set_main_thread_priority(int priority);
#define SO_MAIN_THREAD_PRIORITY 0x50
/* The calling thread's priority; returns the IOS result. CPU work at 0x30 starves IOS's SD driver
 * (game disc reads held 0.6-1.4 s, job I4); at 0x20 the card is free (job I5, 2026-12-13). */
int so_set_my_priority(int priority);
#define SO_CPU_WORK_PRIORITY 0x20

/* ---- files --------------------------------------------------------------- */

/* Reads up to `size` bytes of a file on the boot drive (SD or USB). Returns
 * the length read, or < 0 when the file cannot be opened. Blocking. FatFS is
 * not reentrant: on the Wii, call the file functions from the kernel main
 * thread only (where disc reads run too), as initialisation and the EXI
 * device do. */
int so_read_file(const char *path, void *buf, u32 size);
/* Writes a whole file on the boot drive (replacing it). Returns 0, or < 0.
 * Takes the FatFS lock: fine from any kernel thread. */
int so_write_file(const char *path, const void *buf, u32 size);
/* Adds to a file on the boot drive (create: a new one, in the place of any
 * there). Returns 0, or < 0. Takes the FatFS lock. */
int so_append_file(const char *path, const void *buf, u32 size, int create);
/* Makes a directory on the boot drive, if it is not there. */
void so_make_dir(const char *path);
/* A line or two about the console and the loader's settings, each ended by a
 * newline, for a log file's head (so_logfile.c). Returns the characters. */
int so_platform_info(char *out, int size);
/* The disc (the game's image on the card): ms since its last command ended (0: one is in progress); the
 * card's failed reads and the commands over half a second, this boot (ISO.c, DI.c) */
u32 so_disc_idle_ms(void);
void so_disc_counters(u32 *failed, u32 *slow);
/* The loader's Diagnostic Log switch */
int so_diag_log_setting(void);
/* The loader's Quick Chat setting: 1 on (as without one), 2 in Direct only, 0 off */
int so_quick_chat_setting(void);
/* Reads up to `size` bytes of a file into `out` through `bounce` (32-byte
 * aligned, `bounce_size` bytes), a piece at a time: for destinations the SD
 * and USB drivers must not write to directly, such as the game's memory.
 * Returns the length read, or < 0. */
int so_read_file_bounced(const char *path, u8 *out, u32 size, u8 *bounce, u32 bounce_size);
/* FatFS is not reentrant, and the kernel uses it from two threads at once
 * while a game runs: DIReadThread reads the game image (DI.c) and the EXI
 * device reads Slippi's files. Both hold this lock around their FatFS calls
 * (an overlap failed an open on hardware). No-ops until so_platform_init. */
void so_fs_lock(void);
void so_fs_unlock(void);
/* Someone waits for the FatFS lock now (the disc, the prefetch, a save): the problem reports's writes
 * give way (so_logfile.c) */
int so_fs_wanted(void);
void so_fs_diag(void);

/* A file of the boot drive kept open (for reads while the game runs, with
 * no directory lookups then). so_file_open returns NULL, or a handle on the
 * online heap; `error` receives FatFS's result. so_file_read_at reads up to
 * `size` bytes from `offset` through `bounce` (as so_read_file_bounced) and
 * returns the length read, or < 0 (-1000 - FatFS's result). */
void *so_file_open(const char *path, int *error);
int so_file_read_at(void *file, u32 offset, u8 *out, u32 size, u8 *bounce, u32 bounce_size);

/* Calls `fn` for each file (not folder) in a folder of the boot drive.
 * Returns the number of files, or < 0 when the folder cannot be opened. */
int so_list_dir(const char *path, void (*fn)(const char *name, u32 size, void *ctx), void *ctx);

/* A word of the game's memory (diagnostics; 0 off the Wii). */
u32 so_game_word(u32 address);
/* Nintendont's EXI mailbox (command, data, length), the requests for an
 * unhandled device (count, last command word, device), and the select/imm/
 * dma request counts (diagnostics; zeros off the Wii). */
void so_exi_debug(u32 out[9]);

/* Memory for keeping files in RAM (so_files): Pokemon Stadium's
 * transformations and Slippi's menu files. On the Wii the top of the disc
 * cache's MEM2 region, which ISO.c leaves out in online mode. */
/* MEM2 for the PPC, just below the file cache (0x11570000-0x12570000): the
 * rollback engine's page table and savestates (tools/rollback, RB_SCRATCH).
 * The disc cache below keeps what is left (Melee reads little in a game). */
#define SO_PPC_SCRATCH_SIZE 0x1000000
/* 1 when the disc cache left the scratch free (ISO.c; not with a big
 * memory card): the rollback engine may use it */
extern int so_ppc_scratch_free;

/* Slippi Dolphin's optional codes that the loader's settings have on, and the Screen setting's, as
 * Gecko codes one after the other (Patch.c, SlippWiiOptionalCodes); off the Wii, none unless a test
 * sets some. Returns the bytes written, at most `room`. */
u32 so_optional_codes(u8 *out, u32 room);
/* SlippWii's codes for the online codeset (Patch.c, SlippWiiOnlineCodes): *len bytes */
const u8 *so_online_codes(u32 *len);

/* A word of MEM2 the PowerPC reads or writes too (so_diag.h's test exit word
 * and exit steps), past the ARM's cache; off the Wii, plain memory. */
u32 so_ppc_word(u32 addr);
void so_set_ppc_word(u32 addr, u32 value);
/* `hook` sees every replay write that starts a game (SlippiMemory.c SlippiMemoryOnStart: its 0x35
 * and 0x36, on the writer's thread); off the Wii, never called. */
void so_replay_on_start(void (*hook)(const u8 *buf, u32 len));
/* Ranked's view of that ring (so_replay_reader.h; SlippiMemory.c SlippiMemoryView), the producer's
 * latch of game starts armed from now on. */
void so_replay_view(SoRing *ring, SoRrStarts *starts, u32 guard);
/* Ranked's replay pool, lent by the disc cache's top (so_iso_cache.h; ISO.c ISOCacheLend) under the
 * filesystem lock, outside play: 0 with *mem and *size, or < 0 (none: Ranked refused). One "ranked:" line
 * either way (the region, the cache's bounds). Lent already: the same region. */
int so_ranked_pool_lend(u8 **mem, u32 *size);
/* Given back to the cache (the replay drain and uploads stopped first). */
void so_ranked_pool_return(void);
/* A block the PowerPC wrote, to be read; a block for it to read */
void so_ppc_will_read(u32 addr, u32 len);
void so_ppc_set_block(u32 addr, const void *data, u32 len);

/* Asks IOS's ES to launch a title (the console reboots into it, the PPC
 * too); returns only when that failed: ES's error. Off the Wii, -1. */
int so_launch_title(u64 title_id);

/* What carries the console's network, from IOS's network configuration
 * (/dev/net/ncd/manage), read only:
 *   link     the link's state: SO_LINK_*
 *   flags    of the three connections in the Wii's settings, the chosen
 *            one's (SO_CONNECTION_*); raw[] has all three
 * Returns bit 0 set when the link was read (when not, *link is IOS's error),
 * bit 1 when a chosen connection was found. Off the Wii, 0. */
enum { SO_LINK_BUSY = 1, SO_LINK_NONE, SO_LINK_WIRED, SO_LINK_WIFI_DOWN, SO_LINK_WIFI_UP };
#define SO_CONNECTION_WIRED 0x01	/* the USB LAN adapter; clear: Wi-Fi */
#define SO_CONNECTION_CHOSEN 0x80
int so_net_link(u32 *link, u32 *flags, u8 raw[3]);
/* The wired-only rule, by what so_net_link read (`got`: its return): 1 when
 * the network is the console's Wi-Fi. The connection chosen in the Wii's
 * settings decides, unless the link's state says wired; without a chosen
 * connection the link's state decides; with neither, it is not Wi-Fi
 * (nothing is refused on a console that cannot say). In so_util.c. */
int so_net_is_wifi(int got, u32 link, u32 flags);
#define SO_FILE_CACHE_SIZE 0x600000	/* 5.45 MB used: 1.1 MB of Stadium transformations, 4.4 MB of menus */

/* Reads bytes of the game disc (the image Nintendont runs); 0, or < 0 with
 * no disc (off the Wii). */
int so_disc_read(u32 offset, void *buf, u32 len);
void *so_platform_file_cache(u32 *size);

/* The memory for so_alloc (a fixed MEM2 region on the Wii). */
void *so_platform_arena(u32 *size);

int so_platform_init(void);


/* The game's disc reads (ISO.c's counters): logs "<what>: reads, KB, ms
 * reading, cache hits", clearing them when `reset`; and the newest runs of
 * the disc read (consecutive reads merged), the n-th line of 4 of them: 0
 * when no runs are left. Nothing off the Wii. */
void so_drive_log(const char *what, int reset);
int so_drive_runs_line(int n, const char *what);
#endif
