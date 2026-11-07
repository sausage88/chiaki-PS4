#include "remote.h"

#include <stdio.h>
#include <string.h>

#include <chiaki/thread.h>

#include "psn.h"

void logf_(const char *fmt, ...);

static ChiakiLog *g_log;
static ChiakiMutex g_mutex;
static ChiakiThread g_thread;
static bool g_thread_live; // joined before the next job
static volatile RemoteState g_state = REMOTE_IDLE;
static volatile bool g_cancel;
static char g_step[96], g_error[160];
static RemoteDevice g_devices[REMOTE_MAX_DEVICES];
static int g_ndevices;
static RemoteDevice g_target;
static ChiakiHolepunchSession g_session; // the job's; REMOTE_READY: waiting for remote_take_session
static bool g_listing;                   // the job is a refresh, not a connect

static void set_step(const char *s)
{
	chiaki_mutex_lock(&g_mutex);
	snprintf(g_step, sizeof(g_step), "%s", s);
	chiaki_mutex_unlock(&g_mutex);
	logf_("remote: %s", s);
}

static void fail(const char *why)
{
	chiaki_mutex_lock(&g_mutex);
	snprintf(g_error, sizeof(g_error), "%s", why);
	chiaki_mutex_unlock(&g_mutex);
	logf_("remote: failed: %s", why);
	g_state = REMOTE_FAILED;
}

void remote_init(ChiakiLog *log)
{
	g_log = log;
	chiaki_mutex_init(&g_mutex, false);
}

bool remote_signed_in(void)
{
	char acc[32];
	return psn_account_id(acc, sizeof(acc));
}

static bool token(char *out, size_t size)
{
	char err[256] = "";
	bool signed_out = false;
	if(psn_access_token(out, size, err, sizeof(err), &signed_out))
		return true;
	logf_("remote: token: %s", err);
	fail(signed_out ? "PSN sign-in expired. Link the console again from the list to sign in."
	                : "Could not reach PSN. Is this PS4 online?");
	return false;
}

static void *list_job(void *arg)
{
	(void)arg;
	char tok[1024];
	if(!token(tok, sizeof(tok)))
		return NULL;
	ChiakiHolepunchDeviceInfo *devs = NULL;
	size_t n = 0;
	ChiakiErrorCode err = chiaki_holepunch_list_devices(tok, CHIAKI_HOLEPUNCH_CONSOLE_TYPE_PS5, &devs, &n, g_log);
	if(err != CHIAKI_ERR_SUCCESS)
	{
		logf_("remote: list_devices: %s", chiaki_error_string(err));
		fail("Could not get your consoles from PSN.");
		return NULL;
	}
	chiaki_mutex_lock(&g_mutex);
	g_ndevices = 0;
	for(size_t i = 0; i < n && g_ndevices < REMOTE_MAX_DEVICES; i++)
	{
		RemoteDevice *d = &g_devices[g_ndevices++];
		snprintf(d->name, sizeof(d->name), "%.*s", (int)sizeof(devs[i].device_name), devs[i].device_name);
		memcpy(d->duid, devs[i].device_uid, sizeof(d->duid));
		d->enabled = devs[i].remoteplay_enabled;
		logf_("remote: PSN device \"%s\" remote play %s", d->name, d->enabled ? "on" : "off");
	}
	chiaki_mutex_unlock(&g_mutex);
	if(devs)
		chiaki_holepunch_free_device_list(&devs);
	logf_("remote: %d PS5(s) on PSN", g_ndevices);
	g_state = REMOTE_IDLE;
	return NULL;
}

// chiaki-ng's StreamSession::InitiatePsnConnection + ConnectPsnConnection
static void *connect_job(void *arg)
{
	(void)arg;
	char tok[1024];
	set_step("Signing in to PSN...");
	if(!token(tok, sizeof(tok)))
		return NULL;
	ChiakiHolepunchSession s = chiaki_holepunch_session_init(tok, g_log);
	if(!s)
	{
		fail("Could not start a PSN session.");
		return NULL;
	}
	chiaki_mutex_lock(&g_mutex);
	g_session = s;
	chiaki_mutex_unlock(&g_mutex);
	ChiakiErrorCode err;
	const char *why = NULL;
	set_step("Asking the router for a port...");
	if((err = chiaki_holepunch_upnp_discover(s)) != CHIAKI_ERR_SUCCESS)
		why = "UPnP discovery failed.";
	if(!why && !g_cancel)
	{
		set_step("Creating the session on PSN...");
		if((err = chiaki_holepunch_session_create(s)) != CHIAKI_ERR_SUCCESS)
			why = "PSN did not create the session.";
	}
	if(!why && !g_cancel && (err = holepunch_session_create_offer(s)) != CHIAKI_ERR_SUCCESS)
		why = "Could not prepare the connection.";
	if(!why && !g_cancel)
	{
		set_step("Waking up the console through PSN...");
		if((err = chiaki_holepunch_session_start(s, g_target.duid, CHIAKI_HOLEPUNCH_CONSOLE_TYPE_PS5)) != CHIAKI_ERR_SUCCESS)
			why = "The console did not answer through PSN. Is it on or in rest mode, with Remote Play enabled?";
	}
	if(!why && !g_cancel)
	{
		set_step("Opening a path through the network...");
		if((err = chiaki_holepunch_session_punch_hole(s, CHIAKI_HOLEPUNCH_PORT_TYPE_CTRL)) != CHIAKI_ERR_SUCCESS)
			why = "Could not get through the network (NAT) to the console.";
	}
	if(g_cancel || why)
	{
		if(why)
			logf_("remote: %s (%s)", why, chiaki_error_string(err));
		chiaki_mutex_lock(&g_mutex);
		g_session = NULL;
		chiaki_mutex_unlock(&g_mutex);
		chiaki_holepunch_session_fini(s);
		if(g_cancel)
		{
			logf_("remote: cancelled");
			g_state = REMOTE_IDLE;
		}
		else
			fail(why);
		return NULL;
	}
	set_step("Connected through PSN");
	g_state = REMOTE_READY;
	return NULL;
}

static bool start_job(void *(*fn)(void *), bool listing)
{
	if(g_state == REMOTE_BUSY || g_state == REMOTE_READY)
		return false;
	if(g_thread_live)
	{
		chiaki_thread_join(&g_thread, NULL);
		g_thread_live = false;
	}
	g_cancel = false;
	g_listing = listing;
	g_error[0] = '\0';
	g_state = REMOTE_BUSY;
	if(chiaki_thread_create(&g_thread, fn, NULL) != CHIAKI_ERR_SUCCESS)
	{
		fail("Could not start a thread.");
		return false;
	}
	g_thread_live = true;
	return true;
}

void remote_refresh(void)
{
	if(!remote_signed_in())
		return;
	start_job(list_job, true);
}

int remote_devices(RemoteDevice *out, int max)
{
	chiaki_mutex_lock(&g_mutex);
	int n = g_ndevices < max ? g_ndevices : max;
	memcpy(out, g_devices, sizeof(RemoteDevice) * (size_t)n);
	chiaki_mutex_unlock(&g_mutex);
	return n;
}

bool remote_connect(const RemoteDevice *dev)
{
	g_target = *dev;
	logf_("remote: connect \"%s\"", dev->name);
	return start_job(connect_job, false);
}

void remote_cancel(void)
{
	if(g_state != REMOTE_BUSY || g_listing)
		return;
	g_cancel = true;
	chiaki_mutex_lock(&g_mutex);
	if(g_session)
		chiaki_holepunch_main_thread_cancel(g_session, true);
	chiaki_mutex_unlock(&g_mutex);
}

RemoteState remote_state(void)
{
	// a failed refresh is not worth a screen: it is logged and the list stays as it was
	if(g_state == REMOTE_FAILED && g_listing)
		g_state = REMOTE_IDLE;
	return g_state;
}

const char *remote_step(void) { return g_step; }
const char *remote_error(void) { return g_error; }

ChiakiHolepunchSession remote_take_session(void)
{
	if(g_state != REMOTE_READY)
		return NULL;
	chiaki_mutex_lock(&g_mutex);
	ChiakiHolepunchSession s = g_session;
	g_session = NULL;
	chiaki_mutex_unlock(&g_mutex);
	g_state = REMOTE_IDLE;
	return s;
}
