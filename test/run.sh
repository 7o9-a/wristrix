#!/bin/sh
# Runs the bridge's integration test against a fresh homeserver in Docker.
# Everything runs in containers on a network of its own and is removed afterwards.
#
#   run.sh           Continuwuity with its own accounts
#   run.sh oidc      Continuwuity with a separate identity provider (Dex)
#   run.sh synapse   Synapse with passwords
#   run.sh sso       Synapse with a separate identity provider (Dex), the older way
#   run.sh all       all of these
#   run.sh demo      keeps a pretend world running at http://demo:8080, for emulator.sh
#   run.sh stop      removes everything
set -eu
here=$(cd "$(dirname "$0")" && pwd)
cd "$here/../bridge"
mode=password
case "${1:-}" in oidc | synapse | sso | demo | stop | all) mode=$1; shift ;; esac
if [ "$mode" = all ]; then
	for m in password oidc synapse sso; do echo "=== $m"; "$here/run.sh" $([ $m = password ] || echo $m) "$@"; done
	exit
fi
net=wristrix-test
hs=$net-homeserver; proxy=$net-proxy; runner=$net-runner; idp=$net-idp
continuwuity=${CONTINUWUITY_IMAGE:-forgejo.ellis.link/continuwuation/continuwuity:latest}
synapse=${SYNAPSE_IMAGE:-matrixdotorg/synapse:latest}
cleanup() { docker rm -f $hs $proxy $runner $idp $net-emulator $net-image $net-browser $net-android $net-sable $net-element >/dev/null 2>&1 || true; docker network rm $net >/dev/null 2>&1 || true; }
cleanup
[ "$mode" = stop ] && exit
out=$(mktemp -d)
[ "$mode" = demo ] || [ -n "${TEST_PREPARE:-}" ] || trap 'cleanup; rm -rf "$out"' EXIT INT TERM
export GOTOOLCHAIN=go1.27.4
go test -c -tags "goolm sqlite_fts5" -o "$out/bridge.test" .
docker network create $net >/dev/null

delegated=
if [ "$mode" = oidc ] || [ "$mode" = sso ]; then
	delegated=$mode
	hash=$(docker run --rm caddy:2-alpine caddy hash-password --plaintext 'correct horse battery')
	cat >"$out/dex.yaml" <<-YAML
		issuer: http://idp:5556/dex
		storage: {type: memory}
		web: {http: 0.0.0.0:5556}
		oauth2: {skipApprovalScreen: true}
		enablePasswordDB: true
		staticClients:
		  - {id: homeserver, name: Homeserver, secret: not-a-secret, redirectURIs: ["https://test.local/_continuwuity/oidc/complete", "https://test.local/_synapse/client/oidc/callback"]}
		staticPasswords:
		  - {email: anna, username: anna, preferredUsername: anna, userID: "1", hash: "$hash"}
		  - {email: admin, username: admin, preferredUsername: admin, userID: "3", hash: "$hash"}
		  - {email: ben, username: ben, preferredUsername: ben, userID: "2", hash: "$hash"}
	YAML
	docker create --name $idp --network $net --network-alias idp ghcr.io/dexidp/dex:latest dex serve /dex.yaml >/dev/null
	chmod a+r "$out/dex.yaml"
	docker cp -q "$out/dex.yaml" $idp:/dex.yaml
	docker start $idp >/dev/null
	sleep 1
fi

case $mode in
synapse | sso)
	cat >"$out/homeserver.yaml" <<-YAML
		server_name: test.local
		public_baseurl: https://test.local/
		signing_key_path: /data/signing.key
		media_store_path: /data/media
		report_stats: false
		trusted_key_servers: []
		database: {name: sqlite3, args: {database: /data/homeserver.db}}
		listeners: [{port: 8008, type: http, x_forwarded: true, bind_addresses: [0.0.0.0], resources: [{names: [client]}]}]
		macaroon_secret_key: test
		form_secret: test
		enable_registration: true
		enable_registration_without_verification: true
		rc_login: {address: {per_second: 100, burst_count: 100}, account: {per_second: 100, burst_count: 100}, failed_attempts: {per_second: 100, burst_count: 100}}
		rc_registration: {per_second: 100, burst_count: 100}
		rc_message: {per_second: 100, burst_count: 100}
	YAML
	[ -z "$delegated" ] || cat >>"$out/homeserver.yaml" <<-YAML
		password_config: {enabled: false}
		sso: {client_whitelist: ["https://bridge.test/"]}
		oidc_providers:
		  - idp_id: dex
		    idp_name: Dex
		    issuer: http://idp:5556/dex
		    skip_verification: true
		    client_id: homeserver
		    client_secret: not-a-secret
		    scopes: [openid, profile]
		    user_mapping_provider: {config: {localpart_template: "{{ user.name }}"}}
	YAML
	docker create --name $hs --network $net --entrypoint sh $synapse -c \
		'mkdir -p /data && python -m synapse.app.homeserver -c /homeserver.yaml --generate-keys && exec python -m synapse.app.homeserver -c /homeserver.yaml' >/dev/null
	docker cp -q "$out/homeserver.yaml" $hs:/homeserver.yaml
	docker start $hs >/dev/null
	;;
*)
	set -- "$@"
	docker run -d --name $hs --network $net --tmpfs /var/lib/continuwuity \
		-e CONTINUWUITY_SERVER_NAME=test.local -e CONTINUWUITY_DATABASE_PATH=/var/lib/continuwuity \
		-e CONTINUWUITY_ADDRESS=0.0.0.0 -e CONTINUWUITY_PORT=8008 -e CONTINUWUITY_ALLOW_FEDERATION=false \
		-e CONTINUWUITY_ALLOW_REGISTRATION=true -e CONTINUWUITY_REGISTRATION_TOKEN=testtoken \
		-e 'CONTINUWUITY_TRUSTED_SERVERS=[]' -e 'CONTINUWUITY_WELL_KNOWN={client="https://test.local"}' \
		$([ -z "$delegated" ] || echo "-e CONTINUWUITY_OAUTH__OIDC__DISCOVERY_URL=http://idp:5556/dex -e CONTINUWUITY_OAUTH__OIDC__CLIENT_ID=homeserver -e CONTINUWUITY_OAUTH__OIDC__CLIENT_SECRET=not-a-secret") \
		"$continuwuity" >/dev/null
	;;
esac
docker run -d --name $proxy --network $net --network-alias test.local --network-alias pebble.test --network-alias sable.test --network-alias element.test caddy:2-alpine sh -c \
	"printf 'test.local {\n tls internal\n reverse_proxy $hs:8008\n}\npebble.test {\n tls internal\n reverse_proxy $net-image:8080\n}\nsable.test {\n tls internal\n reverse_proxy $net-sable:8080\n}\nelement.test {\n tls internal\n reverse_proxy $net-element:80\n}\n' >/etc/caddy/Caddyfile && exec caddy run --config /etc/caddy/Caddyfile" >/dev/null
token=
for _ in $(seq 120); do
	if docker exec $proxy test -f /data/caddy/pki/authorities/local/root.crt &&
		docker exec $proxy wget -qO- http://$hs:8008/_matrix/client/versions >/dev/null 2>&1; then
		case $mode in password | demo) ;; *) break ;; esac
		# The first account needs the token from the log
		token=$(docker logs $hs 2>&1 | sed 's/\x1b\[[0-9;]*m//g' | sed -n 's/.*registration token \([A-Za-z0-9]*\).*/\1/p' | head -1)
		[ -n "$token" ] && break
	fi
	sleep 0.5
done
[ -z "$token" ] || token=$token,testtoken
docker cp -q $proxy:/data/caddy/pki/authorities/local/root.crt "$out/ca.crt"
demo=
if [ "$mode" = demo ]; then
	demo=yes
	cp ../watch/build/watch.pbw "$out/wristrix.pbw"
	[ ! -f ../dist/wristrix.apk ] || cp ../dist/wristrix.apk "$out/"
	set -- -test.run TestDemo -test.timeout 24h "$@"
fi
chmod -R a+rX "$out"
docker create --name $runner --network $net --network-alias demo ${demo:+-e TEST_DEMO=:8080} -e "TEST_DEMO_LANG=${DEMO_LANG:-en}" \
	-e TEST_HOMESERVER=https://test.local -e "TEST_DELEGATED=$delegated" -e "TEST_PREPARE=${TEST_PREPARE:-}" -e "TEST_REGISTRATION_TOKENS=$token" \
	-e SSL_CERT_FILE=/t/ca.crt -e "LOG_LEVEL=${LOG_LEVEL:-warn}" debian:trixie-slim /t/bridge.test -test.v "$@" >/dev/null
docker cp -q "$out" $runner:/t
if [ -n "$demo" ]; then
	rm -rf "$out"
	docker start $runner >/dev/null
	timeout 60 sh -c "until docker logs $runner 2>&1 | grep -q 'demo is ready'; do sleep 1; done" || { docker logs $runner; exit 1; }
	echo "Demo is running. Stop it with: test/run.sh stop"
else
	docker start -a $runner || { echo "--- homeserver log"; docker logs --tail 25 $hs; exit 1; }
fi
