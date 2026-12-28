/* slippi_online/so_ranked_send.c
 * The pure part of Ranked's worker (so_ranked_job.h): what a delivery came to, and what comes next.
 */
#include "so_ranked_job.h"
#include "so_ranked_replay.h"
#include "so_http.h"
#include "so_json.h"
#include "string.h"

int so_rkj_outcome(u8 kind, int res, int status, int cancelled, const u8 *body, u32 len, char *url, u32 url_size)
{
	SoJson v, f;
	int ok = 0;
	if (url_size)
		url[0] = '\0';
	if (res == SO_HTTP_UNSENT && cancelled)
		return -1;	/* (no byte of it left: it goes again) */
	if (res == SO_HTTP_REFUSED && (status == 401 || status == 403))
		return SO_RANKED_DENIED;
	if (res != 0)
		return SO_RANKED_FAILED;	/* (delivery unknown: a game report goes again, the same payload, so_rkj_retry_ms) */
	if (kind != SO_RANKED_EV_GAME_REPORT) {
		if (so_http_graphql(body, len, "reportOnlineMatchStatus", &v) == 0 && so_json_bool(&v, &ok) == 0 && ok)
			return SO_RANKED_SENT;
		return SO_RANKED_FAILED;
	}
	if (so_http_graphql(body, len, "reportOnlineGame", &v) < 0 || so_json_type(&v) != SO_JSON_OBJECT ||
	    so_json_get(&v, "success", &f) < 0 || so_json_bool(&f, &ok) < 0 || !ok)
		return SO_RANKED_FAILED;	/* (success false: its uploadUrl, if any, is not used) */
	if (url_size && so_json_get(&v, "uploadUrl", &f) == 0 && so_json_type(&f) == SO_JSON_STRING &&
	    so_json_string(&f, url, (int)url_size) < 0)
		url[0] = '\0';	/* (one that does not fit: no upload, the report stands) */
	return SO_RANKED_SENT;
}

int so_rkj_url_said(const u8 *body, u32 len, const char *url, u32 *n)
{
	SoJson v, f;
	*n = 0;
	if (so_http_graphql(body, len, "reportOnlineGame", &v) < 0 || so_json_type(&v) != SO_JSON_OBJECT)
		return SO_RKJ_URL_UNREAD;
	if (so_json_get(&v, "uploadUrl", &f) < 0)
		return SO_RKJ_URL_ABSENT;
	if (so_json_type(&f) == SO_JSON_NULL)
		return SO_RKJ_URL_NULL;
	if (so_json_type(&f) != SO_JSON_STRING)
		return SO_RKJ_URL_OTHER;
	if (url && url[0]) {
		*n = (u32)strlen(url);
		return SO_RKJ_URL_STRING;
	}
	*n = (u32)(f.end - f.start - 2);	/* (as sent, escapes and all) */
	return *n ? SO_RKJ_URL_TOO_LONG : SO_RKJ_URL_STRING;
}

int so_rkj_next_upload(const int *state, const u32 *deadline_ms, int n, int *ready, int *left)
{
	int i, best = -1;
	*ready = *left = 0;
	for (i = 0; i < n; i++) {
		if (state[i] < 0 || state[i] == SO_REP_NONE)
			continue;
		++*left;
		if (state[i] != SO_REP_READY)
			continue;
		++*ready;
		if (best < 0 || (s32)(deadline_ms[i] - deadline_ms[best]) < 0)
			best = i;
	}
	return best;
}

#define EXPIRES_MAX 604800	/* the longest a V4 signed URL lives: 7 days */

u32 so_rkj_url_life_ms(const char *url, int *read)
{
	static const char name[] = "X-Goog-Expires=";
	const char *q = url ? strchr(url, '?') : NULL;
	u32 secs = 0, n;
	int found = 0;
	*read = 0;
	while (q) {
		q++;	/* (past '?' or '&') */
		if (!strncmp(q, name, sizeof(name) - 1)) {
			const char *v = q + sizeof(name) - 1;
			if (found++)
				return SO_RKJ_URL_MODEL_MS;	/* (two: neither is trusted) */
			for (secs = 0, n = 0; *v >= '0' && *v <= '9'; v++, n++)
				if (n >= 6 || (secs = secs * 10 + (u32)(*v - '0')) > EXPIRES_MAX)
					return SO_RKJ_URL_MODEL_MS;
			if (!n || !secs || (*v && *v != '&'))
				return SO_RKJ_URL_MODEL_MS;
		}
		q = strchr(q, '&');
	}
	if (!found)
		return SO_RKJ_URL_MODEL_MS;
	*read = 1;
	return secs * 1000 > SO_RKJ_URL_MARGIN_MS ? secs * 1000 - SO_RKJ_URL_MARGIN_MS : 0;
}

int so_rkj_retry_ms(u8 kind, int out, int res, int tries, int stopping)
{
	if (kind != SO_RANKED_EV_GAME_REPORT || out != SO_RANKED_FAILED || res == SO_HTTP_INVALID || stopping ||
	    tries >= SO_RKJ_GAME_ATTEMPTS)
		return 0;
	return 100 * tries;
}

int so_rkj_pick(const SoRanked *set, int shutdown, int rank_due, int ended, int settled, int uploads_ready,
	int uploads_left, int held, SoRankedEvent *ev)
{
	int i;
	if (shutdown) {
		for (i = 0; i < SO_RANKED_SLOTS; i++)
			if (set->slot[i].state == SO_RANKED_SLOT_PENDING && set->slot[i].kind == SO_RANKED_EV_ABANDONED)
				break;
		if (i == SO_RANKED_SLOTS || !so_ranked_next(set, ev))
			return SO_RKJ_NONE;
		ev->slot = (u8)i;
		ev->kind = SO_RANKED_EV_ABANDONED;
		ev->game = set->slot[i].game;
		ev->tiebreak = set->slot[i].tiebreak;
		ev->report = NULL;
		return SO_RKJ_EVENT;
	}
	if (so_ranked_next_held(set, held, ev))
		return SO_RKJ_EVENT;
	if (rank_due)
		return SO_RKJ_RANK;
	if (uploads_ready)
		return SO_RKJ_UPLOAD;
	if (!ended || !settled || uploads_left || so_ranked_next(set, ev))	/* (a retry held: not over) */
		return SO_RKJ_NONE;
	return SO_RKJ_CLOSE;
}
