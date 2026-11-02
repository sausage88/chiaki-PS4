#!/usr/bin/env bash
# Upload the PKG over GoldHEN FTP to /data/pkg/. Install it from GoldHEN's Package Installer.
#   upload.sh <file.pkg>
set -euo pipefail
. "$(dirname "$0")/env.sh"
pkg="${1:?usage: upload.sh <file.pkg>}"
curl -sS --fail -u anonymous: --ftp-create-dirs --connect-timeout 10 -T "$pkg" "$(ps4_ftp_base)/data/pkg/$(basename "$pkg")"
echo "uploaded $pkg -> $PS4_HOST:/data/pkg/$(basename "$pkg")"
