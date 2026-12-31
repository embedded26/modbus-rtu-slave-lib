#!/bin/sh
# Gets the lwIP source into a folder, .lwip by default. Needs git.
#
# It is a commit of the main branch and not the release 2.2.1, because 2.2.1 lacks
# later fixes for damaged and hostile TCP and IP packets, among them the one for
# CVE-2026-147166. Change this to 2.2.2 or newer once that is released.
# The commit identifier is also the checksum: git refuses other content.
set -eu

commit=${LWIP_COMMIT:-af676ca4fc19cdd4f2950a0ec3c8c2828ee7ef75}
folder=${1:-.lwip}

if [ -f "$folder/version" ] && [ "$(cat "$folder/version")" = "$commit" ]; then
	exit 0
fi

rm -rf "$folder"
git init --quiet "$folder"
git -C "$folder" fetch --quiet --depth 1 https://github.com/lwip-tcpip/lwip.git "$commit"
git -C "$folder" -c advice.detachedHead=false checkout --quiet FETCH_HEAD
echo "$commit" > "$folder/version"
