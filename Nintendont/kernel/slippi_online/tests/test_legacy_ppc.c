/* The loader's deleting of Ranked's old replay files (loader/source/ranked_legacy.c) on FatFS as the loader
 * builds it, over a RAM disk (tests/fat/host_fat.c): exactly the files Ranked's test builds made, and their
 * folder once empty; a player's own file kept, and the folder with it. A program of its own (run_tests.sh). */
#include <stdio.h>
#include <string.h>
#include "global.h"
#include "ranked_legacy.h"
#include "fat/host_fat.h"

static int failures, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("  %s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failures++; } } while (0)
#define CHECK_INT(a, e) do { long long a_ = (long long)(a), e_ = (long long)(e); checks++; if (a_ != e_) { \
	printf("  %s:%d: %s = %lld, expected %lld\n", __FILE__, __LINE__, #a, a_, e_); failures++; } } while (0)

#define DIR_ "/slippwii/ranked"

int main(void)
{
	char name[48];
	int i;
	CHECK_INT(host_fat_format(600000, 8), 0);
	/* no folder: nothing done */
	CHECK_INT(host_fat_mkdir("/slippwii"), 0);
	CHECK_INT(host_fat_make("/slippwii/config.ini", 100, 'c'), 0);
	CHECK_INT(ranked_legacy_clean("sd"), 0);
	CHECK_INT(host_fat_size("/slippwii/config.ini"), 100);

	/* every name Ranked made, beside a player's own file (and look-alikes): only Ranked's go */
	CHECK_INT(host_fat_mkdir(DIR_), 0);
	CHECK_INT(host_fat_make(DIR_ "/replays.bin", 3u << 20, 0), 0);
	CHECK_INT(host_fat_make(DIR_ "/replays.new", 1u << 20, 0), 0);
	for (i = 0; i < 16; i++) {
		snprintf(name, sizeof(name), DIR_ "/spool%02d.bin", i);
		CHECK_INT(host_fat_make(name, 4096, 1), 0);
	}
	CHECK_INT(host_fat_make(DIR_ "/mine.slp", 5000, 'm'), 0);
	CHECK_INT(host_fat_make(DIR_ "/spool16.bin", 10, 'x'), 0);
	CHECK_INT(host_fat_make("/slippwii/replays.bin", 10, 'y'), 0);
	CHECK_INT(ranked_legacy_clean("sd"), 18);
	CHECK_INT(host_fat_size(DIR_ "/replays.bin"), -1);
	CHECK_INT(host_fat_size(DIR_ "/replays.new"), -1);
	CHECK_INT(host_fat_size(DIR_ "/spool00.bin"), -1);
	CHECK_INT(host_fat_size(DIR_ "/spool15.bin"), -1);
	CHECK_INT(host_fat_size(DIR_ "/mine.slp"), 5000);
	CHECK_INT(host_fat_size(DIR_ "/spool16.bin"), 10);
	CHECK_INT(host_fat_size("/slippwii/replays.bin"), 10);
	CHECK_INT(host_fat_size("/slippwii/config.ini"), 100);
	/* the folder kept (not empty): a second boot deletes nothing */
	CHECK_INT(ranked_legacy_clean("sd"), 0);
	CHECK_INT(host_fat_size(DIR_ "/mine.slp"), 5000);

	/* the folder with only Ranked's files: they go, and then the folder; /slippwii stays */
	CHECK_INT(host_fat_delete(DIR_ "/mine.slp"), 0);
	CHECK_INT(host_fat_delete(DIR_ "/spool16.bin"), 0);
	CHECK_INT(host_fat_make(DIR_ "/replays.bin", 1u << 20, 0), 0);
	CHECK_INT(host_fat_remount(), 0);	/* (a new boot) */
	CHECK_INT(ranked_legacy_clean("sd"), 1);
	CHECK_INT(host_fat_mkdir(DIR_ "/x"), -1);	/* (the folder gone: no subfolder can be made in it) */
	CHECK_INT(ranked_legacy_clean("sd"), 0);
	CHECK_INT(host_fat_size("/slippwii/config.ini"), 100);
	CHECK_INT(host_fat_size("/slippwii/replays.bin"), 10);

	/* the card failing: nothing done, no crash */
	CHECK_INT(host_fat_mkdir(DIR_), 0);
	CHECK_INT(host_fat_make(DIR_ "/replays.bin", 4096, 0), 0);
	host_fat_removed(1);
	CHECK_INT(ranked_legacy_clean("sd"), 0);
	host_fat_removed(0);
	CHECK_INT(host_fat_remount(), 0);
	CHECK_INT(host_fat_size(DIR_ "/replays.bin"), 4096);
	host_fat_unmount();
	printf("%d checks, %d failures\n", checks, failures);
	return failures ? 1 : 0;
}
