// chiakiPs4 — rung 01.01: chiaki-lib runs on Orbis. chiaki_lib_init, an ECDH key through mbedtls
// (entropy from libSceRandom) and LAN discovery through chiaki_discovery_*. Log: /data/chiakips4/boot.log.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>

#include <galois.h>

#include "chiaki/orbis_compat.h"

#include <SDL2/SDL.h>
#include <orbis/Sysmodule.h>
#include <orbis/libkernel.h>

#include <chiaki/common.h>
#include <chiaki/discovery.h>
#include <chiaki/ecdh.h>
#include <chiaki/fec.h>
#include <chiaki/log.h>
#include <chiaki/random.h>
#include <chiaki/thread.h>

#include "regist.h"
#include "stream.h"
#include "video.h"
#include "input.h"

#define LOG_DIR  "/data/chiakips4"
#define LOG_PATH LOG_DIR "/boot.log"

#define MAX_HOSTS 8

static FILE *g_log;
static ChiakiLog g_chiaki_log;

void logf_(const char *fmt, ...)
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

static void chiaki_log_cb(ChiakiLogLevel level, const char *msg, void *user)
{
	(void)user;
	logf_("[lib %c] %s", chiaki_log_level_char(level), msg);
}

typedef struct
{
	char addr[64];
	char name[64];
	char type[16];
	char state[16];
	ChiakiTarget target;
} Host;

static ChiakiMutex g_hosts_mutex;
static Host g_hosts[MAX_HOSTS];
static int g_host_count;

static void discovery_cb(ChiakiDiscoveryHost *dh, void *user)
{
	(void)user;
	if(!dh->host_addr)
		return;
	chiaki_mutex_lock(&g_hosts_mutex);
	int known = 0;
	for(int i = 0; i < g_host_count; i++)
		known |= !strcmp(g_hosts[i].addr, dh->host_addr);
	if(!known && g_host_count < MAX_HOSTS)
	{
		Host *h = &g_hosts[g_host_count++];
		snprintf(h->addr, sizeof(h->addr), "%s", dh->host_addr);
		snprintf(h->name, sizeof(h->name), "%s", dh->host_name ? dh->host_name : "?");
		snprintf(h->type, sizeof(h->type), "%s", dh->host_type ? dh->host_type : "?");
		snprintf(h->state, sizeof(h->state), "%s", chiaki_discovery_host_state_string(dh->state));
		h->target = chiaki_discovery_host_system_version_target(dh);
		logf_("discovery: %s %s \"%s\" %s fw=%s", h->type, h->addr, h->name, h->state,
			dh->system_version ? dh->system_version : "?");
	}
	chiaki_mutex_unlock(&g_hosts_mutex);
}

static void send_srch(ChiakiDiscovery *disc)
{
	const struct { uint16_t port; const char *ver; } targets[] = {
		{ CHIAKI_DISCOVERY_PORT_PS5, CHIAKI_DISCOVERY_PROTOCOL_VERSION_PS5 },
		{ CHIAKI_DISCOVERY_PORT_PS4, CHIAKI_DISCOVERY_PROTOCOL_VERSION_PS4 },
	};
	for(size_t i = 0; i < sizeof(targets) / sizeof(targets[0]); i++)
	{
		ChiakiDiscoveryPacket pkt = { 0 };
		pkt.cmd = CHIAKI_DISCOVERY_CMD_SRCH;
		pkt.protocol_version = (char *)targets[i].ver;
		struct sockaddr_in dst = { 0 };
		dst.sin_family = AF_INET;
		dst.sin_port = htons(targets[i].port);
		dst.sin_addr.s_addr = htonl(INADDR_BROADCAST);
		ChiakiErrorCode err = chiaki_discovery_send(disc, &pkt, (struct sockaddr *)&dst, sizeof(dst));
		if(err != CHIAKI_ERR_SUCCESS)
			logf_("discovery: send :%u failed: %s", targets[i].port, chiaki_error_string(err));
	}
}

// The ECDH key pair the session handshake uses; exercises mbedtls ctr_drbg + our entropy source.
static void ecdh_selftest(void)
{
	ChiakiECDH ecdh;
	ChiakiErrorCode err = chiaki_ecdh_init(&ecdh);
	if(err != CHIAKI_ERR_SUCCESS)
	{
		logf_("ecdh: init failed: %s", chiaki_error_string(err));
		return;
	}
	uint8_t handshake_key[16] = { 0 };
	uint8_t pub[128], sig[32];
	size_t pub_size = sizeof(pub), sig_size = sizeof(sig);
	err = chiaki_ecdh_get_local_pub_key(&ecdh, pub, &pub_size, handshake_key, sig, &sig_size);
	if(err == CHIAKI_ERR_SUCCESS)
		logf_("ecdh: ok, pub %zu bytes %02x%02x%02x%02x.., sig %zu bytes", pub_size, pub[0], pub[1], pub[2], pub[3], sig_size);
	else
		logf_("ecdh: pub key failed: %s", chiaki_error_string(err));
	chiaki_ecdh_fini(&ecdh);
}

int main(void);

// Fatal signals: log the signal, the fault address and rip (FreeBSD ucontext: mc_rip is qword 22),
// with &main so the rip resolves against build/eboot.elf (llvm-nm). Then let the default kill us.
static void crash_handler(int sig, siginfo_t *info, void *ctx)
{
	uintptr_t rip = ctx ? (uintptr_t)((uint64_t *)ctx)[22] : 0;
	logf_("CRASH sig=%d addr=%p rip=%p main=%p", sig, info ? info->si_addr : NULL, (void *)rip, (void *)&main);
	signal(sig, SIG_DFL);
	raise(sig);
}

// 02.02: regist died with nothing logged; a stack overflow would fault again in the handler, so it
// runs on its own stack. sigaltstack is per thread: chiaki threads get theirs in thread_start_cb.
static void crash_altstack(void)
{
	stack_t ss;
	memset(&ss, 0, sizeof(ss));
	ss.ss_size = 64 * 1024;
	ss.ss_sp = malloc(ss.ss_size);
	if(ss.ss_sp)
		sigaltstack(&ss, NULL);
}

static void install_crash_handler(void)
{
	crash_altstack();
	struct sigaction sa;
	memset(&sa, 0, sizeof(sa));
	sa.__sa_handler.__sa_sigaction = crash_handler; // OpenOrbis signal.h: the sa_sigaction macro names a missing member
	sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
	sigaction(SIGSYS, &sa, NULL);
	sigaction(SIGSEGV, &sa, NULL);
	sigaction(SIGBUS, &sa, NULL);
	sigaction(SIGILL, &sa, NULL);
	sigaction(SIGFPE, &sa, NULL);
	sigaction(SIGABRT, &sa, NULL);
}

// Every chiaki thread calls chiaki_thread_set_affinity first: a start marker and its crash stack.
static void thread_start_cb(ChiakiThreadName name, void *user)
{
	(void)user;
	crash_altstack();
	logf_("thread start: %d", (int)name);
}

int sceRandomGetRandomNumber(void *buf, size_t size);

// 01.02: chiaki_lib_init never returned in 01.01; take its steps one at a time.
static void lib_init_steps(void)
{
	uint8_t rnd[16] = { 0 };
	logf_("step: sceRandomGetRandomNumber");
	int r = sceRandomGetRandomNumber(rnd, sizeof(rnd));
	logf_("step: sceRandomGetRandomNumber = %#x, %02x%02x%02x%02x..", r, rnd[0], rnd[1], rnd[2], rnd[3]);
	logf_("step: chiaki_random_bytes_crypt");
	ChiakiErrorCode err = chiaki_random_bytes_crypt(rnd, sizeof(rnd));
	logf_("step: chiaki_random_bytes_crypt = %s, %02x%02x%02x%02x..", chiaki_error_string(err), rnd[0], rnd[1], rnd[2], rnd[3]);
	logf_("step: galois_init_default_field(%d)", CHIAKI_FEC_WORDSIZE);
	int g = galois_init_default_field(CHIAKI_FEC_WORDSIZE);
	logf_("step: galois_init_default_field = %d", g);
}

int main(void)
{
	mkdir(LOG_DIR, 0777);
	rename(LOG_PATH, LOG_DIR "/boot.prev.log"); // 02.02: a restart no longer wipes the last run's log
	g_log = fopen(LOG_PATH, "w");
	logf_("chiakiPs4 " CHIAKIPS4_VERSION " boot, main=%p", (void *)&main);
	install_crash_handler();
	// 01.03: libSceRandom is not loaded by default; calling it unloaded hung 01.02 with no signal.
	// mbedtls' entropy (src/chiaki/entropy_orbis.c) needs it.
	logf_("sysmodule RANDOM: %#x", sceSysmoduleLoadModule(ORBIS_SYSMODULE_RANDOM));

	chiaki_log_init(&g_chiaki_log, CHIAKI_LOG_ALL & ~CHIAKI_LOG_VERBOSE, chiaki_log_cb, NULL);
	chiaki_thread_set_affinity_cb(thread_start_cb, NULL);
	lib_init_steps();
	ChiakiErrorCode err = chiaki_lib_init();
	logf_("chiaki_lib_init: %s", chiaki_error_string(err));
	ecdh_selftest();
	{
		struct ifaddrs *ifa;
		char a[INET_ADDRSTRLEN] = "?", b[INET_ADDRSTRLEN] = "?";
		if(chiakips4_getifaddrs(&ifa) == 0)
		{
			inet_ntop(AF_INET, &((struct sockaddr_in *)ifa->ifa_addr)->sin_addr, a, sizeof(a));
			inet_ntop(AF_INET, &((struct sockaddr_in *)ifa->ifa_broadaddr)->sin_addr, b, sizeof(b));
			chiakips4_freeifaddrs(ifa);
		}
		logf_("netctl: ip %s, broadcast %s", a, b);
	}
	chiaki_mutex_init(&g_hosts_mutex, false);

	if(SDL_Init(SDL_INIT_VIDEO) < 0)
	{
		logf_("SDL_Init failed: %s", SDL_GetError());
		for(;;)
			sceKernelUsleep(1000000);
	}
	SDL_Window *win = SDL_CreateWindow("chiakiPs4", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, 1920, 1080, 0);
	SDL_Renderer *ren = win ? SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE) : NULL;
	if(!ren)
		logf_("SDL window/renderer failed: %s", SDL_GetError());
	// 03.04: the pad is ours (scePad), not SDL's: input.c streams it to the host
	input_init();

	ChiakiDiscovery disc;
	ChiakiDiscoveryThread disc_thread;
	int disc_ok = 0;
	err = chiaki_discovery_init(&disc, &g_chiaki_log, AF_INET);
	if(err == CHIAKI_ERR_SUCCESS)
		err = chiaki_discovery_thread_start(&disc_thread, &disc, discovery_cb, NULL);
	if(err == CHIAKI_ERR_SUCCESS)
	{
		disc_ok = 1;
		send_srch(&disc);
	}
	else
		logf_("discovery: start failed: %s", chiaki_error_string(err));

	// Screen: dark blue = nothing found, green = a PS5 answered, yellow = only PS4s, red = chiaki-lib
	// failed. Registration (02.01): purple = running, cyan = the PS5 is registered, orange = it failed.
	// Cross rescans.
	bool ps5_known = false;
	// 03.01: once the PS5 is registered, wake it if needed and start a session on our own
	bool want_stream = true, stream_started = false, woke = false;
	StreamHost shost;
	for(uint32_t frame = 0;; frame++)
	{
		SDL_Event ev;
		while(SDL_PollEvent(&ev))
			;
		// Our menu keys, only while no session is up (then every button goes to the host):
		// Triangle (re)starts the session, Circle stops it, Cross rescans.
		uint32_t pressed = input_take_pressed();
		if(stream_state() != STREAM_CONNECTED)
		{
			if(pressed & INPUT_TRIANGLE)
				want_stream = true, stream_started = false;
			if(pressed & INPUT_CIRCLE)
			{
				want_stream = false;
				stream_stop();
			}
			if(disc_ok && (pressed & INPUT_CROSS))
			{
				chiaki_mutex_lock(&g_hosts_mutex);
				g_host_count = 0;
				chiaki_mutex_unlock(&g_hosts_mutex);
				send_srch(&disc);
			}
		}
		chiaki_mutex_lock(&g_hosts_mutex);
		int count = g_host_count, ps5 = 0;
		Host ps5_host;
		for(int i = 0; i < count; i++)
			if(!ps5 && !strcmp(g_hosts[i].type, "PS5"))
			{
				ps5 = 1;
				ps5_host = g_hosts[i];
			}
		chiaki_mutex_unlock(&g_hosts_mutex);
		// once a second: is the PS5 in hosts.txt, and is there a regist.txt from the Mac
		if(ps5 && frame % 60 == 0)
		{
			regist_poll(&g_chiaki_log, ps5_host.addr, ps5_host.name, ps5_host.target);
			bool known = regist_host_known(ps5_host.addr);
			if(known && !ps5_known)
				logf_("regist: %s is registered", ps5_host.addr);
			ps5_known = known;
		}
		if(ps5 && ps5_known && want_stream && !stream_started && frame % 60 == 30)
		{
			if(!stream_host_load(ps5_host.addr, &shost))
			{
				logf_("stream: no keys for %s in hosts.txt", ps5_host.addr);
				want_stream = false;
			}
			else if(strcmp(ps5_host.state, "ready"))
			{
				if(!woke)
				{
					ChiakiErrorCode werr = chiaki_discovery_wakeup(&g_chiaki_log, &disc, ps5_host.addr,
						stream_host_credential(&shost), shost.ps5);
					logf_("stream: %s is %s, wakeup: %s", ps5_host.addr, ps5_host.state, chiaki_error_string(werr));
					woke = true;
				}
				// the host list keeps the first answer: forget it and ask again until the PS5 says ready
				chiaki_mutex_lock(&g_hosts_mutex);
				g_host_count = 0;
				chiaki_mutex_unlock(&g_hosts_mutex);
				send_srch(&disc);
			}
			else
			{
				stream_started = true;
				stream_start(&g_chiaki_log, ps5_host.addr, &shost);
			}
		}
		StreamState ss = stream_state();
		uint32_t sframes = stream_frames();
		RegistState rs = regist_state();
		if(ren)
		{
			// 03.01 stream: gray = connecting, connected = blue whose green pulses with every frame, magenta = quit
			// 03.03: once frames decode, the picture replaces the status colours
			bool shown = ss == STREAM_CONNECTED && video_present(ren);
			if(ss == STREAM_CONNECTING)
				SDL_SetRenderDrawColor(ren, 0x50, 0x50, 0x50, 0xff);
			else if(ss == STREAM_CONNECTED)
				SDL_SetRenderDrawColor(ren, 0x10, (uint8_t)(sframes * 8), 0xc0, 0xff);
			else if(ss == STREAM_QUIT)
				SDL_SetRenderDrawColor(ren, 0xc0, 0x20, 0x80, 0xff);
			else if(rs == REGIST_RUNNING)
				SDL_SetRenderDrawColor(ren, 0x60, 0x20, 0x90, 0xff);
			else if(rs == REGIST_FAILED)
				SDL_SetRenderDrawColor(ren, 0xd0, 0x60, 0x10, 0xff);
			else if(ps5 && (rs == REGIST_OK || ps5_known))
				SDL_SetRenderDrawColor(ren, 0x10, 0x90, 0xa0, 0xff);
			else if(!disc_ok)
				SDL_SetRenderDrawColor(ren, 0x90, 0x10, 0x10, 0xff);
			else if(ps5)
				SDL_SetRenderDrawColor(ren, 0x10, 0x80, 0x30, 0xff);
			else if(count)
				SDL_SetRenderDrawColor(ren, 0xa0, 0x90, 0x10, 0xff);
			else
				SDL_SetRenderDrawColor(ren, 0x10, 0x18, 0x40, 0xff);
			if(!shown)
			{
				SDL_RenderClear(ren);
				// one white bar per host found
				SDL_SetRenderDrawColor(ren, 0xff, 0xff, 0xff, 0xff);
				for(int i = 0; i < count; i++)
				{
					SDL_Rect r = { 160, 160 + i * 90, 600, 60 };
					SDL_RenderFillRect(ren, &r);
				}
			}
			SDL_RenderPresent(ren);
		}
		// while streaming, drawing (~30 ms) is the pace; the 16 ms nap is only for the menu
		SDL_Delay(stream_state() == STREAM_CONNECTED ? 1 : 16);
	}
	return 0;
}
