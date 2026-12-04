/* kernel/rtlnet/drv_*.c on their own (big-endian PowerPC under qemu-ppc, as
 * the Wii's ARM is big-endian): receive parsing with crafted transfers, the
 * send header, and the ASIX link (resolution, medium and RX aggregation
 * programmed for each speed), with rtlk.c's three helpers stubbed. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "global.h"
#include "rtlnet/rtlk_drv.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("  FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

/* ---- stubs for rtlk.c ---- */
static struct { u32 len; u8 first, last; } got[64];
static int ngot, nerr;
void rtlk_rx_frame(const u8 *frame, u32 len)
{
	if (ngot < 64) { got[ngot].len = len; got[ngot].first = frame[0]; got[ngot].last = frame[len - 1]; }
	ngot++;
}
void rtlk_rx_error(void) { nerr++; }

/* the ASIX chip as the link code sees it */
static u16 phy[32];
static u8 plsr = 0x02;
static u8 wrote_bulk[5];
static u16 wrote_msr;
static int nwrites, fail_ctrl;
s32 rtlk_ctrl(int in, u8 request, u16 value, u16 index, u16 len, void *data)
{
	u8 *d = data;
	if (fail_ctrl)
		return -7004;
	if (in && request == 0x02) {
		if (value != 3 || len != 2) { printf("FAIL: PHY read v%u len%u\n", value, len); exit(1); }
		d[0] = (u8)phy[index]; d[1] = (u8)(phy[index] >> 8);
		return 2;
	}
	if (in && request == 0x01 && value == 0x02 && index == 1 && len == 1) { d[0] = plsr; return 1; }
	if (!in && request == 0x01 && value == 0x2e && index == 5 && len == 5) { memcpy(wrote_bulk, d, 5); nwrites++; return 5; }
	if (!in && request == 0x01 && value == 0x22 && index == 2 && len == 2) { wrote_msr = (u16)(d[0] | (d[1] << 8)); nwrites++; return 2; }
	if (in && request == 0x05 && value == 0xe908 && index == 0x0100 && len == 4) {	/* Realtek PHYSTATUS */
		d[0] = 0x0b; d[1] = 0; d[2] = 0; d[3] = 0;	/* link, 100 Mbps, full duplex */
		return 4;
	}
	printf("FAIL: unexpected control %s req %02x v %04x i %04x len %u\n", in ? "read" : "write", request, value, index, len);
	exit(1);
}

static void put32(u8 *p, u32 v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
static u32 get32(const u8 *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((u32)p[3] << 24); }

/* ---- ASIX receive ---- */
typedef struct { u32 len; u32 flags; int dummy_after; } Pkt;
/* frames at 0 padded to 8, then headers (each, optionally followed by a
 * dummy header), then (optionally padding2) and rxhdr */
static int ax_build(u8 *buf, const Pkt *p, int n, int padding2, int cnt_adjust)
{
	int pos = 0, i, hdr_off, hdrs = 0;
	for (i = 0; i < n; i++) {
		memset(buf + pos, 0, (p[i].len + 7) & ~7u);
		buf[pos] = (u8)(0x10 + i);
		buf[pos + p[i].len - 1] = (u8)(0x80 + i);
		pos += (p[i].len + 7) & ~7u;
	}
	hdr_off = pos;
	for (i = 0; i < n; i++) {
		put32(buf + pos, (p[i].len << 16) | p[i].flags); pos += 4; hdrs++;
		if (p[i].dummy_after) { put32(buf + pos, 0x80000000u); pos += 4; hdrs++; }
	}
	if (padding2) { put32(buf + pos, 0); pos += 4; }
	put32(buf + pos, (u32)(hdrs + cnt_adjust) | ((u32)hdr_off << 16));
	return pos + 4;
}

static void test_ax_rx(void)
{
	static u8 buf[40000];
	int len;
	printf("== ASIX receive\n");
	{	/* older firmware: frames, headers, rxhdr */
		Pkt p[3] = { { 60, 0 }, { 1514, 0 }, { 42 + 4, 0 } };
		ngot = nerr = 0;
		len = ax_build(buf, p, 3, 0, 0);
		rtlk_drv_ax88179.rx(buf, len);
		CHECK(ngot == 3 && nerr == 0, "3 frames (got %d, %d errors)", ngot, nerr);
		CHECK(got[0].len == 60 && got[1].len == 1514 && got[2].len == 46, "lengths %u %u %u", got[0].len, got[1].len, got[2].len);
		CHECK(got[0].first == 0x10 && got[0].last == 0x80 && got[1].first == 0x11 && got[1].last == 0x81 && got[2].first == 0x12 && got[2].last == 0x82,
		      "frames start and end where they should");
	}
	{	/* newer firmware: a dummy header after each, padding2 */
		Pkt p[3] = { { 98, 0, 1 }, { 590, 0, 1 }, { 1514, 0, 1 } };
		ngot = nerr = 0;
		len = ax_build(buf, p, 3, 1, 0);
		rtlk_drv_ax88179.rx(buf, len);
		CHECK(ngot == 3 && nerr == 0, "dummy headers skipped: 3 frames (got %d, %d errors)", ngot, nerr);
		CHECK(got[2].len == 1514 && got[2].first == 0x12 && got[2].last == 0x82, "the last frame whole");
	}
	{	/* a CRC error and a dropped frame between good ones */
		Pkt p[4] = { { 60, 0 }, { 200, 0x20000000u }, { 300, 0x80000000u }, { 64, 0 } };
		ngot = nerr = 0;
		len = ax_build(buf, p, 4, 0, 0);
		rtlk_drv_ax88179.rx(buf, len);
		CHECK(ngot == 2 && nerr == 2, "flagged frames counted, not delivered (got %d, %d errors)", ngot, nerr);
		CHECK(got[1].len == 64 && got[1].first == 0x13, "the frame after them found");
	}
	{	/* a runt */
		Pkt p[2] = { { 10, 0 }, { 60, 0 } };
		ngot = nerr = 0;
		len = ax_build(buf, p, 2, 0, 0);
		rtlk_drv_ax88179.rx(buf, len);
		CHECK(ngot == 1 && nerr == 1, "a frame shorter than a header is an error (got %d, %d errors)", ngot, nerr);
	}
	{	/* a count that runs past the headers into rxhdr */
		Pkt p[2] = { { 60, 0 }, { 60, 0 } };
		ngot = nerr = 0;
		len = ax_build(buf, p, 2, 0, 5);
		rtlk_drv_ax88179.rx(buf, len);
		CHECK(ngot == 2 && nerr == 1, "too high a count: the frames, then an error (got %d, %d errors)", ngot, nerr);
	}
	{	/* a header offset past the end */
		ngot = nerr = 0;
		memset(buf, 0, 64);
		put32(buf + 60, 1 | (0x7000u << 16));
		rtlk_drv_ax88179.rx(buf, 64);
		CHECK(ngot == 0 && nerr == 1, "a bad offset is an error (got %d, %d errors)", ngot, nerr);
	}
	{	/* a frame length past the frames */
		Pkt p[1] = { { 60, 0 } };
		ngot = nerr = 0;
		len = ax_build(buf, p, 1, 0, 0);
		put32(buf + 64, (200u << 16));	/* its header now says 200 bytes */
		rtlk_drv_ax88179.rx(buf, len);
		CHECK(ngot == 0 && nerr == 1, "a length past the frames is an error (got %d, %d errors)", ngot, nerr);
	}
	{	/* tiny and empty transfers */
		ngot = nerr = 0;
		rtlk_drv_ax88179.rx(buf, 3);
		CHECK(ngot == 0 && nerr == 1, "a 3-byte transfer is an error");
		ngot = nerr = 0;
		put32(buf, 0);
		rtlk_drv_ax88179.rx(buf, 4);
		CHECK(ngot == 0 && nerr == 0, "a transfer of 0 frames is nothing");
	}
	{	/* a full aggregate: 17 full-size frames, as at 100 Mbps (26 KB) */
		Pkt p[17];
		int i;
		for (i = 0; i < 17; i++) { p[i].len = 1514; p[i].flags = 0; p[i].dummy_after = 1; }
		ngot = nerr = 0;
		len = ax_build(buf, p, 17, 1, 0);
		rtlk_drv_ax88179.rx(buf, len);
		CHECK(len <= 0x8000 && ngot == 17 && nerr == 0, "17 full frames in %d bytes (got %d, %d errors)", len, ngot, nerr);
	}
}

/* ---- ASIX link ---- */
static void link_case(const char *name, u16 lpar, u16 gtsr, u8 usb, int espeed, int efdx, u16 emsr, int ebulk)
{
	static const u8 bulk[4][5] = { { 7, 0x4f, 0, 0x12, 0xff }, { 7, 0x20, 0x03, 0x16, 0xff }, { 7, 0xae, 0x07, 0x18, 0xff }, { 7, 0xcc, 0x4c, 0x18, 0x08 } };
	int speed = -1, fdx = -1, r;
	/* cable out first, so the next link is a new one */
	phy[1] = 0x7949;
	r = rtlk_drv_ax88179.link(&speed, &fdx);
	CHECK(r == 0, "%s: no link before", name);
	phy[1] = 0x7949 | 0x0024;	/* link, autonegotiation complete */
	phy[4] = 0x0de1;		/* what the loader advertised */
	phy[9] = 0x0300;
	phy[5] = lpar;
	phy[10] = gtsr;
	plsr = usb;
	nwrites = 0;
	r = rtlk_drv_ax88179.link(&speed, &fdx);
	CHECK(r == 1 && speed == espeed && fdx == efdx, "%s: up at %d Mbps %s (got %d, %d, %d)", name, espeed, efdx ? "full" : "half", r, speed, fdx);
	CHECK(nwrites == 2 && wrote_msr == emsr && !memcmp(wrote_bulk, bulk[ebulk], 5),
	      "%s: medium %04x (expected %04x), aggregation %d", name, wrote_msr, emsr, ebulk);
	nwrites = 0;
	r = rtlk_drv_ax88179.link(&speed, &fdx);
	CHECK(r == 1 && speed == espeed && nwrites == 0, "%s: still up, nothing reprogrammed", name);
}

static void test_ax_link(void)
{
	int s, f;
	printf("== ASIX link\n");
	/* MSR bits: RE 0100, PS 0200, GM 0001, EN_125MHZ 0008, FD 0002, RFC 0010, TFC 0020 */
	link_case("1000 full, USB 2, partner pauses", 0x45e1, 0x0c00, 0x02, 1000, 1, 0x0100 | 0x0001 | 0x0008 | 0x0002 | 0x0030, 1);
	link_case("1000 full, USB 3", 0x01e1, 0x0800, 0x04, 1000, 1, 0x0100 | 0x0001 | 0x0008 | 0x0002, 0);
	link_case("1000 full, USB 1.1", 0x01e1, 0x0800, 0x01, 1000, 1, 0x0100 | 0x0001 | 0x0008 | 0x0002, 3);
	link_case("1000 half only", 0x01e1, 0x0400, 0x02, 1000, 0, 0x0100 | 0x0001 | 0x0008, 1);
	link_case("100 full, partner pauses", 0x05e1, 0x0000, 0x02, 100, 1, 0x0100 | 0x0200 | 0x0002 | 0x0030, 2);
	link_case("100 full, partner asymmetric pause only", 0x09e1, 0x0000, 0x02, 100, 1, 0x0100 | 0x0200 | 0x0002 | 0x0010, 2);
	link_case("100 full, USB 1.1", 0x01e1, 0x0000, 0x01, 100, 1, 0x0100 | 0x0200 | 0x0002, 3);
	link_case("100 half", 0x00a1, 0x0000, 0x02, 100, 0, 0x0100 | 0x0200, 2);
	link_case("10 full", 0x0061, 0x0000, 0x02, 10, 1, 0x0100 | 0x0002, 3);
	link_case("10 half, partner pauses (half duplex: none)", 0x0421, 0x0000, 0x02, 10, 0, 0x0100, 3);
	link_case("partner without autonegotiation, 100 half (parallel detection)", 0x0080, 0x0000, 0x02, 100, 0, 0x0100 | 0x0200, 2);

	printf("== ASIX link edge cases\n");
	phy[1] = 0x7949 | 0x0004;	/* link bit, autonegotiation not complete */
	s = f = -1;
	CHECK(rtlk_drv_ax88179.link(&s, &f) == 0, "a link before autonegotiation completes is down");
	phy[1] = 0x7949 | 0x0024;
	fail_ctrl = 1;
	CHECK(rtlk_drv_ax88179.link(&s, &f) < 0, "a USB error is reported");
	fail_ctrl = 0;
	nwrites = 0;
	CHECK(rtlk_drv_ax88179.link(&s, &f) == 1 && nwrites == 2, "and the link is programmed at the next poll");
}

/* ---- send headers ---- */
static void test_tx(void)
{
	u8 h[8];
	printf("== send headers\n");
	CHECK(RTLK_TX_HDR_LEN == 8, "8-byte headers");
	rtlk_drv_ax88179.tx_header(h, 1514);
	CHECK(get32(h) == 1514 && get32(h + 4) == 0, "ASIX: %08x %08x", get32(h), get32(h + 4));
	rtlk_drv_rtl815x.tx_header(h, 60);
	CHECK(get32(h) == (60u | 0xC0000000u) && get32(h + 4) == 0, "Realtek: %08x %08x", get32(h), get32(h + 4));
}

/* ---- Realtek receive (unchanged code, moved) ---- */
static void test_rtl_rx(void)
{
	static u8 buf[4096];
	int off = 0, i, sizes[3] = { 60, 1514, 42 };
	printf("== Realtek receive\n");
	for (i = 0; i < 3; i++) {
		int len = sizes[i] + 4;
		memset(buf + off, 0, 24);
		put32(buf + off, (u32)len);
		off += 24;
		memset(buf + off, 0, (len + 7) & ~7);
		buf[off] = (u8)(0x10 + i);
		buf[off + sizes[i] - 1] = (u8)(0x80 + i);
		off += (len + 7) & ~7;
	}
	ngot = nerr = 0;
	rtlk_drv_rtl815x.rx(buf, off - 2);	/* the last one without its 2 padding bytes */
	CHECK(ngot == 3 && nerr == 0 && got[0].len == 60 && got[1].len == 1514 && got[2].len == 42 && got[2].first == 0x12 && got[2].last == 0x82,
	      "3 frames, CRC removed (got %d, %d errors)", ngot, nerr);
	memset(buf, 0, 64);
	put32(buf, 0x7fff);
	ngot = nerr = 0;
	rtlk_drv_rtl815x.rx(buf, 64);
	CHECK(ngot == 0 && nerr == 1, "a bad descriptor is an error");
	{
		int s, f;
		CHECK(rtlk_drv_rtl815x.link(&s, &f) == 1 && s == 100 && f == 1, "link: up, 100 Mbps full (got %d %d)", s, f);
	}
}

int main(void)
{
	test_ax_rx();
	test_ax_link();
	test_tx();
	test_rtl_rx();
	printf("\n%s (%d failures)\n", failures ? "FAILED" : "ALL PASSED", failures);
	return failures ? 1 : 0;
}
