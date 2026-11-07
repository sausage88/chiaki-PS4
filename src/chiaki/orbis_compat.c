#include "orbis_compat.h"
#undef fcntl // this file calls the real one (chiakips4_fcntl falls back to us)
#include "dns.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <net/if.h>
#include <stdlib.h>
#include <string.h>

#include <orbis/NetCtl.h>

typedef struct
{
	struct ifaddrs ifa;
	struct sockaddr_in addr, netmask, broadaddr;
	char name[8];
} OrbisIfaddrs;

static int netctl_in_addr(int code, struct in_addr *out)
{
	OrbisNetCtlInfo info;
	memset(&info, 0, sizeof(info));
	if(sceNetCtlGetInfo(code, &info) != 0)
		return 0;
	// ip_address and netmask share the union's first 16 bytes
	return inet_pton(AF_INET, info.ip_address, out) == 1;
}

int chiakips4_getifaddrs(struct ifaddrs **ifap)
{
	OrbisIfaddrs *o = calloc(1, sizeof(*o));
	if(!o)
		return -1;
	struct in_addr ip, mask;
	o->addr.sin_family = o->netmask.sin_family = o->broadaddr.sin_family = AF_INET;
	o->addr.sin_len = o->netmask.sin_len = o->broadaddr.sin_len = sizeof(struct sockaddr_in);
	if(netctl_in_addr(ORBIS_NET_CTL_INFO_IP_ADDRESS, &ip) && netctl_in_addr(ORBIS_NET_CTL_INFO_NETMASK, &mask))
	{
		o->addr.sin_addr = ip;
		o->netmask.sin_addr = mask;
		o->broadaddr.sin_addr.s_addr = ip.s_addr | ~mask.s_addr;
	}
	else
		o->broadaddr.sin_addr.s_addr = htonl(INADDR_BROADCAST); // what 00.01 sent, and the PS5 answered
	strcpy(o->name, "eth0");
	o->ifa.ifa_name = o->name;
	o->ifa.ifa_flags = IFF_UP | IFF_BROADCAST | IFF_RUNNING;
	o->ifa.ifa_addr = (struct sockaddr *)&o->addr;
	o->ifa.ifa_netmask = (struct sockaddr *)&o->netmask;
	o->ifa.ifa_broadaddr = (struct sockaddr *)&o->broadaddr;
	*ifap = &o->ifa;
	return 0;
}

void chiakips4_freeifaddrs(struct ifaddrs *ifa)
{
	free(ifa); // the OrbisIfaddrs block starts with it
}

// libkernel export; pthread.h only declares it under _GNU_SOURCE.
int pthread_timedjoin_np(pthread_t thread, void **retval, const struct timespec *abstime);

int chiakips4_pthread_clockjoin_np(pthread_t thread, void **retval, clockid_t clock, const struct timespec *abstime)
{
	struct timespec now_clk, now_rt, deadline;
	clock_gettime(clock, &now_clk);
	clock_gettime(CLOCK_REALTIME, &now_rt);
	long long rel_ns = (long long)(abstime->tv_sec - now_clk.tv_sec) * 1000000000LL + (abstime->tv_nsec - now_clk.tv_nsec);
	if(rel_ns < 0)
		rel_ns = 0;
	long long ns = now_rt.tv_nsec + rel_ns % 1000000000LL;
	deadline.tv_sec = now_rt.tv_sec + rel_ns / 1000000000LL + ns / 1000000000LL;
	deadline.tv_nsec = ns % 1000000000LL;
	return pthread_timedjoin_np(thread, retval, &deadline);
}

#undef getaddrinfo
#undef freeaddrinfo
#undef pthread_create

typedef struct
{
	struct addrinfo ai;
	struct sockaddr_in addr;
} OrbisAddrinfo;

int chiakips4_getaddrinfo(const char *node, const char *service, const struct addrinfo *hints, struct addrinfo **res)
{
	struct in_addr a;
	int family = hints ? hints->ai_family : AF_UNSPEC;
	// 06.01: names go to our own DNS client (dns.c), not to the console's resolver, which blocks Sony
	if(node && (family == AF_INET || family == AF_UNSPEC)
		&& (inet_pton(AF_INET, node, &a) == 1 || chiakips4_dns_resolve(node, &a)))
	{
		OrbisAddrinfo *o = calloc(1, sizeof(*o));
		if(!o)
			return EAI_MEMORY;
		o->addr.sin_len = sizeof(o->addr);
		o->addr.sin_family = AF_INET;
		o->addr.sin_addr = a;
		o->addr.sin_port = service ? htons((uint16_t)atoi(service)) : 0;
		o->ai.ai_family = AF_INET;
		o->ai.ai_socktype = hints ? hints->ai_socktype : 0;
		o->ai.ai_protocol = hints ? hints->ai_protocol : 0;
		o->ai.ai_addrlen = sizeof(o->addr);
		o->ai.ai_addr = (struct sockaddr *)&o->addr;
		*res = &o->ai;
		return 0;
	}
	return getaddrinfo(node, service, hints, res);
}

void chiakips4_freeaddrinfo(struct addrinfo *ai)
{
	// ours: one block, ai_addr points at the sockaddr right behind the addrinfo
	if(ai && ai->ai_addr == (struct sockaddr *)&((OrbisAddrinfo *)ai)->addr)
		free(ai);
	else
		freeaddrinfo(ai);
}

int chiakips4_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*func)(void *), void *arg)
{
	if(attr)
		return pthread_create(thread, attr, func, arg);
	pthread_attr_t a;
	pthread_attr_init(&a);
	pthread_attr_setstacksize(&a, CHIAKIPS4_THREAD_STACK);
	int r = pthread_create(thread, &a, func, arg);
	pthread_attr_destroy(&a);
	return r;
}

void logf_(const char *fmt, ...); // main.c

#define SCE_NET_SOL_SOCKET 0xffff
#define SCE_NET_SO_NBIO    0x1200
#define FREEBSD_FIONBIO    0x8004667eUL // _IOW('f', 126, int)
int sceNetSetsockopt(int s, int level, int optname, const void *optval, unsigned int optlen);

int chiakips4_socket_set_nonblock(int sock, int nonblock)
{
	static int logged;
	int flags = fcntl(sock, F_GETFL, 0);
	int e1 = errno;
	if(flags != -1 && fcntl(sock, F_SETFL, nonblock ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK)) != -1)
	{
		if(!logged++)
			logf_("nonblock: fcntl ok");
		return 0;
	}
	e1 = errno;
	int v = nonblock ? 1 : 0;
	int r2 = sceNetSetsockopt(sock, SCE_NET_SOL_SOCKET, SCE_NET_SO_NBIO, &v, sizeof(v));
	if(r2 == 0)
	{
		if(!logged++)
			logf_("nonblock: fcntl failed (errno %d), SO_NBIO ok", e1);
		return 0;
	}
	int r3 = ioctl(sock, FREEBSD_FIONBIO, &v);
	int e3 = errno;
	if(r3 == 0)
	{
		if(!logged++)
			logf_("nonblock: fcntl failed (errno %d), SO_NBIO %#x, FIONBIO ok", e1, r2);
		return 0;
	}
	logf_("nonblock: all failed: fcntl errno %d, SO_NBIO %#x, FIONBIO errno %d", e1, r2, e3);
	return -1;
}

#include <stdarg.h>

int chiakips4_fcntl(int fd, int cmd, ...)
{
	va_list ap;
	va_start(ap, cmd);
	long arg = va_arg(ap, long);
	va_end(ap);
	int r = fcntl(fd, cmd, arg);
	if(r != -1)
		return r;
	if(cmd == F_GETFL)
		return 0; // nothing known: callers OR in O_NONBLOCK and set it back
	if(cmd == F_SETFL && chiakips4_socket_set_nonblock(fd, (arg & O_NONBLOCK) != 0) == 0)
		return 0;
	return r;
}
