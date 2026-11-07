// 06.01: our own DNS client, A records only. The console's DNS (set in the PS4's network settings) blocks
// Sony's names on a jailbroken PS4, which is how it should stay for the system. The app alone asks a public
// resolver for the names PSN Remote Play needs; chiakips4_getaddrinfo (orbis_compat.c) sends names here.
#include "dns.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include <pthread.h>

void logf_(const char *fmt, ...);

static const char *const g_servers[] = { "1.1.1.1", "8.8.8.8", "9.9.9.9" };

#define CACHE_SIZE 16
static struct
{
	char name[128];
	struct in_addr addr;
	time_t expires;
} g_cache[CACHE_SIZE];
static pthread_mutex_t g_cache_mutex = PTHREAD_MUTEX_INITIALIZER;

static bool cache_get(const char *name, struct in_addr *out)
{
	bool hit = false;
	time_t now = time(NULL);
	pthread_mutex_lock(&g_cache_mutex);
	for(int i = 0; i < CACHE_SIZE && !hit; i++)
		if(g_cache[i].expires > now && !strcmp(g_cache[i].name, name))
		{
			*out = g_cache[i].addr;
			hit = true;
		}
	pthread_mutex_unlock(&g_cache_mutex);
	return hit;
}

static void cache_put(const char *name, struct in_addr addr, uint32_t ttl)
{
	if(ttl < 30)
		ttl = 30;
	if(ttl > 3600)
		ttl = 3600;
	pthread_mutex_lock(&g_cache_mutex);
	int slot = 0;
	for(int i = 0; i < CACHE_SIZE; i++)
		if(!strcmp(g_cache[i].name, name) || g_cache[i].expires < g_cache[slot].expires)
			slot = i;
	snprintf(g_cache[slot].name, sizeof(g_cache[slot].name), "%s", name);
	g_cache[slot].addr = addr;
	g_cache[slot].expires = time(NULL) + ttl;
	pthread_mutex_unlock(&g_cache_mutex);
}

// "a.b.c" -> 1a1b1c0; returns bytes written or -1
static int encode_name(const char *name, uint8_t *out, size_t cap)
{
	size_t n = 0;
	const char *p = name;
	while(*p)
	{
		const char *dot = strchr(p, '.');
		size_t len = dot ? (size_t)(dot - p) : strlen(p);
		if(len == 0 || len > 63 || n + len + 2 > cap)
			return -1;
		out[n++] = (uint8_t)len;
		memcpy(out + n, p, len);
		n += len;
		p += len;
		if(*p == '.')
			p++;
	}
	out[n++] = 0;
	return (int)n;
}

// skip a (possibly compressed) name at buf[off]; returns the offset after it or -1
static int skip_name(const uint8_t *buf, int len, int off)
{
	while(off < len)
	{
		uint8_t l = buf[off];
		if(l == 0)
			return off + 1;
		if((l & 0xc0) == 0xc0)
			return off + 2;
		off += l + 1;
	}
	return -1;
}

static bool query(const char *server, const char *name, struct in_addr *out, uint32_t *ttl)
{
	uint8_t pkt[512];
	uint16_t id = (uint16_t)(time(NULL) ^ (uintptr_t)name);
	memset(pkt, 0, 12);
	pkt[0] = id >> 8;
	pkt[1] = id & 0xff;
	pkt[2] = 0x01; // recursion desired
	pkt[5] = 1;    // one question
	int n = encode_name(name, pkt + 12, sizeof(pkt) - 16);
	if(n < 0)
		return false;
	int qlen = 12 + n;
	pkt[qlen++] = 0;
	pkt[qlen++] = 1; // A
	pkt[qlen++] = 0;
	pkt[qlen++] = 1; // IN

	int s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	if(s < 0)
		return false;
	struct timeval tv = { .tv_sec = 2, .tv_usec = 0 };
	setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	struct sockaddr_in to = { .sin_len = sizeof(to), .sin_family = AF_INET, .sin_port = htons(53) };
	inet_pton(AF_INET, server, &to.sin_addr);
	bool ok = false;
	if(sendto(s, pkt, qlen, 0, (struct sockaddr *)&to, sizeof(to)) == qlen)
	{
		uint8_t buf[1500];
		int len = (int)recv(s, buf, sizeof(buf), 0);
		if(len >= 12 && buf[0] == pkt[0] && buf[1] == pkt[1] && (buf[3] & 0x0f) == 0)
		{
			int qd = (buf[4] << 8) | buf[5], an = (buf[6] << 8) | buf[7];
			int off = 12;
			for(int i = 0; i < qd && off > 0; i++)
				off = skip_name(buf, len, off) + 4;
			// the first A record (CNAMEs before it are followed by the resolver already)
			for(int i = 0; i < an && off > 0 && off < len && !ok; i++)
			{
				off = skip_name(buf, len, off);
				if(off < 0 || off + 10 > len)
					break;
				uint16_t type = (buf[off] << 8) | buf[off + 1];
				uint32_t t = ((uint32_t)buf[off + 4] << 24) | (buf[off + 5] << 16) | (buf[off + 6] << 8) | buf[off + 7];
				uint16_t rdlen = (buf[off + 8] << 8) | buf[off + 9];
				off += 10;
				if(type == 1 && rdlen == 4 && off + 4 <= len)
				{
					memcpy(&out->s_addr, buf + off, 4);
					*ttl = t;
					ok = true;
				}
				off += rdlen;
			}
		}
	}
	close(s);
	return ok;
}

bool chiakips4_dns_resolve(const char *name, struct in_addr *out)
{
	if(cache_get(name, out))
		return true;
	for(size_t i = 0; i < sizeof(g_servers) / sizeof(g_servers[0]); i++)
	{
		uint32_t ttl = 0;
		if(query(g_servers[i], name, out, &ttl))
		{
			char a[INET_ADDRSTRLEN];
			inet_ntop(AF_INET, out, a, sizeof(a));
			logf_("dns: %s = %s (via %s, ttl %u)", name, a, g_servers[i], ttl);
			cache_put(name, *out, ttl);
			return true;
		}
	}
	logf_("dns: %s: no answer from any resolver", name);
	return false;
}
