/* Host unit tests for the platform-independent slippi_online modules.
 * Build and run with tests/run_tests.sh. */
#include <stdio.h>
#include <stdlib.h>
#include "so_alloc.h"
#include "so_config.h"
#include "so_json.h"
#include "so_mm.h"
#include "so_pads.h"
#include "so_text.h"
#include "so_files.h"
#include "so_logfile.h"
#include "so_platform.h"
#include "so_util.h"
#include "so_start_watch.h"
#include "string.h"
#include "host_platform.h"
#include "test.h"

int test_failures;
int test_checks;

void test_mq(void);	/* test_mq.c */
void test_disc(void);	/* test_disc.c */
void test_next(void);	/* test_next.c */
void test_suggest(void);	/* test_suggest.c */
void test_suggest_send(void);	/* test_suggest.c */
void test_ranked(void);	/* test_ranked.c */
void test_np_ranked(void);	/* test_np_ranked.c */
void test_report(void);	/* test_report.c */
void test_ranked_job(void);	/* test_ranked_job.c */
void test_http(void);	/* test_http.c */
void test_rank(void);	/* test_rank.c */
void test_replay(void);	/* test_replay.c */
void test_exi_ranked(void);	/* test_exi_ranked.c */
void test_iso_cache(void);	/* test_iso_cache.c */

/* ---- so_util ------------------------------------------------------------- */

static void test_snprintf(void)
{
	char buf[32];
	CHECK_INT(so_snprintf(buf, sizeof(buf), "%d|%u|%x|%X", -12, 34u, 0xbeefu, 0xabu), 14);
	CHECK_STR(buf, "-12|34|beef|AB");
	so_snprintf(buf, sizeof(buf), "[%5d][%-4s][%04x]", 42, "ab", 0x1f);
	CHECK_STR(buf, "[   42][ab  ][001f]");
	so_snprintf(buf, sizeof(buf), "%.3s|%.*s|%c%%", "abcdef", 2, "xyz", 'q');
	CHECK_STR(buf, "abc|xy|q%");
	so_snprintf(buf, sizeof(buf), "%lld|%llu", -5000000000LL, 18000000000ULL);
	CHECK_STR(buf, "-5000000000|18000000000");
	/* Truncation always terminates and reports what was written. */
	CHECK_INT(so_snprintf(buf, 6, "%s", "abcdefgh"), 5);
	CHECK_STR(buf, "abcde");
	CHECK_INT(so_snprintf(buf, 1, "%d", 123), 0);
	CHECK_STR(buf, "");
}

static void test_parse(void)
{
	const char *end;
	u32 addr;
	char text[16];
	CHECK_INT(so_parse_long("-123x", &end), -123);
	CHECK_INT(*end, 'x');
	CHECK_INT(so_parse_ipv4("10.0.0.47", &addr), 0);
	CHECK_INT(addr, 0x0A00002F);
	CHECK(so_parse_ipv4("10.0.0", &addr) != 0);
	CHECK(so_parse_ipv4("256.1.1.1", &addr) != 0);
	CHECK(so_parse_ipv4("1.2.3.4x", &addr) != 0);
	CHECK(so_parse_ipv4("mm.slippi.gg", &addr) != 0);
	CHECK(so_parse_ipv4("1.2.3.0004", &addr) != 0);
	CHECK(so_parse_long("99999999999999999999999", NULL) > 0);
	{
		u16 port;
		CHECK_INT(so_parse_endpoint("10.0.0.2:41234", &addr, &port), 0);
		CHECK_INT(addr, 0x0A000002);
		CHECK_INT(port, 41234);
		CHECK(so_parse_endpoint("10.0.0.2", &addr, &port) != 0);
		CHECK(so_parse_endpoint("10.0.0.2:0", &addr, &port) != 0);
		CHECK(so_parse_endpoint("10.0.0.2:70000", &addr, &port) != 0);
		CHECK(so_parse_endpoint("10.0.0.2:1x", &addr, &port) != 0);
	}
	so_format_ipv4(0x0A00002F, text, sizeof(text));
	CHECK_STR(text, "10.0.0.47");
}

static void test_byte_order(void)
{
	u8 b[4];
	so_put_u32(b, 0x12345678);
	CHECK(b[0] == 0x12 && b[3] == 0x78);
	CHECK_INT(so_get_u32(b), 0x12345678);
	so_put_u16(b, 0xABCD);
	CHECK_INT(so_get_u16(b), 0xABCD);
}

/* ---- so_json ------------------------------------------------------------- */

static void test_json_read(void)
{
	static const char text[] =
		" {\"type\":\"get-ticket-resp\",\"isHost\":true,\"matchId\":\"mode.direct-x\","
		"\"players\":[{\"port\":1,\"isLocalPlayer\":false,\"displayName\":\"Ab\\\"cd \\u00e9\\ud83d\\ude00\","
		"\"ipAddress\":\"1.2.3.4:5\",\"rank\":{\"rating\":1234.5}},"
		"{\"port\":2,\"isLocalPlayer\":true,\"chatMessages\":[1,2]}],"
		"\"stages\":[3, 8 ,31],\"items\":0,\"neg\":-7,\"exp\":1e3,\"nil\":null} ";
	SoJson doc, players, p0, p1, stages, v, rank;
	char s[64];
	long n;
	CHECK_INT(so_json_parse(&doc, text, sizeof(text) - 1), 0);
	CHECK_INT(so_json_type(&doc), SO_JSON_OBJECT);
	so_json_get_string(&doc, "type", s, sizeof(s), "");
	CHECK_STR(s, "get-ticket-resp");
	CHECK_INT(so_json_get_bool(&doc, "isHost", 0), 1);
	CHECK_INT(so_json_get_long(&doc, "neg", 0), -7);
	CHECK_INT(so_json_get_long(&doc, "missing", 99), 99);
	CHECK_INT(so_json_get_long(&doc, "matchId", 98), 98);	/* wrong type: default */
	CHECK_INT(so_json_get(&doc, "nil", &v), 0);
	CHECK_INT(so_json_type(&v), SO_JSON_NULL);

	CHECK_INT(so_json_get(&doc, "players", &players), 0);
	CHECK_INT(so_json_count(&players), 2);
	CHECK_INT(so_json_at(&players, 0, &p0), 0);
	CHECK_INT(so_json_at(&players, 1, &p1), 0);
	CHECK(so_json_at(&players, 2, &v) != 0);
	CHECK_INT(so_json_get_long(&p0, "port", 0), 1);
	CHECK_INT(so_json_get_bool(&p1, "isLocalPlayer", 0), 1);
	so_json_get_string(&p0, "displayName", s, sizeof(s), "");
	CHECK_STR(s, "Ab\"cd \xC3\xA9\xF0\x9F\x98\x80");
	CHECK_INT(so_json_get(&p0, "rank", &rank), 0);
	CHECK_INT(so_json_get_long(&rank, "rating", 0), 1234);
	/* A key that only appears in a nested object is not a member. */
	CHECK(so_json_get(&doc, "port", &v) != 0);

	CHECK_INT(so_json_get(&doc, "stages", &stages), 0);
	CHECK_INT(so_json_count(&stages), 3);
	CHECK_INT(so_json_at(&stages, 1, &v), 0);
	CHECK_INT(so_json_long(&v, &n), 0);
	CHECK_INT(n, 8);

	/* Too small an output buffer fails rather than truncating. */
	CHECK(so_json_get(&doc, "matchId", &v) == 0 && so_json_string(&v, s, 5) < 0);
	CHECK_STR(s, "");
}

static void test_json_invalid(void)
{
	static const char *bad[] = {
		"", "{", "{\"a\":}", "{\"a\" 1}", "[1,]", "[1 2]", "{\"a\":1,}", "\"abc",
		"\"a\\x\"", "\"a\nb\"", "tru", "-", "1.", "1e", "{} {}", "[\"\\u12\"]",
		"[[[[[[[[[[[[[[[[[[[[1]]]]]]]]]]]]]]]]]]]",
	};
	unsigned i;
	SoJson doc;
	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		if (so_json_parse(&doc, bad[i], strlen(bad[i])) == 0) {
			printf("  accepted invalid JSON: %s\n", bad[i]);
			test_failures++;
		}
		test_checks++;
	}
	CHECK_INT(so_json_parse(&doc, "[]", 2), 0);
	CHECK_INT(so_json_count(&doc), 0);
	CHECK_INT(so_json_parse(&doc, "{}", 2), 0);
	CHECK(so_json_get(&doc, "a", &doc) != 0);
}

static void test_json_write(void)
{
	char buf[256];
	SoJsonWriter w;
	so_jw_init(&w, buf, sizeof(buf));
	so_jw_object_begin(&w);
	so_jw_key(&w, "a");
	so_jw_long(&w, -1);
	so_jw_key(&w, "b");
	so_jw_array_begin(&w);
	so_jw_long(&w, 130);
	so_jw_long(&w, 96);
	so_jw_array_end(&w);
	so_jw_key(&w, "c");
	so_jw_object_begin(&w);
	so_jw_key(&w, "d");
	so_jw_string(&w, "q\"\\\n\x01");
	so_jw_key(&w, "e");
	so_jw_bool(&w, 1);
	so_jw_object_end(&w);
	so_jw_key(&w, "f");
	so_jw_array_begin(&w);
	so_jw_array_end(&w);
	so_jw_object_end(&w);
	CHECK_INT(so_jw_finish(&w), (int)strlen(buf));
	CHECK_STR(buf, "{\"a\":-1,\"b\":[130,96],\"c\":{\"d\":\"q\\\"\\\\\\n\\u0001\",\"e\":true},\"f\":[]}");

	/* Overflow is reported, never written past the buffer. */
	so_jw_init(&w, buf, 8);
	so_jw_object_begin(&w);
	so_jw_key(&w, "long-key");
	so_jw_string(&w, "value");
	so_jw_object_end(&w);
	CHECK_INT(so_jw_finish(&w), -1);
	CHECK((int)strlen(buf) < 8);

	/* Round trip through the reader. */
	{
		SoJson doc;
		char s[16];
		so_jw_init(&w, buf, sizeof(buf));
		so_jw_object_begin(&w);
		so_jw_key(&w, "k");
		so_jw_string(&w, "x\ty");
		so_jw_object_end(&w);
		CHECK_INT(so_json_parse(&doc, buf, so_jw_finish(&w)), 0);
		so_json_get_string(&doc, "k", s, sizeof(s), "");
		CHECK_STR(s, "x\ty");
	}
}

/* ---- so_alloc ------------------------------------------------------------ */

static void test_alloc(void)
{
	static u8 arena[4096 + 64];
	SoAllocStats st;
	void *a, *b, *c, *d;
	CHECK_INT(so_alloc_init(arena + 3, 4096), 0);
	a = so_malloc(100);
	b = so_malloc(1);
	c = so_malloc(200);
	CHECK(a && b && c);
	CHECK(((size_t)a & 31) == 0 && ((size_t)b & 31) == 0 && ((size_t)c & 31) == 0);
	memset(a, 0xAA, 100);
	memset(b, 0xBB, 1);
	memset(c, 0xCC, 200);
	CHECK(((u8 *)a)[99] == 0xAA && ((u8 *)b)[0] == 0xBB && ((u8 *)c)[0] == 0xCC);
	so_alloc_stats(&st);
	CHECK_INT(st.blocks, 3);

	/* Freeing the middle block, then its neighbours, merges everything. */
	so_free(b);
	d = so_malloc(1);
	CHECK(d == b);	/* first fit reuses the hole */
	so_free(d);
	so_free(a);
	so_free(c);
	so_alloc_stats(&st);
	CHECK_INT(st.used, 0);
	CHECK_INT(st.blocks, 0);
	a = so_malloc(4000);	/* only possible once the arena is one block again */
	CHECK(a != NULL);
	CHECK(so_malloc(200) == NULL);
	so_alloc_stats(&st);
	CHECK_INT(st.failures, 1);
	so_free(a);

	/* A bad free is refused and logged, not corrupting the arena. */
	so_free((u8 *)arena + 200);
	CHECK(strstr(test_last_log(), "bad free") != NULL);
	CHECK(so_malloc(0) == NULL);
	a = so_malloc(4000);
	CHECK(a != NULL);
	so_free(a);
}


/* ---- so_config ----------------------------------------------------------- */

static void test_config(void)
{
	static const char ini[] =
		"# comment\r\n"
		"; also a comment\n"
		"mm_host = 10.0.0.29\n"
		"  local_port=43114  \n"
		"delay=4\n"
		"delay=12\n"			/* out of range: ignored */
		"selftest_code=TEST#123\n"
		"lan_ip=10.0.0.9\n"
		"log_host=10.0.0.29:51451\n"
		"ping_display=0\n"
		"ping_display=7\n"		/* out of range: ignored */
		"bogus=1\n"
		"no equals sign\n"
		"selftest=1";			/* no final newline */
	SoConfig c;
	so_config_defaults(&c);
	CHECK_STR(c.mm_url, SO_MM_URL_DEFAULT);
	CHECK(so_config_is_real_mm(&c));
	CHECK_INT(c.delay, 1);
	CHECK_INT(c.ping_display, 1);
	so_config_parse(&c, ini, sizeof(ini) - 1);
	CHECK_INT(c.ping_display, 0);
	CHECK_STR(c.mm_url, "");	/* (3.6.4's service, retired: a test's server named that way leaves none) */
	CHECK(!so_config_is_real_mm(&c));
	CHECK_INT(c.local_port, 43114);
	CHECK_INT(c.delay, 4);
	CHECK_STR(c.selftest_code, "TEST#123");
	CHECK_INT(c.lan_ip, 0x0A000009);
	CHECK_INT(c.log_host, 0x0A00001D);
	CHECK_INT(c.log_port, 51451);
	CHECK_INT(c.selftest, 1);
	CHECK_STR(c.app_version, SO_APP_VERSION_DEFAULT);
}

static void test_user(void)
{
	static const char good[] =
		"{\"uid\":\"abcDEF123\",\"playKey\":\"secret-key\",\"connectCode\":\"TEST#123\","
		"\"displayName\":\"Test\",\"latestVersion\":\"3.4.1\",\"extra\":[1,{\"x\":2}]}";
	static const char no_key[] = "{\"uid\":\"a\",\"connectCode\":\"TEST#123\"}";
	SoUser u;
	CHECK_INT(so_user_parse(&u, good, sizeof(good) - 1), 0);
	CHECK_STR(u.uid, "abcDEF123");
	CHECK_STR(u.play_key, "secret-key");
	CHECK_STR(u.connect_code, "TEST#123");
	CHECK_STR(u.display_name, "Test");
	CHECK_STR(u.latest_version, "3.4.1");
	CHECK(so_user_parse(&u, no_key, sizeof(no_key) - 1) < 0);
	CHECK(so_user_parse(&u, "not json", 8) < 0);
}

/* What so_config_not_local says of these settings over the defaults: NULL (all local) or what is not. */
static const char *not_local(const char *ini)
{
	static SoConfig c;
	so_config_defaults(&c);
	so_config_parse(&c, ini, (u32)strlen(ini));
	return so_config_not_local(&c);
}

#define LOCAL_ROOT "test_tls_root=04" \
	"0000000000000000000000000000000000000000000000000000000000000000" \
	"0000000000000000000000000000000000000000000000000000000000000000\n"
#define LOCAL_WS "mm_url=wss://matchmaking.slippwii.test:8443/v1/queue\ntest_mm_addr=192.168.50.7\n" LOCAL_ROOT \
	"stun_hosts=192.168.50.7:3478,192.168.50.7:3479\nlog_host=192.168.50.7:51450\n"

/* Local Ranked tests (docs/RANKED_PLAN.md, task 01): every place a test build can send to is an
 * address on this network, written as one, and the account is the dummy. */
static void test_local_only(void)
{
	SoUser u;
	static const char dummy[] = "{\"uid\":\"local-test-uid-wii\",\"playKey\":\"dummy-play-key-wii\","
		"\"connectCode\":\"WIIT#001\"}";
	static const char real[] = "{\"uid\":\"abcDEF123\",\"playKey\":\"secret-key\",\"connectCode\":\"TEST#123\"}";
	static const char half[] = "{\"uid\":\"local-test-uid-wii\",\"playKey\":\"secret-key\",\"connectCode\":\"TEST#123\"}";

	/* what the harness's build has: all local */
	CHECK(not_local(LOCAL_WS) == NULL);
	/* 3.6.4's ENet service, retired: a LAN mm_host leaves no service at all, so no local test */
	CHECK(not_local("mm_host=10.0.0.29\nstun_hosts=\nlog_host=127.0.0.1:51450\n") != NULL);
	CHECK(not_local("mm_host=172.31.0.1\nstun_hosts=\n") != NULL);
	CHECK(not_local(LOCAL_WS "mm_host=10.0.0.29\n") != NULL);	/* (after the service: it empties mm_url) */
	/* a release's: Slippi's matchmaking, its STUN servers */
	CHECK(not_local("") != NULL);
	CHECK(not_local("stun_hosts=\n") != NULL);
	/* the service is Slippi's, by name, whatever address the test gives */
	CHECK(not_local(LOCAL_WS "mm_url=wss://matchmaking.slippi.gg/v1/queue\n") != NULL);
	CHECK(not_local(LOCAL_WS "mm_url=wss://MATCHMAKING.Slippi.GG/v1/queue\n") != NULL);
	CHECK(not_local(LOCAL_WS "mm_url=wss://127.0.0.1@matchmaking.slippwii.test/v1/queue\n") != NULL);
	/* the name is looked up: anything the network's DNS says */
	CHECK(not_local("mm_url=wss://matchmaking.slippwii.test:8443/v1/queue\n" LOCAL_ROOT
			"stun_hosts=192.168.50.7:3478\n") != NULL);
	CHECK(not_local(LOCAL_WS "test_mm_addr=not-an-address\nmm_url=wss://localhost/v1/queue\ntest_mm_addr=0.0.0.0\n") != NULL);
	CHECK(not_local("mm_host=localhost\nstun_hosts=\n") != NULL);
	CHECK(not_local("mm_host=127.0.0.1.example.com\nstun_hosts=\n") != NULL);
	/* a redirect to a public address */
	CHECK(not_local(LOCAL_WS "test_mm_addr=8.8.8.8\n") != NULL);
	CHECK(not_local("mm_host=172.32.0.1\nstun_hosts=\n") != NULL);
	CHECK(not_local("mm_host=11.0.0.1\nstun_hosts=\n") != NULL);
	CHECK(not_local(LOCAL_WS "log_host=203.0.113.9:51450\n") != NULL);	/* the log is sent away */
	CHECK(not_local(LOCAL_WS "stun_hosts=192.168.50.7:3478,stun.l.google.com:19302\n") != NULL);
	CHECK(not_local(LOCAL_WS "stun_hosts=192.168.50.7:3478,1.1.1.1:3478\n") != NULL);
	CHECK(not_local(LOCAL_WS "stun_hosts=192.168.50.7\n") != NULL);	/* (no port: not an endpoint) */
	/* a later line that the kernel turns down keeps the one before: still local */
	CHECK(not_local(LOCAL_WS "stun_hosts=" "1234567890123456789012345678901234567890123456789012345678901234567890"
			"12345678901234567890123456789012345678901234567890\n") == NULL);
	/* no root of the test's own: the wss service is trusted by the real roots only */
	CHECK(not_local("mm_url=wss://matchmaking.slippwii.test:8443/v1/queue\ntest_mm_addr=192.168.50.7\n"
			"stun_hosts=192.168.50.7:3478\n") != NULL);
	CHECK(not_local("mm_url=ws://192.168.50.7:8080/v1/queue\ntest_mm_addr=192.168.50.7\nstun_hosts=\n") == NULL);

	CHECK_INT(so_user_parse(&u, dummy, sizeof(dummy) - 1), 0);
	CHECK(so_user_is_dummy(&u));
	CHECK_INT(so_user_parse(&u, real, sizeof(real) - 1), 0);
	CHECK(!so_user_is_dummy(&u));
	CHECK_INT(so_user_parse(&u, half, sizeof(half) - 1), 0);
	CHECK(!so_user_is_dummy(&u));
	memset(&u, 0, sizeof(u));
	CHECK(!so_user_is_dummy(&u));	/* no account at all */
}

/* What so_config_ranked_not_local says of these settings over the defaults. */
static const char *ranked_not_local(const char *ini)
{
	static SoConfig c;
	so_config_defaults(&c);
	so_config_parse(&c, ini, (u32)strlen(ini));
	return so_config_ranked_not_local(&c);
}

#define LOCAL_RANKED "test_api_addr=192.168.50.7\nranked_api_url=https://internal.slippwii.test:8700/graphql\n" \
	"ranked_users_url=https://users.slippwii.test:8700/user\n"

/* What so_config_ranked_refused says of these settings over the defaults, for this account. */
static const char *ranked_refused(const char *ini, const char *user_json)
{
	static SoConfig c;
	static SoUser u;
	so_config_defaults(&c);
	so_config_parse(&c, ini, (u32)strlen(ini));
	memset(&u, 0, sizeof(u));
	if (user_json)
		so_user_parse(&u, user_json, (u32)strlen(user_json));
	return so_config_ranked_refused(&c, &u);
}

#define REAL_USER "{\"uid\":\"abcDEF123\",\"playKey\":\"secret-key\",\"connectCode\":\"TEST#123\"}"
#define DUMMY_USER "{\"uid\":\"local-test-uid-wii\",\"playKey\":\"dummy-play-key-wii\",\"connectCode\":\"WIIT#001\"}"

/* The never-started watch's clock (so_start_watch.h): 20 s from the setup; in Ranked, GameSetup's strikes not
 * counted (1.9.0-beta.2's live set: a "never started" report 20 s after the setup, the players still striking) */
static void test_start_watch(void)
{
	SoStartWatch w;
	u32 t, waited = 0;
	int due = 0;
	/* Direct, Unranked, Teams: 20 s from the setup, as before (and the second ask keeps the first's time) */
	memset(&w, 0, sizeof(w));
	so_sw_setup(&w, 1000);
	so_sw_setup(&w, 3000);
	CHECK(!so_sw_due(&w, 20999, 20000, &waited));
	CHECK(so_sw_due(&w, 21000, 20000, &waited));
	CHECK_INT(waited, 20000);
	so_sw_clear(&w);	/* (the first poll) */
	CHECK(!so_sw_due(&w, 90000, 20000, &waited));
	/* Ranked: 60 s of strikes after the setup, then the decision: nothing said; the game polled 3 s later */
	memset(&w, 0, sizeof(w));
	so_sw_setup(&w, 1000);
	so_sw_game_setup(&w, 1, 1500);
	for (t = 1500; t <= 61500; t += 100)
		due |= so_sw_due(&w, t, 20000, &waited);
	CHECK(!due);
	so_sw_game_setup(&w, 0, 61500);	/* (0xBF) */
	CHECK(!so_sw_due(&w, 64500, 20000, &waited));
	so_sw_clear(&w);
	CHECK(!so_sw_due(&w, 200000, 20000, &waited));
	/* Ranked: stuck 20 s after GameSetup's decision: said */
	memset(&w, 0, sizeof(w));
	so_sw_game_setup(&w, 1, 500);	/* (GameSetup's status may come before the setup) */
	so_sw_setup(&w, 1000);
	CHECK(!so_sw_due(&w, 40000, 20000, &waited));
	so_sw_game_setup(&w, 0, 40000);
	CHECK(!so_sw_due(&w, 59999, 20000, &waited));
	CHECK(so_sw_due(&w, 60000, 20000, &waited));
	CHECK_INT(waited, 20000);
	/* a tiebreak (no GameSetup): from the setup, as in Direct */
	memset(&w, 0, sizeof(w));
	so_sw_setup(&w, 5000);
	CHECK(so_sw_due(&w, 25000, 20000, &waited));
	/* said once (on 2), and not before its setup */
	w.on = 2;
	CHECK(!so_sw_due(&w, 90000, 20000, &waited));
	memset(&w, 0, sizeof(w));
	CHECK(!so_sw_due(&w, 90000, 20000, &waited));
}

/* Ranked's admission (docs/RANKED_PLAN.md task 18): a release plays it against Slippi's services as compiled,
 * with the player's own account; a test build against local services with a dummy account, as before. */
static void test_ranked_gate(void)
{
	static SoConfig c;
	SoRankedDest d;
	if (!so_config_test_build()) {
		/* a release: the player's account against Slippi's own matchmaking */
		CHECK(ranked_refused("", REAL_USER) == NULL);
		CHECK(ranked_refused("log_host=192.168.50.7:51450\n", REAL_USER) == NULL);	/* (the log streamed: still) */
		CHECK(ranked_refused("mm_url=wss://MATCHMAKING.SLIPPI.GG/v1/queue\n", REAL_USER) == NULL);
		CHECK_STR(ranked_refused("", DUMMY_USER), "a test's account");
		CHECK_STR(ranked_refused("", NULL), "no account");
		/* another matchmaker, or a test's setting that sends a connection elsewhere or trusts another root */
		CHECK_STR(ranked_refused(LOCAL_WS, REAL_USER), "mm_url");
		CHECK_STR(ranked_refused("mm_url=wss://mm.example.test/v1/queue\n", REAL_USER), "mm_url");
		CHECK_STR(ranked_refused("test_mm_addr=192.168.50.7\n", REAL_USER), "test_mm_addr");
		CHECK_STR(ranked_refused(LOCAL_ROOT, REAL_USER), "test_tls_root");
		/* where it sends: Slippi's API as compiled, whatever the card says (the test keys are no settings here,
		 * and the root it names is not used) */
		so_config_defaults(&c);
		so_config_parse(&c, LOCAL_WS LOCAL_RANKED LOCAL_ROOT, (u32)strlen(LOCAL_WS LOCAL_RANKED LOCAL_ROOT));
		so_config_ranked_dest(&c, &d);
		CHECK_STR(d.url, "https://internal.slippi.gg/graphql");
		CHECK_STR(d.url, SO_RANKED_API_URL);
		CHECK_STR(d.users_url, "https://users-rest-dot-slippi.uc.r.appspot.com/user");
		CHECK_INT(d.addr, 0);
		CHECK(d.test_root == NULL);
		return;
	}
	/* a test build: local services only, and a dummy account only */
	CHECK(ranked_refused(LOCAL_WS LOCAL_RANKED, DUMMY_USER) == NULL);
	CHECK_STR(ranked_refused(LOCAL_WS LOCAL_RANKED, REAL_USER), "not a test's account");
	CHECK_STR(ranked_refused(LOCAL_WS LOCAL_RANKED, NULL), "not a test's account");
	CHECK_STR(ranked_refused("", DUMMY_USER), "mm (Slippi's)");
	CHECK_STR(ranked_refused("", REAL_USER), "mm (Slippi's)");
	CHECK_STR(ranked_refused(LOCAL_WS LOCAL_RANKED "ranked_api_url=https://internal.slippi.gg/graphql\n", DUMMY_USER),
		"ranked_api_url");
	so_config_defaults(&c);
	so_config_parse(&c, LOCAL_WS LOCAL_RANKED, (u32)strlen(LOCAL_WS LOCAL_RANKED));
	so_config_ranked_dest(&c, &d);
	CHECK_STR(d.url, "https://internal.slippwii.test:8700/graphql");
	CHECK_STR(d.users_url, "https://users.slippwii.test:8700/user");
	CHECK_INT(d.addr, 0xC0A83207);
	CHECK(d.test_root == c.test_tls_root);
}

/* Ranked's services (docs/RANKED_PLAN.md task 16): a test build's only, and local only. This file is
 * compiled once as a release's (no test settings) and once as a test build's (SO_RANKED_HOST_TEST,
 * run_tests.sh): each checks its own side. */
static void test_ranked_local(void)
{
	static SoConfig c;
	if (!so_config_test_build()) {
		/* a release: the keys are not settings, and nothing makes it a local Ranked test */
		so_config_defaults(&c);
		so_config_parse(&c, LOCAL_WS LOCAL_RANKED "test_ranked_watch_s=3\n",
			(u32)strlen(LOCAL_WS LOCAL_RANKED "test_ranked_watch_s=3\n"));
		CHECK_INT(c.test_api_addr, 0);
		CHECK_STR(c.ranked_api_url, "");
		CHECK_STR(c.ranked_users_url, "");
		CHECK_INT(c.test_ranked_watch_s, 0);
		CHECK_STR(ranked_not_local(LOCAL_WS LOCAL_RANKED), "a release");
		return;
	}
	CHECK(ranked_not_local(LOCAL_WS LOCAL_RANKED) == NULL);
	so_config_defaults(&c);
	so_config_parse(&c, LOCAL_RANKED "test_ranked_watch_s=3\n", (u32)strlen(LOCAL_RANKED "test_ranked_watch_s=3\n"));
	CHECK_INT(c.test_api_addr, 0xC0A83207);
	CHECK_STR(c.ranked_api_url, "https://internal.slippwii.test:8700/graphql");
	CHECK_INT(c.test_ranked_watch_s, 3);
	/* every destination of the matchmaking test, as before */
	CHECK_STR(ranked_not_local(LOCAL_RANKED), "mm (Slippi's)");
	CHECK_STR(ranked_not_local(LOCAL_WS LOCAL_RANKED "log_host=203.0.113.9:51450\n"), "log_host");
	/* the services' address: given, and on this network (never a name's lookup) */
	CHECK_STR(ranked_not_local(LOCAL_WS "ranked_api_url=https://internal.slippwii.test:8700/graphql\n"
			"ranked_users_url=https://users.slippwii.test:8700/user\n"), "test_api_addr");
	CHECK_STR(ranked_not_local(LOCAL_WS LOCAL_RANKED "test_api_addr=8.8.8.8\n"), "test_api_addr");
	/* https, and not Slippi's (by name, in any case) */
	CHECK_STR(ranked_not_local(LOCAL_WS LOCAL_RANKED "ranked_api_url=http://internal.slippwii.test/graphql\n"),
		"ranked_api_url");
	CHECK_STR(ranked_not_local(LOCAL_WS LOCAL_RANKED "ranked_api_url=https://internal.slippi.gg/graphql\n"),
		"ranked_api_url");
	CHECK_STR(ranked_not_local(LOCAL_WS LOCAL_RANKED "ranked_users_url=https://USERS.SLIPPI.GG/user\n"),
		"ranked_users_url");
	CHECK_STR(ranked_not_local(LOCAL_WS "test_api_addr=192.168.50.7\nranked_api_url=https://a.test/graphql\n"),
		"ranked_users_url");
	/* a root to check the services by (here the matchmaking test runs without TLS) */
	CHECK_STR(ranked_not_local("mm_url=ws://192.168.50.7:8080/v1/queue\ntest_mm_addr=192.168.50.7\nstun_hosts=\n"
			LOCAL_RANKED), "test_tls_root");
}

/* ---- so_pads ------------------------------------------------------------- */

static void make_pad(SoLocalPad *p, s32 frame)
{
	int i;
	memset(p, 0, sizeof(*p));
	p->frame = frame;
	p->checksum_frame = frame - 10;
	p->checksum = 0xC0DE0000u + (u32)frame;
	for (i = 0; i < SO_PAD_SIZE; i++)
		p->pad[i] = (u8)(frame * 7 + i);
}

static void test_local_pads(void)
{
	static SoLocalPads q;
	static u8 packet[2048];
	SoLocalPad p;
	s32 f;
	int n;
	so_local_pads_reset(&q);
	CHECK_INT(so_local_pads_encode(&q, 1, packet, sizeof(packet)), 0);
	for (f = 1; f <= 5; f++) {
		make_pad(&p, f);
		so_local_pads_push(&q, &p);
	}
	so_local_pads_drop_acked(&q, 3);	/* frames 3..5 stay */
	CHECK_INT(q.count, 3);
	n = so_local_pads_encode(&q, 1, packet, sizeof(packet));
	CHECK_INT(n, 14 + 3 * 8);
	CHECK_INT(packet[0], 0x80);
	CHECK_INT(so_get_u32(packet + 1), 5);
	CHECK_INT(packet[5], 1);
	CHECK_INT((s32)so_get_u32(packet + 6), 5 - 10);
	CHECK_INT(so_get_u32(packet + 10), 0xC0DE0005u);
	CHECK_INT(packet[14], (u8)(5 * 7));	/* newest first */
	CHECK_INT(packet[14 + 16], (u8)(3 * 7));
	CHECK_INT(so_local_pads_encode(&q, 1, packet, 20), -1);

	/* A peer that never acks: the queue stops at newest - 128. */
	so_local_pads_reset(&q);
	for (f = 1; f <= 300; f++) {
		make_pad(&p, f);
		so_local_pads_push(&q, &p);
		so_local_pads_drop_acked(&q, 0);
	}
	CHECK_INT(q.count, 129);
	CHECK_INT(so_local_pads_at(&q, 128)->frame, 300 - 128);
}

static void test_remote_pads(void)
{
	static SoRemotePads q;
	u8 wire[8 * 4], out[SO_PAD_SIZE];
	int i;
	so_remote_pads_reset(&q);
	CHECK(so_remote_pads_get(&q, 1, out) < 0);
	/* Frames 1-3, newest first. */
	for (i = 0; i < 3; i++)
		memset(wire + i * 8, 3 - i, 8);
	CHECK_INT(so_remote_pads_add(&q, 3, wire, 24), 3);
	CHECK_INT(q.head_frame, 3);
	CHECK(so_remote_pads_get(&q, 1, out) == 0 && out[0] == 1);
	CHECK(so_remote_pads_get(&q, 3, out) == 0 && out[7] == 3);
	CHECK(so_remote_pads_get(&q, 4, out) < 0);
	CHECK(so_remote_pads_get(&q, 0, out) < 0);
	/* A resend overlapping old frames only adds the new ones. */
	for (i = 0; i < 4; i++)
		memset(wire + i * 8, 5 - i, 8);
	CHECK_INT(so_remote_pads_add(&q, 5, wire, 32), 2);
	CHECK(so_remote_pads_get(&q, 4, out) == 0 && out[0] == 4);
	CHECK(so_remote_pads_get(&q, 5, out) == 0 && out[0] == 5);
	/* An old packet adds nothing (and must not be acked). */
	CHECK_INT(so_remote_pads_add(&q, 4, wire, 32), 0);
	/* Too short for the frames it claims, or more than 128. */
	CHECK_INT(so_remote_pads_add(&q, 9, wire, 24), -1);
	CHECK_INT(so_remote_pads_add(&q, 5 + 129, wire, 32), -1);
	/* The ring forgets frames older than its size. */
	so_remote_pads_reset(&q);
	{
		static u8 many[128 * 8];
		s32 f;
		for (f = 128; f <= 512; f += 128)
			CHECK_INT(so_remote_pads_add(&q, f, many, sizeof(many)), 128);
		CHECK(so_remote_pads_get(&q, 512 - 255, out) == 0);
		CHECK(so_remote_pads_get(&q, 512 - 256, out) < 0);
	}
}

static void test_ack_timers(void)
{
	static SoAckTimers t;
	so_ack_timers_reset(&t);
	so_ack_timers_push(&t, 10, 1000);
	so_ack_timers_push(&t, 11, 2000);
	so_ack_timers_push(&t, 12, 3000);
	CHECK_INT(so_ack_timers_ack(&t, 11, 9000), 7000);	/* drops 10 */
	CHECK_INT(t.count, 1);
	CHECK_INT(so_ack_timers_ack(&t, 11, 9000), -1);	/* already used */
	CHECK_INT(so_ack_timers_ack(&t, 13, 9000), -1);	/* never sent: clears 12 */
	CHECK_INT(t.count, 0);
}

static void test_time_sync(void)
{
	static SoTimeSync s;
	int valid, i;
	so_time_sync_reset(&s);
	so_time_sync_offset(&s, &valid);
	CHECK_INT(valid, 0);
	/* 30 samples: the extreme thirds are ignored. */
	for (i = 0; i < 10; i++)
		so_time_sync_add(&s, -1000000);
	for (i = 0; i < 10; i++)
		so_time_sync_add(&s, 2000 + i);
	for (i = 0; i < 10; i++)
		so_time_sync_add(&s, 1000000);
	CHECK_INT(so_time_sync_offset(&s, &valid), 2004);
	CHECK_INT(valid, 1);
	/* Older samples are replaced. */
	for (i = 0; i < 30; i++)
		so_time_sync_add(&s, -500);
	CHECK_INT(so_time_sync_offset(&s, &valid), -500);
	/* One sample works as in Dolphin (trim 0). */
	so_time_sync_reset(&s);
	so_time_sync_add(&s, 77);
	CHECK_INT(so_time_sync_offset(&s, &valid), 77);
	/* We sent frame 100 at t=1 s; their frame 100 arrives 10 ms later with
	 * a 4 ms ping: they sent it 8 ms after us, so we are 8 ms ahead. */
	CHECK_INT(so_time_sync_sample(1010000, 4000, 100, 100, 1000000), 8000);
	/* Their frame 99 at the same moment: one more frame ahead. */
	CHECK_INT(so_time_sync_sample(1010000, 4000, 99, 100, 1000000), 8000 + SO_FRAME_US);
}

static void test_direct_mode(void)
{
	/* with a band of 15 ms over the limit (rollback_direct_try_ms); 2 delay frames, the limit as set, 75 ms */
	CHECK_INT(so_direct_mode(38000, 75, 15, 0), 1);
	CHECK_INT(so_direct_mode(74999, 75, 15, 0), 1);
	CHECK_INT(so_direct_mode(75000, 75, 15, 0), 3);
	CHECK_INT(so_direct_mode(83000, 75, 15, 0), 3);
	CHECK_INT(so_direct_mode(89999, 75, 15, 0), 3);
	CHECK_INT(so_direct_mode(90000, 75, 15, 0), 0);
	CHECK_INT(so_direct_mode(100000, 75, 15, 0), 0);
	CHECK_INT(so_direct_mode(160000, 75, 15, 0), 0);
	/* once in a band, there until 5 ms over its end */
	CHECK_INT(so_direct_mode(79000, 75, 15, 1), 1);
	CHECK_INT(so_direct_mode(80000, 75, 15, 1), 3);
	CHECK_INT(so_direct_mode(79000, 75, 15, 3), 3);
	CHECK_INT(so_direct_mode(94000, 75, 15, 3), 3);
	CHECK_INT(so_direct_mode(95000, 75, 15, 3), 0);
	CHECK_INT(so_direct_mode(94000, 75, 15, 0), 0);
	CHECK_INT(so_direct_mode(94000, 75, 15, 1), 0);
	CHECK_INT(so_direct_mode(74000, 75, 15, 0), 1);	/* (and back under it at once) */
	/* 1 delay frame: 33 ms less; none: 66 */
	CHECK_INT(so_direct_mode(41000, 42, 15, 0), 1);
	CHECK_INT(so_direct_mode(42000, 42, 15, 0), 3);
	CHECK_INT(so_direct_mode(56000, 42, 15, 0), 3);
	CHECK_INT(so_direct_mode(57000, 42, 15, 0), 0);
	CHECK_INT(so_direct_mode(70000, 42, 15, 0), 0);
	CHECK_INT(so_direct_mode(8000, 9, 15, 0), 1);
	CHECK_INT(so_direct_mode(30000, 9, 15, 0), 0);
	/* a limit set under a delay's 33 ms: no band under it, and what is left of the one over it */
	CHECK_INT(so_direct_mode(1000, -10, 15, 0), 3);
	CHECK_INT(so_direct_mode(5000, -10, 15, 0), 0);
	CHECK_INT(so_direct_mode(1000, -30, 15, 0), 0);
	CHECK_INT(so_direct_mode(1000, 0, 15, 1), 3);
	/* with none, as set: 1 under the limit (and until 5 ms over it), 0 over it */
	CHECK_INT(so_direct_mode(38000, 75, 0, 0), 1);
	CHECK_INT(so_direct_mode(74999, 75, 0, 0), 1);
	CHECK_INT(so_direct_mode(75000, 75, 0, 0), 0);
	CHECK_INT(so_direct_mode(83000, 75, 0, 0), 0);
	CHECK_INT(so_direct_mode(100000, 75, 0, 0), 0);
	CHECK_INT(so_direct_mode(79000, 75, 0, 1), 1);
	CHECK_INT(so_direct_mode(80000, 75, 0, 1), 0);
	CHECK_INT(so_direct_mode(79000, 75, 0, 3), 0);	/* (no band to stay in) */
	CHECK_INT(so_direct_mode(41000, 42, 0, 0), 1);
	CHECK_INT(so_direct_mode(42000, 42, 0, 0), 0);
	CHECK_INT(so_direct_mode(1000, -10, 0, 0), 0);
}

static void test_peer_games(void)
{
	static SoPeerGames g;
	CHECK_INT(so_peer_first_game(&g), 1);	/* nobody yet */
	so_peer_connected(&g, "ABCD#123");
	CHECK_INT(so_peer_first_game(&g), 1);
	so_peer_game_started(&g);
	CHECK_INT(so_peer_first_game(&g), 1);	/* the first game against them */
	so_peer_game_started(&g);
	CHECK_INT(so_peer_first_game(&g), 0);	/* the second, on the same connection */
	so_peer_game_started(&g);
	CHECK_INT(so_peer_first_game(&g), 0);
	/* the same opponent on a new connection is still known */
	so_peer_connected(&g, "ABCD#123");
	CHECK_INT(so_peer_first_game(&g), 0);
	so_peer_game_started(&g);
	CHECK_INT(so_peer_first_game(&g), 0);
	/* another is new, and stays new through a connection that ends before a game */
	so_peer_connected(&g, "WXYZ#456");
	CHECK_INT(so_peer_first_game(&g), 1);
	so_peer_connected(&g, "WXYZ#456");
	CHECK_INT(so_peer_first_game(&g), 1);
	/* ... during which the one played last is still known */
	so_peer_connected(&g, "ABCD#123");
	CHECK_INT(so_peer_first_game(&g), 0);
	so_peer_connected(&g, "WXYZ#456");
	so_peer_game_started(&g);
	CHECK_INT(so_peer_first_game(&g), 1);
	/* one game, then a new connection to them: the next game is their second */
	so_peer_connected(&g, "WXYZ#456");
	so_peer_game_started(&g);
	CHECK_INT(so_peer_first_game(&g), 0);
	/* back to the first opponent: the last game played was not theirs */
	so_peer_connected(&g, "ABCD#123");
	CHECK_INT(so_peer_first_game(&g), 1);
	so_peer_game_started(&g);
	CHECK_INT(so_peer_first_game(&g), 1);
	so_peer_game_started(&g);
	CHECK_INT(so_peer_first_game(&g), 0);
}

/* ---- so_mm messages ------------------------------------------------------ */

/* Slippi's version: what a build reports, and when it is behind. */
static void test_versions(void)
{
	SoConfig c;
	CHECK_INT(so_version_cmp("3.6.4", "3.6.4"), 0);
	CHECK(so_version_cmp("3.6.5", "3.6.4") > 0);
	CHECK(so_version_cmp("3.6.4", "3.6.5") < 0);
	CHECK(so_version_cmp("3.10.0", "3.9.9") > 0);	/* by number, not by letter */
	CHECK(so_version_cmp("4.0.0", "3.99.99") > 0);
	CHECK(so_version_cmp("3.7", "3.6.4") > 0);
	CHECK_INT(so_version_cmp("3.6", "3.6.0"), 0);
	CHECK(so_version_cmp("3.6.5-beta.2", "3.6.4") > 0);
	CHECK(so_version_cmp("3.6.4-beta.2", "3.6.4") < 0);	/* a release is over its own pre-releases */
	CHECK(so_version_cmp("3.6.4", "3.6.4-rc.1") > 0);
	CHECK_INT(so_version_cmp("3.6.4+slippwii.1.5.1", "3.6.4"), 0);	/* build metadata does not count */
	CHECK_INT(so_version_cmp("v3.6.4", "3.6.4"), 0);
	CHECK(so_version_cmp("", "3.6.4") < 0);	/* no version: nothing is newer */
	CHECK(so_version_cmp("junk", "3.6.4") < 0);
	CHECK_INT(so_version_cmp("", ""), 0);
	CHECK(so_version_cmp("99999999999999999999.0.0", "3.6.4") > 0);

	/* Wired only: the connection chosen in the Wii's settings (0xa7: chosen, wired; 0xa6: chosen,
	 * wireless), the link's state where IOS gives it, neither on a console that cannot say */
	CHECK_INT(so_net_is_wifi(2, 0, 0xa7), 0);
	CHECK_INT(so_net_is_wifi(2, 0, 0xa6), 1);
	CHECK_INT(so_net_is_wifi(3, SO_LINK_WIFI_UP, 0xa6), 1);
	CHECK_INT(so_net_is_wifi(3, SO_LINK_WIRED, 0xa6), 0);	/* the link says wired: not refused */
	CHECK_INT(so_net_is_wifi(3, SO_LINK_WIFI_UP, 0xa7), 0);
	CHECK_INT(so_net_is_wifi(1, SO_LINK_WIFI_UP, 0), 1);
	CHECK_INT(so_net_is_wifi(1, SO_LINK_WIFI_DOWN, 0), 1);
	CHECK_INT(so_net_is_wifi(1, SO_LINK_WIRED, 0), 0);
	CHECK_INT(so_net_is_wifi(1, SO_LINK_BUSY, 0), 0);
	CHECK_INT(so_net_is_wifi(0, 0, 0), 0);
	CHECK_INT(so_net_is_wifi(0, (u32)-6, 0xa6), 0);	/* (nothing read: the values mean nothing) */

	/* Against Slippi's server the version reported and the client's name are the build's,
	 * whatever config.ini says; a test server takes what a test sets. */
	{
		static const char ini[] = "app_version=9.9.9\ntest_client_name=1\n";
		static const char test_ini[] = "mm_host=10.0.0.29\napp_version=3.6.3\ntest_client_name=2\n";
		so_config_defaults(&c);
		CHECK_INT(so_config_finish(&c), 0);
		so_config_parse(&c, ini, sizeof(ini) - 1);
		CHECK_STR(c.app_version, "9.9.9");
		CHECK_INT(so_config_finish(&c), 1);
		CHECK_STR(c.app_version, SO_APP_VERSION_DEFAULT);
		CHECK_INT(c.client_name_mode, SO_CLIENT_NAME_MODE);
		so_config_defaults(&c);
		so_config_parse(&c, test_ini, sizeof(test_ini) - 1);
		CHECK_INT(so_config_finish(&c), 0);
		CHECK_STR(c.app_version, "3.6.3");
		CHECK_INT(c.client_name_mode, 2);
	}
}

static void test_mm_match(void)
{
	static SoMatchResult r;
	char err[128];
	/* We are port 2; port 1 shares our external IP, so its LAN address is
	 * used. */
	static const char same_lan[] =
		"{\"type\":\"match\",\"matchId\":\"mode.direct-abc\",\"isHost\":false,"
		"\"players\":["
		"{\"port\":1,\"uid\":\"U1\",\"displayName\":\"Abcd\",\"connectCode\":\"ABCD#0\","
		"\"ipAddress\":\"203.0.113.5:50001\",\"ipAddressLan\":\"10.0.0.29:41001\",\"isLocalPlayer\":false,"
		"\"chatMessages\":[\"a\",\"b\",\"c\",\"d\",\"e\",\"f\",\"g\",\"h\",\"i\",\"j\",\"k\",\"l\",\"m\",\"n\",\"o\",\"p\"]},"
		"{\"port\":2,\"uid\":\"U2\",\"displayName\":\"Test\",\"connectCode\":\"TEST#123\","
		"\"ipAddress\":\"203.0.113.5:50002\",\"ipAddressLan\":\"10.0.0.47:41002\",\"isLocalPlayer\":true,"
		"\"chatMessages\":[\"too few\"]}],"
		"\"stages\":[31,32],\"items\":0}";
	static const char other_wan[] =
		"{\"type\":\"match\",\"isHost\":true,\"players\":["
		"{\"port\":1,\"ipAddress\":\"198.51.100.7:50001\",\"isLocalPlayer\":true},"
		"{\"port\":2,\"ipAddress\":\"203.0.113.9:50009\",\"ipAddressLan\":\"10.0.0.2:41000\"}]}";
	static const char refused[] = "{\"type\":\"match\",\"error\":\"Please update\"}";
	static const char no_local[] =
		"{\"type\":\"match\",\"players\":[{\"port\":1,\"ipAddress\":\"1.2.3.4:5\"},"
		"{\"port\":2,\"ipAddress\":\"1.2.3.4:6\"}]}";

	CHECK_INT(so_mm_parse_match_ws(same_lan, sizeof(same_lan) - 1, &r, err, sizeof(err)), 0);
	CHECK_STR(r.match_id, "mode.direct-abc");
	CHECK_INT(r.player_count, 2);
	CHECK_INT(r.local_player_index, 1);
	CHECK_INT(r.is_host, 0);
	CHECK_STR(r.players[0].display_name, "Abcd");
	CHECK_INT(r.players[0].addr, 0x0A00001D);	/* LAN */
	CHECK_INT(r.players[0].udp_port, 41001);
	CHECK_INT(r.players[0].has_chat_messages, 1);
	CHECK_STR(r.players[0].chat_messages[15], "p");
	CHECK_INT(r.players[1].has_chat_messages, 0);
	CHECK_INT(r.stage_count, 2);
	CHECK_INT(r.stages[1], 32);

	CHECK_INT(so_mm_parse_match_ws(other_wan, sizeof(other_wan) - 1, &r, err, sizeof(err)), 0);
	CHECK_INT(r.is_host, 1);
	CHECK_INT(r.local_player_index, 0);
	CHECK_INT(r.players[1].addr, 0xCB007109);	/* external */
	CHECK_INT(r.players[1].udp_port, 50009);
	CHECK_INT(r.stage_count, 6);	/* defaults, with FoD for singles */
	CHECK_INT(r.stages[5], 0x2);

	CHECK(so_mm_parse_match_ws(refused, sizeof(refused) - 1, &r, err, sizeof(err)) < 0);
	CHECK_STR(err, "Please update");
	CHECK(so_mm_parse_match_ws(no_local, sizeof(no_local) - 1, &r, err, sizeof(err)) < 0);
	{
		static const char no_players[] = "{\"type\":\"match\"}";
		CHECK(so_mm_parse_match_ws(no_players, strlen(no_players), &r, err, sizeof(err)) < 0);
		CHECK_STR(err, "Invalid response when getting mm status");
	}
}

static void test_alloc_integrity(void)
{
	static u8 arena[8192 + 32];
	SoAllocIntegrity in;
	void *a, *b, *c;
	u32 *w;
	CHECK_INT(so_alloc_init(arena, sizeof(arena)), 0);
	a = so_malloc(100);
	so_alloc_fill_free();
	CHECK_INT(so_alloc_check(), 0);
	/* Allocations and frees keep the pattern consistent. */
	b = so_malloc(500);
	c = so_malloc(64);
	so_free(b);
	so_free(a);
	CHECK_INT(so_alloc_check(), 0);
	so_alloc_integrity(&in);
	CHECK_INT(in.bad_kind, 0);
	/* A foreign write into free space is found, with its address. */
	w = (u32 *)((u8 *)c + 2048);
	*w = 0xDEADBEEF;
	CHECK(so_alloc_check() < 0);
	so_alloc_integrity(&in);
	CHECK_INT(in.bad_kind, 2);
	CHECK_INT(in.bad_value, 0xDEADBEEF);
	CHECK_INT(in.bad_addr, (u32)(size_t)w);
	/* A damaged header stops the walk: allocation fails, nothing crashes. */
	CHECK_INT(so_alloc_init(arena, sizeof(arena)), 0);
	a = so_malloc(100);
	((u32 *)a)[-8] = 0x7FFFFFFF;	/* its header's size */
	CHECK(so_malloc(100) == NULL);
	CHECK(so_alloc_check() < 0);
	so_alloc_integrity(&in);
	CHECK_INT(in.bad_kind, 1);
}

/* ---- so_text ------------------------------------------------------------- */

static void test_text(void)
{
	static const u8 logout[] = { 0x18, 0x0C, 0xF3, 0x4B, 0x4B, 0x20, 0x0A, 0x20, 0x35, 0x20, 0x28, 0x1A,
		0x20, 0x22, 0x20, 0x32, 0x20, 0x38, 0x0C, 0x00, 0xAF, 0x4B, 0x1A, 0x20, 0x1C, 0x20, 0x38, 0x20,
		0x35, 0x20, 0x28, 0x20, 0xEB, 0x00, 0x00 };
	u8 out[400], name[31], code[10];
	int n;
	n = so_premade_text(SO_TEXT_LOGOUT, 0, NULL, out, sizeof(out));
	CHECK_INT(n, 35);
	CHECK(memcmp(out, logout, sizeof(logout)) == 0);
	/* "Bo: ggs" in P1's colours: name, ':', <S>, white, message, end. */
	n = so_premade_text(SO_TEXT_CHAT_P1, 0x88, "Bo", out, sizeof(out));
	CHECK(n > 0);
	CHECK(out[0] == 0x12 && out[1] == 0x16 && out[2] == 0x0C && out[3] == 229);
	CHECK(out[6] == 0x20 && out[7] == 11 && out[8] == 0x20 && out[9] == 36 + 14);	/* B o */
	CHECK(out[10] == 0x20 && out[11] == 233 && out[12] == 0x1A);	/* ':' then <S> */
	CHECK(out[n - 2] == 0x00 && out[n - 1] == 0x00);
	/* Chat disabled, and an unknown message id. */
	CHECK(so_premade_text(SO_TEXT_CHAT_P1 + 1, SO_CHAT_DISABLED, "x y", out, sizeof(out)) > 0);
	CHECK_INT(so_premade_text(SO_TEXT_CHAT_P1 + 1, 0x99, "x", out, sizeof(out)), -1);
	CHECK_INT(so_premade_text(SO_TEXT_LOGOUT, 0, NULL, out, 10), -1);

	so_game_string("Ab cd!", 15, name);
	CHECK(memcmp(name, "Ab cd\x81\x49", 7) == 0 && name[7] == 0 && name[30] == 0);
	so_game_string("abcdefghijklmnopqrstu", 15, name);
	CHECK(memcmp(name, "abcdefghijklmno", 15) == 0 && name[15] == 0);
	so_game_string("caf\xC3\xA9#", 15, name);	/* non-ASCII dropped, '#' widened */
	CHECK(memcmp(name, "caf\x81\x94", 5) == 0 && name[5] == 0);
	so_game_connect_code("ABCD#123", code);
	CHECK(memcmp(code, "ABCD\x81\x94" "123\0", 10) == 0);
}

/* so_gct_drop / so_gct_link on a small GCT; and, with SO_TEST_GCT_OLD and
 * SO_TEST_GCT_NEW set, that dropping the Dolphin-only codes from an old
 * builder's netplay.gct gives exactly the new builder's file. */
static u32 load_file(const char *path, u8 *buf, u32 size)
{
	FILE *f = fopen(path, "rb");
	u32 n;
	if (!f)
		return 0;
	n = (u32)fread(buf, 1, size, f);
	fclose(f);
	return n;
}

/* SO_GCT_CANVAS_FIX (so_files.h): its C2 run on a small PowerPC model, inside
 * HSD_SisLib_803A5ACC's search of the text canvases as Melee 1.02 has it
 * (0x803A5B20-0x803A5B5C), against what a console does without it (a fault at
 * NULL + 10) and what Dolphin does (an unmapped read is 0). */
enum { CF_FAULT = -2, CF_NULL = -1 };	/* the search's outcome; else the entry's index (4: the zeros) */
static u8 cf_ram[5][16];	/* canvases 0-3 (x0 the next, xA the font), 4 the code's zeros */
static u32 cf_addr(int i) { return 0x80400000u + (u32)i * 16; }
static int cf_index(u32 a) { return a >= 0x80400000u && a < 0x80400050u ? (int)((a - 0x80400000u) / 16) : -1; }
static int cf_lhz(u32 a, int dolphin, u32 *v)
{
	int i = cf_index(a & ~15u);
	if (i >= 0) {
		*v = (u32)cf_ram[i][a & 15] << 8 | cf_ram[i][(a & 15) + 1];
		return 1;
	}
	*v = 0;
	return dolphin;	/* a console faults below 0x80000000 */
}
/* The C2's body, by word, from its first; 0 when it reaches its branch back, else CF_FAULT */
static int cf_run_c2(u32 *r0, u32 *r28, s32 r4, s32 r31, const u8 *code, u32 base)
{
	u32 pc = 0, lr = 0;
	int lt = 0, gt = 0, eq = 0, steps;
	for (steps = 0; steps < 32; steps++) {
		u32 w = so_get_u32(code + pc), op = w >> 26;
		s32 simm = (s16)(w & 0xFFFF);
		u32 ra = (w >> 16) & 31;
		if (pc == 60)
			return 0;	/* the branch back */
		if (op == 10 || op == 11) {	/* cmplwi / cmpwi crf0 */
			s32 v = ra == 28 ? (s32)*r28 : ra == 31 ? r31 : ra == 4 ? r4 : 0x7FFFFFFF;
			if (op == 10) {
				lt = (u32)v < (u32)(w & 0xFFFF); gt = (u32)v > (u32)(w & 0xFFFF);
			} else {
				lt = v < simm; gt = v > simm;
			}
			eq = !lt && !gt;
			pc += 4;
		} else if (op == 16) {	/* bne (bc 4, 2) */
			CHECK((w & 0x03FF0003) == 0x00820000);
			pc = eq ? pc + 4 : pc + (u32)(s32)(s16)(w & 0xFFFC);
		} else if (op == 14 && ra == 0) {	/* li */
			if (((w >> 21) & 31) == 0) *r0 = (u32)simm;
			pc += 4;
		} else if (op == 18) {	/* b / bl */
			s32 d = (s32)((w & 0x03FFFFFC) << 6) >> 6;
			if (w & 1) lr = base + pc + 4;
			pc += (u32)d;
		} else if (w == 0x7F8802A6) {	/* mflr r28 */
			*r28 = lr;
			pc += 4;
		} else if (op == 40) {	/* lhz r0, d(r28) */
			if (!cf_lhz(*r28 + (u32)simm, 0, r0))
				return CF_FAULT;
			pc += 4;
		} else {
			CHECK(!"an instruction the model does not know");
			return CF_FAULT;
		}
	}
	return CF_FAULT;
}
/* The search: list head, font r31, canvas index r4 (>= 0). how: 0 a console, 1 Dolphin, 2 a console with the fix */
static int cf_search(u32 head, s32 font, s32 r4, int how)
{
	u32 r28 = head, r0 = 0;
	int guard;
	const u8 *c2 = so_gct_setup_fix + 8;
	/* the zeros at the code's own address: put the C2 body at entry 4's place, less its 0x20 */
	for (guard = 0; guard < 16; guard++) {
		if (how == 2) {
			if (cf_run_c2(&r0, &r28, r4, font, c2, cf_addr(4) - 0x20) == CF_FAULT)
				return CF_FAULT;
		} else if (!cf_lhz(r28 + 10, how == 1, &r0)) {
			return CF_FAULT;
		}
		if ((s32)r0 == font && --r4 < 0)	/* 0x803A5B28-34 */
			return r28 == 0 ? 4 : (cf_index(r28) >= 0 ? cf_index(r28) : CF_FAULT);
		if (r28 == 0)	/* 0x803A5B38: "unknow camera" */
			return CF_NULL;
		{
			u32 next;
			int i = cf_index(r28);
			if (i < 0)
				return CF_FAULT;
			next = so_get_u32(cf_ram[i]);
			r28 = next;
		}
	}
	return CF_FAULT;	/* no end */
}

/* SO_GS_FIX_* (so_files.h): GameSetup.dat's CompleteGamePrep loop, the file's and the fix's, run on a small
 * PowerPC model. Memory: the scene data at GS_DATA (its five strike selectors' pointers at +0x6C), each
 * selector's icon at +0x20, each icon's material at +0x14; r24 points at a word holding GS_DATA; the call
 * (0x80bf4084 in the crash's load, the block at 0x80bf4154) stands for CSIcon_ConvertMatToStage. A read
 * below 0x80000000 faults on a console and reads 0 on Dolphin. */
#define GS_BASE 0x80bf4154u
#define GS_CALL 0x80bf4084u
#define GS_DATA 0x81000000u
enum { GS_FAULT = -1, GS_OK = 0 };
static u32 gs_sel[5], gs_mat[5];
static int gs_load(u32 a, int dolphin, u32 *v)
{
	int i;
	if (a == 0x81100000u) { *v = GS_DATA; return 1; }	/* r24's word */
	for (i = 0; i < 5; i++) {
		if (a == GS_DATA + 0x6C + 4u * (u32)i) { *v = gs_sel[i]; return 1; }
		if (gs_sel[i] && a == gs_sel[i] + 0x20) { *v = 0x81200000u + 0x100u * (u32)i; return 1; }
		if (a == 0x81200000u + 0x100u * (u32)i + 0x14) { *v = gs_mat[i]; return 1; }
	}
	*v = 0;
	return dolphin || a >= 0x80000000u;
}
/* The 18 words from `code`; stages[] out (what each call returned: material * 3 + 1). */
static int gs_run(const u8 *code, int dolphin, u32 stages[5])
{
	u32 r[32], pc = GS_BASE, mem[8];
	int lt = 0, gt = 0, eq = 0, steps;
	memset(r, 0, sizeof(r));
	memset(mem, 0xAA, sizeof(mem));	/* (the stack's old bytes) */
	r[1] = 0x80500000u; r[24] = 0x81100000u; r[25] = r[1] + 4; r[3] = 0x1234;
	for (steps = 0; steps < 200; steps++) {
		u32 w, op, rd, ra, rb;
		s32 simm;
		if (pc == GS_BASE + 72) {
			int i;
			for (i = 0; i < 5; i++)
				stages[i] = mem[2 + i];
			CHECK(r[30] == 0x1234 && r[31] == 5);
			return GS_OK;
		}
		w = so_get_u32(code + (pc - GS_BASE));
		op = w >> 26; rd = (w >> 21) & 31; ra = (w >> 16) & 31; rb = (w >> 11) & 31;
		simm = (s16)(w & 0xFFFF);
		pc += 4;
		if (w == 0x60000000) {
		} else if (op == 31 && ((w >> 1) & 1023) == 444) {	/* mr (or) */
			r[ra] = r[rd] | r[rb];
		} else if (op == 31 && ((w >> 1) & 511) == 266) {	/* add */
			r[rd] = r[ra] + r[rb];
		} else if (op == 21 && (w & 0xFFFF) == 0x103A) {	/* slwi rA, rS, 2 */
			r[ra] = r[rd] << 2;
		} else if (op == 14) {	/* addi / li */
			r[rd] = (ra ? r[ra] : 0) + (u32)simm;
		} else if (op == 32) {	/* lwz */
			if (!gs_load(r[ra] + (u32)simm, dolphin, &r[rd]))
				return GS_FAULT;
		} else if (op == 36 || op == 37) {	/* stw / stwu, to the stack */
			u32 a = r[ra] + (u32)simm;
			CHECK(a >= r[1] && a < r[1] + 32);
			mem[(a - r[1]) / 4] = r[rd];
			if (op == 37) r[ra] = a;
		} else if (op == 11) {	/* cmpwi crf0 */
			lt = (s32)r[ra] < simm; gt = (s32)r[ra] > simm; eq = !lt && !gt;
		} else if (op == 16) {	/* beq (bc 12, 2) / bne (bc 4, 2) */
			int bo = (int)rd, taken = bo == 12 ? eq : !eq;
			CHECK(ra == 2 && (bo == 12 || bo == 4));
			if (taken) pc = pc - 4 + (u32)(s32)(s16)(w & 0xFFFC);
		} else if (op == 18 && (w & 3) == 1) {	/* bl: the call, by its target */
			s32 d = (s32)((w & 0x03FFFFFC) << 6) >> 6;
			CHECK(pc - 4 + (u32)d == GS_CALL);
			r[3] = r[3] * 3 + 1;
		} else {
			CHECK(!"an instruction the model does not know");
			return GS_FAULT;
		}
	}
	return GS_FAULT;
}

static void test_gamesetup_fix(void)
{
	static u8 file[SO_GS_FIX_AT + SO_GS_FIX_SIZE + 16];
	u32 a[5], b[5], c[5];
	int i;
	/* game 1: the five strike selectors there: the fix reads them as the file does */
	for (i = 0; i < 5; i++) {
		gs_sel[i] = 0x81300000u + 0x40u * (u32)i;
		gs_mat[i] = 7u + (u32)i;
	}
	CHECK_INT(gs_run(so_gs_fix_old, 0, a), GS_OK);
	CHECK_INT(gs_run(so_gs_fix_new, 0, b), GS_OK);
	CHECK(!memcmp(a, b, sizeof(a)) && a[0] == 22 && a[4] == 34);
	/* game 2 on: none made. A console faults (J1213-031); Dolphin reads 0s; the fix as Dolphin */
	memset(gs_sel, 0, sizeof(gs_sel));
	CHECK_INT(gs_run(so_gs_fix_old, 0, a), GS_FAULT);
	CHECK_INT(gs_run(so_gs_fix_old, 1, b), GS_OK);
	CHECK_INT(gs_run(so_gs_fix_new, 0, c), GS_OK);
	CHECK(!memcmp(b, c, sizeof(b)) && c[0] == 1 && c[4] == 1);
	/* applied to GameSetup.dat's bytes only, and only when they are the original's */
	memset(file, 0x5A, sizeof(file));
	memcpy(file + SO_GS_FIX_AT, so_gs_fix_old, SO_GS_FIX_SIZE);
	CHECK_INT(so_files_fix_loaded("SlippiCSS_gui.dat", file, sizeof(file)), 0);
	CHECK_INT(so_files_fix_loaded("GameSetup_gui.dat", file, sizeof(file)), -1);	/* (not its length) */
	CHECK(!memcmp(file + SO_GS_FIX_AT, so_gs_fix_old, SO_GS_FIX_SIZE));
	CHECK_INT(so_files_fix_loaded("GameSetup.dat", file, SO_GS_FIX_AT + SO_GS_FIX_SIZE - 1), -1);
	CHECK_INT(so_files_fix_loaded("GameSetup.dat", file, sizeof(file)), 1);
	CHECK(!memcmp(file + SO_GS_FIX_AT, so_gs_fix_new, SO_GS_FIX_SIZE));
	CHECK(file[SO_GS_FIX_AT - 1] == 0x5A && file[SO_GS_FIX_AT + SO_GS_FIX_SIZE] == 0x5A);
	CHECK_INT(so_files_fix_loaded("GameSetup.dat", file, sizeof(file)), -1);	/* (fixed already) */
	{
		/* Slippi 3.7.0's own file, when a test points at it: its bytes at 0x66B4 are the original's */
		const char *path = getenv("SO_TEST_GAMESETUP");
		static u8 gs[0x8000];
		u32 n = path ? load_file(path, gs, sizeof(gs)) : 0;
		if (n) {
			CHECK_INT(n, 29359);
			CHECK_INT(so_files_fix_loaded("GameSetup.dat", gs, n), 1);
		}
	}	{
		/* GameSetup_gui.dat's five mirrored textures on heights not a power of two: clamped, their t made 1 - t as
		 * HSD's matrix and the mirror made it (scale.y -1, translate.y 1), nothing else */
		static const u32 tobj[5] = {0xb3ad8, 0xb3f90, 0xb6bbc, 0xb6f5c, 0xb78f0};
		static const u32 desc[5] = {0xb3b34, 0xb72f0, 0xb6c18, 0xb6fb8, 0xb7a8c};
		static u8 gui[SO_GUI_WRAP_SIZE], before[SO_GUI_WRAP_SIZE];
		const char *path = getenv("SO_TEST_GAMESETUP_GUI");
		int i;
		memset(gui, 0x5A, sizeof(gui));
		for (i = 0; i < 5; i++) {
			memset(gui + 0x20 + tobj[i] + 0x20, 0, 28);
			so_put_u32(gui + 0x20 + tobj[i] + 0x20, 0x3F800000);	/* scale.y, scale.z 1; translate 0 */
			so_put_u32(gui + 0x20 + tobj[i] + 0x24, 0x3F800000);
			so_put_u32(gui + 0x20 + tobj[i] + 0x38, 2);
			so_put_u32(gui + 0x20 + tobj[i] + 0x4C, desc[i]);
		}
		memcpy(before, gui, sizeof(gui));
		CHECK_INT(so_files_fix_loaded("GameSetup_gui.dat", gui, sizeof(gui) - 1), -1);
		so_put_u32(gui + 0x20 + tobj[4] + 0x4C, desc[4] + 4);	/* one image not the one expected: none fixed */
		CHECK_INT(so_files_fix_loaded("GameSetup_gui.dat", gui, sizeof(gui)), -1);
		so_put_u32(gui + 0x20 + tobj[4] + 0x4C, desc[4]);
		so_put_u32(gui + 0x20 + tobj[2] + 0x38, 1);	/* one wrap_t not GX_MIRROR: none fixed */
		CHECK_INT(so_files_fix_loaded("GameSetup_gui.dat", gui, sizeof(gui)), -1);
		so_put_u32(gui + 0x20 + tobj[2] + 0x38, 2);
		so_put_u32(gui + 0x20 + tobj[3] + 0x2C, 0x3F000000);	/* one translate.y not 0: none fixed */
		CHECK_INT(so_files_fix_loaded("GameSetup_gui.dat", gui, sizeof(gui)), -1);
		so_put_u32(gui + 0x20 + tobj[3] + 0x2C, 0);
		CHECK(!memcmp(gui, before, sizeof(gui)));
		CHECK_INT(so_files_fix_loaded("GameSetup_gui.dat", gui, sizeof(gui)), 1);
		for (i = 0; i < 5; i++) {
			u8 *t = gui + 0x20 + tobj[i];
			CHECK(so_get_u32(t + 0x20) == 0xBF800000 && so_get_u32(t + 0x2C) == 0x3F800000 && so_get_u32(t + 0x38) == 0);
			CHECK(so_get_u32(t + 0x24) == 0x3F800000 && so_get_u32(t + 0x28) == 0 && so_get_u32(t + 0x30) == 0 &&
				so_get_u32(t + 0x34) == 0);
			so_put_u32(t + 0x20, 0x3F800000);
			so_put_u32(t + 0x2C, 0);
			so_put_u32(t + 0x38, 2);
		}
		CHECK(!memcmp(gui, before, sizeof(gui)));	/* those words only */
		/* Slippi 3.7.0's file linked from the disc, when a test points at it */
		if (path) {	/* (named, it must load: a silent skip would pass untested) */
			CHECK_INT(load_file(path, gui, sizeof(gui)), SO_GUI_WRAP_SIZE);
			CHECK_INT(so_files_fix_loaded("GameSetup_gui.dat", gui, sizeof(gui)), 1);
		}
	}
}

static void test_canvas_fix(void)
{
	const u8 *f = so_gct_setup_fix;
	int how;
	/* the code: one C2 of 8 lines at 0x803A5B24, the replaced instruction kept, its last word the branch back */
	CHECK(so_get_u32(f) == 0xC23A5B24 && so_get_u32(f + 4) == 8 && SO_GCT_CANVAS_FIX_SIZE == 8 + 8 * 8);
	CHECK(so_get_u32(f + 8 + 0x38) == 0xA01C000A && so_get_u32(f + 8 + 0x3C) == 0);
	CHECK(so_get_u32(f + 8 + 0x20) == 0 && so_get_u32(f + 8 + 0x24) == 0 && so_get_u32(f + 8 + 0x28) == 0 &&
		so_get_u32(f + 8 + 0x2C) == 0);
	memset(cf_ram, 0, sizeof(cf_ram));
	/* GameSetup's case: no canvas at all, Text_CreateText(0, 0) */
	CHECK(cf_search(0, 0, 0, 0) == CF_FAULT);	/* a console: the crash of J1213-029 */
	CHECK(cf_search(0, 0, 0, 1) == 4);	/* Dolphin: a canvas of zeros */
	CHECK(cf_search(0, 0, 0, 2) == 4);	/* the fix: the code's zeros, as Dolphin */
	/* no canvas, another font or a later canvas: NULL ("unknow camera"), as Dolphin */
	for (how = 1; how <= 2; how++) {
		CHECK(cf_search(0, 2, 0, how) == CF_NULL);
		CHECK(cf_search(0, 0, 1, how) == CF_NULL);
	}
	/* canvases there (fonts 1, 0, 2): searched as before, the fix or not */
	so_put_u32(cf_ram[0], cf_addr(1)); cf_ram[0][11] = 1;
	so_put_u32(cf_ram[1], cf_addr(2)); cf_ram[1][11] = 0;
	so_put_u32(cf_ram[2], 0);          cf_ram[2][11] = 2;
	for (how = 0; how <= 2; how++) {
		CHECK(cf_search(cf_addr(0), 0, 0, how) == 1);
		CHECK(cf_search(cf_addr(0), 2, 0, how) == 2);
		CHECK(cf_search(cf_addr(0), 1, 0, how) == 0);
	}
	/* past the last canvas of a font: Dolphin and the fix agree, a console without it faults */
	CHECK(cf_search(cf_addr(0), 2, 1, 0) == CF_FAULT);
	CHECK(cf_search(cf_addr(0), 2, 1, 1) == CF_NULL && cf_search(cf_addr(0), 2, 1, 2) == CF_NULL);
	CHECK(cf_search(cf_addr(0), 0, 1, 1) == 4 && cf_search(cf_addr(0), 0, 1, 2) == 4);
	CHECK(cf_search(cf_addr(0), 3, 0, 1) == CF_NULL && cf_search(cf_addr(0), 3, 0, 2) == CF_NULL);
	{
		/* appended and linked like any code: its branch goes back to 0x803A5B28 */
		u8 g[8 + SO_GCT_CANVAS_FIX_SIZE + 8];
		u32 len, insn, site;
		s32 disp;
		static const u8 empty[16] = { 0x00, 0xD0, 0xC0, 0xDE, 0x00, 0xD0, 0xC0, 0xDE, 0xF0 };
		memcpy(g, empty, 16);
		len = so_gct_append(g, 16, sizeof(g), so_gct_setup_fix, SO_GCT_CANVAS_FIX_SIZE);
		CHECK(len == sizeof(g));
		CHECK(so_gct_link(g, len, 0x80400000) == 1);
		insn = so_get_u32(g + 8 + 8 + 0x3C);
		site = 0x80400000 + 8 + 8 + 0x3C;
		disp = (s32)((insn & 0x03FFFFFC) << 6) >> 6;
		CHECK((insn & 0xFC000003) == 0x48000000 && site + (u32)disp == 0x803A5B28);
	}
}

/* SO_GCT_ICONS_FIX (so_files.h): its C2 run on a small PowerPC model, as lbArchive_LoadArchive ends for the
 * file `name`. The calls are counted: 1 loads "SlippiCSS_gui.dat" (the archive 0x81000000), 2 finds its
 * "slpCSS" (0x81037640). What 0x80005614's table then holds at +4, or 0 when it was not written. */
#define IF_CODE 0x80400000u	/* the C2's body */
#define IF_NAME 0x80300001u	/* (a name need not be aligned) */
static u32 icons_run(const char *name, int *calls)
{
	static u8 code[SO_GCT_ICONS_FIX_SIZE - 8];
	char text[32] = "";
	u32 r[32] = { 0 }, pc = 0, lr = 0, ctr = 0, table = 0, steps;
	int eq = 0;
	memcpy(code, so_gct_setup_fix + SO_GCT_CANVAS_FIX_SIZE + 8, sizeof(code));
	strcpy(text, name);
	*calls = 0;
	r[29] = IF_NAME;
	r[30] = 0x80C00000u;
	for (steps = 0; steps < 64 && pc != sizeof(code) - 4; steps++) {
		u32 w = so_get_u32(code + pc), op = w >> 26, d = (w >> 21) & 31, a = (w >> 16) & 31, u = w & 0xFFFF;
		u32 s = (u32)(s32)(s16)u;
		pc += 4;
		if (op == 32) {			/* lwz: of the name */
			CHECK(r[a] == IF_NAME && s <= 28);
			r[d] = so_get_u32((u8 *)text + s);
		} else if (op == 27) {		/* xoris */
			r[a] = r[d] ^ u << 16;
		} else if (op == 10) {		/* cmplwi */
			eq = r[a] == u;
		} else if (op == 16) {		/* bne */
			CHECK((w & 0x03FF0003) == 0x00820000);
			if (!eq) pc += s - 4;
		} else if (op == 18) {		/* bl */
			CHECK((w & 3) == 1);
			lr = IF_CODE + pc;
			pc += (u32)((s32)((w & 0x03FFFFFC) << 6) >> 6) - 4;
		} else if (op == 14 || op == 15) {	/* addi, addis */
			r[d] = (a ? r[a] : 0) + (op == 14 ? s : u << 16);
		} else if (op == 24) {		/* ori (nop too) */
			r[a] = r[d] | u;
		} else if (op == 36) {		/* stw: into the code's own table, or the game's pointer to it */
			if (r[a] + s == 0x80005614u)
				table = r[d];
			else {
				CHECK(r[a] + s == IF_CODE + 68);
				so_put_u32(code + 68, r[d]);
			}
		} else if ((w & 0xFC1FFFFF) == 0x7C0802A6) {	/* mflr */
			r[d] = lr;
		} else if ((w & 0xFC1FFFFF) == 0x7C0903A6) {	/* mtctr */
			ctr = r[d];
		} else if (op == 31 && (w & 0x7FF) == 0x378) {	/* mr */
			CHECK(d == ((w >> 11) & 31));
			r[a] = r[d];
		} else if (w == 0x4E800421) {	/* bctrl */
			++*calls;
			if (*calls == 1) {
				CHECK(ctr == 0x80016BE0u && !strcmp((char *)code + (r[3] - IF_CODE), "SlippiCSS_gui.dat"));
				r[3] = 0x81000000u;
			} else {
				CHECK(ctr == 0x80380358u && r[3] == 0x81000000u && !strcmp((char *)code + (r[4] - IF_CODE), "slpCSS"));
				r[3] = 0x81037640u;
			}
			r[0] = r[4] = r[5] = r[6] = r[7] = r[8] = r[9] = r[10] = r[11] = r[12] = 0xDEADBEEFu;
			lr = ctr = 0xDEADBEEFu;
		} else {
			CHECK(!"an instruction the model does not know");
			break;
		}
	}
	CHECK(pc == sizeof(code) - 4 && r[3] == 0x80C00000u && r[30] == 0x80C00000u);	/* the archive asked for */
	return table ? (table == IF_CODE + 64 ? so_get_u32(code + 68) : 1) : 0;
}

static void test_icons_fix(void)
{
	static const char *const others[] = { "GameSetup.dat", "SlippiCSS_gui.dat", "SlippiCSS.dat", "MnExtAll.usd", "PlCo.dat", "" };
	const u8 *f = so_gct_setup_fix + SO_GCT_CANVAS_FIX_SIZE;
	u8 g[8 + SO_GCT_SETUP_FIX_SIZE + 8];
	static const u8 empty[16] = { 0x00, 0xD0, 0xC0, 0xDE, 0x00, 0xD0, 0xC0, 0xDE, 0xF0 };
	u32 i, len, insn, site;
	int calls;
	CHECK(so_get_u32(f) == 0xC2016C44 && SO_GCT_ICONS_FIX_SIZE == 8 + 8 * so_get_u32(f + 4));
	CHECK(so_get_u32(f + SO_GCT_ICONS_FIX_SIZE - 4) == 0);
	CHECK(icons_run("GameSetup_gui.dat", &calls) == 0x81037640u && calls == 2);
	for (i = 0; i < sizeof(others) / sizeof(others[0]); i++)
		CHECK(icons_run(others[i], &calls) == 0 && calls == 0);
	/* added with the canvas fix, both linked: this one's branch goes back to 0x80016C48 */
	memcpy(g, empty, 16);
	len = so_gct_append(g, 16, sizeof(g), so_gct_setup_fix, SO_GCT_SETUP_FIX_SIZE);
	CHECK(len == sizeof(g) && so_gct_link(g, len, 0x80400000) == 2);
	site = 8 + SO_GCT_SETUP_FIX_SIZE - 4;
	insn = so_get_u32(g + site);
	CHECK((insn & 0xFC000003) == 0x48000000 && 0x80400000 + site + (u32)((s32)((insn & 0x03FFFFFC) << 6) >> 6) == 0x80016C48);
}

static void test_gct(void)
{
	static const u8 gct[] = {
		0x00, 0xD0, 0xC0, 0xDE, 0x00, 0xD0, 0xC0, 0xDE,
		0x04, 0x37, 0x61, 0xEC, 0x48, 0x00, 0x00, 0x1C,	/* dropped (04) */
		0xC2, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,	/* kept C2 at 0x80100000, 1 line */
		0x60, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0xC2, 0x37, 0x62, 0x00, 0x00, 0x00, 0x00, 0x01,	/* dropped C2 */
		0x60, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x04, 0x20, 0x00, 0x00, 0x12, 0x34, 0x56, 0x78,	/* kept */
		0xF0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	};
	static const u32 drop[] = { 0x803761EC, 0x80376200 };
	u8 g[sizeof(gct)];
	u32 len;
	memcpy(g, gct, sizeof(g));
	len = so_gct_drop(g, sizeof(g), drop, 2);
	CHECK(len == 8 + 16 + 8 + 8);
	CHECK(so_get_u32(g + 8) == 0xC2100000 && so_get_u32(g + 24) == 0x04200000 && so_get_u32(g + 32) == 0xF0000000);
	{
		/* codes added at the end, before the terminator: a 04 and a C2 of one line */
		static const u8 more[] = {
			0x04, 0x03, 0x0E, 0x44, 0x4E, 0x80, 0x00, 0x20,
			0xC2, 0x16, 0xE9, 0xAC, 0x00, 0x00, 0x00, 0x01,
			0x60, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		};
		u8 big[sizeof(gct) + sizeof(more)];
		u32 with;
		memcpy(big, g, len);
		CHECK(so_gct_append(big, len, len + sizeof(more) - 1, more, sizeof(more)) == len);	/* no room: as it was */
		CHECK(!memcmp(big, g, len));
		with = so_gct_append(big, len, sizeof(big), more, sizeof(more));
		CHECK(with == len + sizeof(more));
		CHECK(!memcmp(big, g, len - 8) && !memcmp(big + len - 8, more, sizeof(more)));
		CHECK(so_get_u32(big + with - 8) == 0xF0000000 && so_get_u32(big + with - 4) == 0);
		CHECK(so_gct_link(big, with, 0x80400000) == 2);	/* the added C2 is linked like the others */
		CHECK(so_gct_append(big, 12, sizeof(big), more, sizeof(more)) == 12);	/* no terminator: as it was */
	}
	/* The C2's last word becomes a branch from load+8+8+4 back to 0x80100004. */
	CHECK(so_gct_link(g, len, 0x80400000) == 1);
	{
		u32 insn = so_get_u32(g + 20), site = 0x80400000 + 8 + 8 + 4;
		s32 disp = (s32)((insn & 0x03FFFFFC) << 6) >> 6;
		CHECK((insn & 0xFC000003) == 0x48000000 && site + (u32)disp == 0x80100004);
	}

	{
		/* the capture check: changed once, where it is; no change when it is not all there */
		static const u8 check[] = {
			0x00, 0xD0, 0xC0, 0xDE, 0x00, 0xD0, 0xC0, 0xDE,
			0xC2, 0x1A, 0x4D, 0xE4, 0x00, 0x00, 0x00, 0x04,
			0x88, 0x7E, 0x03, 0x8C, 0x2C, 0x03, 0x00, 0x00,
			0x41, 0x82, 0x00, 0x2C, 0x80, 0x7E, 0x0A, 0xC9,
			0x7C, 0x1F, 0x18, 0x00, 0x40, 0x81, 0x00, 0x20,
			0x60, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
			0xF0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		};
		u8 c[sizeof(check)];
		memcpy(c, check, sizeof(c));
		CHECK(so_gct_fix_capture_check(c, sizeof(c)) == 1);
		CHECK(so_get_u32(c + 36) == 0x41800020);
		CHECK(memcmp(c, check, 36) == 0 && memcmp(c + 40, check + 40, sizeof(c) - 40) == 0);
		CHECK(so_gct_fix_capture_check(c, sizeof(c)) == 0);	/* done already: no such check */
		memcpy(c, check, sizeof(c));
		c[33] = 0;	/* not the check */
		CHECK(so_gct_fix_capture_check(c, sizeof(c)) == 0);
		CHECK(memcmp(c + 36, check + 36, 4) == 0);
	}

	test_canvas_fix();
	test_icons_fix();
	test_gamesetup_fix();

	{
		const char *old_path = getenv("SO_TEST_GCT_OLD"), *new_path = getenv("SO_TEST_GCT_NEW");
		static u8 a[0x10000], b[0x10000];
		static const u32 dolphin_only[] = { 0x803761EC, 0x80376238 };	/* as so_files.c */
		u32 la, lb;
		if (!old_path || !new_path)
			return;
		la = load_file(old_path, a, sizeof(a));
		lb = load_file(new_path, b, sizeof(b));
		CHECK(la && lb);
		la = so_gct_drop(a, la, dolphin_only, 2);
		CHECK(la == lb && memcmp(a, b, lb) == 0);
		printf("  real codeset: %u bytes after the drop, same as the builder's\n", (unsigned)la);
	}
}

/* Pokemon Stadium's transformations are found in a disc's file table and
 * served from RAM; other disc files are not. */
static void test_disc_files(void)
{
	static u8 arena[0x20000];
	static u8 disc[0x6000];
	static const char *const names[] = { "GrPs1.dat", "GrPs2.dat", "GrPs3.dat", "GrPs4.dat", "GrPs.dat" };
	const u32 fst = 0x1000, count = 6, strings = fst + count * 12;
	u32 i, str = 0;
	u8 got[0x300];
	CHECK_INT(so_alloc_init(arena, sizeof(arena)), 0);
	memset(disc, 0, sizeof(disc));
	so_put_u32(disc + 0x424, fst);
	so_put_u32(disc + 0x428, count * 12 + 64);
	disc[fst] = 1;	/* the root directory */
	so_put_u32(disc + fst + 8, count);
	for (i = 0; i < 5; i++) {
		u8 *e = disc + fst + (i + 1) * 12;
		u32 at = 0x2000 + i * 0x800, size = 0x100 + i * 0x80;
		so_put_u32(e, str);
		so_put_u32(e + 4, at);
		so_put_u32(e + 8, size);
		memset(disc + at, 0x10 + i, size);
		strcpy((char *)disc + strings + str, names[i]);
		str += strlen(names[i]) + 1;
	}
	test_set_disc(disc, sizeof(disc));
	so_files_init();
	so_files_preload();
	for (i = 0; i < 4; i++) {
		u32 size = 0x100 + i * 0x80, k, same = 1;
		CHECK_INT(so_files_size(names[i]), size);
		CHECK_INT(so_files_read(names[i], got, sizeof(got)), size);
		for (k = 0; k < size; k++)
			same &= got[k] == 0x10 + i;
		CHECK(same);
	}
	CHECK_INT(so_files_size("GrPs.dat"), 0);	/* the disc serves the rest itself */
	test_set_disc(NULL, 0);
}

/* ---- so_logfile ------------------------------------------------------------ */

static void test_logfile(void)
{
	static u8 arena[0x10000] __attribute__((aligned(32)));
	char line[160];
	const char *f;
	int i;
	/* what a person would not post: an address's last two numbers, a connect code but for its first character */
	strcpy(line, "12.345 np: connection with 203.0.113.57:51441");
	so_logfile_scrub(line);
	CHECK_STR(line, "12.345 np: connection with 203.0.x.x:51441");
	strcpy(line, "mm: connecting from port 2626 (mode 2, LAN address 192.168.1.20)");
	so_logfile_scrub(line);
	CHECK_STR(line, "mm: connecting from port 2626 (mode 2, LAN address 192.168.x.x)");
	strcpy(line, "account: TEST#123 and X#1, version 1.4.0-beta.3, word 80003100, SO searching #3");
	so_logfile_scrub(line);
	CHECK_STR(line, "account: T***#*** and X#*, version 1.4.0-beta.3, word 80003100, SO searching #3");
	strcpy(line, "exi: the game: mode 3, stage 31, teams 1, delay 4, 3 opponents, rollback 0; ports: 25/4/1/0 2/1/0/0* 20/2/1/1 -");
	so_logfile_scrub(line);	/* (a game's setup, so_exi.c say_setup: nothing of it is an address) */
	CHECK_STR(line, "exi: the game: mode 3, stage 31, teams 1, delay 4, 3 opponents, rollback 0; ports: 25/4/1/0 2/1/0/0* 20/2/1/1 -");
	strcpy(line, "1.2.3.4.5 and 1234.1.1.1 and 1.1.1.1234 and 714.508 are no addresses");
	so_logfile_scrub(line);
	CHECK_STR(line, "1.2.3.4.5 and 1234.1.1.1 and 1.1.1.1234 and 714.508 are no addresses");

	/* a crash, the switch off: the boot's last lines and the report, as a crash file, at once */
	test_log_files_reset();
	so_logfile_test_reset();
	CHECK_INT(so_alloc_init(arena, sizeof(arena)), 0);
	test_set_time_us(0);
	so_logfile_init(0);
	CHECK(!so_logfile_diag());
	for (i = 0; i < 900; i++) {
		so_snprintf(line, sizeof(line), "%d.000 line %d of the boot, with 10.0.0.%d in it", i, i, i % 250);
		so_logfile_line(line);
	}
	CHECK_INT(so_logfile_service(1, 1), 0);	/* (no crash, no switch: no file) */
	CHECK(test_log_file("/slippwii/logs/number.txt", NULL) == NULL);
	so_logfile_line("900.000 CRASH: exception 2 at 8005bc70");
	so_logfile_crash();
	CHECK(so_logfile_service(0, 0) > 0);
	f = test_log_file("/slippwii/logs/crash-1.txt", NULL);
	CHECK(f != NULL);
	if (f) {
		const char *body = strstr(f, "\n\n");
		CHECK(strstr(f, "SlippWii crash report, number 1 on this card\n") == f);
		CHECK(strstr(f, "a test's console\n") != NULL);
		CHECK(strstr(f, "900.000 CRASH: exception 2 at 8005bc70\n") != NULL);
		CHECK(strstr(f, "899.000 line 899 of the boot, with 10.0.x.x in it\n") != NULL);
		CHECK(strstr(f, "line 0 of the boot") == NULL);	/* (older than the ring) */
		CHECK(strstr(f, "10.0.0.") == NULL);
		CHECK(strstr(f, "lines are missing") == NULL);
		/* (the first line of the log in it is a whole one) */
		CHECK(body && body[2] >= '0' && body[2] <= '9' && strstr(body + 2, ".000 line ") < strchr(body + 2, '\n'));
	}
	CHECK_STR(test_log_file("/slippwii/logs/number.txt", NULL), "1\n");
	CHECK(strstr(test_log_file("/slippwii/logs/newest.txt", NULL), "crash-1.txt (number 1)") != NULL);
	so_logfile_line("901.000 exit: done");	/* (what comes after goes on into it) */
	CHECK(so_logfile_service(0, 1) > 0);
	CHECK(strstr(test_log_file("/slippwii/logs/crash-1.txt", NULL), "901.000 exit: done\n") != NULL);

	/* the switch on: every line; between games a write a second (at once when asked), never in a game */
	so_logfile_test_reset();
	CHECK_INT(so_alloc_init(arena, sizeof(arena)), 0);
	test_set_time_us(0);
	so_logfile_init(1);
	CHECK(so_logfile_diag());
	so_logfile_line("0.100 first");
	CHECK(so_logfile_service(1, 0) > 0);
	f = test_log_file("/slippwii/logs/log-2.txt", NULL);
	CHECK(f && strstr(f, "SlippWii diagnostic log, number 2 on this card\n") == f && strstr(f, "0.100 first\n"));
	so_logfile_line("0.200 second");
	CHECK_INT(so_logfile_service(1, 0), 0);
	test_advance_us(1100000);
	CHECK(so_logfile_service(1, 0) > 0);
	so_logfile_line("1.300 in a game");
	test_advance_us(6000000);
	CHECK_INT(so_logfile_service(0, 0), 0);
	CHECK_INT(so_logfile_service(0, 1), 0);
	so_logfile_line("6.500 poll gap");
	so_logfile_now();
	CHECK_INT(so_logfile_service(0, 0), 0);
	CHECK(strstr(test_log_file("/slippwii/logs/log-2.txt", NULL), "1.300 in a game") == NULL);
	CHECK(so_logfile_service(1, 0) > 0);	/* (the game over: what it asked for, still wanted) */
	f = test_log_file("/slippwii/logs/log-2.txt", NULL);
	CHECK(f && strstr(f, "1.300 in a game\n") && strstr(f, "6.500 poll gap\n"));
	/* more than the ring holds between two writes: said, and on from a whole line */
	for (i = 0; i < 1600; i++) {
		so_snprintf(line, sizeof(line), "7.%03d a burst's line %d", i, i);
		so_logfile_line(line);
	}
	CHECK(so_logfile_service(1, 1) > 0);
	f = test_log_file("/slippwii/logs/log-2.txt", NULL);
	CHECK(f && strstr(f, "(lines are missing here") != NULL && strstr(f, "a burst's line 1599\n") != NULL);
	CHECK(f && strstr(f, "a burst's line 0\n") == NULL);

	/* no card: nothing more is tried, and nothing breaks */
	so_logfile_test_reset();
	CHECK_INT(so_alloc_init(arena, sizeof(arena)), 0);
	host_log_files_fail = 1;
	so_logfile_init(1);
	so_logfile_line("0.100 no card");
	CHECK_INT(so_logfile_service(1, 1), 0);
	CHECK(!so_logfile_diag());
	host_log_files_fail = 0;

	/* the ninth file takes the first one's place */
	test_log_files_reset();
	CHECK_INT(so_write_file("/slippwii/logs/number.txt", "8\n", 2), 0);
	so_logfile_test_reset();
	CHECK_INT(so_alloc_init(arena, sizeof(arena)), 0);
	so_logfile_init(0);
	so_logfile_line("0.100 PANIC");
	so_logfile_crash();
	CHECK(so_logfile_service(1, 0) > 0);
	f = test_log_file("/slippwii/logs/crash-1.txt", NULL);
	CHECK(f && strstr(f, "number 9 on this card") != NULL);

	/* a desync, the switch off: the boot's last lines and the game's to its end, as a desync file; the
	 * next game's lines are in no file, and the next report is a new one, from the lines after it */
	test_log_files_reset();
	so_logfile_test_reset();
	CHECK_INT(so_alloc_init(arena, sizeof(arena)), 0);
	test_set_time_us(0);
	so_logfile_init(0);
	so_logfile_line("10.000 np: selections from player 0: char 2/1 (picked), team 1, stage 31");
	so_logfile_line("20.000 exi: checksum differs at frame 500: ours 00010002, player 2's 00010040");
	so_logfile_report_end();	/* (no desync: nothing to end, and no file) */
	CHECK_INT(so_logfile_service(0, 1), 0);
	so_logfile_desync();
	/* (not in the game: its writes would hold the network and the disc for as long as the card takes) */
	CHECK_INT(so_logfile_service(0, 0), 0);
	test_advance_us(6000000);
	CHECK_INT(so_logfile_service(0, 0), 0);
	CHECK(test_log_file("/slippwii/logs/desync-1.txt", NULL) == NULL);
	CHECK(so_logfile_path() == NULL);
	CHECK(so_logfile_service(1, 0) > 0);	/* (the game's polls have stopped: now) */
	f = test_log_file("/slippwii/logs/desync-1.txt", NULL);
	CHECK(f && strstr(f, "SlippWii desync report, number 1 on this card\n") == f);
	CHECK(f && strstr(f, "team 1, stage 31\n") && strstr(f, "checksum differs at frame 500"));
	CHECK(test_log_file("/slippwii/logs/crash-1.txt", NULL) == NULL);
	CHECK(strstr(test_log_file("/slippwii/logs/newest.txt", NULL), "desync-1.txt (number 1)") != NULL);
	CHECK(so_logfile_path() != NULL);
	so_logfile_line("30.000 game over: 900 frames");
	so_logfile_report_end();
	CHECK_INT(so_logfile_service(0, 0), 0);	/* (still in the game's scene) */
	CHECK(so_logfile_service(1, 0) > 0);	/* (the game's last lines) */
	CHECK(strstr(test_log_file("/slippwii/logs/desync-1.txt", NULL), "30.000 game over: 900 frames\n") != NULL);
	CHECK(so_logfile_path() == NULL);
	so_logfile_line("40.000 the next game's line");
	test_advance_us(6000000);
	CHECK_INT(so_logfile_service(0, 1), 0);
	CHECK(strstr(test_log_file("/slippwii/logs/desync-1.txt", NULL), "the next game") == NULL);
	/* a second desync: a new file, from the lines after the first one's */
	so_logfile_line("50.000 exi: checksum differs at frame 77");
	so_logfile_desync();
	CHECK_INT(so_logfile_service(0, 0), 0);	/* (in the game: not yet) */
	CHECK(so_logfile_service(1, 0) > 0);
	f = test_log_file("/slippwii/logs/desync-2.txt", NULL);
	CHECK(f && strstr(f, "number 2 on this card") && strstr(f, "40.000 the next game's line\n") && strstr(f, "frame 77\n"));
	CHECK(f && strstr(f, "frame 500") == NULL);
	/* a crash in that game: its lines go on into the file, and the game's end does not end it */
	so_logfile_line("60.000 CRASH: exception 2");
	so_logfile_crash();
	so_logfile_report_end();
	CHECK(so_logfile_service(0, 0) > 0);
	so_logfile_line("61.000 exit: done");
	CHECK(so_logfile_service(0, 1) > 0);
	f = test_log_file("/slippwii/logs/desync-2.txt", NULL);
	CHECK(f && strstr(f, "60.000 CRASH: exception 2\n") && strstr(f, "61.000 exit: done\n"));
	CHECK(test_log_file("/slippwii/logs/crash-3.txt", NULL) == NULL);
	/* the game's end before the file was ever written: it is written whole, and ended */
	test_log_files_reset();
	so_logfile_test_reset();
	CHECK_INT(so_alloc_init(arena, sizeof(arena)), 0);
	so_logfile_init(0);
	so_logfile_line("1.000 exi: checksum differs at frame 9");
	so_logfile_desync();
	so_logfile_line("2.000 game over");
	so_logfile_report_end();
	CHECK(so_logfile_service(1, 0) > 0);
	f = test_log_file("/slippwii/logs/desync-1.txt", NULL);
	CHECK(f && strstr(f, "frame 9\n") && strstr(f, "2.000 game over\n"));
	CHECK(so_logfile_path() == NULL);
	/* a crash after a desync's file is done: a crash file of its own */
	so_logfile_line("3.000 PANIC");
	so_logfile_crash();
	CHECK(so_logfile_service(1, 0) > 0);
	f = test_log_file("/slippwii/logs/crash-2.txt", NULL);
	CHECK(f && strstr(f, "SlippWii crash report, number 2") == f && strstr(f, "3.000 PANIC\n") && !strstr(f, "frame 9"));
	/* the switch on: a desync's lines are in the log's file, and it goes on after the game */
	test_log_files_reset();
	so_logfile_test_reset();
	CHECK_INT(so_alloc_init(arena, sizeof(arena)), 0);
	so_logfile_init(1);
	so_logfile_line("1.000 exi: checksum differs at frame 9");
	so_logfile_desync();
	CHECK_INT(so_logfile_service(0, 0), 0);
	CHECK(so_logfile_service(1, 0) > 0);
	so_logfile_report_end();
	so_logfile_line("2.000 the next game's line");
	CHECK(so_logfile_service(1, 1) > 0);
	f = test_log_file("/slippwii/logs/log-1.txt", NULL);
	CHECK(f && strstr(f, "frame 9\n") && strstr(f, "2.000 the next game's line\n"));
	CHECK(test_log_file("/slippwii/logs/desync-1.txt", NULL) == NULL);
	so_logfile_event("freeze", "the game stopped for 1200 ms in a match, then went on", 0);
	so_logfile_service(1, 1);	/* (the lines are the host log's, not the ring's: the file and the index are what count) */
	CHECK(strstr(test_log_file("/slippwii/logs/reports.txt", NULL), "1 log-1.txt freeze: the game stopped for 1200 ms") != NULL);
	CHECK(test_log_file("/slippwii/logs/freeze-2.txt", NULL) == NULL);	/* (the log's file has it) */

	/* a problem's report: its kind names the file, its verdict leads it, reports.txt lists it */
	test_log_files_reset();
	so_logfile_test_reset();
	CHECK_INT(so_alloc_init(arena, sizeof(arena)), 0);
	so_logfile_init(0);
	so_logfile_line("5.000 the game has stopped: no pad poll for 1000 ms in a match");
	so_logfile_event("freeze", "the game stopped for 2400 ms in a match, then went on", 0);
	CHECK_INT(so_logfile_service(0, 1), 0);	/* (in a match: not yet) */
	CHECK(so_logfile_service(1, 0) > 0);
	f = test_log_file("/slippwii/logs/freeze-1.txt", NULL);
	CHECK(f && strstr(f, "SlippWii freeze report, number 1 on this card\n") == f);
	CHECK(f && strstr(f, "VERDICT freeze: the game stopped for 2400 ms in a match, then went on\n"));
	CHECK(f && strstr(f, "its failed reads 2, disc commands over half a second 1"));
	CHECK(f && strstr(f, "5.000 the game has stopped"));
	CHECK(strstr(test_log_file("/slippwii/logs/reports.txt", NULL), "1 freeze-1.txt freeze: the game stopped for 2400 ms") != NULL);
	so_logfile_line("9.000 game over");
	so_logfile_report_end();
	CHECK(so_logfile_service(1, 0) > 0);
	CHECK(so_logfile_path() == NULL);
	/* a connection that failed: out of a game, written and ended at once; codes masked */
	so_logfile_event("connect", "Could not reach the Slippi server as ABCD#123", 1);
	so_logfile_service(1, 0);	/* (the lines are the host log's, not the ring's: the file and the index are what count) */
	f = test_log_file("/slippwii/logs/connect-2.txt", NULL);
	CHECK(f && strstr(f, "VERDICT connect: Could not reach the Slippi server as A***#***\n"));
	CHECK(so_logfile_path() == NULL);
	f = test_log_file("/slippwii/logs/reports.txt", NULL);
	CHECK(f && strstr(f, "1 freeze-1.txt freeze:") && strstr(f, "2 connect-2.txt connect: Could not reach"));
	CHECK(f && !strstr(f, "ABCD"));
	/* a hang: a crash's file, at once, in the match; named a crash, the hang its verdict */
	so_logfile_crash();
	so_logfile_event("hang", "no pad poll for 5000 ms in a match: the game has hung", 0);
	so_logfile_service(0, 0);	/* (the lines are the host log's, not the ring's: the file and the index are what count) */
	f = test_log_file("/slippwii/logs/crash-3.txt", NULL);
	CHECK(f && strstr(f, "SlippWii crash report, number 3") == f && strstr(f, "VERDICT hang: no pad poll for 5000 ms"));
	test_log_files_reset();
	so_logfile_test_reset();
}

int main(void)
{
	setvbuf(stdout, NULL, _IONBF, 0);	/* (a crash still shows the test it was in) */
	RUN(test_snprintf);
	RUN(test_parse);
	RUN(test_byte_order);
	RUN(test_json_read);
	RUN(test_json_invalid);
	RUN(test_json_write);
	RUN(test_alloc);
	RUN(test_alloc_integrity);
	RUN(test_config);
	RUN(test_user);
	RUN(test_local_only);
	RUN(test_ranked_local);
	RUN(test_ranked_gate);
	RUN(test_start_watch);
	RUN(test_local_pads);
	RUN(test_remote_pads);
	RUN(test_ack_timers);
	RUN(test_time_sync);
	RUN(test_direct_mode);
	RUN(test_peer_games);
	RUN(test_versions);
	RUN(test_mm_match);
	RUN(test_text);
	RUN(test_gct);
	RUN(test_disc_files);
	RUN(test_logfile);
	RUN(test_mq);
	RUN(test_suggest);
	RUN(test_suggest_send);
	RUN(test_next);
	test_ranked();
	RUN(test_disc);
	test_np_ranked();
	test_report();
	test_ranked_job();
	test_http();
	test_rank();
	test_replay();
	test_exi_ranked();
	test_iso_cache();
	printf("%d checks, %d failures\n", test_checks, test_failures);
	return test_failures ? 1 : 0;
}
