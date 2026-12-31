// Remote Play session with a registered host (rung 03). Frames go to video.c (03.03).
#ifndef CHIAKIPS4_STREAM_H
#define CHIAKIPS4_STREAM_H

#include <stdbool.h>
#include <stdint.h>

#include <chiaki/controller.h>
#include <chiaki/log.h>
#include <arpa/inet.h> // INET6_ADDRSTRLEN for holepunch.h
#include <chiaki/remote/holepunch.h>

typedef enum
{
	STREAM_IDLE,
	STREAM_CONNECTING, // session thread runs, nothing from the host yet
	STREAM_CONNECTED,  // CHIAKI_EVENT_CONNECTED
	STREAM_QUIT,       // CHIAKI_EVENT_QUIT (or init/start failed)
} StreamState;

typedef struct
{
	char regist_key[16]; // rp_regist_key, as the session wants it (ASCII hex, \0-padded)
	uint8_t rp_key[16];  // "morning"
	int target;
	bool ps5;
} StreamHost;

// Last [host] block in hosts.txt for host_addr.
bool stream_host_load(const char *host_addr, StreamHost *out);

// The wakeup credential: rp_regist_key read as a hex number (chiaki-ng discoverymanager.cpp).
uint64_t stream_host_credential(const StreamHost *h);

// 06.16: the picture asked of the PS5, chosen in the menu, kept in /data/chiakips4/settings.txt
typedef enum { QUALITY_720P30, QUALITY_720P60, QUALITY_1080P30, QUALITY_1080P60, QUALITY_COUNT } StreamQuality;
void stream_load_settings(void);
StreamQuality stream_quality(void);
void stream_set_quality(StreamQuality q); // saved
const char *stream_quality_name(StreamQuality q); // "720p 30 fps"

bool stream_start(ChiakiLog *log, const char *host_addr, const StreamHost *h);
// 06.11: over the internet: hp from remote.c (its control hole punched), the PSN AccountID (base64).
// The session owns hp from here, also when the start fails.
bool stream_start_psn(ChiakiLog *log, ChiakiHolepunchSession hp, const char *account_b64);
void stream_stop(void); // stop + join + fini; safe when idle
StreamState stream_state(void);
// The host shows something Remote Play may not send (YouTube, films): no picture until it is closed
bool stream_cant_display(void);
void stream_go_home(void); // the host's home screen
const char *stream_quit_reason(void); // 06.02: why the last session ended ("" if it did not)
bool stream_is_ps5(void);
// From input.c's thread; dropped unless the session is connected.
void stream_set_controller(ChiakiControllerState *state);
uint32_t stream_frames(void);

#endif
