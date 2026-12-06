/* The adapter, simulated over the TAP device (MOCK_CHIP=ax: an ASIX AX88179;
 * ax772d: an ASIX AX88772D in native mode; rtl8156: a Realtek RTL8156; else
 * a Realtek RTL8153), and the IOS calls the kernel code makes (kernel-header
 * world). */
#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>
#include <time.h>
#include "global.h"
#include "string.h"
#include "syscalls.h"
#include "usb.h"

int tap_read(unsigned char *buf, int max, int timeout_ms);
int tap_write(const unsigned char *buf, int len);

static int trace_frames = -1;
static void trace(const char *dir, const u8 *f, int n)
{
	if (trace_frames < 0)
		trace_frames = getenv("MOCK_TRACE") ? 1 : 0;
	if (!trace_frames)
		return;
	{ struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); fprintf(stderr, "%5ld.%03ld ", (long)(t.tv_sec % 100000), t.tv_nsec / 1000000); }
	if (f[12] == 0x08 && f[13] == 0x06)
		fprintf(stderr, "%s ARP op %u who %u.%u.%u.%u\n", dir, f[21], f[38], f[39], f[40], f[41]);
	else if (f[12] == 0x08 && f[13] == 0x00)
		fprintf(stderr, "%s IP proto %u %u.%u.%u.%u -> %u.%u.%u.%u len %d\n", dir, f[23], f[26], f[27], f[28], f[29], f[30], f[31], f[32], f[33], n);
	else
		fprintf(stderr, "%s type %02x%02x len %d\n", dir, f[12], f[13], n);
}
static void put_le32(u8 *p, u32 v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
static u32 get_le32(const u8 *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((u32)p[3] << 24); }

volatile int mock_device_fd = 0x1234;
volatile u32 mock_rx_transfers, mock_rx_frames, mock_tx_frames, mock_aggregated, mock_bad_tx;
volatile int mock_link = 1;
volatile int mock_speed = 100;		/* ASIX: what the partner advertises (100 or 1000) */
volatile u16 mock_ax_msr;		/* ASIX: the medium register as the kernel last wrote it */
volatile u8 mock_ax_bulk[5];		/* ASIX: the RX aggregation as last written */
volatile u32 mock_ax_programs, mock_ax_dummies;
volatile u8 mock_axmac[256];		/* AX88772D: its MAC registers as written */
volatile u32 mock_772d_dropped;		/* AX88772D: frames marked bad put in the aggregates */
volatile u32 mock_8156_programs;	/* RTL8156: MAC_PWR_CTRL4 writes */
volatile u8 mock_8156_pla[8];		/* RTL8156: dwords e810 (PLA_CR's) and e0cc (MAC_PWR_CTRL4's) */
enum { C_RTL, C_AX, C_AX772D, C_RTL8156 };
static int chip = -1;
static int mode(void)
{
	const char *m = getenv("MOCK_CHIP");
	if (chip < 0)
		chip = !m ? C_RTL : !strcmp(m, "ax") ? C_AX : !strcmp(m, "ax772d") ? C_AX772D : !strcmp(m, "rtl8156") ? C_RTL8156 : C_RTL;
	return chip;
}
static int is_ax(void) { return mode() == C_AX || mode() == C_AX772D; }

s32 USB_Initialize(void) { return 7; }

s32 USB_ClearHalt(s32 fd, u8 ep) { (void)fd; (void)ep; return 0; }

/* ASIX: the PHY's registers (as after the loader's advertisement) and PLSR */
static s32 ax_ctrl_read(s32 fd, u8 rt, u8 rq, u16 v, u16 i, u16 len, u8 *d)
{
	u16 val;
	if (fd != mock_device_fd || rt != 0xC0) { printf("FAIL: ASIX read fd %x rt %02x\n", fd, rt); exit(1); }
	if (rq == 0x01 && v == 0x02 && i == 1 && len == 1) { d[0] = 0x02; return 1; }	/* PLSR: USB 2 */
	if (rq != 0x02 || v != 3 || len != 2) { printf("FAIL: unexpected ASIX read rq %02x v %04x i %04x len %u\n", rq, v, i, len); exit(1); }
	if (mode() == C_AX772D && (i == 9 || i == 10)) { printf("FAIL: the AX88772D's gigabit registers were read\n"); exit(1); }
	switch (i) {
	case 1: val = mock_link ? 0x796d : 0x7949; break;	/* BMSR */
	case 4: val = 0x0de1; break;				/* ANAR */
	case 5: val = mock_speed == 10 ? 0x0061 : 0x45e1; break;	/* ANLPAR: 10/100 with pause, or 10 full only */
	case 9: val = 0x0300; break;				/* 1000BASE-T control */
	case 10: val = mock_speed == 1000 ? 0x0c00 : 0; break;	/* 1000BASE-T status */
	default: printf("FAIL: ASIX PHY register %u\n", i); exit(1);
	}
	d[0] = (u8)val; d[1] = (u8)(val >> 8);
	return 2;
}

s32 USB_WriteCtrlMsg(s32 fd, u8 rt, u8 rq, u16 v, u16 i, u16 len, void *data)
{
	const u8 *d = data;
	if (((u32)(size_t)data) & 31) { printf("FAIL: unaligned control buffer\n"); exit(1); }
	if (mode() == C_RTL8156) {
		/* PLA_CR (the byte at e813) and MAC_PWR_CTRL4 (the word at e0ce), as
		 * if_ure's ure_write_1 / ure_write_2 address them */
		int k, at = v == 0xe810 && i == (0x0100 | 0x88) ? 0 : v == 0xe0cc && i == (0x0100 | 0xcc) ? 4 : -1;
		if (fd != mock_device_fd || rt != 0x40 || rq != 0x05 || len != 4 || at < 0) {
			printf("FAIL: unexpected RTL8156 write rq %02x v %04x i %04x len %u\n", rq, v, i, len);
			exit(1);
		}
		for (k = 0; k < 4; k++)
			if ((i >> k) & 1)
				mock_8156_pla[at + k] = d[k];
		if (at == 4)
			mock_8156_programs++;
		return 4;
	}
	if (!is_ax()) { printf("FAIL: the Realtek runtime wrote a register (%04x)\n", v); exit(1); }
	if (fd != mock_device_fd || rt != 0x40 || rq != 0x01) { printf("FAIL: ASIX write fd %x rt %02x rq %02x\n", fd, rt, rq); exit(1); }
	if (mode() == C_AX772D) {
		if (i != len || v + len > 256) { printf("FAIL: AX88772D write v %04x i %u len %u\n", v, i, len); exit(1); }
		memcpy((void *)&mock_axmac[v], d, len);
		if (v == 0x2e) memcpy((void *)mock_ax_bulk, d, 5);
		if (v == 0x22) mock_ax_msr = (u16)(d[0] | (d[1] << 8));
		if (v == 0xb7 && d[0] == 0x03) mock_ax_programs++;
		return len;
	}
	if (v == 0x2e && i == 5 && len == 5) { memcpy((void *)mock_ax_bulk, d, 5); return 5; }
	if (v == 0x22 && i == 2 && len == 2) { mock_ax_msr = (u16)(d[0] | (d[1] << 8)); mock_ax_programs++; return 2; }
	printf("FAIL: unexpected ASIX write v %04x i %04x len %u\n", v, i, len);
	exit(1);
}

/* Realtek: PLA_PHYSTATUS (0xe908): link, 100 Mbps, full duplex */
s32 USB_ReadCtrlMsg(s32 fd, u8 rt, u8 rq, u16 v, u16 i, u16 len, void *data)
{
	if (((u32)(size_t)data) & 31) { printf("FAIL: unaligned control buffer\n"); exit(1); }
	if (is_ax())
		return ax_ctrl_read(fd, rt, rq, v, i, len, data);
	if (mode() == C_RTL8156 && fd == mock_device_fd && rt == 0xC0 && rq == 0x05 && i == 0x0100 && len == 4 && (v == 0xe810 || v == 0xe0cc)) {
		memcpy(data, (const void *)&mock_8156_pla[v == 0xe810 ? 0 : 4], 4);
		return 4;
	}
	if (mode() == C_RTL8156 && fd == mock_device_fd && rt == 0xC0 && rq == 0x05 && v == 0xe908 && i == 0x0100 && len == 4) {
		/* link at 2.5G (no FDX bit: 2.5G is full duplex only), or 1000 full */
		put_le32((u8 *)data, !mock_link ? 0 : mock_speed == 1000 ? 0x00000013 : 0x00000402);
		return 4;
	}
	if (fd != mock_device_fd || rt != 0xC0 || rq != 0x05 || v != 0xe908 || i != 0x0100 || len != 4) {
		printf("FAIL: unexpected control read fd %x rt %02x rq %02x v %04x i %04x len %u\n", fd, rt, rq, v, i, len);
		exit(1);
	}
	put_le32((u8 *)data, mock_link ? 0x0000000B : 0);
	return 4;
}

/* ASIX: the frames, each padded to 8; a 4-byte header each (every other
 * transfer with newer firmware's dummy header after each, and padding before
 * the last word); then the frame count and where the headers start. */
static s32 ax_read_blk(u8 *out, u16 len)
{
	static u8 frames[40][2048];
	static int sizes[40];
	static u32 transfers;
	int n = 0, i, pos = 0, hdrs = 0, hdr_off, newer = (transfers++ & 1), room;
	for (;;) {
		int got = tap_read(frames[n], sizeof(frames[n]), n ? 0 : -1);
		if (got <= 0)
			break;
		sizes[n++] = got;
		trace("RX", frames[n - 1], got);
		room = 0;
		for (i = 0; i < n; i++)
			room += ((sizes[i] + 7) & ~7) + (newer ? 8 : 4);
		if (n == 40 || room + 8 + 2048 > len)
			break;
	}
	for (i = 0; i < n; i++) {
		memcpy(out + pos, frames[i], sizes[i]);
		memset(out + pos + sizes[i], 0, ((sizes[i] + 7) & ~7) - sizes[i]);
		pos += (sizes[i] + 7) & ~7;
	}
	hdr_off = pos;
	for (i = 0; i < n; i++) {
		put_le32(out + pos, ((u32)sizes[i] << 16) | 0x0800);	/* (a good frame) */
		pos += 4; hdrs++;
		if (newer) { put_le32(out + pos, 0x80000000u); pos += 4; hdrs++; mock_ax_dummies++; }
	}
	if (newer) { put_le32(out + pos, 0); pos += 4; }
	put_le32(out + pos, (u32)hdrs | ((u32)hdr_off << 16));
	pos += 4;
	if (pos > len) { printf("FAIL: ASIX aggregate of %d bytes for a read of %u\n", pos, len); exit(1); }
	mock_rx_frames += n;
	if (n > 1) mock_aggregated += n - 1;
	mock_rx_transfers++;
	return pos;
}

/* AX88772D, native: the frames, each padded to 8; an 8-byte descriptor each
 * (every third transfer with a frame marked to drop first); an 8-byte
 * header with the count and where the descriptors start. */
static s32 ax772d_read_blk(u8 *out, u16 len)
{
	static u8 frames[40][2048];
	static int sizes[40], bad[40];
	static u32 transfers;
	int n = 0, i, pos = 0, desc, room = 8;
	if (transfers++ % 3 == 0) {	/* a frame the chip says to drop */
		sizes[0] = 77;
		memset(frames[0], 0xEE, 77);
		bad[0] = 1;
		n = 1;
		room += 80 + 8;
		mock_772d_dropped++;
	}
	for (;;) {
		int got = tap_read(frames[n], sizeof(frames[n]), n ? 0 : -1);
		if (got <= 0)
			break;
		sizes[n] = got;
		bad[n] = 0;
		trace("RX", frames[n], got);
		n++;
		mock_rx_frames++;
		room += ((got + 7) & ~7) + 8;
		if (n == 40 || room + 2048 + 8 > len)
			break;
	}
	for (i = 0; i < n; i++) {
		memcpy(out + pos, frames[i], sizes[i]);
		memset(out + pos + sizes[i], 0, ((sizes[i] + 7) & ~7) - sizes[i]);
		pos += (sizes[i] + 7) & ~7;
	}
	desc = pos;
	for (i = 0; i < n; i++) {
		put_le32(out + pos, ((u32)sizes[i] << 16) | (bad[i] ? 0x80000000u : 0x0800));
		put_le32(out + pos + 4, 0);
		pos += 8;
	}
	put_le32(out + pos, (u32)n | ((u32)desc << 13));
	put_le32(out + pos + 4, 0);
	pos += 8;
	if (pos > len) { printf("FAIL: AX88772D aggregate of %d bytes for a read of %u\n", pos, len); exit(1); }
	if (n > 1) mock_aggregated += n - 1;
	mock_rx_transfers++;
	return pos;
}

/* Bulk IN: one or more frames from the wire, each after a 24-byte descriptor
 * (length counts a 4-byte CRC), padded to 8: what an RTL8153 sends. */
s32 USB_ReadBlkMsg(s32 fd, u8 ep, u16 len, void *data)
{
	u8 *out = (u8 *)data, frame[2048];
	int off = 0, n, first = 1;
	if (((u32)(size_t)data) & 31) { printf("FAIL: unaligned bulk buffer\n"); exit(1); }
	if (fd != mock_device_fd || ep != 0x81) { printf("FAIL: bulk IN fd %x ep %02x\n", fd, ep); exit(1); }
	/* IOS's /dev/usb/ven loses data on reads over 16 KB */
	if (len > 0x4000) { printf("FAIL: a bulk IN read of %u bytes (over 16 KB)\n", len); exit(1); }
	if (mode() == C_AX772D)
		return ax772d_read_blk(out, len);
	if (is_ax())
		return ax_read_blk(out, len);
	for (;;) {
		n = tap_read(frame, sizeof(frame), first ? -1 : 0);	/* wait for the first; aggregate what else is there */
		if (n <= 0)
			break;
		if (off + 24 + ((n + 4 + 7) & ~7) > len)
			break;	/* (a frame that doesn't fit is lost: rare here) */
		memset(out + off, 0, 24);
		put_le32(out + off, (u32)(n + 4));
		memcpy(out + off + 24, frame, n);
		memset(out + off + 24 + n, 0, 4);	/* "CRC" */
		off += 24 + ((n + 4 + 7) & ~7);
		mock_rx_frames++;
		trace("RX", frame, n);
		if (!first)
			mock_aggregated++;
		first = 0;
	}
	mock_rx_transfers++;
	return off;
}

/* Bulk OUT: an 8-byte descriptor (length | first | last), then the frame */
s32 USB_WriteBlkMsg(s32 fd, u8 ep, u16 len, void *data)
{
	const u8 *in = (const u8 *)data;
	u32 d = get_le32(in), flen = d & 0xffff;
	if (((u32)(size_t)data) & 31) { printf("FAIL: unaligned bulk buffer\n"); exit(1); }
	if (fd != mock_device_fd || ep != 0x02) { printf("FAIL: bulk OUT fd %x ep %02x\n", fd, ep); exit(1); }
	if (mode() == C_AX772D) {
		/* native: the length, DROP_PADD when 8 bytes were added so the
		 * transfer isn't a whole number of packets; padded to 8 */
		u32 pad;
		flen = d & 0x1fffff;
		pad = (8 - ((flen + 8) & 7)) & 7;
		if ((flen + 8 + pad) % 512 == 0)
			pad += 8;
		if ((d & ~(0x1fffffu | 0x10000000u)) || get_le32(in + 4) != 0 || flen + 8 + pad != len || flen < 60 || len % 512 == 0 ||
		    !!(d & 0x10000000u) != (pad >= 8) || len % 8) {
			mock_bad_tx++;
			printf("FAIL: bad AX88772D TX descriptor %08x %08x for a frame of %u in a transfer of %u\n", d, get_le32(in + 4), flen, len);
		}
	} else if (is_ax()) {
		flen = d & 0x1ffff;
		if ((d & ~0x1ffffu) || get_le32(in + 4) != 0 || flen + 8 != len || flen < 60 || len % 512 == 0) {
			mock_bad_tx++;
			printf("FAIL: bad ASIX TX header %08x %08x for a transfer of %u\n", d, get_le32(in + 4), len);
		}
	} else if ((d & 0xC0000000u) != 0xC0000000u || flen + 8 != len || flen < 60 || len % 512 == 0) {
		mock_bad_tx++;
		printf("FAIL: bad TX descriptor %08x for a transfer of %u\n", d, len);
	}
	trace("TX", in + 8, (int)flen);
	tap_write(in + 8, (int)flen);
	mock_tx_frames++;
	return len;
}

/* ---- IOS ----------------------------------------------------------------------- */
s32 IOS_Open(const char *path, u32 mode) { (void)path; (void)mode; return -6; }
s32 IOS_Close(s32 fd) { (void)fd; return 0; }
s32 IOS_Ioctl(s32 fd, u32 request, void *in, u32 in_len, void *out, u32 out_len)
{
	(void)in; (void)in_len; (void)out; (void)out_len;
	if (fd == 7 && request == 16)	/* /dev/usb/ven: resume */
		return 0;
	printf("FAIL: an IOS ioctl reached IOS (fd %d, request %u)\n", fd, request);
	return -1;
}
s32 IOS_Ioctlv(s32 fd, u32 request, u32 cnt_in, u32 cnt_io, ioctlv *vec)
{
	(void)cnt_in; (void)cnt_io; (void)vec;
	printf("FAIL: an IOS ioctlv reached IOS (fd %d, request %u)\n", fd, request);
	return -1;
}
s32 IOS_IoctlvAsync(s32 fd, u32 request, u32 cnt_in, u32 cnt_io, ioctlv *vec, s32 queue, struct ipcmessage *msg)
{
	(void)fd; (void)request; (void)cnt_in; (void)cnt_io; (void)vec; (void)queue; (void)msg;
	return -1;
}
s32 mqueue_create(void *buf, u32 n) { (void)buf; (void)n; return -1; }
s32 mqueue_recv(s32 q, struct ipcmessage **msg, u32 flags) { (void)q; (void)msg; (void)flags; return -1; }
s32 mqueue_ack(struct ipcmessage *msg, s32 r) { (void)msg; (void)r; return 0; }
void sync_before_read(void *p, int len) { (void)p; (void)len; }
void sync_after_write(void *p, int len) { (void)p; (void)len; }
void *heap_alloc_aligned(int heap, u32 size, u32 align) { (void)heap; return memalign(align, size ? size : 1); }
void heap_free(int heap, void *p) { (void)heap; free(p); }
