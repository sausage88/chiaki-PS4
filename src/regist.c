#include "regist.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <chiaki/base64.h>

void logf_(const char *fmt, ...);

static ChiakiRegist g_regist;
static bool g_started; // g_regist needs chiaki_regist_fini
static volatile RegistState g_state = REGIST_IDLE;
static char g_host_addr[64];
static char g_host_name[64];

RegistState regist_state(void)
{
	return g_state;
}

bool regist_host_known(const char *host_addr)
{
	FILE *f = fopen(CHIAKIPS4_HOSTS, "r");
	if(!f)
		return false;
	char line[256], want[96];
	snprintf(want, sizeof(want), "host_addr=%s\n", host_addr);
	bool found = false;
	while(!found && fgets(line, sizeof(line), f))
		found = !strcmp(line, want);
	fclose(f);
	return found;
}

static void hex(FILE *f, const char *key, const uint8_t *buf, size_t n)
{
	fprintf(f, "%s=", key);
	for(size_t i = 0; i < n; i++)
		fprintf(f, "%02x", buf[i]);
	fprintf(f, "\n");
}

// Appends one block; a later block for the same host_addr wins when rung 03 reads the file.
static void save_host(const ChiakiRegisteredHost *h)
{
	FILE *f = fopen(CHIAKIPS4_HOSTS, "a");
	if(!f)
	{
		logf_("regist: cannot write " CHIAKIPS4_HOSTS);
		return;
	}
	fprintf(f, "[host]\n");
	fprintf(f, "host_addr=%s\n", g_host_addr);
	fprintf(f, "host_name=%s\n", g_host_name);
	fprintf(f, "target=%d\n", (int)h->target);
	fprintf(f, "server_nickname=%.*s\n", (int)sizeof(h->server_nickname), h->server_nickname);
	hex(f, "server_mac", h->server_mac, sizeof(h->server_mac));
	hex(f, "rp_regist_key", (const uint8_t *)h->rp_regist_key, sizeof(h->rp_regist_key));
	fprintf(f, "rp_key_type=%u\n", h->rp_key_type);
	hex(f, "rp_key", h->rp_key, sizeof(h->rp_key));
	fprintf(f, "console_pin=%u\n", h->console_pin);
	fclose(f);
}

static void regist_cb(ChiakiRegistEvent *event, void *user)
{
	(void)user;
	switch(event->type)
	{
		case CHIAKI_REGIST_EVENT_TYPE_FINISHED_SUCCESS:
			save_host(event->registered_host);
			logf_("regist: OK, %s \"%.*s\" saved to " CHIAKIPS4_HOSTS, g_host_addr,
				(int)sizeof(event->registered_host->server_nickname), event->registered_host->server_nickname);
			g_state = REGIST_OK;
			break;
		case CHIAKI_REGIST_EVENT_TYPE_FINISHED_CANCELED:
			logf_("regist: canceled");
			g_state = REGIST_FAILED;
			break;
		default:
			logf_("regist: FAILED (wrong PIN, PIN expired, or wrong AccountID)");
			g_state = REGIST_FAILED;
			break;
	}
}

// regist.txt: key=value lines. Returns false on a missing or malformed field.
static bool read_request(uint8_t account_id[CHIAKI_PSN_ACCOUNT_ID_SIZE], uint32_t *pin)
{
	FILE *f = fopen(CHIAKIPS4_REGIST_REQ, "r");
	if(!f)
		return false;
	char line[256], account_b64[128] = "";
	long pin_v = -1;
	while(fgets(line, sizeof(line), f))
	{
		line[strcspn(line, "\r\n")] = '\0';
		if(!strncmp(line, "account_id=", 11))
			snprintf(account_b64, sizeof(account_b64), "%s", line + 11);
		else if(!strncmp(line, "pin=", 4))
			pin_v = strtol(line + 4, NULL, 10);
	}
	fclose(f);
	// consumed whatever it holds: a bad request must not be retried every second
	rename(CHIAKIPS4_REGIST_REQ, CHIAKIPS4_DIR "/regist.done");

	size_t n = CHIAKI_PSN_ACCOUNT_ID_SIZE;
	if(chiaki_base64_decode(account_b64, strlen(account_b64), account_id, &n) != CHIAKI_ERR_SUCCESS
		|| n != CHIAKI_PSN_ACCOUNT_ID_SIZE)
	{
		logf_("regist: account_id \"%s\" is not 8 bytes of base64", account_b64);
		return false;
	}
	if(pin_v < 0 || pin_v > 99999999)
	{
		logf_("regist: pin missing or not 8 digits");
		return false;
	}
	*pin = (uint32_t)pin_v;
	return true;
}

void regist_poll(ChiakiLog *log, const char *host_addr, const char *host_name, ChiakiTarget target)
{
	if(g_state == REGIST_RUNNING)
		return;
	uint8_t account_id[CHIAKI_PSN_ACCOUNT_ID_SIZE];
	uint32_t pin;
	if(!read_request(account_id, &pin))
		return;
	if(g_started)
	{
		chiaki_regist_fini(&g_regist);
		g_started = false;
	}

	snprintf(g_host_addr, sizeof(g_host_addr), "%s", host_addr);
	snprintf(g_host_name, sizeof(g_host_name), "%s", host_name);
	ChiakiRegistInfo info;
	memset(&info, 0, sizeof(info));
	info.target = target;
	info.host = g_host_addr;
	info.broadcast = false;
	info.psn_online_id = NULL;
	memcpy(info.psn_account_id, account_id, sizeof(account_id));
	info.pin = pin;
	logf_("regist: %s \"%s\" target=%d, pin %08u", host_addr, host_name, (int)target, pin);
	g_state = REGIST_RUNNING;
	ChiakiErrorCode err = chiaki_regist_start(&g_regist, log, &info, regist_cb, NULL);
	if(err != CHIAKI_ERR_SUCCESS)
	{
		logf_("regist: start failed: %s", chiaki_error_string(err));
		g_state = REGIST_FAILED;
	}
	else
		g_started = true;
}

int regist_list(RegHost *out, int max)
{
	FILE *f = fopen(CHIAKIPS4_HOSTS, "r");
	if(!f)
		return 0;
	int n = 0, cur = -1;
	char line[256];
	while(fgets(line, sizeof(line), f))
	{
		line[strcspn(line, "\r\n")] = '\0';
		if(!strncmp(line, "host_addr=", 10))
		{
			cur = -1;
			for(int i = 0; i < n; i++)
				if(!strcmp(out[i].addr, line + 10))
					cur = i;
			if(cur < 0 && n < max)
			{
				cur = n++;
				memset(&out[cur], 0, sizeof(out[cur]));
				snprintf(out[cur].addr, sizeof(out[cur].addr), "%s", line + 10);
			}
		}
		else if(cur >= 0 && !strncmp(line, "host_name=", 10))
			snprintf(out[cur].name, sizeof(out[cur].name), "%s", line + 10);
		else if(cur >= 0 && !strncmp(line, "target=", 7))
			out[cur].target = atoi(line + 7);
		else if(cur >= 0 && !strncmp(line, "server_mac=", 11) && strcmp(line + 11, "000000000000"))
			snprintf(out[cur].mac, sizeof(out[cur].mac), "%.12s", line + 11);
	}
	fclose(f);
	return n;
}

void regist_reset(void)
{
	if(g_state != REGIST_RUNNING)
		g_state = REGIST_IDLE;
}
