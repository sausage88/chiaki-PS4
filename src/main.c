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

#include <orbis/Sysmodule.h>
#include <orbis/libkernel.h>
#include <orbis/Net.h>
#include <orbis/NetCtl.h>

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
#include "display.h"
#include "audio.h"
#include "web.h"
#include "menu.h"
#include "remote.h"
#include "psn.h"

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
	// 06.14: seconds since boot on every line (where a silent death happens, and how long steps take)
	uint64_t t = sceKernelGetProcessTime();
	printf("[chiakips4] %s\n", line);
	if(g_log)
	{
		fprintf(g_log, "%4u.%03u %s\n", (unsigned)(t / 1000000), (unsigned)(t / 1000 % 1000), line);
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
	uint64_t seen_us; // 06.02: last answer (sceKernelGetProcessTime)
} Host;

static ChiakiMutex g_hosts_mutex;
static Host g_hosts[MAX_HOSTS];
static int g_host_count;
static char g_own_ip[INET_ADDRSTRLEN]; // 06.02: the PS4's own Remote Play answers too; it is not listed

// 06.02: an answer adds a console or refreshes its name/state, so the menu does not flicker; main prunes
// consoles that stopped answering.
static void discovery_cb(ChiakiDiscoveryHost *dh, void *user)
{
	(void)user;
	if(!dh->host_addr || !strcmp(dh->host_addr, g_own_ip))
		return;
	chiaki_mutex_lock(&g_hosts_mutex);
	Host *h = NULL;
	for(int i = 0; i < g_host_count && !h; i++)
		if(!strcmp(g_hosts[i].addr, dh->host_addr))
			h = &g_hosts[i];
	bool fresh = !h;
	if(!h && g_host_count < MAX_HOSTS)
		h = &g_hosts[g_host_count++];
	if(h)
	{
		const char *state = chiaki_discovery_host_state_string(dh->state);
		if(fresh || strcmp(h->state, state))
			logf_("discovery: %s %s \"%s\" %s fw=%s", dh->host_type ? dh->host_type : "?", dh->host_addr,
				dh->host_name ? dh->host_name : "?", state, dh->system_version ? dh->system_version : "?");
		snprintf(h->addr, sizeof(h->addr), "%s", dh->host_addr);
		snprintf(h->name, sizeof(h->name), "%s", dh->host_name ? dh->host_name : "?");
		snprintf(h->type, sizeof(h->type), "%s", dh->host_type ? dh->host_type : "?");
		snprintf(h->state, sizeof(h->state), "%s", state);
		h->target = chiaki_discovery_host_system_version_target(dh);
		h->seen_us = sceKernelGetProcessTime();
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
const char *sceKernelGetFsSandboxRandomWord(void);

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
	logf_("crash handler installed");
	// 01.03: libSceRandom is not loaded by default; calling it unloaded hung 01.02 with no signal.
	// mbedtls' entropy (src/chiaki/entropy_orbis.c) needs it. 03.07: with the system caps of 03.06 the app
	// died right here, so load it by path from the sandbox's common/lib first (as Piglet is loaded).
	{
		char path[256];
		const char *word = sceKernelGetFsSandboxRandomWord();
		snprintf(path, sizeof(path), "/%s/common/lib/libSceRandom.sprx", word ? word : "");
		int start = 0;
		int h = sceKernelLoadStartModule(path, 0, 0, 0, 0, &start);
		logf_("libSceRandom by path: %#x", (unsigned)h);
		if(h < 0)
			logf_("sysmodule RANDOM: %#x", sceSysmoduleLoadModule(ORBIS_SYSMODULE_RANDOM));
	}

	// 03.07: with system caps (03.06) nothing loads the network for us: the first sceNetCtlGetInfo was
	// CE-34878. Lumen's net_init.c sequence.
	logf_("net: NET %#x, NETCTL %#x", sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_NET),
		sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_NETCTL));
	logf_("net: sceNetInit %#x, pool %d, sceNetCtlInit %#x", sceNetInit(), sceNetPoolCreate("chiakips4", 512 * 1024, 0),
		sceNetCtlInit());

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
		snprintf(g_own_ip, sizeof(g_own_ip), "%s", a);
		logf_("netctl: ip %s, broadcast %s", a, b);
	}
	chiaki_mutex_init(&g_hosts_mutex, false);

	// 03.05: Piglet (GPU); 03.10: no SDL / VideoOut any more
	display_init();
	logf_("display: %s", display_backend());
	// 03.04: the pad is ours (scePad), not SDL's: input.c streams it to the host
	input_init();
	audio_init(); // 04.01
	// 06.02: the screens: the HL2 port's GamepadUI-style painter, fonts shipped in the PKG
	bool menu_ok = menu_init("/app0");
	// 06.11: the PS5s of the signed-in PSN account, for Remote Play over the internet
	stream_load_settings(); // 06.16
	remote_init(&g_chiaki_log);
	remote_refresh();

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

	// 06.02: no connecting on our own any more: the menu lists the consoles and the user picks one.
	enum { APP_MENU, APP_LINK, APP_SIGNIN, APP_WAKE, APP_REMOTE, APP_CONNECT, APP_STREAM } app = APP_MENU;
	bool psn_ready = psn_remote_ready(); // 06.13: a sign-in with a device id: play over the internet
	int sel = 0;
	Host target;               // the console being linked / woken / connected
	memset(&target, 0, sizeof(target));
	StreamHost shost;
	uint64_t deadline = 0, last_srch = 0, linked_at = 0;
	char notice_head[64] = "", notice_line[128] = "";
	MenuModel model;
	for(uint32_t frame = 0;; frame++)
	{
		uint64_t now = sceKernelGetProcessTime();
		uint32_t pressed = input_take_pressed();
		bool paused = app == APP_STREAM && stream_cant_display();
		if(paused && (pressed & INPUT_OPTIONS))
			stream_go_home();
		if(app == APP_STREAM)
			pressed = 0; // every button is the host's

		// discovery upkeep: ask every 2 s outside a session, forget consoles silent for 7 s
		if(disc_ok && app != APP_STREAM && now - last_srch > 2000000)
		{
			send_srch(&disc);
			last_srch = now;
		}
		chiaki_mutex_lock(&g_hosts_mutex);
		for(int i = 0; i < g_host_count;)
			if(app != APP_STREAM && now - g_hosts[i].seen_us > 7000000)
				g_hosts[i] = g_hosts[--g_host_count];
			else
				i++;
		int count = g_host_count;
		Host hosts[MAX_HOSTS];
		memcpy(hosts, g_hosts, sizeof(Host) * (size_t)count);
		chiaki_mutex_unlock(&g_hosts_mutex);
		// stable order: by address
		for(int i = 1; i < count; i++)
			for(int j = i; j > 0 && strcmp(hosts[j - 1].addr, hosts[j].addr) > 0; j--)
			{
				Host t = hosts[j];
				hosts[j] = hosts[j - 1];
				hosts[j - 1] = t;
			}
		RegHost linked[MENU_MAX_CONSOLES];
		int nlinked = (frame % 30 == 0 || frame < 2) ? regist_list(linked, MENU_MAX_CONSOLES) : -1;
		static RegHost linked_cache[MENU_MAX_CONSOLES];
		static int nlinked_cache;
		if(nlinked >= 0)
		{
			memcpy(linked_cache, linked, sizeof(linked));
			nlinked_cache = nlinked;
		}
		bool is_linked[MAX_HOSTS] = { false };
		for(int i = 0; i < count; i++)
			for(int k = 0; k < nlinked_cache; k++)
				is_linked[i] |= !strcmp(linked_cache[k].addr, hosts[i].addr);
		// 06.11: PSN's PS5s: one on this network too gets □ (over the internet); the others are listed after
		// the LAN ones (✕ connects over the internet). Matched by name (the discovery name is the PSN one).
		RemoteDevice rdev[REMOTE_MAX_DEVICES];
		int nrdev = remote_devices(rdev, REMOTE_MAX_DEVICES);
		int lan_psn[MAX_HOSTS];
		RemoteDevice ronly[REMOTE_MAX_DEVICES];
		int nronly = 0;
		for(int i = 0; i < count; i++)
		{
			lan_psn[i] = -1;
			for(int k = 0; k < nrdev; k++)
				if(!strcmp(rdev[k].name, hosts[i].name))
					lan_psn[i] = k;
		}
		for(int k = 0; k < nrdev; k++)
		{
			bool on_lan = false;
			for(int i = 0; i < count; i++)
				on_lan |= lan_psn[i] == k;
			if(!on_lan && count + nronly < MENU_MAX_CONSOLES)
				ronly[nronly++] = rdev[k];
		}
		int total = count + nronly;
		if(sel >= total)
			sel = total ? total - 1 : 0;
		const RemoteDevice *go_remote = NULL; // set by ✕ / □ below
		bool go_signin = false;
		if(frame % 30 == 0)
			psn_ready = psn_remote_ready();
		const Host *now_target = NULL; // the target's latest answer
		for(int i = 0; i < count; i++)
			if(!strcmp(hosts[i].addr, target.addr))
				now_target = &hosts[i];

		switch(app)
		{
			case APP_MENU:
				if((pressed & INPUT_UP) && sel > 0)
					sel--;
				if((pressed & INPUT_DOWN) && sel + 1 < total)
					sel++;
				if(pressed & (INPUT_LEFT | INPUT_RIGHT))
					stream_set_quality((StreamQuality)((stream_quality() + ((pressed & INPUT_RIGHT) ? 1 : QUALITY_COUNT - 1))
						% QUALITY_COUNT));
				if(pressed & INPUT_TRIANGLE)
				{
					chiaki_mutex_lock(&g_hosts_mutex);
					g_host_count = 0;
					chiaki_mutex_unlock(&g_hosts_mutex);
					send_srch(&disc);
					last_srch = now;
					remote_refresh();
				}
				// 06.13: without a sign-in that has a device id, □ / ✕ over the internet signs in first
				if((pressed & INPUT_CROSS) && sel >= count && sel < total)
					go_remote = &ronly[sel - count];
				else if((pressed & INPUT_SQUARE) && sel < count && (lan_psn[sel] >= 0 || !psn_ready))
					go_remote = lan_psn[sel] >= 0 ? &rdev[lan_psn[sel]] : NULL, go_signin = !psn_ready;
				if(go_remote && !psn_ready)
					go_remote = NULL, go_signin = true;
				if(go_signin)
				{
					notice_head[0] = notice_line[0] = '\0';
					web_start(true);
					linked_at = 0;
					app = APP_SIGNIN;
				}
				else if(go_remote)
				{
					notice_head[0] = notice_line[0] = '\0';
					memset(&target, 0, sizeof(target));
					snprintf(target.name, sizeof(target.name), "%s", go_remote->name);
					snprintf(target.type, sizeof(target.type), "PS5");
					if(remote_connect(go_remote))
						app = APP_REMOTE;
					else
						snprintf(notice_head, sizeof(notice_head), "Busy, try again in a moment");
				}
				else if((pressed & INPUT_CROSS) && sel < count)
				{
					target = hosts[sel];
					notice_head[0] = notice_line[0] = '\0';
					if(!is_linked[sel])
					{
						regist_reset();
						web_start(false); // 06.07: the phone page, only while linking
						linked_at = 0;
						app = APP_LINK;
					}
					else if(!stream_host_load(target.addr, &shost))
						snprintf(notice_head, sizeof(notice_head), "No keys for %s", target.name);
					else if(strcmp(target.state, "ready"))
					{
						ChiakiErrorCode werr = chiaki_discovery_wakeup(&g_chiaki_log, &disc, target.addr,
							stream_host_credential(&shost), shost.ps5);
						logf_("menu: wake %s (%s): %s", target.name, target.state, chiaki_error_string(werr));
						deadline = now + 60000000;
						app = APP_WAKE;
					}
					else
					{
						stream_start(&g_chiaki_log, target.addr, &shost);
						app = APP_CONNECT;
					}
				}
				break;
			case APP_LINK:
				if(frame % 60 == 0 && now_target)
					regist_poll(&g_chiaki_log, now_target->addr, now_target->name, now_target->target);
				// 06.08: the server lives exactly as long as this screen. After a link the screen stays 5 s,
				// so the phone page gets to say "Linked" too, then goes back to the list.
				if(!linked_at && regist_state() == REGIST_OK && regist_host_known(target.addr))
					linked_at = now;
				if((linked_at && now - linked_at > 5000000) || (pressed & INPUT_CIRCLE))
				{
					if(linked_at)
					{
						snprintf(notice_head, sizeof(notice_head), "Linked %s", target.name);
						// 06.10: the PS5 may leave its PIN screen open, and refuses sessions (0x80108b13) until it closes
						snprintf(notice_line, sizeof(notice_line), "Close the Link Device screen on the PS5 if it is still open");
					}
					linked_at = 0;
					web_stop();
					remote_refresh(); // 06.11: the sign-in may be new: its PS5s
					app = APP_MENU;
				}
				break;
			case APP_WAKE:
				if(now_target && !strcmp(now_target->state, "ready"))
				{
					logf_("menu: %s is awake", target.name);
					stream_start(&g_chiaki_log, target.addr, &shost);
					app = APP_CONNECT;
				}
				else if(now > deadline)
				{
					snprintf(notice_head, sizeof(notice_head), "%s did not wake up", target.name);
					snprintf(notice_line, sizeof(notice_line), "Is it in rest mode with Remote Play enabled?");
					app = APP_MENU;
				}
				if(pressed & INPUT_CIRCLE)
					app = APP_MENU;
				break;
			case APP_SIGNIN: // 06.13: like APP_LINK, the phone page signs in to PSN only
				if(!linked_at && frame % 30 == 0 && psn_remote_ready())
					linked_at = now;
				if((linked_at && now - linked_at > 3000000) || (pressed & INPUT_CIRCLE))
				{
					if(linked_at)
					{
						snprintf(notice_head, sizeof(notice_head), "Signed in to PSN");
						snprintf(notice_line, sizeof(notice_line), "Your PS5s can be played over the internet now");
						psn_ready = true;
					}
					linked_at = 0;
					web_stop();
					remote_refresh();
					app = APP_MENU;
				}
				break;
			case APP_REMOTE: // 06.11: remote.c punches the hole on its thread
			{
				RemoteState rs = remote_state();
				if(pressed & INPUT_CIRCLE)
				{
					remote_cancel();
					app = APP_MENU;
				}
				else if(rs == REMOTE_READY)
				{
					// 06.14: every chiaki log line (verbose too) until the PSN session is up: it died silently in 06.13
					g_chiaki_log.level_mask = CHIAKI_LOG_ALL;
					char acc[32] = "";
					ChiakiHolepunchSession hp = remote_take_session();
					psn_account_id(acc, sizeof(acc));
					stream_start_psn(&g_chiaki_log, hp, acc);
					app = APP_CONNECT;
				}
				else if(rs == REMOTE_FAILED || rs == REMOTE_IDLE)
				{
					snprintf(notice_head, sizeof(notice_head), "Could not connect to %s", target.name);
					snprintf(notice_line, sizeof(notice_line), "%s", rs == REMOTE_FAILED ? remote_error() : "Cancelled");
					app = APP_MENU;
				}
				break;
			}
			case APP_CONNECT:
			case APP_STREAM:
			{
				StreamState ss = stream_state();
				if(app == APP_CONNECT && frame % 60 == 0)
					logf_("connect: waiting, stream state %d", (int)ss);
				if(ss == STREAM_CONNECTED && app == APP_CONNECT)
				{
					app = APP_STREAM;
					g_chiaki_log.level_mask = CHIAKI_LOG_ALL & ~CHIAKI_LOG_VERBOSE;
				}
				// Circle cancels while connecting; a game is left with the PS button (the app closes) or when the
				// host ends the session. 06.09: no L3 + R3 chord: games use it.
				bool leave = app == APP_CONNECT && (pressed & INPUT_CIRCLE);
				if(ss == STREAM_QUIT || leave)
				{
					if(ss == STREAM_QUIT && !leave)
					{
						snprintf(notice_head, sizeof(notice_head), "Disconnected from %s", target.name);
						snprintf(notice_line, sizeof(notice_line), "%s", stream_quit_reason());
					}
					logf_("menu: leave %s (%s)", target.name, leave ? "user" : stream_quit_reason());
					stream_stop();
					g_chiaki_log.level_mask = CHIAKI_LOG_ALL & ~CHIAKI_LOG_VERBOSE;
					app = APP_MENU;
				}
				break;
			}
		}

		// the phone page shows the console being linked, else the first one listed
		if(frame % 60 == 0)
		{
			WebStatus ws;
			memset(&ws, 0, sizeof(ws));
			const Host *wh = app == APP_LINK ? &target : (count ? &hosts[0] : NULL);
			if(wh)
			{
				snprintf(ws.ps5_name, sizeof(ws.ps5_name), "%s", wh->name);
				snprintf(ws.ps5_addr, sizeof(ws.ps5_addr), "%s", wh->addr);
				for(int k = 0; k < nlinked_cache; k++)
					ws.ps5_linked |= !strcmp(linked_cache[k].addr, wh->addr);
			}
			ws.regist = regist_state();
			ws.streaming = app == APP_STREAM;
			web_set_status(&ws);
		}

		// the screen
		memset(&model, 0, sizeof(model));
		snprintf(model.notice_head, sizeof(model.notice_head), "%s", notice_head);
		snprintf(model.notice_line, sizeof(model.notice_line), "%s", notice_line);
		if(app == APP_MENU)
		{
			model.screen = MENU_LIST;
			model.n = count < MENU_MAX_CONSOLES ? count : MENU_MAX_CONSOLES;
			model.sel = sel;
			for(int i = 0; i < model.n; i++)
			{
				snprintf(model.console[i].name, sizeof(model.console[i].name), "%s", hosts[i].name);
				snprintf(model.console[i].line, sizeof(model.console[i].line), "%s  /  %s  /  %s", hosts[i].type,
					!strcmp(hosts[i].state, "ready") ? "On" : !strcmp(hosts[i].state, "standby") ? "Rest mode" : hosts[i].state,
					is_linked[i] ? "Linked" : "Not linked");
			}
			for(int k = 0; k < nronly && model.n < MENU_MAX_CONSOLES; k++)
			{
				MenuConsole *mc = &model.console[model.n++];
				snprintf(mc->name, sizeof(mc->name), "%s", ronly[k].name);
				snprintf(mc->line, sizeof(mc->line), "PS5  /  Over the internet%s", ronly[k].enabled ? "" : "  /  Remote Play off");
			}
			for(int k = 0; k < nlinked_cache && model.nmissing < MENU_MAX_CONSOLES; k++)
			{
				bool seen = false;
				for(int i = 0; i < count; i++)
					seen |= !strcmp(hosts[i].addr, linked_cache[k].addr);
				for(int r = 0; r < nronly; r++)
					seen |= !strcmp(ronly[r].name, linked_cache[k].name); // listed: over the internet
				if(!seen)
				{
					MenuConsole *mc = &model.missing[model.nmissing++];
					snprintf(mc->name, sizeof(mc->name), "%s", linked_cache[k].name[0] ? linked_cache[k].name : linked_cache[k].addr);
					snprintf(mc->line, sizeof(mc->line), "linked, not on this network (%s)", linked_cache[k].addr);
				}
			}
			if(sel < count)
				snprintf(model.cross, sizeof(model.cross), "%s", !is_linked[sel] ? "Link"
					: !strcmp(hosts[sel].state, "ready") ? "Connect" : "Wake up and connect");
			else if(sel < total)
				snprintf(model.cross, sizeof(model.cross), "%s", psn_ready ? "Connect over the internet" : "Sign in to PSN");
			snprintf(model.quality, sizeof(model.quality), "%s", stream_quality_name(stream_quality()));
			if(sel < count && !psn_ready)
				snprintf(model.square, sizeof(model.square), "Set up internet play");
			else if(sel < count && lan_psn[sel] >= 0)
				snprintf(model.square, sizeof(model.square), "Over the internet");
		}
		else if(app == APP_LINK)
		{
			model.screen = MENU_LINK;
			snprintf(model.title, sizeof(model.title), "Link %s", target.name);
			snprintf(model.url, sizeof(model.url), "%s", web_url());
			int l = 0;
			snprintf(model.lines[l++], 160, "1. Scan the code with your phone (same Wi-Fi as this PS4).");
			snprintf(model.lines[l++], 160, "2. On the page: sign in to PSN with the account that owns the %s.", target.type);
			snprintf(model.lines[l++], 160, "3. On the %s: Settings > System > Remote Play > Link Device.", target.type);
			snprintf(model.lines[l++], 160, "4. Type its PIN on the page and press Link.");
			RegistState rs = regist_state();
			if(linked_at)
			{
				snprintf(model.lines[l++], 160, "Linked! Going back to the list...");
				snprintf(model.lines[l++], 160, "If the PIN is still shown on the %s, close that screen.", target.type);
			}
			else if(rs == REGIST_RUNNING)
				snprintf(model.lines[l++], 160, "Linking...");
			else if(rs == REGIST_FAILED)
				snprintf(model.lines[l++], 160, "Linking failed: wrong or expired PIN? Get a new one and try again.");
			else if(!now_target)
				snprintf(model.lines[l++], 160, "(%s does not answer right now)", target.name);
		}
		else if(app == APP_SIGNIN)
		{
			model.screen = MENU_LINK;
			snprintf(model.title, sizeof(model.title), "Play over the internet");
			snprintf(model.url, sizeof(model.url), "%s", web_url());
			int l = 0;
			snprintf(model.lines[l++], 160, "1. Scan the code with your phone (same Wi-Fi as this PS4).");
			snprintf(model.lines[l++], 160, "2. On the page: sign in to PSN with the account that owns the PS5.");
			snprintf(model.lines[l++], 160, "3. Paste the address Sony opens and press Sign in.");
			if(linked_at)
				snprintf(model.lines[l++], 160, "Signed in! Going back to the list...");
		}
		else if(app == APP_WAKE || app == APP_CONNECT || app == APP_REMOTE)
		{
			model.screen = MENU_BUSY;
			snprintf(model.title, sizeof(model.title), "%s", target.name);
			snprintf(model.lines[0], 160, "%s", app == APP_WAKE ? "Waking up the console..."
				: app == APP_REMOTE ? remote_step() : "Connecting...");
			if(app == APP_WAKE)
				snprintf(model.lines[1], 160, "This takes up to a minute.");
			else if(app == APP_REMOTE)
				snprintf(model.lines[1], 160, "Over the internet, through PSN. This can take half a minute.");
		}
		else if(paused)
		{
			model.screen = MENU_PAUSED;
			snprintf(model.title, sizeof(model.title), "Paused");
			snprintf(model.lines[0], 160, "%s is showing content that can't be sent over Remote Play.", target.name);
			snprintf(model.lines[1], 160, "Press OPTIONS to go to its home screen.");
			snprintf(model.lines[2], 160, "The picture comes back by itself when the content is closed.");
		}
		int uw = 0, uh = 0;
		bool dirty = false;
		const uint32_t *ui = (menu_ok && (app != APP_STREAM || paused)) ? menu_paint(&model, &uw, &uh, &dirty) : NULL;
		display_frame(ui, uw, uh, dirty, app == APP_STREAM && !paused);
		if(frame < 2)
			logf_("loop: frame %u, %d consoles", frame, count);
		// while streaming, drawing is the pace; 16 ms in the menu
		sceKernelUsleep(app == APP_STREAM && !paused ? 1000 : 16000);
	}
	return 0;
}
