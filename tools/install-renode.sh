#!/bin/sh
# Installs the Renode emulator and its test runner into a folder, .renode by default.
# Needs curl and Python 3 with venv. The download is pinned and checked.
set -eu

version=1.17.1
sha256=ac94177678f0ad8f76f0a95bb1b8ad666b448d9a71545b1a06c80b3a847f8d9c
folder=${1:-.renode}

if [ -f "$folder/version" ] && [ "$(cat "$folder/version")" = "$version" ]; then
	exit 0
fi

rm -rf "$folder"
mkdir -p "$folder/app"
curl --fail --location --silent --show-error --retry 3 --output "$folder/renode.tar.gz" \
	"https://github.com/renode/renode/releases/download/v$version/renode-$version.linux-portable.tar.gz"
echo "$sha256  $folder/renode.tar.gz" | sha256sum --check --quiet
tar -xzf "$folder/renode.tar.gz" -C "$folder/app" --strip-components=1
rm "$folder/renode.tar.gz"

python3 -m venv "$folder/python"
"$folder/python/bin/pip" install --quiet --disable-pip-version-check -r "$folder/app/tests/requirements.txt"
echo "$version" > "$folder/version"
