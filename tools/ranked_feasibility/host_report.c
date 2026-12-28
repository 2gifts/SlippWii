/* FEASIBILITY ONLY: rf_report.c on a PC. Reads f32 bit patterns (hex, one a line) and prints each
 * one's decimal; then prints a report built from a made-up BD. measure_report.py checks both. */
#include <stdio.h>
#include <stdlib.h>
#include "global.h"
int rf_f32_decimal(u32 bits, char *out, int size);
typedef struct { const char *uid, *play_key, *iso_hash, *match_id; const char *player_uids[4]; int mode; } RfReportIds;
int rf_report_game(const u8 *bd, const RfReportIds *ids, char *out, int size);
int main(void)
{
	char line[64], out[200];
	static char json[4096];
	u8 bd[369] = {0xBD};
	unsigned bits;
	RfReportIds ids = {"uidA", "KEY", "0123abcd", "mode.ranked-x", {"uidA", "uidB", 0, 0}, 0};
	while (fgets(line, sizeof(line), stdin) && sscanf(line, "%x", &bits) == 1) {
		int n = rf_f32_decimal(bits, out, sizeof(out));
		printf("%08x %s\n", bits, n < 0 ? "ERR" : out);
	}
	bd[2] = 0; bd[3] = 0; bd[4] = 0x70; bd[5] = 0xF1;	/* 28913 frames */
	bd[14] = 0xFF; bd[15] = 2; bd[16] = 0xFF;
	bd[21 + 2] = 0x43; bd[21 + 3] = 0x16; bd[21 + 4] = 0x33; bd[21 + 5] = 0x33;	/* 150.2 */
	bd[57 + 0x0F] = 31;
	printf("REPORT %d %s\n", rf_report_game(bd, &ids, json, sizeof(json)), json);
	return 0;
}
