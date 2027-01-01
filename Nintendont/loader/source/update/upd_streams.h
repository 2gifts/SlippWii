/* loader/source/update/upd_streams.h
 * The updater's streams: which releases an installed copy follows ("Update Stream" in the settings).
 *
 * A release's tag says its stream: "v1.10.0-beta.4" is on "beta", "v1.10.0" on "stable". GitHub's list
 * of releases says which streams there are, so a new one needs no new SlippWii. A copy is offered the
 * highest version of its stream and of stable.
 *
 * The list is not signed and is not trusted: it only says which release's update.txt to ask for, and
 * that is signed (upd_core.h).
 */
#ifndef UPD_STREAMS_H
#define UPD_STREAMS_H

#include "upd_core.h"

#define UPD_STREAM_STABLE "stable"
#define UPD_STREAM_BETA "beta"
#define UPD_STREAMS 8			/* the most the settings hold */
#define UPD_STREAM_NAME 13		/* a name and its end: 12 letters */
#define UPD_STREAMS_TEXT 256		/* room for the settings as text */
#define UPD_RELEASES 30			/* how many the list is asked for (update.c) */
#define UPD_LIST_MAX (1u << 20)		/* bytes of GitHub's list: 30 releases were 203 KB in 2026-12 */

typedef struct {
	char selected[UPD_STREAM_NAME];
	int count;
	char name[UPD_STREAMS][UPD_STREAM_NAME];	/* stable first */
} UpdStreams;

typedef struct {
	char version[24];			/* the tag without its "v" */
	char stream[UPD_STREAM_NAME];
	int has_manifest;			/* an update.txt is attached: it can be installed from here */
} UpdRelease;

typedef struct {
	int count;
	UpdRelease release[UPD_RELEASES];
} UpdReleases;

/* The stream of a version, "1.10.0" or "1.10.0-beta.4": 1, or 0 when it is neither of the two forms. */
int upd_stream_of(const char *version, char stream[UPD_STREAM_NAME]);

/* The settings from the card's text: 1, or 0 when there is none or it is damaged. Then they are stable and
 * beta, with the stream of `installed` selected: somebody who put a beta on the card goes on getting them. */
int upd_streams_read(const char *text, const char *installed, UpdStreams *s);
void upd_streams_write(const UpdStreams *s, char *text, int size);
/* The next stream is the selected one; after the last, the first. */
void upd_streams_next(UpdStreams *s);
/* The streams anew from the releases: stable, beta, the selected one, and what else has a release. `fresh` gets
 * the first that was not there before, or "". Returns whether anything changed. */
int upd_streams_merge(UpdStreams *s, const UpdReleases *list, char fresh[UPD_STREAM_NAME]);

/* GitHub's list (api.github.com, /repos/.../releases) read: UPD_OK or UPD_E_FORMAT. A release whose tag is
 * no version of ours is left out. */
int upd_releases_read(const uint8_t *json, uint32_t len, UpdReleases *list);

/* What `selected` is to have: the highest version of it and of stable that can be installed (`best`), and a
 * higher one that can't because it has no update.txt (`missed`). NULL: none. */
void upd_pick(const UpdReleases *list, const char *selected, const UpdRelease **best, const UpdRelease **missed);

enum { UPD_OFFER_NONE, UPD_OFFER_NEWER, UPD_OFFER_OLDER };
/* What `version` (stable, or on `selected`) is to a copy that is `installed`. The same X.Y.Z on another
 * stream counts as newer, whatever the two N are. Older only when a person asks (`by_hand`), and only for a
 * copy from a stream it no longer follows: it would wait for a higher number otherwise, maybe for months. */
int upd_offer(const char *installed, const char *version, const char *selected, int by_hand);

/* Where to ask: GitHub (update.c), or a test's server. */
typedef struct {
	const char *list;	/* the releases; NULL: not asked for (tests) */
	const char *latest;	/* the latest stable release's update.txt */
	const char *download;	/* a release's files are under this, "vX.Y.Z/update.txt" */
	const unsigned char *key;
	int flags;
} UpdSource;

typedef struct {
	UpdManifest m;			/* only its version is set when nothing is offered from a list */
	int offer;			/* UPD_OFFER_* */
	char missed[24];		/* a higher version that has to be installed with a computer, or "" */
	char fresh[UPD_STREAM_NAME];	/* a stream that is new in the settings, or "" */
	int streams_changed;		/* `s` is to be written */
} UpdLook;

/* The whole look for an update. By hand the streams are brought up to date too. On stable the update comes
 * from `latest` and a list that can't be had is no error; on another stream it is one, for nothing could
 * then be said about that stream; `latest` is asked there only when the list has no stable release.
 * Returns what upd_check does. */
int upd_look(const UpdSource *src, UpdStreams *s, const char *installed, int by_hand, const char *agent,
	UpdLook *look, char *err, int err_size);

#endif
