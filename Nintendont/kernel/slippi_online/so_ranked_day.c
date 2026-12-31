/* slippi_online/so_ranked_day.c
 * When Ranked Day is (so_ranked_day.h). No I/O.
 */
#include "so_ranked_day.h"
#include "so_util.h"
#include "string.h"

#define DAY 86400u
#define FIRST 1713168000u	/* 2024-04-15 08:00 UTC: FREE_ACCESS_OFFSET_FROM */
#define EVERY 4

static struct { volatile u32 utc, ms; } heard;	/* a server's time, and the kernel's when it came */

static int number(const char *t, int digits)
{
	int n = 0;
	for (; digits; digits--, t++) {
		if (*t < '0' || *t > '9')
			return -1;
		n = n * 10 + *t - '0';
	}
	return n;
}

u32 so_http_date(const char *t)
{
	static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
	int day, month, year, h, m, s, y;
	if (strlen(t) != 29 || t[3] != ',' || t[4] != ' ' || t[7] != ' ' || t[11] != ' ' || t[16] != ' ' || t[19] != ':' ||
	    t[22] != ':' || strncmp(t + 25, " GMT", 4))
		return 0;
	day = number(t + 5, 2);
	year = number(t + 12, 4);
	h = number(t + 17, 2);
	m = number(t + 20, 2);
	s = number(t + 23, 2);
	for (month = 0; month < 12 && strncmp(t + 8, months + month * 3, 3); month++)
		;
	if (month == 12 || day < 1 || day > 31 || year < 2024 || year > 2099 || h < 0 || h > 23 || m < 0 || m > 59 ||
	    s < 0 || s > 60)
		return 0;
	/* (days since 1970, the year begun in March: 2000 to 2099 has a leap day every fourth year) */
	month = month < 2 ? month + 10 : month - 2;
	y = month >= 10 ? year - 1 : year;
	return (u32)((y - 2000) * 365 + (y - 2000) / 4 + (month * 153 + 2) / 5 + day - 1 + 11017) * DAY +
		(u32)(h * 3600 + m * 60 + s);
}

int so_ranked_day(u32 utc, u32 *left)
{
	u32 at;
	if (utc < FIRST) {
		*left = FIRST - utc;
		return SO_RANKED_DAY_NEXT;
	}
	at = (utc - FIRST) % (EVERY * DAY);
	*left = (at < DAY ? DAY : EVERY * DAY) - at;
	return at < DAY ? SO_RANKED_DAY_NOW : SO_RANKED_DAY_NEXT;
}

void so_ranked_day_heard(const char *date, u32 now_ms)
{
	u32 utc = so_http_date(date);
	if (!utc)
		return;
	heard.ms = now_ms;
	heard.utc = utc;
}

void so_ranked_day_answer(u8 out[4], u32 now_ms)
{
	u32 left, minutes;
	memset(out, 0, 4);
	if (!heard.utc)
		return;
	out[0] = (u8)so_ranked_day(heard.utc + (now_ms - heard.ms) / 1000, &left);
	minutes = (left + 59) / 60;
	out[1] = (u8)(minutes / 1440);
	out[2] = (u8)(minutes / 60 % 24);
	out[3] = (u8)(minutes % 60);
}
