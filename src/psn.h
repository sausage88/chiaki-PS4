// PSN sign-in (rung 06): the OAuth flow of chiaki-ng's gui/src/psntoken.cpp and scripts/psn-account-id.py,
// over curl + mbedtls. One sign-in gives the AccountID (for linking with the PS5) and the refresh token
// (for Remote Play over the internet), kept in /data/chiakips4/psn.txt. The PS4 itself never signs in.
#ifndef CHIAKIPS4_PSN_H
#define CHIAKIPS4_PSN_H

#include <stdbool.h>
#include <stddef.h>

#define CHIAKIPS4_PSN_FILE "/data/chiakips4/psn.txt"
#define PSN_REDIRECT_URL   "https://remoteplay.dl.playstation.net/remoteplay/redirect"

// The page the phone opens to sign in (Sony's, with chiaki-ng's client and scopes).
const char *psn_login_url(void);

// `redirect` is the address of Sony's "redirect" page after the sign-in (or just its code=...).
// Trades the code for tokens, asks for the account, saves psn.txt. account_b64: 8 bytes as base64.
// *code_bad (06.06): the failure is the code itself (none in the address, or Sony's invalid_grant: expired
// or used), so a new sign-in is needed.
bool psn_sign_in(const char *redirect, char *account_b64, size_t account_size, char *err, size_t err_size,
	bool *code_bad);

// AccountID from psn.txt, if signed in before.
bool psn_account_id(char *account_b64, size_t size);

// 06.13: signed in with a device id (duid), which play over the internet needs; false for older sign-ins.
bool psn_remote_ready(void);

// 06.11: a valid access token for Remote Play over the internet (holepunch): the saved one, or a new one
// from the refresh token (saved back). *signed_out: no sign-in, or Sony refused the refresh token.
bool psn_access_token(char *out, size_t size, char *err, size_t err_size, bool *signed_out);

#endif
