#!/bin/sh
# mac/cyberduck.sh [xbox-ip]
#
# Opens the app's folder on the console, Hdd1:\Apps\<repository name>\, in Cyberduck: to look at what is there, drag a
# file over or fetch one by hand. Cyberduck is optional and nothing else here uses it: mac/deploy.sh and mac/log.sh
# copy over FTP with curl, which macOS ships. Cyberduck asks for the FTP password itself and can keep it in the
# Keychain; this script only gives it the address and the login's name.
#
# Leave the app first: Aurora's FTP server only runs while Aurora is on screen.
set -eu
. "$(dirname "$0")/lib.sh"

CYBERDUCK_ID=ch.sudo.cyberduck

case "${1:-}" in
-h | --help)
	sed -n '2,9s/^# \{0,1\}//p' "$0"
	exit 0
	;;
esac

repo_init
make_tmp
xbox_config "${1:-}"
ftp_check

# The app's folder is there once the app was deployed; before that, open the nearest folder that is.
folder=
for candidate in "$XBOX_APPS_DIR/$REPO/" "$XBOX_APPS_DIR/"; do
	if ftp_curl --max-time 30 -l -o /dev/null "ftp://$XBOX_IP/$candidate" 2>/dev/null; then
		folder=$candidate
		break
	fi
done
[ "$folder" = "$XBOX_APPS_DIR/$REPO/" ] ||
	warn "$XBOX_APPS_DIR/$REPO isn't on the console yet (mac/deploy.sh makes it): opening /$folder instead"

# The login's name goes into the address only if it needs no escaping there. The password never does.
case "$FTP_USER" in
*[!A-Za-z0-9._-]*) url="ftp://$XBOX_IP/$folder" ;;
*) url="ftp://$FTP_USER@$XBOX_IP/$folder" ;;
esac

open -b "$CYBERDUCK_ID" "$url" 2>"$TMP/open.err" ||
	die "couldn't open Cyberduck ($(tr '\n' ' ' <"$TMP/open.err")): is it installed? It is optional: mac/deploy.sh and mac/log.sh copy without it"
say "Opened /$folder on the console in Cyberduck"
