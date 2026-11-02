#!/usr/bin/env bash
# Pull /data/chiakips4/boot.log from the console → _boot_latest.log.
set -euo pipefail
. "$(dirname "$0")/env.sh"
cd "$(dirname "$0")/.."
curl -sS --fail -u anonymous: --connect-timeout 10 -o _boot_latest.log "$(ps4_ftp_base)/data/chiakips4/boot.log"
cat _boot_latest.log
