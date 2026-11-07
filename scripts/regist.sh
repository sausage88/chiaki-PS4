#!/usr/bin/env bash
# Ask the running chiakiPs4 to register with the PS5: uploads /data/chiakips4/regist.txt over FTP.
# The app picks it up within a second and writes the result to boot.log and hosts.txt.
#   regist.sh <PIN>                 # AccountID from CHIAKI_ACCOUNT_ID (local.env)
#   regist.sh <PIN> <AccountID>     # base64, from `make account-id`
# PIN: PS5 → Settings → System → Remote Play → Link Device (8 digits, valid for a few minutes).
set -euo pipefail
. "$(dirname "$0")/env.sh"
pin="${1:?usage: regist.sh <PIN> [AccountID]}"
account="${2:-${CHIAKI_ACCOUNT_ID:-}}"
pin="${pin//[^0-9]/}"
[ ${#pin} = 8 ] || { echo "PIN must be 8 digits"; exit 1; }
[ -n "$account" ] || { echo "no AccountID: pass it or set CHIAKI_ACCOUNT_ID in local.env (make account-id)"; exit 1; }
tmp="$(mktemp)"
trap 'rm -f "$tmp"' EXIT
printf 'account_id=%s\npin=%s\n' "$account" "$pin" > "$tmp"
curl -sS --fail -u anonymous: --ftp-create-dirs --connect-timeout 10 -T "$tmp" "$(ps4_ftp_base)/data/chiakips4/regist.txt"
echo "sent regist.txt (pin $pin) → the app registers within a second; then: make fetch-log"
