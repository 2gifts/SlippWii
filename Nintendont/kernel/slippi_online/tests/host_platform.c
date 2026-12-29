/* Host implementation of so_platform.h for the unit tests: single-threaded,
 * with a clock the tests set by hand. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "so_platform.h"
#include "so_util.h"
#include "string.h"
#include "host_platform.h"

const u8 *host_optional_codes;	/* tests: what so_optional_codes gives */
u32 host_optional_len;

u32 so_optional_codes(u8 *out, u32 room)
{
	u32 n = host_optional_len <= room ? host_optional_len : 0;
	if (n)
		memcpy(out, host_optional_codes, n);
	return n;
}

const u8 *so_online_codes(u32 *len)
{
	*len = 0;
	return 0;
}
#include "so_client.h"

const SoConfig *so_client_config(void)
{
	static SoConfig config;
	return &config;
}

static u64 now_us;
int host_mutex_taken;	/* tests: another thread has every lock (so_mutex_try) */
static u32 random_state = 0x2545F491;
static int log_echo;

void test_set_time_us(u64 us) { now_us = us; }
void test_advance_us(u64 us) { now_us += us; }
void test_log_echo(int on) { log_echo = on; }

u64 so_time_us(void) { return now_us; }
u32 so_time_ms(void) { return (u32)(now_us / 1000); }
void so_sleep_us(u32 us) { now_us += us; }

u32 so_random(void)
{
	u32 x = random_state;
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	return random_state = x;
}

int so_mutex_init(SoMutex *m) { m->queue = 1; return 0; }
void so_mutex_lock(SoMutex *m) { (void)m; }
int so_mutex_try(SoMutex *m) { return !host_mutex_taken; }
void so_mutex_unlock(SoMutex *m) { (void)m; }

int so_event_init(SoEvent *e) { e->queue = 0; return 0; }
void so_event_signal(SoEvent *e) { e->queue = 1; }
void so_main_loop_wake(void) {}
int so_event_wait(SoEvent *e, u32 timeout_us)
{
	int signalled = e->queue;
	if (!signalled)
		now_us += timeout_us;
	e->queue = 0;
	return signalled;
}

s32 so_thread_start(u32 (*entry)(void *), void *arg, void *stack_top, u32 stack_size, u32 priority)
{
	(void)entry; (void)arg; (void)stack_top; (void)stack_size; (void)priority;
	return -1;
}

static char last_log[256];

void so_log(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	so_vsnprintf(last_log, sizeof(last_log), fmt, ap);
	va_end(ap);
	if (log_echo)
		printf("    log: %s\n", last_log);
}

const char *test_last_log(void) { return last_log; }

void so_log_private(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	so_vsnprintf(last_log, sizeof(last_log), fmt, ap);
	va_end(ap);
}

/* The log's folder, in memory */
#define LOG_FILES 24
#define LOG_FILE_MOST 0x12000
static struct {
	char path[64];
	char *data;
	u32 len;
} log_files[LOG_FILES];
int host_diag_log, host_log_files_fail;

static int log_path(const char *path) { return !strncmp(path, "/slippwii/logs", 14); }

static int log_file_at(const char *path, int make)
{
	int i;
	for (i = 0; i < LOG_FILES; i++)
		if (log_files[i].data && !strcmp(log_files[i].path, path))
			return i;
	for (i = 0; make && i < LOG_FILES; i++)
		if (!log_files[i].data) {
			snprintf(log_files[i].path, sizeof(log_files[i].path), "%s", path);
			log_files[i].data = (char *)malloc(LOG_FILE_MOST);
			log_files[i].len = 0;
			return i;
		}
	return -1;
}

const char *test_log_file(const char *path, u32 *len)
{
	int i = log_file_at(path, 0);
	if (i < 0)
		return NULL;
	if (len)
		*len = log_files[i].len;
	log_files[i].data[log_files[i].len] = 0;
	return log_files[i].data;
}

void test_log_files_reset(void)
{
	int i;
	for (i = 0; i < LOG_FILES; i++) {
		free(log_files[i].data);
		log_files[i].data = NULL;
	}
}

int so_append_file(const char *path, const void *buf, u32 size, int create)
{
	int i;
	if (host_log_files_fail || !log_path(path) || (i = log_file_at(path, 1)) < 0)
		return -1;
	if (create)
		log_files[i].len = 0;
	if (log_files[i].len + size >= LOG_FILE_MOST)
		return -2;
	memcpy(log_files[i].data + log_files[i].len, buf, size);
	log_files[i].len += size;
	return 0;
}

void so_make_dir(const char *path) { (void)path; }
int so_platform_info(char *out, int size) { return so_snprintf(out, size, "a test's console\n"); }
u32 so_disc_idle_ms(void) { return 1000; }
void so_disc_counters(u32 *failed, u32 *slow) { *failed = 2; *slow = 1; }
int so_diag_log_setting(void) { return host_diag_log; }
int so_quick_chat_setting(void) { return 1; }

int so_log_take(char *out, int size) { (void)out; (void)size; return 0; }

static char status[32];

void so_set_status(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	so_vsnprintf(status, sizeof(status), fmt, ap);
	va_end(ap);
}

const char *so_status(void) { return status; }
int so_platform_init(void) { return 0; }
int so_list_dir(const char *path, void (*fn)(const char *name, u32 size, void *ctx), void *ctx)
{
	(void)path; (void)fn; (void)ctx;
	return -1;
}
void *so_platform_file_cache(u32 *size)
{
	static u8 cache[0x10000];
	*size = sizeof(cache);
	return cache;
}

static const u8 *disc;
static u32 disc_len;

void test_set_disc(const u8 *d, u32 len)
{
	disc = d;
	disc_len = len;
}

int so_disc_read(u32 offset, void *buf, u32 len)
{
	if (!disc || offset > disc_len || len > disc_len - offset)
		return -1;
	memcpy(buf, disc + offset, len);
	return 0;
}
/* so_set_my_priority: the calling thread's (one: the tests'), and how often it changed */
int host_priority = 0x30, host_priority_changes;
int so_set_my_priority(int priority)
{
	host_priority = priority;
	host_priority_changes++;
	return 0;
}

/* so_fs_lock's holds, counted (host_platform.h): a hold taken inside another is a bug in its caller */
int host_fs_holds, host_fs_depth, host_fs_nested;
void so_fs_lock(void)
{
	host_fs_holds++;
	if (host_fs_depth++)
		host_fs_nested++;
}
void so_fs_unlock(void) { host_fs_depth--; }
void *so_file_open(const char *path, int *error) { (void)path; *error = 4; return NULL; }
int so_file_read_at(void *file, u32 offset, u8 *out, u32 size, u8 *bounce, u32 bounce_size)
{
	(void)file; (void)offset; (void)out; (void)size; (void)bounce; (void)bounce_size;
	return -1;
}
int so_read_file_bounced(const char *path, u8 *out, u32 size, u8 *bounce, u32 bounce_size)
{
	(void)path; (void)out; (void)size; (void)bounce; (void)bounce_size;
	return -1;
}

int so_write_file(const char *path, const void *buf, u32 size)
{
	FILE *f;
	if (log_path(path))
		return so_append_file(path, buf, size, 1);
	f = fopen(path, "wb");
	int ok;
	if (!f)
		return -1;
	ok = fwrite(buf, 1, size, f) == size;
	fclose(f);
	return ok ? 0 : -2;
}

int so_read_file(const char *path, void *buf, u32 size)
{
	FILE *f;
	int n;
	if (log_path(path)) {
		u32 len = 0;
		const char *data = test_log_file(path, &len);
		if (!data)
			return -1;
		if (len > size)
			len = size;
		memcpy(buf, data, len);
		return (int)len;
	}
	f = fopen(path, "rb");
	if (!f)
		return -1;
	n = (int)fread(buf, 1, size, f);
	fclose(f);
	return n;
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

/* so_disc.c: the loader's block and the boot, as the tests set them (test_disc.c) */
#include "so_disc.h"
u8 host_disc_block[DISC_HANDOFF_SIZE];
SoDiscBoot host_disc_boot;

void so_platform_disc_handoff(u8 block[DISC_HANDOFF_SIZE], SoDiscBoot *boot)
{
	memcpy(block, host_disc_block, DISC_HANDOFF_SIZE);
	*boot = host_disc_boot;
}

int host_fs_wanted;
int so_fs_wanted(void) { return host_fs_wanted; }

int host_pool_fail, host_pool_lends, host_pool_returns;
u32 host_pool_size = 4653056;
static u8 *host_pool;
static u32 host_pool_have;
int so_ranked_pool_lend(u8 **mem, u32 *size)
{
	if (host_pool_fail)
		return host_pool_fail;
	if (host_pool_have != host_pool_size) {
		free(host_pool);
		host_pool = (u8 *)malloc(host_pool_size);
		host_pool_have = host_pool_size;
	}
	memset(host_pool, 0xA5, host_pool_size);	/* (whatever the disc cache left there) */
	*mem = host_pool;
	*size = host_pool_size;
	host_pool_lends++;
	return 0;
}
void so_ranked_pool_return(void)
{
	host_pool_returns++;
}

