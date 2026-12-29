/* PC test build: so_platform.h on Win32 (threads, events, time, files), so
 * the Wii client code can run against the local test tools. */
#include <winsock2.h>
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "so_platform.h"
#include "so_util.h"
#include "string.h"
#include "pc.h"
#include "so_disc.h"

/* Each thread's priority as the Wii's would be (so_thread_start's, then so_set_my_priority's): Ranked's
 * tests check which thread made the storage's steps, and at what priority. */
static __thread u32 pc_start_priority, pc_priority;

#define MAX_OBJECTS 64

static LARGE_INTEGER freq, origin;
static u32 random_state = 0x2545F491;
static CRITICAL_SECTION mutexes[MAX_OBJECTS];
static HANDLE events[MAX_OBJECTS];
static int mutex_count, event_count;
static CRITICAL_SECTION log_lock;
static char data_dir[260] = ".";
static char status[32];

void so_pc_set_data_dir(const char *dir)
{
	strlcpy(data_dir, dir, sizeof(data_dir));
}

volatile SoTrace so_traces[SO_THREAD_COUNT];
volatile u32 so_timer_failures;

u32 so_ticks(void)
{
	return (u32)so_time_us();
}

u32 so_ticks_to_ms(u32 ticks)
{
	return ticks / 1000;
}

u64 so_time_us(void)
{
	LARGE_INTEGER now;
	QueryPerformanceCounter(&now);
	return (u64)((now.QuadPart - origin.QuadPart) * 1000000 / freq.QuadPart);
}

u32 so_time_ms(void)
{
	return (u32)(so_time_us() / 1000);
}

void so_sleep_us(u32 us)
{
	Sleep(us >= 1000 ? us / 1000 : (us ? 1 : 0));
}

/* The PPC's scratch is free: the rollback engine's side is the game's here
 * (pc_game.c --rollback). */
int so_ppc_scratch_free = 1;

int so_launch_title(u64 title_id)
{
	(void)title_id;
	return -1;
}

int so_net_link(u32 *link, u32 *flags, u8 raw[3])
{
	*link = *flags = 0;
	memset(raw, 0, 3);
	return 0;
}

/* The replay ring, as SlippiMemory.c keeps it on the Wii (its size, its cursor, the latch of each
 * game's 0x35 before the cursor moves past it, the hook): the fake game writes into it
 * (so_pc_replay_write) what EXI.c would. */
#define PC_RING_SIZE 0x00280000
static u8 pc_ring[PC_RING_SIZE];
static volatile u64 pc_ring_cursor;
static SoRrStarts *pc_ring_starts;
static void (*pc_ring_hook)(const u8 *buf, u32 len);

void so_replay_on_start(void (*hook)(const u8 *buf, u32 len))
{
	pc_ring_hook = hook;
}

static u64 pc_ring_now(void *unused)
{
	(void)unused;
	return pc_ring_cursor;
}

void so_replay_view(SoRing *ring, SoRrStarts *starts, u32 guard)
{
	ring->base = pc_ring;
	ring->size = PC_RING_SIZE;
	ring->guard = guard;
	ring->cursor = pc_ring_now;
	ring->ctx = NULL;
	ring->starts = starts;
	pc_ring_starts = starts;
}

void so_pc_replay_write(const u8 *buf, u32 len)
{
	u32 at = (u32)(pc_ring_cursor % PC_RING_SIZE), first = len < PC_RING_SIZE - at ? len : PC_RING_SIZE - at;
	memcpy(pc_ring + at, buf, first);
	memcpy(pc_ring, buf + first, len - first);
	if (len && buf[0] == 0x35) {
		if (pc_ring_starts)
			so_rr_note_start(pc_ring_starts, pc_ring_cursor);
		if (pc_ring_hook)
			pc_ring_hook(buf, len);
	}
	pc_ring_cursor += len;
}

/* Ranked's replay pool (the Wii's: lent by the disc cache's top, 4,653,056 bytes): SO_PC_RANKED_POOL its size in
 * bytes ("none": the cache lends none, Ranked refused) */
static u8 *pc_pool;
int so_ranked_pool_lend(u8 **mem, u32 *size)
{
	const char *e = getenv("SO_PC_RANKED_POOL");
	u32 n = e && *e ? (u32)strtoul(e, NULL, 10) : 4653056u;
	if (e && !strcmp(e, "none")) {
		so_log("ranked: the disc cache lends no replay pool (pc: none)");
		return -3;
	}
	if (!pc_pool && (pc_pool = (u8 *)malloc(n)) == NULL)
		return -3;
	so_log("ranked: the replay pool (pc: %u KB)", (unsigned)(n >> 10));
	*mem = pc_pool;
	*size = n;
	return 0;
}

void so_ranked_pool_return(void)
{
	so_log("ranked: the replay pool given back to the disc cache");
}


/* so_disc.c: a PC has no image file (Dolphin's failed check: an empty isoHash), and Slippi's files
 * are as this release made them. */
void so_platform_disc_handoff(u8 block[DISC_HANDOFF_SIZE], SoDiscBoot *boot)
{
	memset(block, 0, DISC_HANDOFF_SIZE);
	memset(boot, 0, sizeof(*boot));
	boot->game_path = "";
	memcpy(block, "SWDH", 4);
	block[4] = DISC_HANDOFF_VERSION;
	block[5] = DISC_HANDOFF_NO_FILE;
	block[6] = DISC_FORMAT_FST;
	block[7] = DISC_FLAG_FILES_READY;
	disc_handoff_put32(block + 16, disc_handoff_path_crc(""));
	disc_handoff_put32(block + 60, disc_handoff_crc32(0, block, 60));
}

/* The words shared with the PowerPC (so_diag.h), and the game's memory a test sets (a panic's frame,
 * pc_game.c): plain memory here, by address; 0 where nothing was set. */
static struct {
	u32 addr, value;
} ppc_words[256];
static u32 ppc_word_count;
static SRWLOCK ppc_words_lock = SRWLOCK_INIT;

u32 so_ppc_word(u32 addr)
{
	u32 i, value = 0;
	AcquireSRWLockShared(&ppc_words_lock);
	for (i = 0; i < ppc_word_count; i++)
		if (ppc_words[i].addr == addr)
			value = ppc_words[i].value;
	ReleaseSRWLockShared(&ppc_words_lock);
	return value;
}

void so_ppc_will_read(u32 addr, u32 len)
{
	(void)addr;
	(void)len;
}

void so_ppc_set_block(u32 addr, const void *data, u32 len)
{
	(void)addr;
	(void)data;
	(void)len;
}

void so_set_ppc_word(u32 addr, u32 value)
{
	u32 i;
	AcquireSRWLockExclusive(&ppc_words_lock);
	for (i = 0; i < ppc_word_count && ppc_words[i].addr != addr; i++)
		;
	if (i == 256 && value) {
		fprintf(stderr, "so_set_ppc_word: more than 256 words (%08x)\n", (unsigned)addr);
		abort();
	}
	if (i < ppc_word_count || value) {	/* (a word never set reads 0 already) */
		ppc_words[i].addr = addr;
		ppc_words[i].value = value;
		if (i == ppc_word_count)
			ppc_word_count++;
	}
	ReleaseSRWLockExclusive(&ppc_words_lock);
}

u32 so_random(void)
{
	u32 x = random_state;
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	return random_state = x;
}

int so_mutex_init(SoMutex *m)
{
	if (mutex_count >= MAX_OBJECTS)
		return -1;
	InitializeCriticalSection(&mutexes[mutex_count]);
	m->queue = mutex_count++;
	return 0;
}

int so_mutex_try(SoMutex *m)
{
	(void)m;
	return 0;	/* (so_np_send_pad_now is the Wii's) */
}

void so_mutex_lock(SoMutex *m)
{
	EnterCriticalSection(&mutexes[m->queue]);
}

void so_mutex_unlock(SoMutex *m)
{
	LeaveCriticalSection(&mutexes[m->queue]);
}

int so_event_init(SoEvent *e)
{
	if (event_count >= MAX_OBJECTS)
		return -1;
	events[event_count] = CreateEvent(NULL, FALSE, FALSE, NULL);
	e->queue = event_count++;
	return 0;
}

volatile u32 so_main_loop_waited;
int so_main_loop_init(void) { return 0; }
void so_main_loop_wake(void) {}
int so_main_loop_woken(void) { return 0; }

void so_event_signal(SoEvent *e)
{
	SetEvent(events[e->queue]);
}

int so_event_wait(SoEvent *e, u32 timeout_us)
{
	DWORD ms = timeout_us ? (timeout_us + 999) / 1000 : INFINITE;
	return WaitForSingleObject(events[e->queue], ms) == WAIT_OBJECT_0;
}

typedef struct {
	u32 (*entry)(void *);
	void *arg;
	u32 priority;
} Launch;

static DWORD WINAPI trampoline(LPVOID p)
{
	Launch l = *(Launch *)p;
	free(p);
	pc_start_priority = pc_priority = l.priority;
	return l.entry(l.arg);
}

s32 so_thread_start(u32 (*entry)(void *), void *arg, void *stack_top, u32 stack_size, u32 priority)
{
	Launch *l = malloc(sizeof(*l));
	HANDLE h;
	(void)stack_top;
	(void)stack_size;
	(void)priority;
	l->entry = entry;
	l->arg = arg;
	l->priority = priority;
	h = CreateThread(NULL, 0, trampoline, l, 0, NULL);
	if (!h)
		return -1;
	CloseHandle(h);
	return 1;
}

void so_log(const char *fmt, ...)
{
	char line[256];
	va_list ap;
	u32 ms = so_time_ms();
	int n = so_snprintf(line, sizeof(line), "%u.%03u ", (unsigned)(ms / 1000), (unsigned)(ms % 1000));
	va_start(ap, fmt);
	so_vsnprintf(line + n, sizeof(line) - n, fmt, ap);
	va_end(ap);
	EnterCriticalSection(&log_lock);
	printf("wii-pc | %s\n", line);
	fflush(stdout);
	LeaveCriticalSection(&log_lock);
}

int so_log_take(char *out, int size)
{
	(void)out;
	(void)size;
	return 0;	/* printed directly */
}

void so_set_status(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	so_vsnprintf(status, sizeof(status), fmt, ap);
	va_end(ap);
}

const char *so_status(void)
{
	return status;
}

/* "/slippwii/x" -> <data dir>/x (and other paths by their file name) */
static void map_path(const char *path, char *full, int size)
{
	static const char prefix[] = "/slippwii/";
	const char *name = strrchr(path, '/');
	if (strncmp(path, prefix, sizeof(prefix) - 1) == 0)
		name = path + sizeof(prefix) - 2;
	so_snprintf(full, size, "%s/%s", data_dir, name ? name + 1 : path);
}

int so_list_dir(const char *path, void (*fn)(const char *name, u32 size, void *ctx), void *ctx)
{
	char full[400];
	WIN32_FIND_DATAA found;
	HANDLE h;
	int n = 0;
	map_path(path, full, sizeof(full) - 2);
	strlcpy(full + strlen(full), "/*", 3);
	h = FindFirstFileA(full, &found);
	if (h == INVALID_HANDLE_VALUE)
		return -1;
	do {
		if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
			continue;
		fn(found.cFileName, (u32)found.nFileSizeLow, ctx);
		n++;
	} while (FindNextFileA(h, &found));
	FindClose(h);
	return n;
}

void so_exi_debug(u32 out[9])
{
	memset(out, 0, 9 * sizeof(u32));
}

void *so_platform_file_cache(u32 *size)
{
	static void *cache;
	*size = SO_FILE_CACHE_SIZE;
	if (!cache)
		cache = malloc(SO_FILE_CACHE_SIZE);
	return cache;
}

int so_disc_read(u32 offset, void *buf, u32 len)
{
	(void)offset;
	(void)buf;
	(void)len;
	return -1;	/* no disc on the PC */
}

void so_fs_lock(void) {}
void so_fs_diag(void) {}
void so_pf_diag(void) {}
u32 so_pf_idle_ms(void) { return 0xFFFFFFFFu; }
void DIDiag(void) {}
void so_fs_unlock(void) {}
int so_fs_wanted(void) { return 0; }

void *so_file_open(const char *path, int *error)
{
	char full[400];
	FILE *f;
	map_path(path, full, sizeof(full));
	f = fopen(full, "rb");
	*error = f ? 0 : 4;	/* FR_NO_FILE */
	return f;
}

int so_file_read_at(void *file, u32 offset, u8 *out, u32 size, u8 *bounce, u32 bounce_size)
{
	(void)bounce;
	(void)bounce_size;
	if (fseek((FILE *)file, (long)offset, SEEK_SET) != 0)
		return -1001;
	return (int)fread(out, 1, size, (FILE *)file);
}

u32 so_game_word(u32 address)
{
	(void)address;
	return 0;
}

int so_read_file_bounced(const char *path, u8 *out, u32 size, u8 *bounce, u32 bounce_size)
{
	(void)bounce;
	(void)bounce_size;
	return so_read_file(path, out, size);
}

int so_write_file(const char *path, const void *buf, u32 size)
{
	char full[400];
	FILE *f;
	int ok;
	map_path(path, full, sizeof(full));
	f = fopen(full, "wb");
	if (!f)
		return -1;
	ok = fwrite(buf, 1, size, f) == size;
	fclose(f);
	return ok ? 0 : -2;
}

/* (the log on the card: none on a PC, whose log is its output) */
void so_log_private(const char *fmt, ...)
{
	char line[256];
	va_list ap;
	va_start(ap, fmt);
	so_vsnprintf(line, sizeof(line), fmt, ap);
	va_end(ap);
	so_log("%s", line);
}

int so_append_file(const char *path, const void *buf, u32 size, int create)
{
	(void)path; (void)buf; (void)size; (void)create;
	return -1;
}

void so_make_dir(const char *path) { (void)path; }
int so_platform_info(char *out, int size) { return so_snprintf(out, size, "a PC\n"); }
u32 so_disc_idle_ms(void) { return 0x7FFFFFFF; }	/* (no disc here: idle for good) */
void so_disc_counters(u32 *failed, u32 *slow) { *failed = *slow = 0; }
int so_diag_log_setting(void) { return 0; }
int so_quick_chat_setting(void) { return 1; }

u32 so_optional_codes(u8 *out, u32 room)
{
	(void)out;
	(void)room;
	return 0;	/* (the loader's settings: none on a PC) */
}

const u8 *so_online_codes(u32 *len)
{
	*len = 0;	/* (codes for the PowerPC) */
	return 0;
}

int so_read_file(const char *path, void *buf, u32 size)
{
	char full[400];
	FILE *f;
	int n;
	map_path(path, full, sizeof(full));
	f = fopen(full, "rb");
	if (!f)
		return -1;
	n = (int)fread(buf, 1, size, f);
	fclose(f);
	return n;
}

void so_capture_main_thread(void)
{
}

int so_set_main_thread_priority(int priority)
{
	(void)priority;
	return 0;
}

int thread_get_id(void)
{
	return (int)GetCurrentThreadId();
}

int thread_set_priority(int id, unsigned int priority)
{
	if (id == thread_get_id())
		pc_priority = priority;
	return 0;
}

int so_set_my_priority(int priority)
{
	pc_priority = (u32)priority;
	return 0;
}

void *so_platform_arena(u32 *size)
{
	*size = 512 * 1024;
	return malloc(*size);
}

int so_platform_init(void)
{
	QueryPerformanceFrequency(&freq);
	QueryPerformanceCounter(&origin);
	InitializeCriticalSection(&log_lock);
	timeBeginPeriod(1);
	random_state ^= (u32)GetTickCount() ^ (u32)GetCurrentProcessId() << 16;
	return 0;
}

size_t so_test_strlcpy(char *dest, const char *src, size_t size)
{
	size_t n = strlen(src);
	if (size) {
		size_t copy = n < size - 1 ? n : size - 1;
		memcpy(dest, src, copy);
		dest[copy] = '\0';
	}
	return n;
}

void so_drive_log(const char *what, int reset) { (void)what; (void)reset; }
int so_drive_runs_line(int n, const char *what) { (void)n; (void)what; return 0; }

/* so_prefetch (Wii only) */
void so_pf_init(void) {}
void so_pf_close(void) {}
void so_pf_open(void) {}
void so_pf_want_char(int who, unsigned char character, unsigned char color) { (void)who; (void)character; (void)color; }
void so_pf_want_stage(unsigned short stage) { (void)stage; }

void so_patch_check_codes(void) {}	/* (Patch.c on the Wii) */
