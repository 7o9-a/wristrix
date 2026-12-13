#!/bin/sh
# Checks the web page in a real browser, with the built image (./build.sh) and Continuwuity behind an identity
# provider. Screenshots go to the folder given as the first argument.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
shots=${1:?folder for screenshots}; mkdir -p "$shots"
net=wristrix-test
trap '"$here/run.sh" stop' EXIT INT TERM
key=$(TEST_PREPARE=yes "$here/run.sh" oidc -test.run TestDelegated | sed -n 's/^RECOVERY KEY: //p')
[ -n "$key" ] || { echo "could not prepare the accounts"; exit 1; }
tmp=$(mktemp -d)
docker cp -q $net-proxy:/data/caddy/pki/authorities/local/root.crt "$tmp/ca.crt"
docker create --name $net-image --network $net --read-only --tmpfs /tmp --cap-drop ALL --security-opt no-new-privileges:true \
	-v /app/data -e BASE_URL=https://pebble.test -e ALLOWED_HOMESERVERS=test.local -e "MASTER_KEY=$(head -c 32 /dev/urandom | base64)" \
	-e SSL_CERT_FILE=/tmp/ca.crt -e "CA=$(cat "$tmp/ca.crt")" "${IMAGE:-wristrix}" \
	sh -c 'echo "$CA" >/tmp/ca.crt && exec /app/bridge' >/dev/null
docker start $net-image >/dev/null
docker create --name $net-browser --network $net --ipc host -w /t -e "KEY=$key" mcr.microsoft.com/playwright:v1.56.0-noble \
	sh -c 'npm i --silent --no-save playwright@1.56.0 >/dev/null && node web.js' >/dev/null
mkdir "$tmp/t" && cp "$here/web.js" "$here/../watch/src/config/settings.html" "$here"/../watch/src/pkjs/*.js "$tmp/t/" && docker cp -q "$tmp/t" $net-browser:/
code=0; docker start -a $net-browser || code=$?
docker cp -q $net-browser:/t/shots/. "$shots" || true
echo "--- bridge log"; docker logs $net-image 2>&1 | tail -30
rm -rf "$tmp"
exit $code
