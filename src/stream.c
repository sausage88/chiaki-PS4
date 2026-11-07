#include "stream.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <chiaki/session.h>

void logf_(const char *fmt, ...);

static ChiakiSession g_session;
static bool g_session_init;
static volatile StreamState g_state = STREAM_IDLE;
static volatile uint32_t g_frames;
static uint64_t g_bytes;
static int32_t g_lost;
static FILE *g_dump;
static size_t g_dump_size;

StreamState stream_state(void) { return g_state; }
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
			g_state = STREAM_QUIT;
			break;
		case CHIAKI_EVENT_LOGIN_PIN_REQUEST:
			logf_("stream: host asks for the login PIN (incorrect=%d): not supported yet", event->login_pin_request.pin_incorrect);
			break;
		case CHIAKI_EVENT_NICKNAME_RECEIVED:
			logf_("stream: nickname %.*s", (int)sizeof(event->server_nickname), event->server_nickname);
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
	if(n % 300 == 0)
		logf_("stream: %u frames, %llu KB, %d lost%s", n, (unsigned long long)(g_bytes / 1024), g_lost,
			frame_recovered ? " (last recovered)" : "");
	if(g_dump && g_dump_size + buf_size <= STREAM_DUMP_MAX)
	{
		fwrite(buf, 1, buf_size, g_dump);
		g_dump_size += buf_size;
		if(g_dump_size + 256 * 1024 > STREAM_DUMP_MAX)
		{
			fclose(g_dump);
			g_dump = NULL;
			logf_("stream: dump closed at %zu bytes (" CHIAKIPS4_STREAM_DUMP ")", g_dump_size);
		}
	}
	return true;
}

bool stream_start(ChiakiLog *log, const char *host_addr, const StreamHost *h)
{
	if(g_session_init)
		stream_stop();
	ChiakiConnectInfo info;
	memset(&info, 0, sizeof(info));
	info.ps5 = h->ps5;
	info.host = host_addr;
	memcpy(info.regist_key, h->regist_key, sizeof(info.regist_key));
	memcpy(info.morning, h->rp_key, sizeof(info.morning));
	// The PS4 Slim decodes H.264 only; 720p30 to start with.
	chiaki_connect_video_profile_preset(&info.video_profile, CHIAKI_VIDEO_RESOLUTION_PRESET_720p, CHIAKI_VIDEO_FPS_PRESET_30);
	info.video_profile.codec = CHIAKI_CODEC_H264;
	info.video_profile_auto_downgrade = true;
	info.audio_video_disabled = CHIAKI_NONE_DISABLED;
	info.packet_loss_max = 0.05;
	info.enable_idr_on_fec_failure = true;

	g_frames = 0;
	g_bytes = 0;
	g_lost = 0;
	g_dump_size = 0;
	g_dump = fopen(CHIAKIPS4_STREAM_DUMP, "wb");

	logf_("stream: start %s ps5=%d target=%d %ux%u@%u %u kbps h264", host_addr, h->ps5, h->target,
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
	g_state = STREAM_CONNECTING;
	err = chiaki_session_start(&g_session);
	if(err != CHIAKI_ERR_SUCCESS)
	{
		logf_("stream: session_start failed: %s", chiaki_error_string(err));
		chiaki_session_fini(&g_session);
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
	chiaki_session_fini(&g_session);
	g_session_init = false;
	if(g_dump)
	{
		fclose(g_dump);
		g_dump = NULL;
	}
	if(g_state != STREAM_QUIT)
		g_state = STREAM_IDLE;
}
