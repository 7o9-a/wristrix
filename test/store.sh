#!/bin/sh
# Takes the screenshots for the appstore and the README, from the app in dist/: store.sh, or store.sh emery
# Then draw the banners with: uv run tools/icons.py
set -eu
cd "$(dirname "$0")"
export SCALE=1 DEMO_LANG=en
E=./emulator.sh; box=wristrix-test-emulator; out=../store
trap './run.sh stop' EXIT INT TERM
press() { $E pebble emu-button click "$@" >/dev/null; sleep 1.5; }
for p in ${*:-gabbro emery flint}; do
	./run.sh demo >/dev/null
	$E start "$p" >/dev/null 2>&1; sleep 8
	shot() { $E shot "$out/${p}_$1.png"; }
	$E demo link; sleep 5
	$E demo 'photo?who=clara&room=clara&text=Made%20it!'; sleep 9
	press select --duration 900; press select; sleep 5; shot 2
	press back; press back
	$E demo 'say?who=ben&room=ben&text=Are%20you%20coming%20tonight%3F%20We%20start%20at%20eight%20%F0%9F%8D%95'; sleep 5; shot 1
	press select --duration 900; shot 4
	press back; press back; sleep 2; shot 3
	[ "$p" != flint ] || { press select; press select --duration 900; press up; press select; shot 5; continue; }
	# The settings page can't be reached here, so put the choice into the app: light blue on black
	docker exec -i $box python3 - <<-'P'
		import zipfile
		with zipfile.ZipFile('/app.pbw') as old, zipfile.ZipFile('/look.pbw', 'w', zipfile.ZIP_DEFLATED) as new:
		    for name in old.namelist():
		        data = old.read(name)
		        if name.endswith('pebble-js-app.js'):
		            data = data.replace(b"this.storage.getItem('colour')", b"'6'").replace(b"this.storage.getItem('dark')", b"'1'")
		        new.writestr(name, data)
	P
	docker exec $box pebble install --emulator "$p" --vnc /look.pbw >/dev/null; sleep 9
	$E demo 'say?who=ben&room=ben&text=I%20keep%20a%20seat%20for%20you'; sleep 6; shot 5
done
