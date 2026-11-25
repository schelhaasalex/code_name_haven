#!/usr/bin/env sh
# The station's site, put together in public/: the page, the firmware
# (scripts/station-firmware.sh made it), the card (scripts/card/postcard.html)
# and the app's fonts — each one file in the repo, not a copy of it.
#
# Vercel runs this with the project's root at station/. SUPABASE_URL is the
# project's environment variable; the domain on the cards is read from
# project.yml, as scripts/dock-tags.sh reads it.
set -eu
cd "$(dirname "$0")"
: "${SUPABASE_URL:?is not set}"

domain=$(sed -n 's/^[[:space:]]*LINK_DOMAIN:[[:space:]]*\([^[:space:]#]*\).*/\1/p' ../project.yml | head -1)
[ -n "$domain" ] || { echo "No LINK_DOMAIN in project.yml" >&2; exit 1; }
# "No app yet? …" only once the page a scan opens can send someone to the app.
store=""
grep -q 'var STORE_URL = "[^"]' ../links/index.html && store="No app yet? The same scan takes you to it."

rm -rf public && mkdir -p public/fonts
cp index.html station.js public/
cp -R firmware public/firmware
cp ../scripts/card/postcard.html public/card.html
cp ../ReclaimKit/Sources/ReclaimKit/Resources/Fonts/Fraunces.ttf ../ReclaimKit/Sources/ReclaimKit/Resources/Fonts/WorkSans.ttf public/fonts/
cat > public/config.js <<JS
window.STATION = {
  domain: "$domain",
  store: "$store",
  api: "${SUPABASE_URL%/}/functions/v1/station"
};
JS
echo "station: firmware $(sed -n 's/.*"version": "\([^"]*\)".*/\1/p' firmware/manifest.json), cards for $domain"
