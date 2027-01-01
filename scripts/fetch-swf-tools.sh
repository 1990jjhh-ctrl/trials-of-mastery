#!/usr/bin/env bash
# Fetches the tools that build a menu's .swf: the JPEXS decompiler (FFDec) and
# the Java runtime it runs on. They are build tools only and never shipped.
#
# The archives stay in build/swf-tools/downloads. Every run checks them against
# the checksums below and unpacks them anew, so nothing else is ever run:
#   build/swf-tools/ffdec/ffdec-cli.jar
#   build/swf-tools/jre/bin/java
set -euo pipefail

FFDEC_URL="https://github.com/jindrapetrik/jpexs-decompiler/releases/download/version26.7.0/ffdec_cli_26.7.0.zip"
FFDEC_SHA256="f9ae9be3a88d821b18ba26eec6c552ddd1e6fbb7943b9af833379d1bcbdebc20"
# Eclipse Temurin, Linux x64. Its checksum is published next to the archive, as
# <url>.sha256.txt.
JRE_URL="https://github.com/adoptium/temurin21-binaries/releases/download/jdk-21.0.13.1%2B2/OpenJDK21U-jre_x64_linux_hotspot_21.0.13.1_2.tar.gz"
JRE_SHA256="18f44fab9065217f3ba61d0eef8a7b5f3c3713aa7293001b0d4ac10ede3850f0"

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TOOLS="$ROOT/build/swf-tools"
DOWNLOADS="$TOOLS/downloads"

has_checksum() {
	[[ -f "$1" ]] && echo "$2  $1" | sha256sum --check --status
}

# fetch <url> <sha256> <file>: downloads the file unless it is there already.
fetch() {
	has_checksum "$3" "$2" && return 0
	curl --fail --silent --show-error --location --retry 3 --output "$3.part" "$1"
	if ! has_checksum "$3.part" "$2"; then
		echo "Wrong SHA-256 for $1: expected $2, got $(sha256sum "$3.part" | cut -d ' ' -f 1)" >&2
		rm "$3.part"
		return 1
	fi
	mv "$3.part" "$3"
}

fetch_ffdec() {
	local archive="$DOWNLOADS/ffdec.zip"
	fetch "$FFDEC_URL" "$FFDEC_SHA256" "$archive"
	unzip -q "$archive" -d "$TOOLS/ffdec"
}

fetch_jre() {
	local archive="$DOWNLOADS/jre.tar.gz"
	fetch "$JRE_URL" "$JRE_SHA256" "$archive"
	mkdir "$TOOLS/jre"
	tar -xzf "$archive" -C "$TOOLS/jre" --strip-components=1
}

rm -rf "$TOOLS/ffdec" "$TOOLS/jre"
mkdir -p "$DOWNLOADS"
fetch_ffdec &
ffdec_pid=$!
fetch_jre &
jre_pid=$!
failed=0
wait "$ffdec_pid" || failed=1
wait "$jre_pid" || failed=1
exit "$failed"
