/* slippi_online/so_config.c
 * config.ini and user.json (see so_config.h).
 */
#include "so_config.h"
#include "so_alloc.h"
#include "so_http.h"
#include "so_json.h"
#include "so_mm.h"
#include "so_platform.h"
#include "so_util.h"
#include "string.h"

void so_config_defaults(SoConfig *config)
{
	memset(config, 0, sizeof(*config));
	config->rollback_wait_ms = 11;	/* see input_wait in tools/rollback/rollback.c */
	config->rollback_early = 1;	/* early rollback: rb_idle in tools/rollback/rollback.c (on since 2026-11-23: docs/FINDINGS.md) */
	config->rollback_refresh = 2;	/* a rollback's frames take the opponent's inputs that came during it (rollback.c, rb_refresh) */
	config->rollback_skipcap = 2;	/* a heavy rollback pass leaves out a capture (rollback.c, skip_capture): X+1's when its input is final;
					 * in deeper passes the new frame's, when the pass runs late */
	config->rollback_refresh_early = 1;	/* and those still waiting for the network thread (so_netplay.c, early_put) */
	config->rollback_poll_early_us = 5500;
	config->rollback_poll_deep_us = 2500;
	strlcpy(config->user_path, SO_USER_PATH, sizeof(config->user_path));
	strlcpy(config->mm_url, SO_MM_URL_DEFAULT, sizeof(config->mm_url));
	strlcpy(config->stun_hosts, SO_STUN_HOSTS_DEFAULT, sizeof(config->stun_hosts));
	strlcpy(config->app_version, SO_APP_VERSION_DEFAULT, sizeof(config->app_version));
	config->client_name_mode = SO_CLIENT_NAME_MODE;
	config->delay = 1;	/* (the delay that equals a tournament console: docs/INPUT_DELAY.md; 2 until 1.8.3) */
	config->rollback = 1;	/* (the default since 1.4.0; 0 in config.ini: the game waits for late inputs, as 1.3 did) */
	config->boot_quiet_s = 60;
	config->selftest_stage_pause_s = 3;
	config->online_main_priority = 0x7C;
	config->online_loop_us = 500;
	config->multi_delay_room_ms = 20;
	config->multi_hold_ms = 4;	/* (2026-11-19, 64 Teams games: 30% fewer frames waited at 144 ms, the same elsewhere) */
	config->multi_stream = 100;	/* (1 in config.ini: a send a frame, as it was; 0: not while the game runs) */
	config->rollback_direct = 1;	/* (on since 1.4.0-beta.3; 0 in config.ini is the off-switch) */
	config->rollback_direct_ping_ms = 193;	/* 160 ms at 1 delay frame (193 - 33) */
	config->rollback_direct_try_ms = 0;
	config->rollback_direct_early_ms = 20;
	config->test_spike_every = 300;
	config->fast_ack = 1;
	config->log_port = 51450;
	config->selftest_frames = 600;
	config->chat = 1;
	config->input_suggestions = 1;
	config->rumble = 1;
	config->ping_display = 1;
}

static int parse_ranged(const char *value, long min, long max, long *out)
{
	const char *end;
	long v = so_parse_long(value, &end);
	if (end == value || *end != '\0' || v < min || v > max)
		return -1;
	*out = v;
	return 0;
}

static int copy_value(char *out, int size, const char *value)
{
	if ((int)strlen(value) >= size)
		return -1;
	strlcpy(out, value, size);
	return 0;
}

/* 2 * size hex digits into bytes: 0, or -1. */
static int parse_hex(const char *value, u8 *out, int size)
{
	int i;
	if ((int)strlen(value) != 2 * size)
		return -1;
	for (i = 0; i < 2 * size; i++) {
		char ch = value[i];
		int digit = ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 :
			ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1;
		if (digit < 0)
			return -1;
		out[i / 2] = (u8)(i & 1 ? out[i / 2] | digit : digit << 4);
	}
	return 0;
}

/* (in any case: a name is the same host, and a test's settings must never be honoured for it) */
static int names_slippi(const char *s)
{
	static const char want[] = "slippi.gg";
	for (; *s; s++) {
		int i;
		for (i = 0; want[i]; i++) {
			char c = s[i];
			if (c >= 'A' && c <= 'Z')
				c = (char)(c + ('a' - 'A'));
			if (c != want[i])
				break;
		}
		if (!want[i])
			return 1;
	}
	return 0;
}

/* Applies one setting; returns < 0 for a bad value or unknown key. */
static int apply(SoConfig *c, const char *key, const char *value)
{
	long v;
	/* (Ranked's services: a test build's only; a release does not know these keys) */
	if (so_config_test_build()) {
		if (!strcmp(key, "test_api_addr"))
			return so_parse_ipv4(value, &c->test_api_addr);
		if (!strcmp(key, "ranked_api_url"))
			return copy_value(c->ranked_api_url, sizeof(c->ranked_api_url), value);
		if (!strcmp(key, "ranked_users_url"))
			return copy_value(c->ranked_users_url, sizeof(c->ranked_users_url), value);
		if (!strcmp(key, "test_ranked_watch_s")) {
			if (parse_ranged(value, 1, 255, &v) < 0)
				return -1;
			c->test_ranked_watch_s = (u8)v;
			return 0;
		}
		if (!strcmp(key, "test_ranked_no_capture")) {
			if (parse_ranged(value, 0, 1, &v) < 0)
				return -1;
			c->test_ranked_no_capture = (u8)v;
			return 0;
		}
		if (!strcmp(key, "test_ranked_discard")) {
			if (parse_ranged(value, 0, 1, &v) < 0)
				return -1;
			c->test_ranked_discard = (u8)v;
			return 0;
		}
		if (!strcmp(key, "test_quality_frame")) {
			if (parse_ranged(value, 0, 65535, &v) < 0)
				return -1;
			c->test_quality_frame = (u16)v;
			return 0;
		}
	}
	if (!strcmp(key, "user_path"))
		return copy_value(c->user_path, sizeof(c->user_path), value);
	if (!strcmp(key, "mm_host")) {
		/* Slippi 3.6.4's ENet service, retired. A config that names it is a stale one or a
		 * test's: Slippi's own host still means Slippi's service; any other leaves none, so the
		 * search fails (so_client.c) instead of reaching Slippi's with a test's account (an
		 * mm_url line after it chooses again). */
		strlcpy(c->mm_url, names_slippi(value) ? SO_MM_URL_DEFAULT : "", sizeof(c->mm_url));
		return 0;
	}
	if (!strcmp(key, "mm_url"))
		return copy_value(c->mm_url, sizeof(c->mm_url), value);
	if (!strcmp(key, "stun_hosts"))
		return copy_value(c->stun_hosts, sizeof(c->stun_hosts), value);
	if (!strcmp(key, "test_files_root"))
		return copy_value(c->test_files_root, sizeof(c->test_files_root), value);
	if (!strcmp(key, "test_mm_addr"))
		return so_parse_ipv4(value, &c->test_mm_addr);
	if (!strcmp(key, "test_tls_root")) {
		c->test_tls_root_set = parse_hex(value, c->test_tls_root, sizeof(c->test_tls_root)) == 0;
		return c->test_tls_root_set ? 0 : -1;
	}
	if (!strcmp(key, "app_version"))
		return copy_value(c->app_version, sizeof(c->app_version), value);
	if (!strcmp(key, "selftest_code"))
		return copy_value(c->selftest_code, sizeof(c->selftest_code), value);
	if (!strcmp(key, "lan_ip"))
		return so_parse_ipv4(value, &c->lan_ip);
	if (!strcmp(key, "log_host"))
		return so_parse_endpoint(value, &c->log_host, &c->log_port) == 0 ? 0 :
			so_parse_ipv4(value, &c->log_host);

#define RANGED(name, field, min, max) \
	if (!strcmp(key, name)) { \
		if (parse_ranged(value, min, max, &v) < 0) \
			return -1; \
		c->field = v; \
		return 0; \
	}
	RANGED("test_client_name", client_name_mode, 0, 2)
	RANGED("local_port", local_port, 0, 65535)
	RANGED("delay", delay, 1, 9)
	RANGED("log_packets", log_packets, 0, 1)
	RANGED("boot_quiet_s", boot_quiet_s, 0, 255)
	RANGED("status_beacon", status_beacon, 0, 1)
	RANGED("ack_delay_us", ack_delay_us, 0, 50000)
	RANGED("fast_ack", fast_ack, 0, 1)
	RANGED("selftest", selftest, 0, 1)
	RANGED("selftest_frames", selftest_frames, 1, 36000)
	RANGED("selftest_allow_real_mm", selftest_allow_real_mm, 0, 1)
	RANGED("selftest_async_probe", selftest_async_probe, 0, 1)
	RANGED("selftest_stage_pause_s", selftest_stage_pause_s, 1, 120)
	RANGED("diag_step_pause_ms", diag_step_pause_ms, 0, 10000)
	RANGED("selftest_memory_walk", selftest_memory_walk, 0, 1)
	RANGED("diag_main_priority", diag_main_priority, 0, 0x7F)
	RANGED("online_main_priority", online_main_priority, 0, 0x7F)
	RANGED("online_loop_us", online_loop_us, 20, 5000)
	RANGED("online_net_priority", online_net_priority, 0, 0x7F)
	RANGED("prefetch_off", prefetch_off, 0, 1)
	RANGED("test_read_pace", test_read_pace, 0, 16)
	RANGED("test_read_seek_ms", test_read_seek_ms, 0, 10)
	RANGED("test_no_frozen_assume", test_no_frozen_assume, 0, 1)
	RANGED("rollback_direct", rollback_direct, 0, 3)
	RANGED("rollback_direct_ping_ms", rollback_direct_ping_ms, 0, 1000)
	RANGED("rollback_direct_try_ms", rollback_direct_try_ms, 0, 1000)
	RANGED("rollback_direct_early_ms", rollback_direct_early_ms, 0, 1000)
	RANGED("rollback_answer_early", rollback_answer_early, 0, 1)
	RANGED("rollback_sync_most_us", rollback_sync_most_us, 0, 12000)
	RANGED("rollback_nudge_on_us", rollback_nudge_on_us, 0, 10000)
	RANGED("rollback_nudge_off_us", rollback_nudge_off_us, 0, 10000)
	RANGED("chat", chat, 0, 2)
	RANGED("input_suggestions", input_suggestions, 0, 1)
	RANGED("rumble", rumble, 0, 1)
	RANGED("ping_display", ping_display, 0, 1)
	RANGED("test_drop_pct", test_drop_pct, 0, 90)
	RANGED("rollback", rollback, 0, 1)
	RANGED("test_lag_frames", test_lag_frames, 0, 6)
	RANGED("test_multi_rollback", test_multi_rollback, 0, 1)
	RANGED("test_hand", test_hand, 0, 1)
	RANGED("test_pad_record", test_pad_record, 0, 1)
	RANGED("multi_delay_room_ms", multi_delay_room_ms, 0, 60)
	RANGED("multi_hold_ms", multi_hold_ms, 0, 8)
	RANGED("multi_stream", multi_stream, 0, 250)
	RANGED("test_spike_ms", test_spike_ms, 0, 2000)
	RANGED("test_spike_every", test_spike_every, 20, 3000)
	RANGED("test_stuck_frame", test_stuck_frame, 0, 60000)
	RANGED("test_hang_frame", test_hang_frame, 0, 60000)
	RANGED("test_freeze_frame", test_freeze_frame, 0, 60000)
	RANGED("test_mute_frame", test_mute_frame, 0, 60000)
	RANGED("test_crash_frame", test_crash_frame, 0, 60000)
	RANGED("test_desync_frame", test_desync_frame, 0, 60000)
	RANGED("test_start_limit_ms", test_start_limit_ms, 0, 60000)
	RANGED("test_logfile_dump", test_logfile_dump, 0, 2)
	RANGED("test_slow_frame_ms", test_slow_frame_ms, 0, 30)
	RANGED("test_old_capture_check", test_old_capture_check, 0, 1)
	RANGED("test_file_sleep", test_file_sleep, 0, 1)
	RANGED("test_one_a_loop", test_one_a_loop, 0, 1)
	RANGED("test_lag_reduction", test_lag_reduction, 0, 2)
	RANGED("test_frozen_pads", test_frozen_pads, 0, 1)
	RANGED("test_scratch_junk", test_scratch_junk, 0, 1)
	RANGED("test_no_scratch", test_no_scratch, 0, 1)
	RANGED("test_disc_fail", test_disc_fail, 0, 10000)
	RANGED("test_disc_no_retry", test_disc_no_retry, 0, 1)
	RANGED("rollback_wait_ms", rollback_wait_ms, 0, 16)
	RANGED("rollback_early", rollback_early, 0, 1)
	RANGED("rollback_refresh", rollback_refresh, 0, 2)
	RANGED("rollback_skipcap", rollback_skipcap, 0, 2)
	RANGED("rollback_refresh_early", rollback_refresh_early, 0, 1)
	RANGED("rollback_poll_early_us", rollback_poll_early_us, 0, 12000)
	RANGED("rollback_poll_deep_us", rollback_poll_deep_us, 0, 6000)
	RANGED("test_control", test_control, 0, 1)
	RANGED("test_wifi", test_wifi, 0, 1)
	RANGED("test_latest_keep", test_latest_keep, 0, 1)
#undef RANGED
	return -2;
}

static char *trim(char *s)
{
	char *end;
	while (*s == ' ' || *s == '\t')
		s++;
	end = s + strlen(s);
	while (end > s && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r'))
		*--end = '\0';
	return s;
}

void so_config_parse(SoConfig *config, const char *text, u32 len)
{
	char line[256];	/* (a test's root key is 130 characters) */
	u32 pos = 0;
	while (pos < len) {
		u32 n = 0;
		char *key, *value, *eq;
		int res;
		while (pos < len && text[pos] != '\n') {
			if (n + 1 < sizeof(line))
				line[n++] = text[pos];
			pos++;
		}
		pos++;	/* '\n' */
		line[n] = '\0';
		if (line[0] == '#' || line[0] == ';')
			continue;
		key = trim(line);
		if (!*key)
			continue;
		eq = strchr(key, '=');
		if (!eq) {
			so_log("config: ignoring line without '=': %s", key);
			continue;
		}
		*eq = '\0';
		key = trim(key);
		value = trim(eq + 1);
		res = apply(config, key, value);
		if (res == -2)
			so_log("config: unknown setting '%s'", key);
		else if (res < 0)
			so_log("config: bad value for '%s'", key);
	}
}

int so_user_parse(SoUser *user, const char *text, u32 len)
{
	SoJson doc;
	memset(user, 0, sizeof(*user));
	if (so_json_parse(&doc, text, len) < 0 || so_json_type(&doc) != SO_JSON_OBJECT)
		return -1;
	so_json_get_string(&doc, "uid", user->uid, sizeof(user->uid), "");
	so_json_get_string(&doc, "playKey", user->play_key, sizeof(user->play_key), "");
	so_json_get_string(&doc, "connectCode", user->connect_code, sizeof(user->connect_code), "");
	so_json_get_string(&doc, "displayName", user->display_name, sizeof(user->display_name), "");
	so_json_get_string(&doc, "latestVersion", user->latest_version, sizeof(user->latest_version), "");
	if (!user->uid[0] || !user->play_key[0] || !strchr(user->connect_code, '#'))
		return -2;
	return 0;
}

int so_config_next(const SoConfig *config)
{
	return so_version_cmp(config->app_version, "3.6.4") > 0;
}

int so_config_is_real_mm(const SoConfig *config)
{
	return names_slippi(config->mm_url);
}

int so_config_finish(SoConfig *config)
{
	int changed;
	if (!so_config_is_real_mm(config))
		return 0;	/* a test server: tests choose */
	changed = strcmp(config->app_version, SO_APP_VERSION_DEFAULT) != 0 || config->client_name_mode != SO_CLIENT_NAME_MODE ||
		  strcmp(config->mm_url, SO_MM_URL_DEFAULT) != 0;
	strlcpy(config->app_version, SO_APP_VERSION_DEFAULT, sizeof(config->app_version));
	strlcpy(config->mm_url, SO_MM_URL_DEFAULT, sizeof(config->mm_url));
	config->client_name_mode = SO_CLIENT_NAME_MODE;
	return changed;
}

/* Loopback (127/8) or private (10/8, 172.16/12, 192.168/16): an address on the test network. */
static int local_addr(u32 a)
{
	return (a >> 24) == 127 || (a >> 24) == 10 || (a >> 20) == 0xAC1 || (a >> 16) == 0xC0A8;
}

/* "a.b.c.d:port,..." with every entry such an address ("" too: no STUN). */
static int local_endpoints(const char *list)
{
	char one[24];
	while (*list) {
		const char *comma = strchr(list, ',');
		u32 n = comma ? (u32)(comma - list) : (u32)strlen(list), addr;
		u16 port;
		if (n >= sizeof(one))
			return 0;
		memcpy(one, list, n);
		one[n] = '\0';
		if (so_parse_endpoint(one, &addr, &port) < 0 || !local_addr(addr))
			return 0;
		list += n + (comma ? 1 : 0);
	}
	return 1;
}

const char *so_config_not_local(const SoConfig *config)
{
	char host[sizeof(config->mm_url)], path[sizeof(config->mm_url)];
	int secure;
	u16 port;
	if (so_config_is_real_mm(config))
		return "mm (Slippi's)";
	/* (no service at all, as a config that named 3.6.4's retired mm_host leaves: no local test's) */
	if (!config->mm_url[0] ||
	    so_mm_parse_url(config->mm_url, &secure, host, sizeof(host), &port, path, sizeof(path)) < 0 ||
	    strchr(host, '@'))
		return "mm_url";
	/* (the name is then for the certificate only, never looked up: so_client.c, begin_search) */
	if (!config->test_mm_addr || !local_addr(config->test_mm_addr))
		return "test_mm_addr";
	if (secure && !config->test_tls_root_set)
		return "test_tls_root";
	if (!local_endpoints(config->stun_hosts))
		return "stun_hosts";
	if (config->log_host && !local_addr(config->log_host))
		return "log_host";
	return NULL;
}

/* An https URL to a host that is not Slippi's (a test service's). */
static int test_https(const char *url)
{
	char host[64], target[64];
	u16 port;
	return url[0] && so_http_split_url(url, host, sizeof(host), &port, target, sizeof(target)) == 0 &&
		!names_slippi(host);
}

const char *so_config_ranked_not_local(const SoConfig *config)
{
	const char *bad;
	if (!so_config_test_build())
		return "a release";
	if ((bad = so_config_not_local(config)) != NULL)
		return bad;
	if (!config->test_api_addr || !local_addr(config->test_api_addr))
		return "test_api_addr";
	if (!test_https(config->ranked_api_url))
		return "ranked_api_url";
	if (!test_https(config->ranked_users_url))
		return "ranked_users_url";
	if (!config->test_tls_root_set)
		return "test_tls_root";
	return NULL;
}

int so_user_is_dummy(const SoUser *user)
{
	return !strncmp(user->uid, "local-test-uid-", 15) && !strncmp(user->play_key, "dummy-play-key-", 15);
}

const char *so_config_ranked_refused(const SoConfig *config, const SoUser *user)
{
	const char *bad;
	if (so_config_test_build()) {
		if ((bad = so_config_ranked_not_local(config)) != NULL)
			return bad;
		return so_user_is_dummy(user) ? NULL : "not a test's account";
	}
	if (!so_config_is_real_mm(config))
		return "mm_url";
	if (config->test_mm_addr)
		return "test_mm_addr";
	if (config->test_tls_root_set)
		return "test_tls_root";
	if (!user->uid[0] || !user->play_key[0])
		return "no account";
	if (so_user_is_dummy(user))
		return "a test's account";
	return NULL;
}

void so_config_ranked_dest(const SoConfig *config, SoRankedDest *dest)
{
	if (so_config_test_build()) {
		dest->url = config->ranked_api_url;
		dest->users_url = config->ranked_users_url;
		dest->addr = config->test_api_addr;
		dest->test_root = config->test_tls_root_set ? config->test_tls_root : NULL;
	} else {
		dest->url = SO_RANKED_API_URL;
		dest->users_url = SO_RANKED_USERS_URL;
		dest->addr = 0;
		dest->test_root = NULL;
	}
}

/* Test builds only (slippi-wii tools/sweep writes it, then restores the
 * empty default): settings compiled in, applied over config.ini, so an
 * automated test needs nothing on the SD card. */
static const char test_overrides[] =
#include "so_test_config.inc"
;
#ifndef SO_TEST_CODE	/* (another in a test build's settings: tools/sweep/two_wiis.py) */
#define SO_TEST_CODE "WIIT#001"
#define SO_TEST_UID "local-test-uid-wii"	/* (the fake server's for Ranked: tools/test_ranked_mm.py) */
#endif

int so_config_test_build(void)
{
#ifdef SO_RANKED_HOST_TEST
	return 1;	/* (tests/pc/build.sh's Ranked PC client; never the kernel's Makefile) */
#else
	return test_overrides[0] != '\0';
#endif
}

#define FILE_MAX 2048

/* The settings, then the account, read into `text` (FILE_MAX bytes). */
static int load(SoConfig *config, SoUser *user, char *text)
{
	int n, res;

	so_config_defaults(config);
	n = so_read_file(SO_CONFIG_PATH, text, FILE_MAX - 1);
	if (n >= 0)
		so_config_parse(config, text, (u32)n);
	if (test_overrides[0]) {
		so_config_parse(config, test_overrides, (u32)strlen(test_overrides));
		/* A test server never gets the player's own account. */
		if (!so_config_is_real_mm(config))
			strlcpy(config->user_path, SO_TEST_USER_PATH, sizeof(config->user_path));
		so_log("config: TEST BUILD: compiled-in settings over %s", SO_CONFIG_PATH);
	}
	if (so_config_finish(config))
		so_log("config: the version and the service are not settings on Slippi's server: this build speaks Slippi %s",
			SO_APP_VERSION_DEFAULT);

	memset(user, 0, sizeof(*user));
	n = so_read_file(config->user_path, text, FILE_MAX - 1);
	if (n < 0 && test_overrides[0] && !so_config_is_real_mm(config)) {
		/* A test build against a test server: the dummy account
		 * (online_selftest.py's WII_USER), nothing needed on the SD card */
		strlcpy(text, "{\"uid\": \"" SO_TEST_UID "\", \"playKey\": \"dummy-play-key-wii\", "
			"\"connectCode\": \"" SO_TEST_CODE "\", \"displayName\": \"Test Wii\", \"latestVersion\": \"3.6.4\"}",
			FILE_MAX);
		n = (int)strlen(text);
		so_log("account: %s not found; the test account", config->user_path);
	}
	if (n < 0) {
		so_log("account: %s not found", config->user_path);
		return -1;
	}
	res = so_user_parse(user, text, (u32)n);
	if (res < 0) {
		so_log("account: %s is not a valid Slippi user.json", config->user_path);
		return -2;
	}
	/* Never the play key itself. */
	so_log_private("account: %s (%s), play key %d chars", user->connect_code, user->display_name,
		(int)strlen(user->play_key));
	so_log("account: found (its play key has %d characters)", (int)strlen(user->play_key));
	return 0;
}

int so_config_load(SoConfig *config, SoUser *user)
{
	/* on the online heap, only while loading (the kernel's data is full) */
	char *text = so_malloc(FILE_MAX);
	int res;
	if (!text) {
		so_config_defaults(config);
		memset(user, 0, sizeof(*user));
		return -1;
	}
	res = load(config, user, text);
	memset(text, 0, FILE_MAX);	/* do not leave the play key around */
	so_free(text);
	return res;
}
