// Remote Play over the internet (rung 06.11): chiaki-ng's PSN holepunch (lib/src/remote/holepunch.c).
// The PS5s come from PSN's device list for the signed-in account (psn.c's token, not the PS4's own PSN);
// connecting punches the NAT through Sony's session server, then stream.c runs the session over RUDP.
// The work runs on a thread of its own; the main loop polls.
#ifndef CHIAKIPS4_REMOTE_H
#define CHIAKIPS4_REMOTE_H

#include <stdbool.h>
#include <stdint.h>

#include <chiaki/log.h>
#include <arpa/inet.h> // INET6_ADDRSTRLEN for holepunch.h
#include <chiaki/remote/holepunch.h>

#define REMOTE_MAX_DEVICES 8

typedef struct
{
	char name[32];
	uint8_t duid[32];
	bool enabled; // Remote Play enabled on it
} RemoteDevice;

typedef enum
{
	REMOTE_IDLE,
	REMOTE_BUSY,   // listing or connecting
	REMOTE_READY,  // connect: the hole is punched, remote_take_session() hands it over
	REMOTE_FAILED, // remote_error() says why
} RemoteState;

void remote_init(ChiakiLog *log);

// Fetch the device list again (no-op while busy). Without a PSN sign-in it stays empty.
void remote_refresh(void);
// The last list; returns the count.
int remote_devices(RemoteDevice *out, int max);
bool remote_signed_in(void); // psn.txt has an account

// Punch a hole to the device (by duid). Fails at once while busy.
bool remote_connect(const RemoteDevice *dev);
void remote_cancel(void);
RemoteState remote_state(void);
const char *remote_step(void);  // what it is doing now, for the screen
const char *remote_error(void); // REMOTE_FAILED
// REMOTE_READY: the holepunch session for stream_start_psn (the stream owns it from here), state back to idle.
ChiakiHolepunchSession remote_take_session(void);

#endif
