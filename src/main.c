// chiakiPs4 — rung 0.01: the eboot boots, shows a screen and finds PlayStation hosts on the LAN.
// Discovery is sent by hand (the packet chiaki-ng's lib/src/discovery.c sends) so the rung does not
// depend on chiaki-lib building yet. Log: /data/chiakips4/boot.log (fetch with `make fetch-log`).
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <SDL2/SDL.h>
#include <orbis/Sysmodule.h>
#include <orbis/libkernel.h>

#define LOG_DIR  "/data/chiakips4"
#define LOG_PATH LOG_DIR "/boot.log"

// lib/include/chiaki/discovery.h
#define DISCOVERY_PORT_PS4 987
#define DISCOVERY_PORT_PS5 9302
#define DISCOVERY_VER_PS4  "00020020"
#define DISCOVERY_VER_PS5  "00030010"

#define MAX_HOSTS 8

static FILE *g_log;

static void logf_(const char *fmt, ...)
{
	va_list ap;
	char line[1024];
	va_start(ap, fmt);
	vsnprintf(line, sizeof(line), fmt, ap);
	va_end(ap);
	printf("[chiakips4] %s\n", line);
	if(g_log)
	{
		fprintf(g_log, "%s\n", line);
		fflush(g_log);
	}
}

typedef struct
{
	char addr[INET_ADDRSTRLEN];
	char name[64];
	char type[16];
	char status[32];
} Host;

static Host g_hosts[MAX_HOSTS];
static int g_host_count;

static void header_value(const char *buf, const char *key, char *out, size_t out_size)
{
	out[0] = '\0';
	const char *p = strstr(buf, key);
	if(!p)
		return;
	p += strlen(key);
	if(*p == ':')
		p++;
	size_t n = 0;
	while(p[n] && p[n] != '\r' && p[n] != '\n' && n + 1 < out_size)
		n++;
	memcpy(out, p, n);
	out[n] = '\0';
}

// Broadcasts SRCH on both PS4 and PS5 ports and collects answers for timeout_ms.
static void discover(int timeout_ms)
{
	int fd = socket(AF_INET, SOCK_DGRAM, 0);
	if(fd < 0)
	{
		logf_("discovery: socket failed errno=%d", errno);
		return;
	}
	int one = 1;
	if(setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &one, sizeof(one)) < 0)
		logf_("discovery: SO_BROADCAST failed errno=%d", errno);
	struct timeval tv = { 0, 200 * 1000 };
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

	struct sockaddr_in local = { 0 };
	local.sin_family = AF_INET;
	local.sin_addr.s_addr = htonl(INADDR_ANY);
	if(bind(fd, (struct sockaddr *)&local, sizeof(local)) < 0)
		logf_("discovery: bind failed errno=%d", errno);

	const struct { int port; const char *ver; } targets[] = {
		{ DISCOVERY_PORT_PS5, DISCOVERY_VER_PS5 },
		{ DISCOVERY_PORT_PS4, DISCOVERY_VER_PS4 },
	};
	for(size_t i = 0; i < sizeof(targets) / sizeof(targets[0]); i++)
	{
		char pkt[128];
		int n = snprintf(pkt, sizeof(pkt), "SRCH * HTTP/1.1\ndevice-discovery-protocol-version:%s\n", targets[i].ver);
		struct sockaddr_in dst = { 0 };
		dst.sin_family = AF_INET;
		dst.sin_port = htons(targets[i].port);
		dst.sin_addr.s_addr = htonl(INADDR_BROADCAST);
		if(sendto(fd, pkt, n, 0, (struct sockaddr *)&dst, sizeof(dst)) < 0)
			logf_("discovery: sendto :%d failed errno=%d", targets[i].port, errno);
	}

	uint32_t t0 = SDL_GetTicks();
	while((int)(SDL_GetTicks() - t0) < timeout_ms)
	{
		char buf[1024];
		struct sockaddr_in from;
		socklen_t from_len = sizeof(from);
		ssize_t n = recvfrom(fd, buf, sizeof(buf) - 1, 0, (struct sockaddr *)&from, &from_len);
		if(n <= 0)
			continue;
		buf[n] = '\0';
		if(strncmp(buf, "HTTP/1.1", 8) != 0)
			continue; // our own SRCH echoed back by the broadcast
		Host h;
		inet_ntop(AF_INET, &from.sin_addr, h.addr, sizeof(h.addr));
		header_value(buf, "host-name", h.name, sizeof(h.name));
		header_value(buf, "host-type", h.type, sizeof(h.type));
		snprintf(h.status, sizeof(h.status), "%.*s", (int)strcspn(buf + 9, "\r\n"), buf + 9);
		int dup = 0;
		for(int i = 0; i < g_host_count; i++)
			dup |= !strcmp(g_hosts[i].addr, h.addr);
		if(dup || g_host_count >= MAX_HOSTS)
			continue;
		g_hosts[g_host_count++] = h;
		logf_("discovery: %s %s \"%s\" (%s)", h.type, h.addr, h.name, h.status);
	}
	close(fd);
	logf_("discovery: %d host(s)", g_host_count);
}

int main(void)
{
	mkdir(LOG_DIR, 0777);
	g_log = fopen(LOG_PATH, "w");
	logf_("chiakiPs4 " CHIAKIPS4_VERSION " boot");

	if(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) < 0)
	{
		logf_("SDL_Init failed: %s", SDL_GetError());
		for(;;)
			sceKernelUsleep(1000000);
	}
	SDL_Window *win = SDL_CreateWindow("chiakiPs4", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, 1920, 1080, 0);
	SDL_Renderer *ren = win ? SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE) : NULL;
	if(!ren)
		logf_("SDL window/renderer failed: %s", SDL_GetError());
	for(int i = 0; i < SDL_NumJoysticks(); i++)
		if(SDL_IsGameController(i))
			SDL_GameControllerOpen(i);

	discover(2000);

	// Screen: dark blue = nothing found, green = a PS5 answered, yellow = only PS4s. Cross rescans.
	for(;;)
	{
		SDL_Event ev;
		while(SDL_PollEvent(&ev))
		{
			if(ev.type == SDL_CONTROLLERBUTTONDOWN && ev.cbutton.button == SDL_CONTROLLER_BUTTON_A)
			{
				g_host_count = 0;
				discover(2000);
			}
		}
		int ps5 = 0;
		for(int i = 0; i < g_host_count; i++)
			ps5 |= !strcmp(g_hosts[i].type, "PS5");
		if(ren)
		{
			if(ps5)
				SDL_SetRenderDrawColor(ren, 0x10, 0x80, 0x30, 0xff);
			else if(g_host_count)
				SDL_SetRenderDrawColor(ren, 0xa0, 0x90, 0x10, 0xff);
			else
				SDL_SetRenderDrawColor(ren, 0x10, 0x18, 0x40, 0xff);
			SDL_RenderClear(ren);
			// one white bar per host found
			SDL_SetRenderDrawColor(ren, 0xff, 0xff, 0xff, 0xff);
			for(int i = 0; i < g_host_count; i++)
			{
				SDL_Rect r = { 160, 160 + i * 90, 600, 60 };
				SDL_RenderFillRect(ren, &r);
			}
			SDL_RenderPresent(ren);
		}
		SDL_Delay(16);
	}
	return 0;
}
