#include "orbis_compat.h"

#include <arpa/inet.h>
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
