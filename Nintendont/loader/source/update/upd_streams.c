/* loader/source/update/upd_streams.c
 * The updater's streams (see upd_streams.h).
 */
#include "upd_streams.h"

#include <stdio.h>
#include <string.h>

/* ---- versions ---- */

static const char *digits(const char *s)
{
	const char *p = s;
	while (*p >= '0' && *p <= '9')
		p++;
	return p == s || p - s > 6 ? NULL : p;
}

static int name_ok(const char *s, size_t n)
{
	size_t i;
	if (n < 1 || n >= UPD_STREAM_NAME || s[0] < 'a' || s[0] > 'z')
		return 0;
	for (i = 1; i < n; i++)
		if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9')))
			return 0;
	return 1;
}

int upd_stream_of(const char *version, char stream[UPD_STREAM_NAME])
{
	const char *p = version, *dot;
	int i;
	for (i = 0; i < 3; i++) {
		p = digits(p);
		if (!p || (i < 2 && *p++ != '.'))
			return 0;
	}
	if (!*p) {
		strcpy(stream, UPD_STREAM_STABLE);
		return 1;
	}
	if (*p++ != '-')
		return 0;
	dot = strchr(p, '.');
	if (!dot || !name_ok(p, (size_t)(dot - p)))
		return 0;
	memcpy(stream, p, (size_t)(dot - p));
	stream[dot - p] = 0;
	p = digits(dot + 1);
	return p && !*p && strcmp(stream, UPD_STREAM_STABLE) != 0;
}

/* ---- the settings ---- */

static int has(const UpdStreams *s, const char *name)
{
	int i;
	for (i = 0; i < s->count; i++)
		if (strcmp(s->name[i], name) == 0)
			return 1;
	return 0;
}

static void add(UpdStreams *s, const char *name)
{
	if (s->count < UPD_STREAMS && !has(s, name))
		strcpy(s->name[s->count++], name);
}

int upd_streams_read(const char *text, const char *installed, UpdStreams *s)
{
	const char *line, *eol;
	memset(s, 0, sizeof(*s));
	add(s, UPD_STREAM_STABLE);
	for (line = text; *line; line = *eol ? eol + 1 : eol) {
		char name[UPD_STREAM_NAME];
		const char *v = strchr(line, '=');
		size_t n;
		eol = line + strcspn(line, "\r\n");
		if (!v || v > eol)
			continue;
		n = (size_t)(eol - ++v);
		if (!name_ok(v, n))
			continue;
		memcpy(name, v, n);
		name[n] = 0;
		if (strncmp(line, "stream=", 7) == 0)
			add(s, name);
		else if (strncmp(line, "selected=", 9) == 0)
			strcpy(s->selected, name);
	}
	if (s->selected[0] && has(s, s->selected))
		return 1;
	memset(s, 0, sizeof(*s));
	add(s, UPD_STREAM_STABLE);
	add(s, UPD_STREAM_BETA);
	if (!upd_stream_of(installed, s->selected))
		strcpy(s->selected, UPD_STREAM_STABLE);
	add(s, s->selected);
	return 0;
}

void upd_streams_write(const UpdStreams *s, char *text, int size)
{
	int i, n = snprintf(text, (size_t)size, "selected=%s\n", s->selected);
	for (i = 0; i < s->count && n < size; i++)
		n += snprintf(text + n, (size_t)(size - n), "stream=%s\n", s->name[i]);
}

void upd_streams_next(UpdStreams *s)
{
	int i;
	for (i = 0; i < s->count && strcmp(s->name[i], s->selected) != 0; i++)
		;
	strcpy(s->selected, s->name[i + 1 < s->count ? i + 1 : 0]);
}

int upd_streams_merge(UpdStreams *s, const UpdReleases *list, char fresh[UPD_STREAM_NAME])
{
	UpdStreams now;
	int i, changed;
	memset(&now, 0, sizeof(now));
	strcpy(now.selected, s->selected);
	add(&now, UPD_STREAM_STABLE);
	add(&now, UPD_STREAM_BETA);
	add(&now, s->selected);
	for (i = 0; i < list->count; i++)
		add(&now, list->release[i].stream);
	fresh[0] = 0;
	for (i = now.count - 1; i >= 0; i--)
		if (!has(s, now.name[i]))
			strcpy(fresh, now.name[i]);
	changed = memcmp(s, &now, sizeof(now)) != 0;
	*s = now;
	return changed;
}

/* ---- GitHub's list ----
 *
 * As much of JSON as walking through it needs: every value is stepped over whole, and only the keys asked
 * for, at their own place, are looked at. Release notes that quote such a key are inside a string. */

typedef struct {
	const char *p, *end;
	int bad;
} Json;

static char next(Json *j)
{
	while (j->p < j->end && (*j->p == ' ' || *j->p == '\t' || *j->p == '\r' || *j->p == '\n'))
		j->p++;
	return j->p < j->end ? *j->p : 0;
}

static int take(Json *j, char ch)
{
	if (next(j) != ch)
		return 0;
	j->p++;
	return 1;
}

/* A string into `out`; "" when it is too long or has an escape in it (none that is looked at has). */
static void string(Json *j, char *out, size_t size)
{
	size_t n = 0;
	int odd = 0;
	out[0] = 0;
	if (!take(j, '"')) {
		j->bad = 1;
		return;
	}
	for (; j->p < j->end && *j->p != '"'; j->p++) {
		if (*j->p == '\\') {
			odd = 1;
			j->p++;
			if (j->p == j->end)
				break;
		}
		if (n + 1 < size)
			out[n++] = *j->p;
		else
			odd = 1;
	}
	if (j->p == j->end) {
		j->bad = 1;
		return;
	}
	j->p++;
	out[odd ? 0 : n] = 0;
}

/* In an object or array: whether another item follows. `first`: none was read yet. */
static int more(Json *j, char close, int first)
{
	if (j->bad || take(j, close))
		return 0;
	if (!first && !take(j, ','))
		j->bad = 1;
	return !j->bad;
}

static int key(Json *j, char *out, size_t size)
{
	string(j, out, size);
	if (!take(j, ':'))
		j->bad = 1;
	return !j->bad;
}

static void skip(Json *j, int depth)
{
	char text[2], ch = next(j);
	int first;
	if (depth > 16) {
		j->bad = 1;
	} else if (ch == '"') {
		string(j, text, sizeof(text));
	} else if (ch == '{' || ch == '[') {
		j->p++;
		for (first = 1; more(j, ch == '{' ? '}' : ']', first); first = 0) {
			if (ch == '{' && !key(j, text, sizeof(text)))
				return;
			skip(j, depth + 1);
		}
	} else {	/* a number, true, false, null */
		const char *from = j->p;
		while (j->p < j->end && !strchr(",]} \t\r\n", *j->p))
			j->p++;
		if (j->p == from)
			j->bad = 1;
	}
}

static int assets(Json *j)
{
	char name[16];
	int first, inner, found = 0;
	if (!take(j, '['))
		j->bad = 1;
	for (first = 1; more(j, ']', first); first = 0) {
		if (!take(j, '{'))
			j->bad = 1;
		for (inner = 1; more(j, '}', inner); inner = 0) {
			if (!key(j, name, sizeof(name)))
				break;
			if (strcmp(name, "name") == 0 && next(j) == '"') {
				string(j, name, sizeof(name));
				found |= strcmp(name, "update.txt") == 0;
			} else {
				skip(j, 3);
			}
		}
	}
	return found;
}

int upd_releases_read(const uint8_t *json, uint32_t len, UpdReleases *list)
{
	Json j = { (const char *)json, (const char *)json + len, 0 };
	int first, inner;
	memset(list, 0, sizeof(*list));
	if (!take(&j, '['))
		return UPD_E_FORMAT;
	for (first = 1; more(&j, ']', first); first = 0) {
		char name[16], tag[25] = "";
		int pre = 0, manifest = 0;
		if (!take(&j, '{'))
			j.bad = 1;
		for (inner = 1; more(&j, '}', inner); inner = 0) {
			if (!key(&j, name, sizeof(name)))
				break;
			if (strcmp(name, "tag_name") == 0 && next(&j) == '"') {
				string(&j, tag, sizeof(tag));
			} else if (strcmp(name, "assets") == 0) {
				manifest = assets(&j);
			} else {
				if (strcmp(name, "prerelease") == 0)
					pre = next(&j) == 't';
				skip(&j, 1);
			}
		}
		if (!j.bad && tag[0] == 'v' && list->count < UPD_RELEASES) {
			UpdRelease *r = &list->release[list->count];
			/* (a pre-release with a plain version, as v0.1.0 was, is on no stream) */
			if (upd_stream_of(tag + 1, r->stream) && !(pre && strcmp(r->stream, UPD_STREAM_STABLE) == 0)) {
				strcpy(r->version, tag + 1);
				r->has_manifest = manifest;
				list->count++;
			}
		}
	}
	if (j.bad) {
		list->count = 0;
		return UPD_E_FORMAT;
	}
	return UPD_OK;
}

/* ---- what is offered ---- */

void upd_pick(const UpdReleases *list, const char *selected, const UpdRelease **best, const UpdRelease **missed)
{
	int i;
	*best = *missed = NULL;
	for (i = 0; i < list->count; i++) {
		const UpdRelease *r = &list->release[i], **to = r->has_manifest ? best : missed;
		if (strcmp(r->stream, selected) != 0 && strcmp(r->stream, UPD_STREAM_STABLE) != 0)
			continue;
		if (!*to || upd_version_cmp(r->version, (*to)->version) > 0)
			*to = r;
	}
	if (*best && *missed && upd_version_cmp((*missed)->version, (*best)->version) <= 0)
		*missed = NULL;
}

/* Whether `version`, which is stable or on the chosen stream, is to replace `installed` as a newer one.
 * 2.0.0-beta.3 and 2.0.0-rewrite.5 have no order: each stream counts its own N. The player chose the stream
 * that `version` is on, so it is the one to have. */
static int supersedes(const char *version, const char *installed)
{
	char to[UPD_STREAM_NAME], from[UPD_STREAM_NAME];
	size_t n = strcspn(version, "-");
	if (upd_stream_of(version, to) && upd_stream_of(installed, from) && strcmp(to, from) != 0 &&
	    version[n] && installed[strcspn(installed, "-")] &&
	    n == strcspn(installed, "-") && strncmp(version, installed, n) == 0)
		return 1;
	return upd_version_cmp(version, installed) > 0;
}

int upd_offer(const char *installed, const char *version, const char *selected, int by_hand)
{
	char stream[UPD_STREAM_NAME];
	if (supersedes(version, installed))
		return UPD_OFFER_NEWER;
	if (!by_hand || strcmp(version, installed) == 0 || !upd_stream_of(installed, stream) ||
	    strcmp(stream, UPD_STREAM_STABLE) == 0 || strcmp(stream, selected) == 0)
		return UPD_OFFER_NONE;
	return UPD_OFFER_OLDER;
}

/* ---- the look ---- */

static int get_list(const UpdSource *src, int tries, const char *agent, UpdReleases *list, char *err, int err_size)
{
	uint8_t *json = (uint8_t *)upd_plat_alloc(UPD_LIST_MAX);
	uint32_t got = 0;
	int res, n;
	if (!json) {
		snprintf(err, (size_t)err_size, "out of memory");
		return UPD_E_MEMORY;
	}
	for (n = 1;; n++) {
		res = upd_http_get(src->list, json, UPD_LIST_MAX, &got, src->flags, agent, NULL, NULL, err, err_size);
		if (res == 200 || !upd_worth_retry(res) || n >= tries)
			break;
		upd_plat_retry(n + 1, tries);
	}
	if (res == 200) {
		res = upd_releases_read(json, got, list);
		if (res != UPD_OK)
			snprintf(err, (size_t)err_size, "GitHub's list of releases cannot be read");
	}
	upd_plat_free(json);
	return res;
}

static int has_stable(const UpdReleases *list)
{
	int i;
	for (i = 0; i < list->count; i++)
		if (strcmp(list->release[i].stream, UPD_STREAM_STABLE) == 0)
			return 1;
	return 0;
}

/* The latest stable release's update.txt. Betas' are signed with the same key, so the version is looked at
 * too: a beta that was published as the latest by mistake, or was put in its place on the way here, must not
 * reach somebody who chose stable. */
static int check_latest(const UpdSource *src, const char *agent, UpdManifest *m, char *err, int err_size)
{
	char stream[UPD_STREAM_NAME];
	int res = upd_check(src->latest, src->key, src->flags, agent, m, err, err_size);
	if (res == UPD_OK && (!upd_stream_of(m->version, stream) || strcmp(stream, UPD_STREAM_STABLE) != 0)) {
		snprintf(err, (size_t)err_size, "the latest release, %s, is not a stable version", m->version);
		return UPD_E_FORMAT;
	}
	return res;
}

int upd_look(const UpdSource *src, UpdStreams *s, const char *installed, int by_hand, const char *agent,
	UpdLook *look, char *err, int err_size)
{
	static UpdReleases list;
	const UpdRelease *best, *missed;
	char url[256];
	int res, stable = strcmp(s->selected, UPD_STREAM_STABLE) == 0;

	memset(look, 0, sizeof(*look));
	if (src->list && (by_hand || !stable)) {
		/* (on stable it only brings the names: one try, not a wait for them) */
		res = get_list(src, stable ? 1 : UPD_CHECK_TRIES, agent, &list, err, err_size);
		if (res == UPD_OK && by_hand)
			look->streams_changed = upd_streams_merge(s, &list, look->fresh);
		if (res != UPD_OK && !stable)
			return res;
	}
	if (stable || !src->list) {
		res = check_latest(src, agent, &look->m, err, err_size);
		if (res == UPD_OK)
			look->offer = upd_offer(installed, look->m.version, s->selected, by_hand);
		return res;
	}

	upd_pick(&list, s->selected, &best, &missed);
	/* So many pre-releases since the last stable one that the list ends before it: it is asked for by
	 * itself. (404: there is none, or none that can be installed from here.) */
	if (!has_stable(&list)) {
		res = check_latest(src, agent, &look->m, err, err_size);
		if (res != UPD_OK && res != 404)
			return res;
		if (res == UPD_OK && (!best || upd_version_cmp(look->m.version, best->version) > 0)) {
			if (missed && upd_version_cmp(missed->version, look->m.version) > 0 &&
			    supersedes(missed->version, installed))
				strcpy(look->missed, missed->version);
			look->offer = upd_offer(installed, look->m.version, s->selected, by_hand);
			return UPD_OK;
		}
		memset(&look->m, 0, sizeof(look->m));
		err[0] = 0;
	}
	if (missed && supersedes(missed->version, installed))
		strcpy(look->missed, missed->version);
	if (!best) {
		snprintf(err, (size_t)err_size, "no recent release can be installed from here");
		return UPD_E_FORMAT;
	}
	look->offer = upd_offer(installed, best->version, s->selected, by_hand);
	if (look->offer == UPD_OFFER_NONE) {
		strcpy(look->m.version, best->version);
		return UPD_OK;
	}
	snprintf(url, sizeof(url), "%sv%s/update.txt", src->download, best->version);
	res = upd_check(url, src->key, src->flags, agent, &look->m, err, err_size);
	if (res == UPD_OK && strcmp(look->m.version, best->version) != 0) {
		snprintf(err, (size_t)err_size, "%s's update information is for %s", best->version, look->m.version);
		return UPD_E_FORMAT;
	}
	return res;
}
