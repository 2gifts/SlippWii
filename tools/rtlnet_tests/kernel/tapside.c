/* The Linux side of the kernel test rig (libc world, no kernel headers):
 * the TAP device that stands in for the Ethernet wire, and servers/clients
 * on the host's network stack that talk to the "Wii" over it. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <pthread.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <linux/if.h>
#include <linux/if_tun.h>

static int tap_fd = -1;

int tap_open(const char *name)
{
	struct ifreq ifr;
	tap_fd = open("/dev/net/tun", O_RDWR);
	if (tap_fd < 0)
		return -1;
	memset(&ifr, 0, sizeof(ifr));
	ifr.ifr_flags = IFF_TAP | IFF_NO_PI;
	strncpy(ifr.ifr_name, name, IFNAMSIZ - 1);
	if (ioctl(tap_fd, TUNSETIFF, &ifr) < 0)
		return -1;
	return 0;
}

/* One frame from the wire; waits up to timeout_ms (-1: forever). 0: none. */
int tap_read(unsigned char *buf, int max, int timeout_ms)
{
	struct pollfd p = { tap_fd, POLLIN, 0 };
	if (poll(&p, 1, timeout_ms) <= 0)
		return 0;
	return (int)read(tap_fd, buf, max);
}

int tap_write(const unsigned char *buf, int len)
{
	return (int)write(tap_fd, buf, len);
}

/* ---- TCP echo server ------------------------------------------------------------ */
static void *tcp_echo_client(void *p)
{
	int c = (int)(long)p;
	char buf[4096];
	int n;
	while ((n = (int)recv(c, buf, sizeof(buf), 0)) > 0)
		send(c, buf, n, 0);
	close(c);
	return NULL;
}

static void *tcp_echo(void *p)
{
	int s = (int)(long)p;
	for (;;) {
		int c = accept(s, NULL, NULL);
		pthread_t t;
		if (c < 0)
			continue;
		pthread_create(&t, NULL, tcp_echo_client, (void *)(long)c);
		pthread_detach(t);
	}
	return NULL;
}

int host_tcp_echo(int port)
{
	struct sockaddr_in a;
	int s = socket(AF_INET, SOCK_STREAM, 0), one = 1;
	pthread_t t;
	setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_port = htons(port);
	a.sin_addr.s_addr = inet_addr("10.77.0.1");
	if (bind(s, (struct sockaddr *)&a, sizeof(a)) < 0 || listen(s, 4) < 0)
		return -1;
	pthread_create(&t, NULL, tcp_echo, (void *)(long)s);
	pthread_detach(t);
	return 0;
}

/* ---- UDP echo (replies from the same port, as a Slippi peer would) --------------- */
static void *udp_echo(void *p)
{
	int s = (int)(long)p;
	char buf[2048];
	for (;;) {
		struct sockaddr_in from;
		socklen_t fl = sizeof(from);
		int n = (int)recvfrom(s, buf, sizeof(buf), 0, (struct sockaddr *)&from, &fl);
		if (n > 0)
			sendto(s, buf, n, 0, (struct sockaddr *)&from, fl);
	}
	return NULL;
}

int host_udp_echo(int port)
{
	struct sockaddr_in a;
	int s = socket(AF_INET, SOCK_DGRAM, 0);
	pthread_t t;
	memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_port = htons(port);
	a.sin_addr.s_addr = inet_addr("10.77.0.1");
	if (bind(s, (struct sockaddr *)&a, sizeof(a)) < 0)
		return -1;
	pthread_create(&t, NULL, udp_echo, (void *)(long)s);
	pthread_detach(t);
	return 0;
}

/* ---- a client of the Wii's TCP server (console mirroring's role) ------------------- */
/* Connects to ip:port, sends msg, reads a reply into out. Returns its length. */
int host_tcp_exchange(unsigned ip, int port, const char *msg, char *out, int out_size)
{
	struct sockaddr_in a;
	struct timeval tv = { 5, 0 };
	int s = socket(AF_INET, SOCK_STREAM, 0), n;
	memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_port = htons(port);
	a.sin_addr.s_addr = htonl(ip);
	setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	if (connect(s, (struct sockaddr *)&a, sizeof(a)) < 0) {
		close(s);
		return -1;
	}
	send(s, msg, strlen(msg), 0);
	n = (int)recv(s, out, out_size - 1, 0);
	if (n >= 0)
		out[n] = 0;
	close(s);
	return n;
}

/* As host_tcp_exchange, but reads until the server closes: everything it sent */
int host_tcp_exchange_all(unsigned ip, int port, const char *msg, char *out, int out_size)
{
	struct sockaddr_in a;
	struct timeval tv = { 5, 0 };
	int s = socket(AF_INET, SOCK_STREAM, 0), n, got = 0;
	memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_port = htons(port);
	a.sin_addr.s_addr = htonl(ip);
	setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	if (connect(s, (struct sockaddr *)&a, sizeof(a)) < 0) {
		close(s);
		return -1;
	}
	send(s, msg, strlen(msg), 0);
	while (got < out_size && (n = (int)recv(s, out + got, out_size - got, 0)) > 0)
		got += n;
	close(s);
	return got;
}

/* ---- broadcast listener (the LAN discovery's role) ----------------------------------- */
static int bcast_sock = -1;
int host_bcast_listen(int port)
{
	struct sockaddr_in a;
	int one = 1;
	bcast_sock = socket(AF_INET, SOCK_DGRAM, 0);
	setsockopt(bcast_sock, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	setsockopt(bcast_sock, SOL_SOCKET, SO_BINDTODEVICE, "rtltap0", 8);
	memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_port = htons(port);
	a.sin_addr.s_addr = INADDR_ANY;
	return bind(bcast_sock, (struct sockaddr *)&a, sizeof(a));
}

int host_bcast_take(char *out, int out_size, int timeout_ms)
{
	struct pollfd p = { bcast_sock, POLLIN, 0 };
	int n;
	if (poll(&p, 1, timeout_ms) <= 0)
		return 0;
	n = (int)recv(bcast_sock, out, out_size - 1, 0);
	if (n >= 0)
		out[n] = 0;
	return n;
}
