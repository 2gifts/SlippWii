/* A real-time, threaded stand-in for so_platform.c (pthreads, the host clock). */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
#include <unistd.h>
#include "slippi_online/so_platform.h"

volatile SoTrace so_traces[SO_THREAD_COUNT];
const char *volatile so_phase;
volatile u32 so_step_pause_us;
volatile u32 so_timer_failures;
int so_ppc_scratch_free;

u64 so_time_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (u64)t.tv_sec * 1000000 + t.tv_nsec / 1000; }
u32 so_time_ms(void) { return (u32)(so_time_us() / 1000); }
void so_sleep_us(u32 us) { if (us) usleep(us); }
u32 so_ticks(void) { return so_time_ms(); }
u32 so_ticks_to_ms(u32 t) { return t; }
u32 so_random(void) { return (u32)random(); }

/* Mutexes and events: pointers to pthread objects kept in the queue field. */
typedef struct { pthread_mutex_t m; pthread_cond_t c; int pending; } Ev;
int so_mutex_init(SoMutex *m) { pthread_mutex_t *p = malloc(sizeof(*p)); pthread_mutex_init(p, NULL); m->queue = (s32)(uintptr_t)p; return 0; }
void so_mutex_lock(SoMutex *m) { pthread_mutex_lock((pthread_mutex_t *)(uintptr_t)m->queue); }
void so_mutex_unlock(SoMutex *m) { pthread_mutex_unlock((pthread_mutex_t *)(uintptr_t)m->queue); }
int so_event_init(SoEvent *e) { Ev *v = calloc(1, sizeof(*v)); pthread_mutex_init(&v->m, NULL); pthread_cond_init(&v->c, NULL); e->queue = (s32)(uintptr_t)v; return 0; }
void so_event_signal(SoEvent *e) { Ev *v = (Ev *)(uintptr_t)e->queue; pthread_mutex_lock(&v->m); v->pending = 1; pthread_cond_signal(&v->c); pthread_mutex_unlock(&v->m); }
int so_event_wait(SoEvent *e, u32 timeout_us)
{
	Ev *v = (Ev *)(uintptr_t)e->queue;
	int got;
	pthread_mutex_lock(&v->m);
	if (!v->pending) {
		if (timeout_us) {
			struct timespec t;
			clock_gettime(CLOCK_REALTIME, &t);
			t.tv_nsec += (long)(timeout_us % 1000000) * 1000;
			t.tv_sec += timeout_us / 1000000 + t.tv_nsec / 1000000000;
			t.tv_nsec %= 1000000000;
			pthread_cond_timedwait(&v->c, &v->m, &t);
		} else {
			while (!v->pending)
				pthread_cond_wait(&v->c, &v->m);
		}
	}
	got = v->pending;
	v->pending = 0;
	pthread_mutex_unlock(&v->m);
	return got;
}

typedef struct { u32 (*entry)(void *); void *arg; } Start;
static void *trampoline(void *p) { Start s = *(Start *)p; free(p); s.entry(s.arg); return NULL; }
s32 so_thread_start(u32 (*entry)(void *), void *arg, void *stack_top, u32 stack_size, u32 priority)
{
	pthread_t t; Start *s = malloc(sizeof(*s));
	(void)stack_top; (void)stack_size; (void)priority;
	s->entry = entry; s->arg = arg;
	if (pthread_create(&t, NULL, trampoline, s)) return -1;
	pthread_detach(t);
	return 1;
}

int host_log_echo = 1;
void so_log(const char *fmt, ...) { va_list ap; if (!host_log_echo) return; va_start(ap, fmt); printf("    [log] "); vprintf(fmt, ap); printf("\n"); va_end(ap); fflush(stdout); }
void so_log_private(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vprintf(fmt, ap); printf("\n"); va_end(ap); }
int so_platform_init(void) { return 0; }
size_t so_test_strlcpy(char *dest, const char *src, size_t size) { size_t n = strlen(src); if (size) { size_t c = n < size - 1 ? n : size - 1; memcpy(dest, src, c); dest[c] = 0; } return n; }
void udelay(int us) { usleep(us); }
void mdelay(int ms) { usleep(ms * 1000); }

/* kernel.ld's stack symbols (the host's threads have stacks of their own) */
char __slippi_online_done_stack_addr, __slippi_online_done_stack_size;
char __slippi_online_rx_stack_addr, __slippi_online_rx_stack_size;

/* lwIP's asserts, on in these tests (RTLK_LWIP_ASSERTS) */
void rtlk_assert_failed(const char *what, const char *file, int line)
{
	printf("FAIL: lwIP assert \"%s\" (%s:%d)\n", what, file, line);
	fflush(stdout);
	_exit(1);
}
