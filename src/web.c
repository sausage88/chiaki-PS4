#include "chiaki/orbis_compat.h" // first: its pthread attr types must precede musl's
#include "web.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <chiaki/thread.h>

#include "psn.h"
#include "regist.h"

void logf_(const char *fmt, ...);

static ChiakiThread g_thread;
static ChiakiMutex g_mutex;
static WebStatus g_status;
static char g_url[64];
static char g_last_msg[256]; // the outcome of the last form (plain text), under the Link button
static int g_msg_kind;       // 0 none, 1 ok, 2 error
enum { BAD_NONE, BAD_LINK, BAD_PIN };
static int g_bad;            // 06.06: the field the error is about, outlined in red
static char g_last_pin[16];  // 06.03/06.05: what was typed, kept in the form after a failure
static char g_last_redirect[2048];
static bool g_signin_only;   // 06.13: the PSN sign-in alone (for play over the internet), no PIN

const char *web_url(void)
{
	return g_url;
}

void web_set_status(const WebStatus *st)
{
	chiaki_mutex_lock(&g_mutex);
	g_status = *st;
	chiaki_mutex_unlock(&g_mutex);
}

static void url_decode(char *s)
{
	char *o = s;
	for(; *s; s++)
	{
		if(*s == '+')
			*o++ = ' ';
		else if(*s == '%' && isxdigit((unsigned char)s[1]) && isxdigit((unsigned char)s[2]))
		{
			char h[3] = { s[1], s[2], 0 };
			*o++ = (char)strtol(h, NULL, 16);
			s += 2;
		}
		else
			*o++ = *s;
	}
	*o = '\0';
}

// key=value out of an urlencoded form, decoded
static void form_get(const char *form, const char *key, char *out, size_t size)
{
	out[0] = '\0';
	size_t kl = strlen(key);
	for(const char *p = form; p && *p;)
	{
		if(!strncmp(p, key, kl) && p[kl] == '=')
		{
			p += kl + 1;
			size_t n = strcspn(p, "&");
			if(n >= size)
				n = size - 1;
			memcpy(out, p, n);
			out[n] = '\0';
			url_decode(out);
			return;
		}
		p = strchr(p, '&');
		if(p)
			p++;
	}
}

static void html_escape(const char *in, char *out, size_t size)
{
	size_t o = 0;
	for(; *in && o + 7 < size; in++)
	{
		const char *e = *in == '<' ? "&lt;" : *in == '>' ? "&gt;" : *in == '&' ? "&amp;" : *in == '"' ? "&quot;" : NULL;
		if(e)
		{
			strcpy(out + o, e);
			o += strlen(e);
		}
		else
			out[o++] = *in;
	}
	out[o] = '\0';
}

// OpenOrbis' string.h hides strcasestr; headers are short, a case-insensitive scan does
static const char *find_ci(const char *hay, const char *needle)
{
	size_t n = strlen(needle);
	for(; *hay; hay++)
		if(!strncasecmp(hay, needle, n))
			return hay;
	return NULL;
}

static void send_all(int s, const char *p, size_t n)
{
	while(n)
	{
		ssize_t w = send(s, p, n, 0);
		if(w <= 0)
			return;
		p += w;
		n -= (size_t)w;
	}
}

static void reply(int s, const char *status, const char *type, const char *body)
{
	char hdr[256];
	int n = snprintf(hdr, sizeof(hdr),
		"HTTP/1.1 %s\r\nContent-Type: %s; charset=utf-8\r\nContent-Length: %zu\r\nCache-Control: no-store\r\n"
		"Connection: close\r\n\r\n", status, type, strlen(body));
	send_all(s, hdr, (size_t)n);
	send_all(s, body, strlen(body));
}

// The state line under the Link button (also served alone at /status for the page's script).
static void state_text(char *out, size_t size, int *bad)
{
	WebStatus st;
	int kind;
	char msg[256];
	chiaki_mutex_lock(&g_mutex);
	st = g_status;
	kind = g_msg_kind;
	*bad = g_bad;
	snprintf(msg, sizeof(msg), "%s", g_last_msg);
	chiaki_mutex_unlock(&g_mutex);
	const char *state;
	char buf[160];
	if(g_signin_only)
		state = psn_remote_ready() ? "Ready for play over the internet." : "";
	else if(st.streaming)
		state = "Playing.";
	else if(st.regist == REGIST_RUNNING)
		state = "Linking...";
	else if(st.regist == REGIST_OK && st.ps5_linked)
	{
		snprintf(buf, sizeof(buf), "Linked: %s is ready to play. Pick it on the TV.", st.ps5_name);
		state = buf;
	}
	else if(st.regist == REGIST_FAILED)
	{
		// the sign-in went through, so it is the PIN
		state = "The PIN didn't work. Get a new PIN on the PS5.";
		*bad = BAD_PIN;
		kind = 0;
	}
	else if(st.ps5_name[0])
	{
		snprintf(buf, sizeof(buf), "%s found%s.", st.ps5_name, st.ps5_linked ? ", already linked" : ", not linked yet");
		state = buf;
	}
	else
		state = "Looking for your PS5 on the network...";
	// the form's own outcome first (sign-in errors), then the console's state
	char esc[512];
	html_escape(msg, esc, sizeof(esc));
	char st_esc[320];
	html_escape(state, st_esc, sizeof(st_esc));
	if(kind)
		snprintf(out, size, "<div class=%s>%s</div><div>%s</div>", kind == 1 ? "ok" : "err", esc, st_esc);
	else
		snprintf(out, size, "<div>%s</div>", st_esc);
}

static void page(int s)
{
	char account[32];
	bool signed_in = psn_account_id(account, sizeof(account));
	char state[1024], redirect[2400], pin[32];
	int bad;
	state_text(state, sizeof(state), &bad);
	chiaki_mutex_lock(&g_mutex);
	html_escape(g_last_redirect, redirect, sizeof(redirect));
	snprintf(pin, sizeof(pin), "%s", g_last_pin);
	chiaki_mutex_unlock(&g_mutex);

	// 06.13: the sign-in alone: no PS5 steps, no PIN
	const char *head = g_signin_only ? "Sign in to PSN" : "Link your PS5";
	const char *steps = g_signin_only
		? "<li>Sign in to PSN with the account that owns the PS5. Sony then opens an empty &quot;redirect&quot; page: "
		  "copy its address and paste it below. It works for about a minute.</li>"
		  "<li>Press Sign in. Then you can play over the internet, away from home too.</li>"
		: "<li>%s</li>"
		  "<li>On the PS5: Settings &gt; System &gt; Remote Play &gt; <b>Link Device</b>. It shows a PIN.</li>"
		  "<li>Type the PIN below and press Link.</li>";
	char steps_buf[1024];
	snprintf(steps_buf, sizeof(steps_buf), steps, signed_in
		? "<span class=ok>Signed in to PSN.</span> To use another account, sign in again and paste the new address; "
		  "otherwise leave the address empty."
		: "Sign in to PSN with the account that owns the PS5. Sony then opens an empty &quot;redirect&quot; page: "
		  "copy its address and paste it below. It works for about a minute.");
	char pin_input[512] = "";
	if(!g_signin_only)
		snprintf(pin_input, sizeof(pin_input), "<input id=pin name=pin class='%s' inputmode=numeric pattern='[0-9 ]*' "
			"placeholder='PIN from the PS5 (8 digits)' autocomplete=off value='%s'>", bad == BAD_PIN ? "bad" : "", pin);
	static char body[16384];
	snprintf(body, sizeof(body),
		"<!doctype html><html lang=en><head><meta charset=utf-8>"
		"<meta name=viewport content='width=device-width,initial-scale=1'>"
		"<title>chiaki PS4</title><style>"
		"body{font:17px -apple-system,system-ui,sans-serif;margin:0;padding:20px;background:#0d1117;color:#e6edf3}"
		"h1{font-size:22px;margin:0 0 4px}.sub{color:#8b949e;margin-bottom:20px}"
		".card{background:#161b22;border:1px solid #30363d;border-radius:12px;padding:16px;margin-bottom:16px}"
		".ok{color:#3fb950}.err{color:#f85149}ol{padding-left:20px;margin:8px 0}li{margin:8px 0}"
		"a.btn,button{display:block;width:100%%;box-sizing:border-box;padding:14px;border-radius:10px;border:0;"
		"background:#1f6feb;color:#fff;font-size:17px;text-align:center;text-decoration:none;margin:10px 0}"
		"textarea,input{width:100%%;box-sizing:border-box;padding:12px;border-radius:8px;border:1px solid #30363d;"
		"background:#0d1117;color:#e6edf3;font-size:16px;margin:6px 0}textarea{height:84px}"
		"#state div{margin:4px 0}.bad{border:2px solid #f85149}"
		"</style></head><body>"
		"<h1>chiaki PS4</h1><div class=sub>PS5 Remote Play on your PS4</div>"
		"<div class=card><b>%s</b><ol>%s</ol>"
		"<form method=post action=/link>"
		"<a class=btn target=_blank href='LOGIN'>%s</a>"
		"<textarea id=link name=redirect class='%s' placeholder='Address of the &quot;redirect&quot; page "
		"(https://remoteplay.dl.playstation.net/...)'>%s</textarea>"
		"%s"
		"<button type=submit>%s</button></form>"
		"<div id=state>%s</div></div>"
		"<div class=sub>Your PSN account never signs in on the PS4: the app keeps only a Remote Play token, "
		"as chiaki does on a computer. The console's own DNS settings stay as they are.</div>"
		"<script>setInterval(function(){fetch('/status').then(function(r){return r.json()})"
		".then(function(j){document.getElementById('state').innerHTML=j.html;"
		"document.getElementById('link').className=j.bad==1?'bad':'';"
		"var p=document.getElementById('pin');if(p)p.className=j.bad==2?'bad':''}).catch(function(){})},2000)</script>"
		"</body></html>",
		head, steps_buf, (signed_in && !g_signin_only) ? "Sign in with another account" : "Sign in to PSN",
		bad == BAD_LINK ? "bad" : "", redirect, pin_input, g_signin_only ? "Sign in" : "Link", state);
	// the login URL is long: splice it in for the LOGIN marker
	static char out[20480];
	const char *login = psn_login_url();
	char *o = out;
	for(const char *p = body; *p && (size_t)(o - out) < sizeof(out) - strlen(login) - 1;)
	{
		if(!strncmp(p, "LOGIN", 5))
		{
			o += sprintf(o, "%s", login);
			p += 5;
		}
		else
			*o++ = *p++;
	}
	*o = '\0';
	reply(s, "200 OK", "text/html", out);
}

static void set_msg(int kind, const char *text, int bad)
{
	chiaki_mutex_lock(&g_mutex);
	g_msg_kind = kind;
	g_bad = bad;
	snprintf(g_last_msg, sizeof(g_last_msg), "%s", text);
	chiaki_mutex_unlock(&g_mutex);
}

static void link_form(int s, const char *form)
{
	static char redirect[2048];
	char pin[32], digits[16] = "";
	form_get(form, "redirect", redirect, sizeof(redirect));
	form_get(form, "pin", pin, sizeof(pin));
	size_t nd = 0;
	for(const char *p = pin; *p && nd < 8; p++)
		if(isdigit((unsigned char)*p))
			digits[nd++] = *p;
	digits[nd] = '\0';
	// 06.05: what was typed stays in the form until it worked
	chiaki_mutex_lock(&g_mutex);
	snprintf(g_last_pin, sizeof(g_last_pin), "%s", digits);
	snprintf(g_last_redirect, sizeof(g_last_redirect), "%s", redirect);
	chiaki_mutex_unlock(&g_mutex);

	char account[32], err[256] = "";
	bool have = false;
	if(redirect[0])
	{
		logf_("web: sign-in with a %zu-char redirect address", strlen(redirect));
		bool code_bad = false;
		have = psn_sign_in(redirect, account, sizeof(account), err, sizeof(err), &code_bad);
		if(!have && code_bad)
			set_msg(2, "The link has expired. Sign in again to get a new one.", BAD_LINK);
		else if(!have)
			set_msg(2, err, BAD_NONE);
	}
	else
	{
		have = !g_signin_only && psn_account_id(account, sizeof(account));
		if(!have)
			set_msg(2, "Sign in to PSN and paste the link of the redirect page.", BAD_LINK);
	}
	if(have && g_signin_only)
	{
		set_msg(1, "Signed in to PSN. You can close this page.", BAD_NONE);
		chiaki_mutex_lock(&g_mutex);
		g_last_redirect[0] = '\0';
		chiaki_mutex_unlock(&g_mutex);
	}
	else if(have && nd != 8)
		set_msg(1, "Signed in to PSN. Now type the 8-digit PIN from the PS5.", BAD_PIN);
	else if(have)
	{
		FILE *f = fopen(CHIAKIPS4_REGIST_REQ, "w");
		if(f)
		{
			fprintf(f, "account_id=%s\npin=%s\n", account, digits);
			fclose(f);
			set_msg(1, "Signed in. Linking with the PS5...", BAD_NONE);
			logf_("web: regist request written (pin %s)", digits);
			// the code is spent: clear the link; the PIN stays until it worked
			chiaki_mutex_lock(&g_mutex);
			g_last_redirect[0] = '\0';
			chiaki_mutex_unlock(&g_mutex);
		}
		else
			set_msg(2, "Could not write the link request.", BAD_NONE);
	}
	// back to the page (POST -> redirect -> GET, so a reload does not send the form again)
	const char *r = "HTTP/1.1 303 See Other\r\nLocation: /\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
	send_all(s, r, strlen(r));
}

static void handle(int s)
{
	static char req[16384];
	struct timeval tv = { .tv_sec = 5 };
	setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	size_t n = 0;
	// read the headers, then as much body as Content-Length says
	while(n < sizeof(req) - 1)
	{
		ssize_t r = recv(s, req + n, sizeof(req) - 1 - n, 0);
		if(r <= 0)
			break;
		n += (size_t)r;
		req[n] = '\0';
		char *end = strstr(req, "\r\n\r\n");
		if(end)
		{
			const char *cl = find_ci(req, "Content-Length:");
			size_t want = cl ? (size_t)atol(cl + 15) : 0;
			if(n >= (size_t)(end + 4 - req) + want)
				break;
		}
	}
	req[n] = '\0';
	if(!strncmp(req, "POST /link", 10))
	{
		char *body = strstr(req, "\r\n\r\n");
		link_form(s, body ? body + 4 : "");
	}
	else if(!strncmp(req, "GET / ", 6) || !strncmp(req, "GET /?", 6))
		page(s);
	else if(!strncmp(req, "GET /status", 11))
	{
		char st[1024], json[2300];
		int bad;
		state_text(st, sizeof(st), &bad);
		size_t o = (size_t)snprintf(json, sizeof(json), "{\"bad\":%d,\"html\":\"", bad);
		for(const char *p = st; *p && o + 8 < sizeof(json); p++)
		{
			if(*p == '"' || *p == '\\')
				json[o++] = '\\';
			json[o++] = *p;
		}
		snprintf(json + o, sizeof(json) - o, "\"}");
		reply(s, "200 OK", "application/json", json);
	}
	else
		reply(s, "404 Not Found", "text/plain", "not found");
}

static volatile bool g_stop;
static bool g_running;
static int g_listen = -1;

static void *web_thread(void *user)
{
	(void)user;
	// 06.07: select with a timeout, so web_stop is noticed within half a second
	while(!g_stop)
	{
		fd_set rd;
		FD_ZERO(&rd);
		FD_SET(g_listen, &rd);
		struct timeval tv = { .tv_sec = 0, .tv_usec = 500000 };
		if(select(g_listen + 1, &rd, NULL, NULL, &tv) <= 0)
			continue;
		int s = accept(g_listen, NULL, NULL);
		if(s < 0)
			continue;
		handle(s);
		close(s);
	}
	return NULL;
}

bool web_start(bool signin_only)
{
	g_signin_only = signin_only;
	static bool mutex_ok;
	if(!mutex_ok)
		mutex_ok = chiaki_mutex_init(&g_mutex, false) == CHIAKI_ERR_SUCCESS;
	if(g_running)
		return true;
	int ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	int one = 1;
	setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	struct sockaddr_in a = { .sin_len = sizeof(a), .sin_family = AF_INET, .sin_port = htons(WEB_PORT) };
	if(ls < 0 || bind(ls, (struct sockaddr *)&a, sizeof(a)) < 0 || listen(ls, 4) < 0)
	{
		logf_("web: cannot listen on %d", WEB_PORT);
		if(ls >= 0)
			close(ls);
		return false;
	}
	struct ifaddrs *ifa;
	char ip[INET_ADDRSTRLEN] = "?";
	if(chiakips4_getifaddrs(&ifa) == 0)
	{
		inet_ntop(AF_INET, &((struct sockaddr_in *)ifa->ifa_addr)->sin_addr, ip, sizeof(ip));
		chiakips4_freeifaddrs(ifa);
	}
	snprintf(g_url, sizeof(g_url), "http://%s:%d/", ip, WEB_PORT);
	g_listen = ls;
	g_stop = false;
	// a fresh page for each linking
	chiaki_mutex_lock(&g_mutex);
	g_last_msg[0] = g_last_pin[0] = g_last_redirect[0] = '\0';
	g_msg_kind = 0;
	g_bad = BAD_NONE;
	chiaki_mutex_unlock(&g_mutex);
	if(chiaki_thread_create(&g_thread, web_thread, NULL) != CHIAKI_ERR_SUCCESS)
	{
		close(ls);
		g_listen = -1;
		return false;
	}
	g_running = true;
	logf_("web: up at %s", g_url);
	return true;
}

void web_stop(void)
{
	if(!g_running)
		return;
	g_stop = true;
	chiaki_thread_join(&g_thread, NULL);
	close(g_listen);
	g_listen = -1;
	g_running = false;
	logf_("web: down");
}
