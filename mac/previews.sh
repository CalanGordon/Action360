#!/bin/sh
# mac/previews.sh
#
# Fetches the pictures the latest build drew of the set into previews/, which git ignores: the build's baker
# (tools/bake_preview.c) draws the set from a few places on GitHub's machine and .github/workflows/build.yml puts the
# pictures on the release "latest" as preview_<name>.jpg, even when the app's own build then fails. They show where
# things stand and roughly how the light falls before the console does; they are not the console's picture.
set -eu
. "$(dirname "$0")/lib.sh"

case "${1:-}" in
-h | --help)
	sed -n '2,7s/^# \{0,1\}//p' "$0"
	exit 0
	;;
esac

repo_init
make_tmp

gh_api /releases/tags/latest >"$TMP/release.json" 2>"$TMP/api.err" ||
	die "$SLUG has no release 'latest' to fetch ($(cat "$TMP/api.err")): has a build passed yet? https://github.com/$SLUG/actions"

mkdir -p "$ROOT/previews"
rm -f "$ROOT"/previews/preview_*
count=0
i=0
while name=$(json "$TMP/release.json" "assets.$i.name"); do
	case "$name" in
	preview_*.jpg | preview_build.txt)
		url=$(json "$TMP/release.json" "assets.$i.url") || die "the release 'latest' gives no address for $name"
		if gh_download "$url" "$ROOT/previews/$name" 2>"$TMP/download.err"; then
			case "$name" in
			*.jpg)
				say "previews/$name"
				count=$((count + 1))
				;;
			esac
		else
			warn "couldn't fetch $name ($(cat "$TMP/download.err"))"
		fi
		;;
	esac
	i=$((i + 1))
done
[ "$count" -gt 0 ] || die "the release 'latest' holds no previews: https://github.com/$SLUG/releases/tag/latest"
if [ -f "$ROOT/previews/preview_build.txt" ]; then
	commit=$(sed -n 's/^commit=//p' "$ROOT/previews/preview_build.txt" | cut -c1-7)
	head=$(git -C "$ROOT" rev-parse HEAD 2>/dev/null | cut -c1-7)
	say "drawn by the build of commit $commit (HEAD is $head)"
fi
