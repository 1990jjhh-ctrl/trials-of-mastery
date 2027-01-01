#!/usr/bin/env bash
# Builds stat-menu.swf, the stat menu's movie, from stat-menu.xml and scripts/.
# The finished file is committed, so only who changes its sources runs this.
#
# Usage: build-swf.sh           rebuild stat-menu.swf
#        build-swf.sh --check   only check that it matches its sources
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
TOOLS="$ROOT/build/swf-tools"
MOVIE="$HERE/stat-menu.swf"

if (($# > 1)) || [[ "${1:---check}" != "--check" ]]; then
	echo "Usage: build-swf.sh [--check]" >&2
	exit 2
fi

"$ROOT/scripts/fetch-swf-tools.sh"

WORK="$(mktemp -d -p "$ROOT/build")"
trap 'rm -rf "$WORK"' EXIT
mkdir "$WORK/home"

# FFDec keeps its settings in the home folder; give it one of its own.
ffdec() {
	"$TOOLS/jre/bin/java" -Djava.awt.headless=true -Duser.home="$WORK/home" -Djava.io.tmpdir="$WORK" \
		-jar "$TOOLS/ffdec/ffdec-cli.jar" "$@"
}

ffdec -xml2swf "$HERE/stat-menu.xml" "$WORK/skeleton.swf"
ffdec -importScript "$WORK/skeleton.swf" "$WORK/stat-menu.swf" "$HERE/scripts"
# FFDec leaves a script it cannot compile out, but still ends with success.
ffdec -export script "$WORK/exported" "$WORK/stat-menu.swf" >/dev/null
if ! grep -q "function ShowPage" "$WORK/exported/scripts/frame_1/DoAction.as"; then
	echo "FFDec did not compile the script, see its output above" >&2
	exit 1
fi

if (($# == 0)); then
	cp "$WORK/stat-menu.swf" "$MOVIE"
	sha256sum "$MOVIE"
	exit 0
fi
sha256sum "$MOVIE" "$WORK/stat-menu.swf"
if ! cmp "$MOVIE" "$WORK/stat-menu.swf"; then
	echo "stat-menu.swf does not match its sources: run modules/stats/menu/build-swf.sh and commit the result" >&2
	exit 1
fi
echo "stat-menu.swf matches its sources"
