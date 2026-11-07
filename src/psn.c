#include "psn.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <curl/curl.h>
#include <json-c/json.h>

#include <chiaki/base64.h>
#include <arpa/inet.h> // INET6_ADDRSTRLEN for holepunch.h
#include <chiaki/remote/holepunch.h>

void logf_(const char *fmt, ...);

// chiaki-ng gui/include/psnaccountid.h
#define PSN_CLIENT_ID     "ba495a24-818c-472b-b12d-ff231c1b5745"
#define PSN_CLIENT_SECRET "mvaiZkRsAsI1IBkY"
#define PSN_TOKEN_URL     "https://auth.api.sonyentertainmentnetwork.com/2.0/oauth/token"
#define PSN_SCOPE         "psn:clientapp%20referenceDataService:countryConfig.read%20pushNotification:webSocket.desktop.connect%20sessionManager:remotePlaySession.system.update" // form-encoded
#define PSN_CA_BUNDLE     "/app0/cacert.pem" // the Mozilla roots macOS ships (assets/cacert.pem)

// 06.13: chiaki-ng's psnLoginUrl() adds a client device id (duid=); without it the token works for the device
// list but Sony's push websocket, which holepunch needs, answers 403. One per run; kept in psn.txt.
static char g_duid[CHIAKI_DUID_STR_SIZE + 1];

const char *psn_login_url(void)
{
	static char url[1024];
	if(!g_duid[0])
	{
		size_t n = sizeof(g_duid);
		if(chiaki_holepunch_generate_client_device_uid(g_duid, &n) != CHIAKI_ERR_SUCCESS)
			g_duid[0] = '\0';
	}
	snprintf(url, sizeof(url), "https://auth.api.sonyentertainmentnetwork.com/2.0/oauth/authorize?service_entity=urn:service-entity:psn"
		"&response_type=code&client_id=" PSN_CLIENT_ID "&redirect_uri=" PSN_REDIRECT_URL
		"&scope=psn:clientapp%%20referenceDataService:countryConfig.read%%20pushNotification:webSocket.desktop.connect"
		"%%20sessionManager:remotePlaySession.system.update&request_locale=en_US&ui=pr&service_logo=ps"
		"&layout_type=popup&smcid=remoteplay&prompt=always&PlatformPrivacyWs1=minimal&duid=%s&", g_duid);
	return url;
}

typedef struct
{
	char *data;
	size_t size;
} Buf;

static size_t on_data(char *p, size_t size, size_t n, void *user)
{
	Buf *b = user;
	size_t add = size * n;
	char *d = realloc(b->data, b->size + add + 1);
	if(!d)
		return 0;
	memcpy(d + b->size, p, add);
	b->data = d;
	b->size += add;
	d[b->size] = '\0';
	return add;
}

// One request with the client's basic auth. post: form body or NULL for GET. Returns the HTTP status (0: no reply).
static long request(const char *url, const char *post, Buf *out, char *err, size_t err_size)
{
	static bool inited;
	if(!inited)
	{
		curl_global_init(CURL_GLOBAL_DEFAULT);
		inited = true;
	}
	CURL *c = curl_easy_init();
	if(!c)
	{
		snprintf(err, err_size, "curl_easy_init failed");
		return 0;
	}
	char curl_err[CURL_ERROR_SIZE] = "";
	curl_easy_setopt(c, CURLOPT_URL, url);
	curl_easy_setopt(c, CURLOPT_USERPWD, PSN_CLIENT_ID ":" PSN_CLIENT_SECRET);
	curl_easy_setopt(c, CURLOPT_HTTPAUTH, CURLAUTH_BASIC);
	curl_easy_setopt(c, CURLOPT_CAINFO, PSN_CA_BUNDLE);
	curl_easy_setopt(c, CURLOPT_TIMEOUT, 20L);
	curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(c, CURLOPT_ERRORBUFFER, curl_err);
	curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_data);
	curl_easy_setopt(c, CURLOPT_WRITEDATA, out);
	struct curl_slist *hdr = NULL;
	if(post)
	{
		hdr = curl_slist_append(hdr, "Content-Type: application/x-www-form-urlencoded");
		curl_easy_setopt(c, CURLOPT_HTTPHEADER, hdr);
		curl_easy_setopt(c, CURLOPT_POSTFIELDS, post);
	}
	CURLcode r = curl_easy_perform(c);
	long status = 0;
	if(r == CURLE_OK)
		curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
	else
	{
		snprintf(err, err_size, "%s: %s", curl_easy_strerror(r), curl_err);
		logf_("psn: %s: %s", url, err);
	}
	curl_slist_free_all(hdr);
	curl_easy_cleanup(c);
	return status;
}

// code=... out of the redirect address (or the bare code)
static bool extract_code(const char *s, char *code, size_t size)
{
	const char *p = strstr(s, "code=");
	p = p ? p + 5 : s;
	size_t n = strcspn(p, "&# \r\n\t");
	if(n == 0 || n >= size)
		return false;
	memcpy(code, p, n);
	code[n] = '\0';
	return true;
}

static const char *json_str(struct json_object *o, const char *key)
{
	struct json_object *v;
	return json_object_object_get_ex(o, key, &v) ? json_object_get_string(v) : NULL;
}

static bool save(const char *account, const char *refresh, const char *access, long long expires, const char *duid)
{
	FILE *f = fopen(CHIAKIPS4_PSN_FILE, "w");
	if(!f)
		return false;
	fprintf(f, "account_id=%s\nrefresh_token=%s\naccess_token=%s\naccess_expires=%lld\nduid=%s\n", account, refresh, access,
		expires, duid);
	fclose(f);
	return true;
}

typedef struct
{
	char account[32];
	char refresh[1024];
	char access[1024];
	long long expires;
	char duid[CHIAKI_DUID_STR_SIZE + 1]; // 06.13: "" for a sign-in from before (no internet play)
} Saved;

static bool load(Saved *sv)
{
	memset(sv, 0, sizeof(*sv));
	FILE *f = fopen(CHIAKIPS4_PSN_FILE, "r");
	if(!f)
		return false;
	char line[2048];
	while(fgets(line, sizeof(line), f))
	{
		line[strcspn(line, "\r\n")] = '\0';
		if(!strncmp(line, "account_id=", 11))
			snprintf(sv->account, sizeof(sv->account), "%s", line + 11);
		else if(!strncmp(line, "refresh_token=", 14))
			snprintf(sv->refresh, sizeof(sv->refresh), "%s", line + 14);
		else if(!strncmp(line, "access_token=", 13))
			snprintf(sv->access, sizeof(sv->access), "%s", line + 13);
		else if(!strncmp(line, "access_expires=", 15))
			sv->expires = strtoll(line + 15, NULL, 10);
		else if(!strncmp(line, "duid=", 5))
			snprintf(sv->duid, sizeof(sv->duid), "%s", line + 5);
	}
	fclose(f);
	return sv->account[0] != '\0';
}

bool psn_sign_in(const char *redirect, char *account_b64, size_t account_size, char *err, size_t err_size,
	bool *code_bad)
{
	char code[256];
	*code_bad = false;
	if(!extract_code(redirect, code, sizeof(code)))
	{
		snprintf(err, err_size, "no code= in the address");
		*code_bad = true;
		return false;
	}
	char body[1024];
	snprintf(body, sizeof(body), "grant_type=authorization_code&code=%s&scope=%s&redirect_uri=%s&", code, PSN_SCOPE,
		PSN_REDIRECT_URL);
	Buf tok = { 0 };
	long st = request(PSN_TOKEN_URL, body, &tok, err, err_size);
	logf_("psn: token request: HTTP %ld", st);
	if(st != 200)
	{
		// 400 invalid_grant: the code expired (about a minute) or was used already
		*code_bad = st == 400 || (tok.data && strstr(tok.data, "invalid_grant"));
		if(st)
			snprintf(err, err_size, "Sony said HTTP %ld: %.200s", st, tok.data ? tok.data : "");
		free(tok.data);
		return false;
	}
	struct json_object *tj = json_tokener_parse(tok.data);
	free(tok.data);
	const char *access = tj ? json_str(tj, "access_token") : NULL;
	const char *refresh = tj ? json_str(tj, "refresh_token") : NULL;
	struct json_object *exp_o;
	long expires_in = (tj && json_object_object_get_ex(tj, "expires_in", &exp_o)) ? json_object_get_int(exp_o) : 0;
	if(!access || !refresh)
	{
		snprintf(err, err_size, "no tokens in Sony's answer");
		json_object_put(tj);
		return false;
	}

	char url[1024];
	snprintf(url, sizeof(url), PSN_TOKEN_URL "/%s", access);
	Buf acc = { 0 };
	st = request(url, NULL, &acc, err, err_size);
	logf_("psn: account request: HTTP %ld", st);
	struct json_object *aj = st == 200 ? json_tokener_parse(acc.data) : NULL;
	free(acc.data);
	const char *user_id = aj ? json_str(aj, "user_id") : NULL;
	if(!user_id)
	{
		if(st)
			snprintf(err, err_size, "no user_id (HTTP %ld)", st);
		json_object_put(aj);
		json_object_put(tj);
		return false;
	}
	// chiaki-ng: the AccountID is the user id as 8 little-endian bytes, base64
	uint64_t id = strtoull(user_id, NULL, 10);
	uint8_t le[8];
	for(int i = 0; i < 8; i++)
		le[i] = (uint8_t)(id >> (8 * i));
	chiaki_base64_encode(le, sizeof(le), account_b64, account_size);
	logf_("psn: signed in, AccountID %s", account_b64);

	save(account_b64, refresh, access, (long long)time(NULL) + expires_in, g_duid);
	json_object_put(aj);
	json_object_put(tj);
	return true;
}

bool psn_account_id(char *account_b64, size_t size)
{
	Saved sv;
	if(!load(&sv))
		return false;
	snprintf(account_b64, size, "%s", sv.account);
	return true;
}

bool psn_remote_ready(void)
{
	Saved sv;
	return load(&sv) && sv.refresh[0] && sv.duid[0];
}

bool psn_access_token(char *out, size_t size, char *err, size_t err_size, bool *signed_out)
{
	*signed_out = false;
	Saved sv;
	if(!load(&sv) || !sv.refresh[0])
	{
		snprintf(err, err_size, "not signed in to PSN");
		*signed_out = true;
		return false;
	}
	// chiaki-ng refreshes a minute before the expiry
	if(sv.access[0] && (long long)time(NULL) + 60 < sv.expires)
	{
		snprintf(out, size, "%s", sv.access);
		return true;
	}
	char body[2048];
	snprintf(body, sizeof(body), "grant_type=refresh_token&refresh_token=%s&scope=%s&redirect_uri=%s&", sv.refresh, PSN_SCOPE,
		PSN_REDIRECT_URL);
	Buf tok = { 0 };
	long st = request(PSN_TOKEN_URL, body, &tok, err, err_size);
	logf_("psn: token refresh: HTTP %ld", st);
	if(st != 200)
	{
		// 400 invalid_grant: the refresh token expired or was revoked: sign in again
		*signed_out = st == 400 || st == 401 || (tok.data && strstr(tok.data, "invalid_grant"));
		if(st)
			snprintf(err, err_size, "Sony said HTTP %ld: %.200s", st, tok.data ? tok.data : "");
		free(tok.data);
		return false;
	}
	struct json_object *tj = json_tokener_parse(tok.data);
	free(tok.data);
	const char *access = tj ? json_str(tj, "access_token") : NULL;
	const char *refresh = tj ? json_str(tj, "refresh_token") : NULL;
	struct json_object *exp_o;
	long expires_in = (tj && json_object_object_get_ex(tj, "expires_in", &exp_o)) ? json_object_get_int(exp_o) : 0;
	if(!access)
	{
		snprintf(err, err_size, "no access token in Sony's answer");
		json_object_put(tj);
		return false;
	}
	save(sv.account, refresh ? refresh : sv.refresh, access, (long long)time(NULL) + expires_in, sv.duid);
	snprintf(out, size, "%s", access);
	json_object_put(tj);
	return true;
}
