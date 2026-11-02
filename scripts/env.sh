# Sourced by the scripts. Override in local.env (gitignored) or the environment.
_here="$(cd "$(dirname "${BASH_SOURCE[0]:-$0}")/.." && pwd)"
[ -f "$_here/local.env" ] && . "$_here/local.env"
# Same console as the SourceEngine port: reuse its local.env when ours is missing.
[ ! -f "$_here/local.env" ] && [ -f "$_here/../SourceEngine/ps4/local.env" ] && . "$_here/../SourceEngine/ps4/local.env"
export PS4_HOST="${PS4_HOST:-192.168.1.100}"
export PS4_FTP_PORT="${PS4_FTP_PORT:-2121}"
ps4_ftp_base() { echo "ftp://${PS4_HOST}:${PS4_FTP_PORT}"; }
unset _here
