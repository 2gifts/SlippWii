/* slippi_online/so_disc.c
 * The disc check and Ranked's prerequisites (see so_disc.h).
 */
#include "so_disc.h"
#include "so_config.h"	/* SO_SLIPPI_NEXT */
#include "so_mm.h"	/* SO_MODE_* */
#include "so_platform.h"
#include "so_util.h"
#include "string.h"

#if SO_SLIPPI_NEXT
const char *const so_ranked_files[] = { "GameSetup.dat", "GameSetup_gui.dat", "SlippiCSS.dat", "SlippiCSS_gui.dat" };
#else
const char *const so_ranked_files[] = { "GameSetup.dat", "GameSetup_gui.dat", "SlippiCSS.dat", "slpCSS.dat" };
#endif
const int so_ranked_file_count = sizeof(so_ranked_files) / sizeof(so_ranked_files[0]);

int so_disc_check(const u8 b[DISC_HANDOFF_SIZE], const SoDiscBoot *boot, SoDisc *out)
{
	int i;
	memset(out, 0, sizeof(*out));
	out->status = SO_DISC_INVALID;
	if (memcmp(b, "SWDH", 4) != 0 || b[4] != DISC_HANDOFF_VERSION || b[5] == DISC_HANDOFF_NONE ||
	    b[5] >= DISC_HANDOFF_STATUS_COUNT || b[6] >= DISC_FORMAT_COUNT ||
	    disc_handoff_get32(b + 60) != disc_handoff_crc32(0, b, 60))
		return out->status;
	if (b[40] >= DISC_VERDICT_COUNT)
		return out->status;
	for (i = 41; i < 60; i++)
		if (b[i])
			return out->status;
	/* About the game this kernel boots? */
	out->status = SO_DISC_STALE;
	if (disc_handoff_get32(b + 16) != disc_handoff_path_crc(boot->game_path) ||
	    disc_handoff_get32(b + 20) != boot->use_usb)
		return out->status;
	out->format = b[6];
	out->flags = b[7];
	if (b[5] == DISC_HANDOFF_OK || b[5] == DISC_HANDOFF_KNOWN_DESYNC || b[5] == DISC_HANDOFF_NOT_COMPUTED) {
		/* The file the loader looked at is the one the kernel opened (any file format: its
		 * digest is of the file as stored). */
		if (!boot->iso_open || b[6] == DISC_FORMAT_FST || b[6] == DISC_FORMAT_DRIVE ||
		    disc_handoff_get32(b + 8) != boot->iso_size || disc_handoff_get32(b + 12) != boot->iso_cluster)
			return out->status;
		if (b[5] != DISC_HANDOFF_NOT_COMPUTED) {
			memcpy(out->digest, b + 24, 16);
			out->verdict = b[40];
		}
	}
	out->status = b[5];
	return out->status;
}

void so_disc_hex(const SoDisc *disc, char out[33])
{
	static const char digits[] = "0123456789abcdef";
	int i;
	out[0] = '\0';
	if (disc->status != DISC_HANDOFF_OK && disc->status != DISC_HANDOFF_KNOWN_DESYNC)
		return;
	for (i = 0; i < 16; i++) {
		out[i * 2] = digits[disc->digest[i] >> 4];
		out[i * 2 + 1] = digits[disc->digest[i] & 15];
	}
	out[32] = '\0';
}

static const char *status_text(int s)
{
	static const char *const status[DISC_HANDOFF_STATUS_COUNT] = {
		"no check this boot", "not checked yet", "checked", "known to desync", "no image file", "not NTSC 1.02",
		"unreadable",
	};
	return s == SO_DISC_STALE ? "another file's check" :
		s >= 0 && s < DISC_HANDOFF_STATUS_COUNT ? status[s] : "no check (a damaged block)";
}

static const char *format_text(int f)
{
	static const char *const format[DISC_FORMAT_COUNT] = {
		"unknown", "an image file", "a trimmed image file", "a CISO file", "an extracted game", "the disc drive",
		"a multi-game image file",
	};
	return f >= 0 && f < DISC_FORMAT_COUNT ? format[f] : "unknown";
}

void so_disc_report(const SoDisc *disc, char *out, int size)
{
	static const char *const verdict[DISC_VERDICT_COUNT] = {
		"", ", not on the Slippi Launcher's list (modified, damaged or trimmed)", ", a known good NTSC 1.02",
		", one the Slippi Launcher refuses",
	};
	char id[33];
	so_disc_hex(disc, id);
	id[8] = '\0';
	so_snprintf(out, size, "%s, %s%s%s%s", status_text(disc->status), format_text(disc->format),
		verdict[disc->verdict], id[0] ? "; MD5 " : "", id);
}

void so_disc_say(const SoDisc *disc, char *out, int size)
{
	int s = disc ? disc->status : SO_DISC_INVALID, f = disc ? disc->format : 0;
	so_snprintf(out, size, "%s, %s; isoHash %s", status_text(s), format_text(f),
		s == DISC_HANDOFF_OK ? "the image's MD5" : "empty");
}

static void read_boot(SoDisc *disc)
{
	u8 block[DISC_HANDOFF_SIZE];
	SoDiscBoot boot;
	so_platform_disc_handoff(block, &boot);
	so_disc_check(block, &boot, disc);
}

void so_disc_report_now(char *out, int size)
{
	SoDisc disc;
	read_boot(&disc);
	so_disc_report(&disc, out, size);
}

const SoDisc *so_disc_current(void)
{
	static SoDisc disc;
	static int read;
	if (!read) {
		read_boot(&disc);
		read = 1;
	}
	return &disc;
}

#define DESYNC_REFUSAL "Cannot queue for this mode with a modded ISO known to desync"

const char *so_disc_search_refusal(const SoDisc *disc, int mode)
{
	if (mode != SO_MODE_UNRANKED && mode != SO_MODE_RANKED && mode != SO_MODE_PARTY)
		return NULL;
	return disc && disc->status == DISC_HANDOFF_KNOWN_DESYNC ? DESYNC_REFUSAL : NULL;
}

int so_ranked_prereq(const SoRankedPrereq *in)
{
	const SoDisc *d = in->disc;
	int i;
	switch (d ? d->status : SO_DISC_INVALID) {
	case DISC_HANDOFF_OK:
	case DISC_HANDOFF_NO_FILE:	/* treated as Slippi Dolphin's failed check: no digest */
	case DISC_HANDOFF_UNREADABLE:
		break;
	case DISC_HANDOFF_KNOWN_DESYNC:
		return SO_PREREQ_DISC_KNOWN_DESYNC;
	case DISC_HANDOFF_NOT_COMPUTED:
		return SO_PREREQ_DISC_NOT_VERIFIED;
	case DISC_HANDOFF_WRONG_GAME:
		return SO_PREREQ_DISC_WRONG_GAME;
	default:
		return SO_PREREQ_DISC_NO_CHECK;
	}
	if (!(d->flags & DISC_FLAG_FILES_READY))
		return SO_PREREQ_FILES_NOT_READY;
	for (i = 0; i < so_ranked_file_count; i++)
		if (!in->file_size || in->file_size(so_ranked_files[i]) == 0)
			return SO_PREREQ_FILE_MISSING;
	if (in->test_files)
		return SO_PREREQ_TEST_FILES;
	if (in->codeset_len == 0)
		return SO_PREREQ_NO_CODESET;
	if (!in->rollback || !in->scratch_free)
		return SO_PREREQ_NO_ROLLBACK;
	return SO_PREREQ_OK;
}

const char *so_ranked_prereq_text(int reason)
{
	static const char *const text[SO_PREREQ_COUNT] = {
		"Ready",
		"Disc not checked: start SlippWii again",
		"Ranked needs NTSC Melee 1.02",
		"Disc not checked yet: restart SlippWii and let the check finish",
		DESYNC_REFUSAL,
		"Slippi's files are not ready: start SlippWii again",
		"A Slippi file is missing: copy SlippWii again",
		"Test files in use",
		"Slippi's online codes are missing",
		"Rollback is not available",
	};
	return reason >= 0 && reason < SO_PREREQ_COUNT ? text[reason] : "Not ready";
}
