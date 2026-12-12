#!/usr/bin/env bash
# Writes the release text for TAG to stdout, listing the downloads the release has right now.
# Usage: release-notes.sh TAG OWNER/REPO   (needs GH_TOKEN; ASSETS="..." overrides the lookup, for testing)
set -u
TAG="$1"
REPO="$2"
if [ -z "${ASSETS+x}" ]; then
	ASSETS="$(gh release view "$TAG" --repo "$REPO" --json assets --jq '.assets[].name' 2>/dev/null)"
fi

row() {
	local name
	name="$(printf '%s\n' "$ASSETS" | grep -F -- "$1" | head -n 1)"
	[ -n "$name" ] && printf '| `%s` | %s |\n' "$name" "$2"
}

cat <<EOF
reVC with full PS5 DualSense support: lightbar, player LEDs, adaptive triggers, HD haptics, the controller speaker, gyro aiming, the touchpad map and modern pad controls.

**You need your own copy of GTA Vice City.** These downloads contain no game files: unpack the one for your system into your Vice City folder. The README-DualSense.txt inside has the details, and the [full guide](https://github.com/${REPO}/blob/${TAG}/docs/DualSenseFX.md) covers every feature and setting.

| Download | System |
|---|---|
EOF
row "-linux-x64" "Linux x64 (needs GLFW, OpenAL and mpg123 from your distribution; SDL3 is included)"
row "-windows-x64" "Windows 10/11 x64"
row "-macos-arm64" "macOS 15+ on Apple Silicon (not signed by Apple: right-click → Open the first time)"
if ! printf '%s\n' "$ASSETS" | grep -qF -- "-macos-arm64"; then
	printf '\nThe macOS (Apple Silicon) build will be added here as soon as GitHub has a Mac machine free to build it.\n'
fi
cat <<EOF

Everything works with the DualSense on a USB cable. Over Bluetooth you get the lightbar, LEDs, adaptive triggers, rumble, gyro and touchpad; HD haptics and the speaker need USB.

Built on [reVC](https://github.com/mrxenginner/reVC) by the re3 team, from mrxenginner's fork.
EOF
