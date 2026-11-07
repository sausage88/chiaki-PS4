#include "psn.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <curl/curl.h>
#include <json-c/json.h>

#include <chiaki/base64.h>

void logf_(const char *fmt, ...);

// chiaki-ng gui/include/psnaccountid.h
#define PSN_CLIENT_ID     "ba495a24-818c-472b-b12d-ff231c1b5745"
#define PSN_CLIENT_SECRET "mvaiZkRsAsI1IBkY"
#define PSN_TOKEN_URL     "https://auth.api.sonyentertainmentnetwork.com/2.0/oauth/token"
#define PSN_SCOPE         "psn:clientapp%20referenceDataService:countryConfig.read%20pushNotification:webSocket.desktop.connect%20sessionManager:remotePlaySession.system.update" // form-encoded
#define PSN_CA_BUNDLE     "/app0/cacert.pem" // the Mozilla roots macOS ships (assets/cacert.pem)

const char *psn_login_url(void)
{
	return "https://auth.api.sonyentertainmentnetwork.com/2.0/oauth/authorize?service_entity=urn:service-entity:psn"
		"&response_type=code&client_id=" PSN_CLIENT_ID "&redirect_uri=" PSN_REDIRECT_URL
		"&scope=psn:clientapp%20referenceDataService:countryConfig.read%20pushNotification:webSocket.desktop.connect"
		"%20sessionManager:remotePlaySession.system.update&request_locale=en_US&ui=pr&service_logo=ps"
		"&layout_type=popup&smcid=remoteplay&prompt=always&PlatformPrivacyWs1=minimal&";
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

	FILE *f = fopen(CHIAKIPS4_PSN_FILE, "w");
	if(f)
	{
		fprintf(f, "account_id=%s\nrefresh_token=%s\naccess_token=%s\naccess_expires=%lld\n", account_b64, refresh, access,
			(long long)time(NULL) + expires_in);
		fclose(f);
	}
	json_object_put(aj);
	json_object_put(tj);
	return true;
}

bool psn_account_id(char *account_b64, size_t size)
{
	FILE *f = fopen(CHIAKIPS4_PSN_FILE, "r");
	if(!f)
		return false;
	char line[2048];
	bool ok = false;
	while(!ok && fgets(line, sizeof(line), f))
	{
		line[strcspn(line, "\r\n")] = '\0';
		if(!strncmp(line, "account_id=", 11) && line[11])
		{
			snprintf(account_b64, size, "%s", line + 11);
			ok = true;
		}
	}
	fclose(f);
	return ok;
}
