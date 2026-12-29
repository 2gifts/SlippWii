/* Test controls for host_platform.c. */
#ifndef HOST_PLATFORM_H
#define HOST_PLATFORM_H

#include "global.h"

void test_set_time_us(u64 us);
void test_advance_us(u64 us);
void test_log_echo(int on);
const char *test_last_log(void);
/* The disc so_disc_read reads (NULL: none). */
void test_set_disc(const u8 *disc, u32 len);
/* The files under /slippwii/logs are kept in memory: one's bytes (NULL: no such file), and all gone */
const char *test_log_file(const char *path, u32 *len);
void test_log_files_reset(void);
extern int host_mutex_taken;	/* another thread has every lock (so_mutex_try) */
extern int host_diag_log;	/* what so_diag_log_setting says */
extern int host_log_files_fail;	/* writes there fail (no card) */
/* so_set_my_priority: the priority now (0x30 at start) and the changes made */
extern int host_priority, host_priority_changes;
/* so_fs_lock: holds taken, the depth now, holds taken inside another (none, ever) */
extern int host_fs_holds, host_fs_depth, host_fs_nested;
/* so_fs_wanted's answer */
extern int host_fs_wanted;
/* so_ranked_pool_lend: fails with host_pool_fail when nonzero, else host_pool_size bytes (filled with 0xA5
 * at each lend); lends and returns counted */
extern int host_pool_fail, host_pool_lends, host_pool_returns;
extern u32 host_pool_size;

#endif
