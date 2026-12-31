// Registration (PIN pairing) with a PS5/PS4 and the saved host keys.
//   /data/chiakips4/regist.txt  — request, written from the Mac (`make regist PIN=...`):
//                                   account_id=<base64 PSN AccountID>  pin=<8 digits>
//   /data/chiakips4/hosts.txt   — result, one block per host; rung 03 starts sessions from it.
#ifndef CHIAKIPS4_REGIST_H
#define CHIAKIPS4_REGIST_H

#include <stdbool.h>

#include <chiaki/common.h>
#include <chiaki/log.h>
#include <chiaki/regist.h>

#define CHIAKIPS4_DIR        "/data/chiakips4"
#define CHIAKIPS4_REGIST_REQ CHIAKIPS4_DIR "/regist.txt"
#define CHIAKIPS4_HOSTS      CHIAKIPS4_DIR "/hosts.txt"

typedef enum
{
	REGIST_IDLE,     // nothing asked
	REGIST_RUNNING,
	REGIST_OK,
	REGIST_FAILED,
} RegistState;

// True if hosts.txt has a registered host at this address.
bool regist_host_known(const char *host_addr);

// Looks for regist.txt; if present, consumes it and registers with host_addr. Non-blocking:
// the result arrives on chiaki's thread, regist_state() reports it.
void regist_poll(ChiakiLog *log, const char *host_addr, const char *host_name, ChiakiTarget target);

RegistState regist_state(void);
void regist_reset(void); // 06.02: back to IDLE before a new attempt (not while one runs)

// 06.02: the linked consoles in hosts.txt (a later block for an address wins). -> the count.
typedef struct
{
	char addr[64];
	char name[64];
	char mac[13]; // lower case hex, "" if unknown
	int target;
} RegHost;
int regist_list(RegHost *out, int max);

#endif
