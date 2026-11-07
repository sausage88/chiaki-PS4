#include "audio.h"

#include <string.h>

#include <orbis/AudioOut.h>
#include <orbis/Sysmodule.h>
#include <orbis/UserService.h>

#include <chiaki/thread.h>

void logf_(const char *fmt, ...);

// Ring of interleaved stereo samples (frames of 2 x int16).
#define RING_FRAMES (AUDIO_RATE / 4) // 250 ms of room; AUDIO_MAX_MS caps what is kept
static int16_t g_ring[RING_FRAMES * 2];
static size_t g_head, g_tail; // in frames; head = write, tail = read
static ChiakiMutex g_mutex;
static ChiakiThread g_thread;
static int g_port = -1;
static volatile uint32_t g_underruns, g_dropped;
static bool g_ok;

static size_t queued(void)
{
	return (g_head + RING_FRAMES - g_tail) % RING_FRAMES;
}

static void *audio_thread(void *user)
{
	(void)user;
	static int16_t block[AUDIO_GRAIN * 2];
	bool primed = false;
	for(;;)
	{
		chiaki_mutex_lock(&g_mutex);
		size_t q = queued();
		// start (and restart after an underrun) with two blocks queued, so one late frame is not a click
		if(!primed && q >= AUDIO_GRAIN * 2)
			primed = true;
		if(primed && q >= AUDIO_GRAIN)
		{
			for(size_t i = 0; i < AUDIO_GRAIN; i++)
			{
				block[i * 2] = g_ring[g_tail * 2];
				block[i * 2 + 1] = g_ring[g_tail * 2 + 1];
				g_tail = (g_tail + 1) % RING_FRAMES;
			}
		}
		else
		{
			if(primed)
				g_underruns++;
			primed = false;
			memset(block, 0, sizeof(block));
		}
		chiaki_mutex_unlock(&g_mutex);
		sceAudioOutOutput(g_port, block); // blocks until the port takes it: this paces the thread
	}
	return NULL;
}

bool audio_init(void)
{
	int m = sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_AUDIOOUT);
	int r = sceAudioOutInit();
	logf_("audio: module %#x, sceAudioOutInit %#x", m, r);
	// 04.02: sceAudioOutOpen(initial user) was 0x809b0001 under the system caps (04.01). Try the users
	// one by one: initial, foreground, SYSTEM (0xFF, what SDL passes), then every logged-in user.
	int32_t tries[8], n = 0, uid = -1;
	if(sceUserServiceGetInitialUser(&uid) == 0)
		tries[n++] = uid;
	if(sceUserServiceGetForegroundUser(&uid) == 0)
		tries[n++] = uid;
	tries[n++] = 0xFF;
	OrbisUserServiceLoginUserIdList list;
	memset(&list, 0, sizeof(list));
	if(sceUserServiceGetLoginUserIdList(&list) == 0)
		for(int i = 0; i < 4 && n < 8; i++)
			if(list.userId[i] > 0)
				tries[n++] = list.userId[i];
	for(int i = 0; i < n && g_port <= 0; i++)
	{
		g_port = sceAudioOutOpen(tries[i], ORBIS_AUDIO_OUT_PORT_TYPE_MAIN, 0, AUDIO_GRAIN, AUDIO_RATE,
			ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_STEREO);
		logf_("audio: sceAudioOutOpen(user %d) = %#x", tries[i], (unsigned)g_port);
	}
	if(g_port <= 0)
		return false;
	int32_t vols[2] = { 0x8000, 0x8000 }; // 0 dB
	sceAudioOutSetVolume(g_port, 1 | 2, vols);
	if(chiaki_mutex_init(&g_mutex, false) != CHIAKI_ERR_SUCCESS
		|| chiaki_thread_create(&g_thread, audio_thread, NULL) != CHIAKI_ERR_SUCCESS)
		return false;
	g_ok = true;
	logf_("audio: port %d, %u Hz stereo, %u-sample blocks", g_port, AUDIO_RATE, AUDIO_GRAIN);
	return true;
}

void audio_settings_cb(uint32_t channels, uint32_t rate, void *user)
{
	(void)user;
	logf_("audio: stream is %u ch, %u Hz%s", channels, rate,
		(channels == 2 && rate == AUDIO_RATE) ? "" : " (not 48 kHz stereo: not handled yet)");
}

void audio_frame_cb(int16_t *buf, size_t samples_count, void *user)
{
	(void)user;
	if(!g_ok)
		return;
	chiaki_mutex_lock(&g_mutex);
	for(size_t i = 0; i < samples_count; i++)
	{
		if(queued() == RING_FRAMES - 1)
			break;
		g_ring[g_head * 2] = buf[i * 2];
		g_ring[g_head * 2 + 1] = buf[i * 2 + 1];
		g_head = (g_head + 1) % RING_FRAMES;
	}
	size_t max = AUDIO_RATE * AUDIO_MAX_MS / 1000;
	size_t q = queued();
	if(q > max)
	{
		g_tail = (g_tail + (q - max)) % RING_FRAMES;
		g_dropped += (uint32_t)(q - max);
	}
	chiaki_mutex_unlock(&g_mutex);
}

void audio_stats(uint32_t *underruns, uint32_t *dropped)
{
	*underruns = g_underruns;
	*dropped = g_dropped;
	g_underruns = 0;
	g_dropped = 0;
}
