#include "stream.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <orbis/libkernel.h>
#include <chiaki/base64.h>
#include <chiaki/session.h>

#include "video.h"
#include "audio.h"
#include "input.h"

#include <chiaki/opusdecoder.h>

void logf_(const char *fmt, ...);

static ChiakiSession g_session;
static bool g_session_init;
static bool g_ps5;
static ChiakiOpusDecoder g_opus;
static char g_quit[160];
// input.c's thread sends controller states; stream_stop must not fini the session under it
static ChiakiMutex g_session_mutex;
static bool g_session_mutex_ok;
static volatile StreamState g_state = STREAM_IDLE;
static volatile uint32_t g_frames;
static uint64_t g_bytes;
static uint64_t g_stats_us; // 06.16: wall time of the last stats line, for the real fps
static int32_t g_lost;

StreamState stream_state(void) { return g_state; }
const char *stream_quit_reason(void) { return g_quit; }
uint32_t stream_frames(void) { return g_frames; }

static int unhex(const char *s, uint8_t *out, size_t n)
{
	for(size_t i = 0; i < n; i++)
	{
		unsigned v;
		if(sscanf(s + i * 2, "%2x", &v) != 1)
			return 0;
		out[i] = (uint8_t)v;
	}
	return 1;
}

bool stream_host_load(const char *host_addr, StreamHost *out)
{
	FILE *f = fopen("/data/chiakips4/hosts.txt", "r");
	if(!f)
		return false;
	char line[256];
	bool in_block = false, found = false;
	StreamHost cur;
	memset(&cur, 0, sizeof(cur));
	while(fgets(line, sizeof(line), f))
	{
		line[strcspn(line, "\r\n")] = '\0';
		if(!strcmp(line, "[host]"))
		{
			in_block = false;
			memset(&cur, 0, sizeof(cur));
			continue;
		}
		char *eq = strchr(line, '=');
		if(!eq)
			continue;
		*eq = '\0';
		const char *k = line, *v = eq + 1;
		if(!strcmp(k, "host_addr"))
			in_block = !strcmp(v, host_addr);
		else if(!in_block)
			continue;
		else if(!strcmp(k, "target"))
		{
			cur.target = atoi(v);
			cur.ps5 = cur.target >= 1000000; // CHIAKI_TARGET_PS5_UNKNOWN
		}
		else if(!strcmp(k, "rp_regist_key"))
			found = unhex(v, (uint8_t *)cur.regist_key, sizeof(cur.regist_key));
		else if(!strcmp(k, "rp_key") && found && unhex(v, cur.rp_key, sizeof(cur.rp_key)))
			*out = cur; // a later block for the same host wins
	}
	fclose(f);
	return found;
}

uint64_t stream_host_credential(const StreamHost *h)
{
	char s[sizeof(h->regist_key) + 1];
	memcpy(s, h->regist_key, sizeof(h->regist_key));
	s[sizeof(h->regist_key)] = '\0';
	return strtoull(s, NULL, 16);
}

static volatile bool g_cant_display;

// chiaki-lib calls this without checking that it is set: left out, protected content killed the app
static void cant_display_cb(void *user, bool cant_display)
{
	(void)user;
	logf_("stream: the host %s", cant_display ? "shows content that cannot be streamed" : "can be streamed again");
	g_cant_display = cant_display;
}

bool stream_cant_display(void)
{
	return g_cant_display;
}

static void event_cb(ChiakiEvent *event, void *user)
{
	(void)user;
	switch(event->type)
	{
		case CHIAKI_EVENT_CONNECTED:
			logf_("stream: CONNECTED");
			g_state = STREAM_CONNECTED;
			break;
		case CHIAKI_EVENT_QUIT:
			logf_("stream: QUIT %s%s%s after %u frames, %llu bytes", chiaki_quit_reason_string(event->quit.reason),
				event->quit.reason_str ? ": " : "", event->quit.reason_str ? event->quit.reason_str : "",
				g_frames, (unsigned long long)g_bytes);
			// 06.10: what the user can do about it, where we know (session-reason-code.patch passes the PS5's code)
			if(event->quit.reason_str && !strcmp(event->quit.reason_str, "0x80108b13"))
				snprintf(g_quit, sizeof(g_quit), "Close the Link Device screen on the PS5, then connect again.");
			else if(event->quit.reason == CHIAKI_QUIT_REASON_SESSION_REQUEST_RP_IN_USE)
				snprintf(g_quit, sizeof(g_quit), "Remote Play is in use by another device.");
			else if(event->quit.reason == CHIAKI_QUIT_REASON_STREAM_CONNECTION_REMOTE_SHUTDOWN)
				snprintf(g_quit, sizeof(g_quit), "The console went to rest mode or shut down.");
			else
				snprintf(g_quit, sizeof(g_quit), "%s%s%s", chiaki_quit_reason_string(event->quit.reason),
					event->quit.reason_str ? ": " : "", event->quit.reason_str ? event->quit.reason_str : "");
			g_state = STREAM_QUIT;
			break;
		case CHIAKI_EVENT_LOGIN_PIN_REQUEST:
			logf_("stream: host asks for the login PIN (incorrect=%d): not supported yet", event->login_pin_request.pin_incorrect);
			break;
		case CHIAKI_EVENT_NICKNAME_RECEIVED:
			logf_("stream: nickname %.*s", (int)sizeof(event->server_nickname), event->server_nickname);
			break;
		case CHIAKI_EVENT_RUMBLE:
		{
			static uint32_t n;
			if(n++ < 5 || n % 200 == 0)
				logf_("stream: rumble %u/%u (#%u)", event->rumble.left, event->rumble.right, n);
			input_rumble(event->rumble.left, event->rumble.right);
			break;
		}
		case CHIAKI_EVENT_LED_COLOR:
			input_lightbar(event->led_state[0], event->led_state[1], event->led_state[2]);
			break;
		case CHIAKI_EVENT_MOTION_RESET:
			logf_("stream: motion reset");
			input_motion_reset();
			break;
		case CHIAKI_EVENT_VIDEO_FEC_FAILURE:
			logf_("stream: FEC failure at frame %d", event->video_fec_failure.frame_index);
			break;
		default:
			logf_("stream: event %d", (int)event->type);
			break;
	}
}

static bool video_cb(uint8_t *buf, size_t buf_size, int32_t frames_lost, bool frame_recovered, void *user)
{
	(void)user;
	uint32_t n = ++g_frames;
	g_bytes += buf_size;
	g_lost += frames_lost;
	if(n == 1)
		logf_("stream: first frame %zu bytes: %02x %02x %02x %02x %02x %02x", buf_size,
			buf[0], buf[1], buf[2], buf[3], buf_size > 4 ? buf[4] : 0, buf_size > 5 ? buf[5] : 0);
	bool ok = video_push(buf, buf_size);
	if(n == 1)
		g_stats_us = sceKernelGetProcessTime();
	if(n % 300 == 0)
	{
		uint64_t t = sceKernelGetProcessTime();
		double fps = t > g_stats_us ? 300e6 / (double)(t - g_stats_us) : 0;
		g_stats_us = t;
		double dec;
		uint32_t nd;
		VideoDrawStats draw;
		video_stats(&dec, &nd, &draw);
		uint32_t aund, adrop, over, skipped;
		double dmax;
		audio_stats(&aund, &adrop);
		video_load_stats(&dmax, &over, &skipped);
		logf_("stream: %u frames (%.1f fps), %llu KB, %d lost%s; decode %.1f ms (max %.1f, %u over budget, %u without deblock) x%u, "
			"convert %.1f + texture %.1f + swap %.1f ms x%u; audio underruns %u, dropped %u", n, fps, (unsigned long long)(g_bytes / 1024), g_lost,
			frame_recovered ? " (last recovered)" : "", dec, dmax, over, skipped, nd, draw.convert_ms, draw.texture_ms, draw.swap_ms, draw.shown, aund, adrop);
	}
	return ok;
}

static void haptics_cb(uint8_t *buf, size_t buf_size, void *user)
{
	(void)user;
	input_haptics_frame(buf, buf_size);
}

bool stream_is_ps5(void) { return g_ps5; }

void stream_set_controller(ChiakiControllerState *state)
{
	if(!g_session_mutex_ok)
		return;
	chiaki_mutex_lock(&g_session_mutex);
	if(g_session_init && g_state == STREAM_CONNECTED)
		chiaki_session_set_controller_state(&g_session, state);
	chiaki_mutex_unlock(&g_session_mutex);
}

void stream_go_home(void)
{
	if(!g_session_mutex_ok)
		return;
	chiaki_mutex_lock(&g_session_mutex);
	if(g_session_init && g_state == STREAM_CONNECTED)
		logf_("stream: go home: %s", chiaki_error_string(chiaki_session_go_home(&g_session)));
	chiaki_mutex_unlock(&g_session_mutex);
}

#define SETTINGS_FILE "/data/chiakips4/settings.txt"
static StreamQuality g_quality = QUALITY_1080P60; // 06.17: 59.9 fps, 0 lost, 7-10 ms decode on the LAN

StreamQuality stream_quality(void) { return g_quality; }

const char *stream_quality_name(StreamQuality q)
{
	static const char *names[QUALITY_COUNT] = { "720p 30 fps", "720p 60 fps", "1080p 30 fps", "1080p 60 fps" };
	return q < QUALITY_COUNT ? names[q] : "?";
}

void stream_load_settings(void)
{
	FILE *f = fopen(SETTINGS_FILE, "r");
	if(!f)
		return;
	char line[128];
	while(fgets(line, sizeof(line), f))
		if(!strncmp(line, "video=", 6))
		{
			int q = atoi(line + 6);
			if(q >= 0 && q < QUALITY_COUNT)
				g_quality = (StreamQuality)q;
		}
	fclose(f);
	logf_("settings: video %s", stream_quality_name(g_quality));
}

void stream_set_quality(StreamQuality q)
{
	g_quality = q;
	FILE *f = fopen(SETTINGS_FILE, "w");
	if(f)
	{
		fprintf(f, "video=%d\n", (int)q);
		fclose(f);
	}
	logf_("settings: video %s", stream_quality_name(q));
}

// 06.11: the LAN (keys from hosts.txt) and PSN (holepunch) starts share everything past the connect info
static bool start(ChiakiLog *log, ChiakiConnectInfo *info_in, const char *label, int target);

bool stream_start(ChiakiLog *log, const char *host_addr, const StreamHost *h)
{
	ChiakiConnectInfo info;
	memset(&info, 0, sizeof(info));
	info.ps5 = h->ps5;
	info.host = host_addr;
	memcpy(info.regist_key, h->regist_key, sizeof(info.regist_key));
	memcpy(info.morning, h->rp_key, sizeof(info.morning));
	return start(log, &info, host_addr, h->target);
}

bool stream_start_psn(ChiakiLog *log, ChiakiHolepunchSession hp, const char *account_b64)
{
	ChiakiConnectInfo info;
	memset(&info, 0, sizeof(info));
	info.ps5 = true;
	info.holepunch_session = hp; // the session registers over RUDP itself and finis hp
	size_t n = sizeof(info.psn_account_id);
	if(chiaki_base64_decode(account_b64, strlen(account_b64), info.psn_account_id, &n) != CHIAKI_ERR_SUCCESS
		|| n != sizeof(info.psn_account_id))
	{
		logf_("stream: bad AccountID %s", account_b64);
		chiaki_holepunch_session_fini(hp);
		g_state = STREAM_QUIT;
		snprintf(g_quit, sizeof(g_quit), "The PSN account is not set up. Link the console again.");
		return false;
	}
	return start(log, &info, "PSN", 0);
}

static bool start(ChiakiLog *log, ChiakiConnectInfo *info_in, const char *label, int target)
{
	if(!g_session_mutex_ok)
		g_session_mutex_ok = chiaki_mutex_init(&g_session_mutex, false) == CHIAKI_ERR_SUCCESS;
	g_ps5 = info_in->ps5;
	if(g_session_init)
		stream_stop();
	ChiakiConnectInfo info = *info_in;
	// The PS4 Slim decodes H.264 only; 720p30 to start with.
	// 06.16: the menu's choice (06.15's honest timings: 720p decodes in ~6.5 ms, room for 1080p or 60 fps)
	bool hd = g_quality == QUALITY_1080P30 || g_quality == QUALITY_1080P60;
	bool fps60 = g_quality == QUALITY_720P60 || g_quality == QUALITY_1080P60;
	chiaki_connect_video_profile_preset(&info.video_profile, hd ? CHIAKI_VIDEO_RESOLUTION_PRESET_1080p
		: CHIAKI_VIDEO_RESOLUTION_PRESET_720p, fps60 ? CHIAKI_VIDEO_FPS_PRESET_60 : CHIAKI_VIDEO_FPS_PRESET_30);
	video_set_fps(fps60 ? 60 : 30);
	info.video_profile.codec = CHIAKI_CODEC_H264;
	// 06.11: over the internet, less than the LAN's 10 Mbit/s (home uploads and hotspots)
	if(info.holepunch_session)
		info.video_profile.bitrate = hd ? 10000 : 6000;
	// 1080p30 decodes in 6-12 ms of its 33: room for more than the preset's 15 Mbit/s. At 60 fps there is not.
	else if(g_quality == QUALITY_1080P30)
		info.video_profile.bitrate = 25000;
	info.video_profile_auto_downgrade = true;
	info.audio_video_disabled = CHIAKI_NONE_DISABLED;
	info.packet_loss_max = 0.05;
	// 04.05: present as a DualSense, as chiaki-ng does: games then send haptics (input_haptics_frame)
	// instead of nothing; plain rumble events stay handled too.
	// The pad speaker does not come over Remote Play either way: with this on only audio sub-types 0x00 (main)
	// and 0x02 (haptics) arrive (04.06); off, only 0x00, still without the speaker sounds, and no vibration (04.07).
	info.enable_dualsense = true;
	info.enable_idr_on_fec_failure = true;

	g_frames = 0;
	g_quit[0] = '\0';
	g_bytes = 0;
	g_lost = 0;
	static bool video_ok;
	if(!video_ok)
		video_ok = video_init();

	logf_("stream: start %s ps5=%d target=%d %ux%u@%u %u kbps h264", label, info.ps5, target,
		info.video_profile.width, info.video_profile.height, info.video_profile.max_fps, info.video_profile.bitrate);
	ChiakiErrorCode err = chiaki_session_init(&g_session, &info, log);
	if(err != CHIAKI_ERR_SUCCESS)
	{
		logf_("stream: session_init failed: %s", chiaki_error_string(err));
		g_state = STREAM_QUIT;
		return false;
	}
	g_session_init = true;
	chiaki_session_set_event_cb(&g_session, event_cb, NULL);
	chiaki_session_set_video_sample_cb(&g_session, video_cb, NULL);
	g_cant_display = false;
	ChiakiCtrlDisplaySink display_sink = { .user = NULL, .cantdisplay_cb = cant_display_cb };
	chiaki_session_ctrl_set_display_sink(&g_session, &display_sink);
	// 04.01: Opus → audio.c
	chiaki_opus_decoder_init(&g_opus, log);
	chiaki_opus_decoder_set_cb(&g_opus, audio_settings_cb, audio_frame_cb, NULL);
	ChiakiAudioSink sink;
	chiaki_opus_decoder_get_sink(&g_opus, &sink);
	chiaki_session_set_audio_sink(&g_session, &sink);
	ChiakiAudioSink haptics = { 0 };
	haptics.frame_cb = haptics_cb;
	chiaki_session_set_haptics_sink(&g_session, &haptics);
	g_state = STREAM_CONNECTING;
	err = chiaki_session_start(&g_session);
	if(err != CHIAKI_ERR_SUCCESS)
	{
		logf_("stream: session_start failed: %s", chiaki_error_string(err));
		chiaki_session_fini(&g_session);
		chiaki_opus_decoder_fini(&g_opus);
		g_session_init = false;
		g_state = STREAM_QUIT;
		return false;
	}
	return true;
}

void stream_stop(void)
{
	if(!g_session_init)
		return;
	chiaki_session_stop(&g_session);
	chiaki_session_join(&g_session);
	chiaki_mutex_lock(&g_session_mutex);
	chiaki_session_fini(&g_session);
	chiaki_opus_decoder_fini(&g_opus);
	g_session_init = false;
	chiaki_mutex_unlock(&g_session_mutex);
	if(g_state != STREAM_QUIT)
		g_state = STREAM_IDLE;
}
